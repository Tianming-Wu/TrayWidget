#pragma once
#include "system_load.hpp"
#include <micula/segmented.h>

namespace tray {
using namespace micula;

inline RectF cardContent(RectF box,bool pinned) {
    if (pinned) return box;
    return Rect(box.left+3,box.top+2,std::max(1.f,Width(box)-6),Height(box)-4);
}

// A sub-editor within the layout draft. The real card is left alone until
// Apply; the preview reads from the same sampler as the taskbar.
struct MetricEditor final : Widget {
    RectF previewBox{};
    bool pinned = false;
    float header() const { return std::max(48.f,Height(previewBox)); }
    float height() const { return header()+288; }
    Segmented *style, *grouping;
    const LoadData& data;
    SystemLoad* preview;
    Button *one, *two, *first, *second, *apply, *cancel, *remove, *more;
    std::array<Button*,8> options{};
    std::array<Source,8> sources{};
    Kind key = Kind::Empty;
    CardSpec value{};
    bool lower = false, creating = false;
    size_t page = 0;
    std::function<bool(CardSpec)> fits;
    std::function<void(bool,bool)> close;

    explicit MetricEditor(const LoadData& load) : data(load) {
        visible = false;
        preview = Add(new SystemLoad(data,Kind::Cpu));
        auto button = [this](const wchar_t* text,std::function<void()> run) {
            return Add(new Button(text,ButtonStyle::Subtle,std::move(run)));
        };
        one = button(L"单指标",[this] { value.second = {}; value.combined = false; value.bottom = MetricStyle::Default; lower = false; refresh(); });
        two = button(L"双指标",[this] {
            if (value.single()) value.second = {value.first.type==Measure::Memory ? Measure::Paging : Measure::Memory};
            lower = true;
            refresh();
        });
        first = button(L"",[this] { lower = false; refresh(); });
        second = button(L"",[this] { lower = true; refresh(); });
        grouping = Add(new Segmented({L"分行",L"叠加"},0,[this](int index) {
            value.combined = index==1;
            refresh();
        }));
        grouping->SetAccessibleName(L"图表布局");
        style = Add(new Segmented({L"仪表",L"曲线",L"面积图",L"柱状图"},0,[this](int index) {
            (lower ? value.bottom : value.top) = MetricStyle(index+int(value.combined));
            refresh();
        }));
        style->SetAccessibleName(L"显示样式");
        for (size_t i=0; i<options.size(); ++i)
            options[i] = button(L"",[this,i] {
                (lower ? value.second : value.first) = sources[i];
                refresh();
            });
        cancel = button(L"取消",[this] { close(false,false); });
        remove = button(L"删除组件",[this] { close(true,true); });
        more = button(L"切换显卡",[this] { ++page; refresh(); });
        apply = button(L"添加",[this] { close(true,false); });
        apply->style = ButtonStyle::Accent;
        SetLayout(new CustomLayout([this](Widget*,const Room&,const RectF&) {
            preview->rect = cardContent(previewBox,pinned);
            style->rect = Rect(0,header()+48,426,32);
            one->rect = Rect(220,header()/2-16,98,32);
            two->rect = Rect(322,header()/2-16,98,32);
            first->rect = Rect(0,header()+8,value.single() ? 210.f : 131.f,32);
            second->rect = Rect(135,header()+8,131,32);
            grouping->rect = Rect(274,header()+8,152,32);
            for (int i=0; i<int(options.size()); ++i)
                options[i]->rect = Rect(float(i%2*216),header()+88+i/2*36,210,32);
            remove->rect = Rect(0,height()-32,90,32);
            more->rect = Rect(94,height()-32,98,32);
            cancel->rect = Rect(270,height()-32,68,32);
            apply->rect = Rect(346,height()-32,80,32);
        }));
    }

    void open(const Slots& plan,Kind id) {
        key = id;
        creating = !plan.available(id);
        value = creating ? CardSpec{{Measure::Cpu}} : plan.spec(id);
        lower = false;
        page = 0;
        for (size_t i=0; i<data.cards.size(); ++i)
            if (data.cards[i].id==value.first.adapter) page = i/2;
        visible = true;
        refresh();
    }

