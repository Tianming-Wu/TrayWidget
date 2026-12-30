#pragma once
#include "usage.hpp"
#include <micula/micula.h>

namespace tray {
// Passive Chart rendered in the card's own coordinate space, including
// the desktop drag overlay. Only the card participates in hit testing.
struct HistoryPlot {
    micula::Chart chart;
    Metric::History samples{}, other{};
    MetricStyle style = MetricStyle::Default, second = MetricStyle::Default;
    std::vector<bool> lowerSeries;

    HistoryPlot() {
        chart.xAxis.gridVisible = chart.yAxis.gridVisible = false;
        // Pad both edges so the strokes at 0% and 100% remain visible.
        chart.yAxis.range = {-5,105};
    }

    bool pairedBars() const { return style==MetricStyle::Bars && second==MetricStyle::Bars; }

    void append(const Metric::History& values,MetricStyle type,bool lower) {
        // Leave a break at unavailable samples rather than drawing a drop
        // to zero during warm-up or a line across a missing interval.
        micula::ChartSeries* series = nullptr;
        const double offset = pairedBars() ? (lower ? .21 : -.21) : 0.;
        for (size_t i=0; i<values.size(); ++i) {
            if (values[i]<0) { series = nullptr; continue; }
            if (!series) {
                series = type==MetricStyle::Bars ? &chart.AddBar() :
                         type==MetricStyle::Area ? &chart.AddArea() : &chart.AddLine();
                series->interpolation = micula::ChartInterpolation::Monotone;
                if (pairedBars()) series->barWidth = .36;
                lowerSeries.push_back(lower);
            }
            series->Push(double(i)+offset,values[i]);
        }
    }

    void update(const Metric::History& values,MetricStyle next,
                const Metric::History* extra=nullptr,MetricStyle nextSecond=MetricStyle::Default) {
        if (style==next && samples==values && second==nextSecond && (!extra || other==*extra)) return;
        samples = values;
        style = next;
        second = nextSecond;
        chart.ClearSeries();
        lowerSeries.clear();
        // Bars first, then areas and finally thin traces. Both series use
        // the same absolute percentage scale and sample positions.
        if (extra) other = *extra;
        const bool lowerFirst = extra && second>style;
        if (lowerFirst) append(other,second,true);
        append(samples,style,false);
        if (extra && !lowerFirst) append(other,second,true);
    }

    void paint(const micula::Painter& p,micula::RectF box,micula::ColorF ink,
               micula::ColorF otherInk = {}) {
        using namespace micula;
        if (lowerSeries.empty() || Width(box)<1 || Height(box)<1) return;
        const bool bars = style==MetricStyle::Bars || second==MetricStyle::Bars;
        const double pitch = pairedBars() ? 5. : bars ? 3. : 1.75;
        const double count = std::clamp(std::floor(Width(box)/pitch),4.,double(samples.size()));
        const double end = double(samples.size()-1);
        chart.rect = box;
        chart.xAxis.range = {end-count+1-(bars ? .5 : .2),end+(bars ? .5 : .2)};
        for (size_t i=0; i<lowerSeries.size(); ++i) {
            auto& series = chart.Series(i);
            const auto color = lowerSeries[i] ? otherInk : ink;
            series.color = color;
            series.fill = Fade(color,series.Type()==ChartType::Bar ? .88f : .23f);
            series.thickness = Height(box)<10 ? 1.f : Height(box)<20 ? 1.3f : 1.6f;
        }
        chart.Paint(p);
    }
};
} // namespace tray
