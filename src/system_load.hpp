#pragma once
#include "slots.hpp"
#include "history_plot.hpp"
#include <micula/micula.h>

namespace tray {
struct SystemLoad final : micula::Widget {
    const LoadData& data;
    CardSpec spec;
    std::array<std::unique_ptr<HistoryPlot>,2> plots;
    void plot(const micula::Painter& p, int row, const Metric& metric, MetricStyle style,
              micula::RectF bounds, micula::ColorF ink) {
        auto& graph = plots[row];
        if (!graph) graph = std::make_unique<HistoryPlot>();
        graph->update(metric.history,style);
        graph->paint(p,bounds,ink);
    }
    SystemLoad(const LoadData& source, Kind type) : data(source), spec(Slots::standard(type)) {}
    mutable std::wstring accessible;
    const wchar_t* AccessibleName() const override {
        const auto card = spec.resolved();
        if (card.first.type==Measure::None) return nullptr;
        accessible = data.label(card.first);
        if (!card.single()) accessible += L" 和 "+data.label(card.second);
        return accessible.c_str();
    }
    static std::wstring percent(int value) {
        return value < 0 ? L"—" : std::to_wstring(value)+L"%";
    }
    void Paint(const micula::Painter& p) override { paintAt(p,rect); }
    void paintAt(const micula::Painter& p, micula::RectF bounds) {
        using namespace micula;
        auto color = [&](Source source) {
            switch (source.type) {
            case Measure::Cpu: return Rgb(p.pal->dark ? 0x45d4ac : 0x007b62);
            case Measure::Memory: return Rgb(p.pal->dark ? 0xb299ff : 0x7146c9);
            case Measure::Paging: return Rgb(p.pal->dark ? 0xffbf67 : 0xb85400);
            case Measure::Dedicated: return Rgb(p.pal->dark ? 0xfe94d5 : 0xb42978);
            default: return Rgb(p.pal->dark ? 0x58c5ff : 0x006cb8);
            }
        };
        const float mid = (bounds.top + bounds.bottom)*.5f;
        if (spec.single()) {
            const auto type = spec.first.type;
            const bool processor = type==Measure::Cpu, graphics = type==Measure::Gpu || type==Measure::Engine;
            const auto& metric = data.get(spec.first);
            const auto ink = color(spec.first);
            const auto label = data.label(spec.first);
            const auto value = percent(metric.value);
            if (spec.top!=MetricStyle::Default) {
                if (Width(bounds)<86) {
                    const float center = (bounds.left+bounds.right)*.5f;
                    p.Text(label,Rect(center-p.MeasureWidth(label,p.font->caption)/2,mid-22,40,15),p.font->caption,ink);
                    p.Text(value,Rect(center-p.MeasureWidth(value,p.font->bodyStrong)/2,mid-8,48,17),
                           p.font->bodyStrong,p.pal->textPrimary);
                    plot(p,0,metric,spec.top,{bounds.left+5,mid+10,bounds.right-5,bounds.bottom-2},ink);
                } else {
                    p.Text(label,Rect(bounds.left+6,mid-18,44,17),p.font->caption,ink);
                    p.Text(value,Rect(bounds.left+6,mid-1,44,20),p.font->bodyStrong,p.pal->textPrimary);
                    plot(p,0,metric,spec.top,{bounds.left+48,mid-16,bounds.right-5,mid+16},ink);
                }
                return;
            }
            if (Width(bounds) < 86) {
                const float center = (bounds.left+bounds.right)*.5f;
                p.Text(label,Rect(center-p.MeasureWidth(label,p.font->caption)/2,mid-19,40,16),p.font->caption,ink);
                p.Text(value,Rect(center-p.MeasureWidth(value,p.font->bodyStrong)/2,mid-4,48,18),p.font->bodyStrong,p.pal->textPrimary);
                const float width = Width(bounds)-18;
                p.FillRound(Rect(bounds.left+9,mid+16,width,2),1,Fade(ink,.18f));
                if (metric.value > 0) p.FillRound(Rect(bounds.left+9,mid+16,width*metric.value/100.f,2),1,ink);
                return;
            }
            const float x = bounds.left+18;
            const float radius = std::min(12.f,Height(bounds)*.5f-3);
            p.StrokeEllipse(x,mid,radius,radius,Fade(ink,.17f),2.6f);
            auto point = [&](float fraction) {
                float a = fraction*6.2831853f;
                return Point(x+radius*std::sin(a),mid-radius*std::cos(a));
            };
            for (int i=0; i<metric.value; i+=2) {
                auto a = point(i*.01f), b = point(std::min(i+2,metric.value)*.01f);
                p.Line(a.x,a.y,b.x,b.y,ink,2.6f);
                p.FillEllipse(b.x,b.y,1.3f,1.3f,ink);
            }
            if (processor) {
                p.StrokeRound(Rect(x-5,mid-5,10,10),1,ink,1.5f);
                p.FillRound(Rect(x-2,mid-2,4,4),1,ink);
                for (float d : {-3.f,0.f,3.f}) for (float sign : {-1.f,1.f}) {
                    p.Line(x+d,mid+5*sign,x+d,mid+7*sign,ink,1.25f);
                    p.Line(x+5*sign,mid+d,x+7*sign,mid+d,ink,1.25f);
                }
            } else if (type==Measure::Paging) {
                p.StrokeRound(Rect(x-5,mid-6,10,12),1,ink,1.4f);
                for (float y : {-2.f,1.f,4.f}) p.Line(x-3,mid+y,x+3,mid+y,ink,1.2f);
            } else if (graphics) {
                p.StrokeRound(Rect(x-8,mid-5,16,10),2,ink,1.5f);
                for (float dx : {-3.6f,3.6f}) p.StrokeEllipse(x+dx,mid,2.1f,2.1f,ink,1.4f);
                p.Line(x-5,mid+7,x+3,mid+7,ink,1.5f);
            } else {
                p.StrokeRound(Rect(x-8,mid-4.5f,16,9),1.5f,ink,1.5f);
                for (float dx : {-4.f,0.f,4.f}) {
                    p.FillRound(Rect(x+dx-1.25f,mid-2,2.5f,4),.6f,ink);
                    p.Line(x+dx,mid+4.5f,x+dx,mid+6.5f,ink,1.4f);
                }
            }
            p.Text(label,Rect(x+19,mid-18,48,17),
                   p.font->caption,p.pal->textSecondary);
            p.Text(value,Rect(x+19,mid-1,48,20),p.font->bodyStrong,p.pal->textPrimary);
            if (Width(bounds) >= 180) {
                float step = (Width(bounds)-90)/metric.history.size();
                for (size_t i=0; i<metric.history.size(); ++i) {
                    const int v = metric.history[i];
                    float h = std::max(2.f,.30f*v);
                    p.FillRound(Rect(bounds.left+82+step*i,mid+15-h,step-1.4f,h),1.2f,
                                Fade(ink,std::min(1.f,(Width(bounds)-180)/20)*(v <= 0 ? .22f : .85f)));
                }
            }
            return;
        }
        const auto pair = spec.resolved();
        const float labelWidth = std::max({30.f,p.MeasureWidth(data.label(pair.first),p.font->caption)+5,
                                           p.MeasureWidth(data.label(pair.second),p.font->caption)+5});
        const bool compact = Width(bounds)-54-labelWidth<26;
        if (pair.combined) {
            const auto upper = color(pair.first);
            auto lower = color(pair.second);
            if (upper.r==lower.r && upper.g==lower.g && upper.b==lower.b)
                lower = Rgb(p.pal->dark ? 0xffb65c : 0xba5300);
            auto reading = [&](float y,Source source,ColorF ink) {
                const auto text = percent(data.get(source).value);
                p.Text(data.label(source),Rect(bounds.left+8,y-9,labelWidth,18),p.font->caption,ink);
                p.Text(text,Rect(bounds.right-6-p.MeasureWidth(text,p.font->caption),y-9,36,18),
                       p.font->caption,p.pal->textPrimary);
            };
            const float offset = compact ? Height(bounds)*.5f-7 : 10.f;
            reading(mid-offset,pair.first,upper);
            reading(mid+offset,pair.second,lower);
            const auto box = compact ? Rect(bounds.left+8,mid-6,Width(bounds)-14,12) :
                Rect(bounds.left+8+labelWidth,mid-17,Width(bounds)-54-labelWidth,34);
            if (!plots[0]) plots[0] = std::make_unique<HistoryPlot>();
            plots[0]->update(data.get(pair.first).history,pair.style(false),
                             &data.get(pair.second).history,pair.style(true));
            plots[0]->paint(p,box,upper,lower);
            return;
        }
        auto row = [&](int index,float y,Source source,MetricStyle style) {
            const auto ink = color(source);
            const auto label = data.label(source);
            const auto& metric = data.get(source);
            const int value = metric.value;
            const bool chart = style!=MetricStyle::Default;
            const float x = bounds.left + 8, w = Width(bounds) - 54 - labelWidth;
            const float textY = compact && chart ? y-3 : y;
            p.Text(label,Rect(x,textY-9,labelWidth,18),p.font->caption,chart ? ink : p.pal->textPrimary);
            const auto text = percent(value);
            p.Text(text,Rect(bounds.right-6-p.MeasureWidth(text,p.font->caption),textY-9,36,18),
                   p.font->caption,p.pal->textPrimary);
            if (chart) {
                const auto box = compact ? Rect(x,y+4,Width(bounds)-14,6) : Rect(x+labelWidth,y-8,w,16);
                plot(p,index,metric,style,box,ink);
                return;
            }
            if (w <= 0) return;
            p.FillRound(Rect(x+labelWidth,y-2,w,4),2,Fade(p.pal->textPrimary,.14f));
            if (value > 0) p.FillRound(Rect(x+labelWidth,y-2,w*value/100.f,4),2,ink);
        };
        const float offset = std::min(spec.styled() ? 11.f : 9.f,Height(bounds)*.25f);
        row(0,mid-offset,pair.first,spec.top);
        row(1,mid+offset,pair.second,spec.bottom);
    }
};
} // namespace tray
