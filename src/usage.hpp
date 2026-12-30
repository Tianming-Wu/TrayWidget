#pragma once
#include "metrics.hpp"
#include <windows.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace tray {
// GPU Engine instances are per process. Aggregate processes sharing a
// hardware engine, then take the busiest engine across all adapters.
inline int gpuPercent(const PDH_FMT_COUNTERVALUE_ITEM_W* items, DWORD count,
                      std::wstring_view adapter = {}) {
    std::map<std::wstring_view,double> totals;
    double peak = -1;
    for (DWORD i=0; i<count; ++i) {
        const auto& value = items[i].FmtValue;
        if (!items[i].szName || (value.CStatus != PDH_CSTATUS_VALID_DATA &&
            value.CStatus != PDH_CSTATUS_NEW_DATA) || !std::isfinite(value.doubleValue) ||
            value.doubleValue < 0) continue;
        const std::wstring_view id(items[i].szName);
        const auto begin = id.find(L"_luid_"), end = id.find(L"_engtype_");
        if (begin == id.npos || end == id.npos || begin >= end) continue;
        if (!adapter.empty() && !id.substr(begin+1).starts_with(adapter)) continue;
        auto& engine = totals[id.substr(begin,end-begin)];
        engine += value.doubleValue;
        peak = std::max(peak,engine);
    }
    return int(std::lround(std::min(100.,peak)));
}

struct Metric {
    int value = -1;
    // Empty slots and unavailable samples are gaps, distinct from a real 0%.
    using History = std::array<int,30>;
    History history = [] { History empty; empty.fill(-1); return empty; }();
    void push(int next) {
        value = next;
        std::move(history.begin()+1,history.end(),history.begin());
        history.back() = next;
    }
};

struct GraphicsCard {
    std::uint64_t id = 0;
    std::wstring model, luid;
    std::uint64_t capacity = 0;
    Metric engine, dedicated;
    bool detected = false;
};

struct Counters {
    Metric gpu, paging;
    std::vector<GraphicsCard> cards;
};

struct LoadData : Counters {
    Metric cpu, memory;
    const Metric& get(Source source) const {
        switch (source.type) {
        case Measure::Cpu: return cpu;
        case Measure::Memory: return memory;
        case Measure::Paging: return paging;
        case Measure::Gpu: return gpu;
        default:
            for (const auto& card : cards) if (card.id==source.adapter)
                return source.type==Measure::Engine ? card.engine : card.dedicated;
            static const Metric missing;
            return missing;
        }
    }
    std::wstring label(Source source) const {
        switch (source.type) {
        case Measure::Cpu: return L"CPU";
        case Measure::Memory: return L"内存";
        case Measure::Paging: return L"分页";
        case Measure::Gpu: return L"GPU";
        default:
            for (size_t i=0; i<cards.size(); ++i) if (cards[i].id==source.adapter)
                return (source.type==Measure::Engine ? L"GPU" : L"显存")+std::to_wstring(i);
            return source.type==Measure::Dedicated ? L"显存?" : L"GPU?";
        }
    }
};

inline std::vector<GraphicsCard> enumerateGraphics() {
    using Microsoft::WRL::ComPtr;
    std::vector<GraphicsCard> result;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return result;
    for (UINT i=0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(i,&adapter))) break;
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(adapter->GetDesc1(&d)) || d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ||
            !d.VendorId || !d.DeviceId || (!d.DedicatedVideoMemory && !d.SharedSystemMemory)) continue;
        // LUID joins the PDH instances for this boot. Persist the PCI model
        // and instance ordinal instead, so a changed LUID does not break cards.
        std::uint64_t id = (std::uint64_t(d.VendorId)<<32) | (std::uint64_t(d.DeviceId)<<16);
        while (std::any_of(result.begin(),result.end(),[&](const auto& a){ return a.id==id; })) ++id;
        wchar_t key[64]{};
        swprintf_s(key,L"luid_0x%08X_0x%08X_phys_",unsigned(d.AdapterLuid.HighPart),unsigned(d.AdapterLuid.LowPart));
        result.push_back({id,d.Description,key,d.DedicatedVideoMemory});
    }
    return result;
}