    void refresh() {
        if (!visible) return;
        preview->spec = value.resolved();
        auto set = [](Button* b,const std::wstring& label,bool chosen) {
            if (label!=b->GetLabel()) b->SetLabel(label);
            b->style = chosen ? ButtonStyle::Standard : ButtonStyle::Subtle;
        };
        grouping->visible = !value.single();
        if (grouping->selected!=int(value.combined))
            grouping->SetOptions({L"分行",L"叠加"},int(value.combined));
        const int selected = int(value.style(lower))-int(value.combined);
        const auto label = value.single() ? L"仪表" : L"进度条";
        if (value.combined) {
            if (style->selected!=selected || style->Options().size()!=3)
                style->SetOptions({L"曲线",L"面积图",L"柱状图"},selected);
        } else if (style->selected!=selected || style->Options().front()!=label) {
            style->SetOptions({label,L"曲线",L"面积图",L"柱状图"},selected);
        }
        set(one,L"单指标",value.single());
        set(two,L"双指标",!value.single());
        set(first,(value.single() ? L"指标 · " : L"上行 · ")+data.label(preview->spec.first),!lower);
        second->visible = !value.single();
        if (second->visible) set(second,L"下行 · "+data.label(preview->spec.second),lower);
        apply->enabled = fits(value);
        const std::wstring action = creating ? L"添加" : L"应用";
        if (apply->GetLabel()!=action) apply->SetLabel(action);
        remove->visible = !creating;
        more->visible = data.cards.size()>2;
        if (page*2>=data.cards.size()) page = 0;
        auto choice = [&](size_t i,Source source,const std::wstring& text,const std::wstring& tip) {
            auto* b = options[i];
            b->visible = true;
            sources[i] = source;
            if (b->GetLabel()!=text) b->SetLabel(text);
            b->style = source==(lower ? value.second : value.first) ? ButtonStyle::Accent : ButtonStyle::Subtle;
            b->SetTips(tip);
        };
        choice(0,{Measure::Cpu},L"CPU",L"处理器使用率");
        choice(1,{Measure::Memory},L"内存",L"物理内存使用率");
        choice(2,{Measure::Paging},L"分页文件",L"所有分页文件的使用率");
        if ((lower ? value.first : value.second).type==Measure::Dedicated)
            choice(3,{Measure::Gpu},L"GPU · 跟随显存",L"使用另一行显存对应的显卡");
        else choice(3,{Measure::Gpu},L"GPU · 最忙引擎",L"所有显卡中最忙的引擎");
        for (size_t i=0; i<2; ++i) {
            const size_t index = page*2+i, slot = 4+i*2;
            if (index>=data.cards.size()) {
                options[slot]->visible = options[slot+1]->visible = false;
                continue;
            }
            const auto& card = data.cards[index];
            std::wstring model = card.model;
            for (auto part : {L"NVIDIA ",L"GeForce ",L"AMD ",L"Intel(R) ",L" Laptop GPU",L"(TM)"}) {
                auto pos = model.find(part);
                if (pos!=model.npos) model.erase(pos,wcslen(part));
            }
            if (model.size()>14) model = L"…"+model.substr(model.size()-13);
            const auto number = std::to_wstring(index);
            choice(slot,{Measure::Engine,card.id},L"GPU"+number+L" · "+model,card.model);
            choice(slot+1,{Measure::Dedicated,card.id},L"显存"+number+L" · "+model,card.model+L" 专用显存");
            options[slot+1]->enabled = card.capacity>0;
        }
        InvalidateLayout();
        Invalidate();
    }

    void Paint(const Painter& p) override {
        const float y = rect.top+header();
        p.FillRound(Rect(rect.left+previewBox.left,rect.top+previewBox.top,Width(previewBox),Height(previewBox)),4,p.pal->cardBg);
        p.FillRound(Rect(rect.left+216,rect.top+header()/2-18,210,36),5,Fade(p.pal->textPrimary,.055f));
        p.FillRound(Rect(rect.left,y+88,426,140),4,p.pal->cardBg);
        if (!value.single())
            p.FillRound(Rect(rect.left+(lower ? 155 : 20),y+37,91,2),1,p.pal->accent);
        const auto status = !apply->enabled ? L"当前位置空间不足，请先调整大小或移开相邻组件" :
            data.cards.empty() ? L"正在查找可用的显卡计数器" :
            lower ? L"选择下行指标" : value.single() ? L"选择数据源" : L"选择上行指标";
        p.Text(status,Rect(rect.left+4,y+230,410,22),p.font->caption,p.pal->textSecondary);
    }
};
} // namespace tray
