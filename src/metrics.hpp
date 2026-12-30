#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tray {
enum class Measure { None, Cpu, Memory, Paging, Gpu, Engine, Dedicated };

struct Source {
    Measure type = Measure::None;
    std::uint64_t adapter = 0;
    bool operator==(const Source&) const = default;
    bool graphics() const { return type==Measure::Gpu || type==Measure::Engine || type==Measure::Dedicated; }
    std::wstring encode() const {
        switch (type) {
        case Measure::Cpu: return L"cpu";
        case Measure::Memory: return L"ram";
        case Measure::Paging: return L"page";
        case Measure::Gpu: return L"gpu";
        case Measure::Engine: return L"gpu-"+std::to_wstring(adapter);
        case Measure::Dedicated: return L"vram-"+std::to_wstring(adapter);
        default: return {};
        }
    }
    static std::optional<Source> parse(std::wstring_view token) {
        for (auto type : {Measure::Cpu,Measure::Memory,Measure::Paging,Measure::Gpu})
            if (token == Source{type}.encode()) return Source{type};
        const bool gpu = token.starts_with(L"gpu-");
        if (!gpu && !token.starts_with(L"vram-")) return {};
        token.remove_prefix(gpu ? 4 : 5);
        std::uint64_t id = 0;
        for (auto c : token) {
            if (c<L'0' || c>L'9' || id>(UINT64_MAX-(c-L'0'))/10) return {};
            id = id*10+(c-L'0');
        }
        if (!id) return {};
        return Source{gpu ? Measure::Engine : Measure::Dedicated,id};
    }
};

enum class MetricStyle { Default, Line, Area, Bars };
inline constexpr std::wstring_view styleCodes = L"dlab";

struct CardSpec {
    Source first, second;
    MetricStyle top = MetricStyle::Default, bottom = MetricStyle::Default;
    bool combined = false;
    bool operator==(const CardSpec&) const = default;
    bool single() const { return second.type==Measure::None; }
    // Keep the stored generic GPU binding so changing the paired VRAM
    // source follows that adapter. Explicit per-device choices always win.
    CardSpec resolved() const {
        auto card = *this;
        if (first.type==Measure::Gpu && second.type==Measure::Dedicated)
            card.first = {Measure::Engine,second.adapter};
        if (second.type==Measure::Gpu && first.type==Measure::Dedicated)
            card.second = {Measure::Engine,first.adapter};
        return card;
    }
    MetricStyle style(bool lower) const {
        const auto choice = lower ? bottom : top;
        if (combined && choice==MetricStyle::Default) return lower ? MetricStyle::Line : MetricStyle::Area;
        return choice;
    }
    bool styled() const { return combined || top!=MetricStyle::Default || bottom!=MetricStyle::Default; }
};
} // namespace tray