class HardwareQuery {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER engine = nullptr, dedicated = nullptr, paging = nullptr;
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> buffer;
    DWORD readArray(PDH_HCOUNTER counter) {
        if (!counter) return 0;
        DWORD bytes = DWORD(buffer.size()*sizeof(buffer[0])), count = 0;
        for (int attempt=0; attempt<3; ++attempt) {
            auto error = PdhGetFormattedCounterArrayW(counter,PDH_FMT_DOUBLE,&bytes,&count,
                                                       buffer.empty() ? nullptr : buffer.data());
            if (error == ERROR_SUCCESS) return count;
            if (error != PDH_MORE_DATA || !bytes) break;
            buffer.resize((bytes+sizeof(buffer[0])-1)/sizeof(buffer[0]));
            bytes = DWORD(buffer.size()*sizeof(buffer[0]));
        }
        return 0;
    }
public:
    Counters data;
    HardwareQuery(bool graphics,bool page) {
        if (graphics) data.cards = enumerateGraphics();
        if (PdhOpenQueryW(nullptr,0,&query)!=ERROR_SUCCESS) return;
        if (graphics) {
            PdhAddEnglishCounterW(query,LR"(\GPU Engine(*)\Utilization Percentage)",0,&engine);
            PdhAddEnglishCounterW(query,LR"(\GPU Adapter Memory(*)\Dedicated Usage)",0,&dedicated);
        }
        if (page) PdhAddEnglishCounterW(query,LR"(\Paging File(_Total)\% Usage)",0,&paging);
    }
    HardwareQuery(const HardwareQuery&) = delete;
    ~HardwareQuery() { if (query) PdhCloseQuery(query); }
    void sample() {
        const bool ok = query && PdhCollectQueryData(query)==ERROR_SUCCESS;
        PDH_FMT_COUNTERVALUE value{};
        const bool valid = ok && paging && PdhGetFormattedCounterValue(paging,PDH_FMT_DOUBLE,nullptr,&value)==ERROR_SUCCESS
                           && value.CStatus<=PDH_CSTATUS_NEW_DATA && std::isfinite(value.doubleValue);
        data.paging.push(valid ? int(std::lround(std::clamp(value.doubleValue,0.,100.))) : -1);
        const auto n = ok ? readArray(engine) : 0;
        data.gpu.push(gpuPercent(buffer.data(),n));
        for (auto& card : data.cards) card.engine.push(gpuPercent(buffer.data(),n,card.luid));
        const auto count = ok ? readArray(dedicated) : 0;
        for (auto& card : data.cards) {
            double bytes = -1;
            for (DWORD i=0; i<count; ++i) {
                const auto& item = buffer[i];
                if (item.szName && std::wstring_view(item.szName).starts_with(card.luid) &&
                    item.FmtValue.CStatus<=PDH_CSTATUS_NEW_DATA && item.FmtValue.doubleValue>=0)
                    bytes = std::max(0.,bytes)+item.FmtValue.doubleValue;
            }
            card.dedicated.push(card.capacity && bytes>=0 ?
                int(std::lround(std::min(100.,100.*bytes/card.capacity))) : -1);
            // A missed sample should not renumber the visible adapters.
            if (card.engine.value>=0 || card.dedicated.value>=0) card.detected = true;
        }
    }
};

struct LoadSampler {
    LoadData data;
    std::uint64_t lastIdle = 0, lastTotal = 0;
    bool graphicsEnabled = false, pagingEnabled = false;
    Counters latest;
    std::mutex guard;
    std::jthread worker;

    void enableCounters(bool graphics,bool paging) {
        if (graphics==graphicsEnabled && paging==pagingEnabled) return;
        worker = {};
        graphicsEnabled = graphics;
        pagingEnabled = paging;
        latest = {};
        static_cast<Counters&>(data) = {};
        if (!graphics && !paging) return;
        worker = std::jthread([this,graphics,paging](std::stop_token stop) {
            HardwareQuery sensor(graphics,paging);
            std::condition_variable_any wake;
            std::mutex mutex;
            std::unique_lock lock(mutex);
            while (!stop.stop_requested()) {
                sensor.sample();
                {
                    std::lock_guard publish(guard);
                    latest = sensor.data;
                    // Some virtual outputs mirror the physical adapter's
                    // description but have no PDH instances of their own.
                    std::erase_if(latest.cards,[](const auto& card) {
                        return !card.detected;
                    });
                }
                wake.wait_for(lock,stop,std::chrono::seconds(1),[]{ return false; });
            }
        });
    }

    void sample() {
        FILETIME idle{}, kernel{}, user{};
        int cpu = -1;
        if (GetSystemTimes(&idle, &kernel, &user)) {
            auto ticks = [](FILETIME t) {
                return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
            };
            const auto total = ticks(kernel) + ticks(user);
            const auto rest = ticks(idle);
            if (lastTotal && total > lastTotal && rest >= lastIdle) {
                const double busy = 1. - double(rest-lastIdle) / double(total-lastTotal);
                cpu = int(std::lround(100 * std::clamp(busy, 0., 1.)));
            }
            lastTotal = total;
            lastIdle = rest;
        }
        MEMORYSTATUSEX status{};
        status.dwLength = sizeof(status);
        data.cpu.push(cpu);
        data.memory.push(GlobalMemoryStatusEx(&status) ? int(status.dwMemoryLoad) : -1);
        std::lock_guard read(guard);
        static_cast<Counters&>(data) = latest;
    }
};
} // namespace tray
