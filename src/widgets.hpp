#pragma once
// Network sampling and graph adapted from Micula examples/chart/taskbar_network.cpp.
// See LICENSE-Micula.txt.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <micula/micula.h>
#include <chrono>
#include <map>

namespace tray {
using namespace micula;

struct Network final : Widget {
    struct Traffic { ULONG64 down, up; };
    Chart* plot;
    ChartSeries *down, *up;
    std::map<ULONG64, Traffic> previous;
    using Clock = std::chrono::steady_clock;
    Clock::time_point last;
    double sample = 0;
    bool numbersOnly = false;
    std::wstring receive = L"—", send = L"—";
    static constexpr float textLeft = 16;
    const float textRight;

    // Measure the format once in DIPs. Content changes must never move the plot.
    static float rateWidth(const Fonts& fonts) {
        float width = 0;
        for (const auto* unit : {L"B/s", L"KB/s", L"MB/s", L"GB/s"})
            for (const auto* number : {L"999 ", L"99.9 ", L"1000 "})
                width = std::max(width, fonts.Measure(fonts.caption, std::wstring(number) + unit));
        return std::ceil(width);
    }

    Network() : textRight(textLeft + rateWidth(CurrentFonts())) {
        plot = Add(new Chart);
        plot->height = 0;
        plot->SetAccessibleName(L"上传和下载速率，右键打开菜单");
        plot->xAxis.range = {-59, 0};
        plot->xAxis.gridVisible = plot->yAxis.gridVisible = false;
        down = &plot->AddArea();
        up = &plot->AddLine();
        for (auto *line : {down, up}) {
            line->SetCapacity(60);
            line->thickness = 1.5f;
        }
        SetLayout(new CustomLayout([this](Widget*, const Room&, const RectF& box) {
            const float start = textRight + 6;
            plot->visible = !numbersOnly && box.right - start >= 32;
            plot->rect = {start, 6, box.right - 4, box.bottom - 6};
        }));
    }

    void Paint(const Painter& p) override {
        down->color = Rgb(p.pal->dark ? 0x48caff : 0x006ac1);
        up->color = Rgb(p.pal->dark ? 0xffb65c : 0xba5300);
        auto box = rect;
        if (!plot->visible) box.left += std::max(0.f,(Width(box)-textRight-6)*.5f);
        const float mid = (box.top + box.bottom) * .5f;
        auto row = [&](float y, float direction, const std::wstring& rate, ColorF ink) {
            const float tip = y + direction * 4, x = box.left + 8;
            p.Line(x, y - direction * 4, x, tip, ink, 1.5f);
            for (float dx : {-3.5f, 3.5f}) p.Line(x+dx, tip-direction*3.5f, x, tip, ink, 1.5f);
            const float left = std::max(textLeft, textRight - p.MeasureWidth(rate, p.font->caption));
            p.Text(rate, {box.left+left, y-8, box.left+textRight+1, y+8}, p.font->caption, p.pal->textPrimary);
        };
        const float offset = std::min(9.f, Height(box) * .25f);
        row(mid-offset, -1, send, *up->color);
        row(mid+offset, 1, receive, *down->color);
    }

    static std::wstring Rate(double bytes) {
        const wchar_t *units[] = {L"B/s", L"KB/s", L"MB/s", L"GB/s"};
        int unit = 0;
        while (bytes >= 1000 && unit < 3) { bytes /= 1000; ++unit; }
        wchar_t value[40];
        swprintf(value, 40, L"%.*f %ls", unit && bytes < 99.95 ? 1 : 0, bytes, units[unit]);
        return value;
    }

    void sampleTraffic() {
        MIB_IF_TABLE2 *table = nullptr;
        if (GetIfTable2(&table) != NO_ERROR) {
            receive = send = L"—";
            Invalidate();
            return;
        }
        const auto now = Clock::now();
        std::map<ULONG64, Traffic> current;
        Traffic delta{};
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const auto &r = table->Table[i];
            if (r.OperStatus != IfOperStatusUp || !r.InterfaceAndOperStatusFlags.HardwareInterface ||
                r.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            const auto id = r.InterfaceLuid.Value;
            current[id] = {r.InOctets, r.OutOctets};
            const auto it = previous.find(id);
            if (it == previous.end()) continue;
            const auto before = it->second;
            if (r.InOctets >= before.down) delta.down += r.InOctets - before.down;
            if (r.OutOctets >= before.up) delta.up += r.OutOctets - before.up;
        }
        FreeMibTable(table);
        previous.swap(current);
        const double elapsed = std::chrono::duration<double>(now-last).count();
        const bool first = last == Clock::time_point{};
        last = now;
        if (first || elapsed <= 0) return;
        const double rx = delta.down / elapsed, tx = delta.up / elapsed;
        receive = Rate(rx);
        send = Rate(tx);
        sample += elapsed;
        down->Push(sample, rx);
        up->Push(sample, tx);
        plot->ScrollTo(sample, false);
        double peak = 1000;
        for (auto *line : {down, up})
            for (auto point : line->Data())
                if (point.x >= sample - 59) peak = (std::max)(peak, point.y);
        plot->yAxis.range = {0, peak * 1.08};
        Invalidate();
    }
};
} // namespace tray
