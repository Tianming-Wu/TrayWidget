#pragma once
#include <micula/micula.h>
#include "title_rules.hpp"

namespace tray {
using namespace micula;
using mediaRT::PlaybackCommand;

struct MediaTitle final : Widget {
    Microsoft::WRL::ComPtr<IDWriteTextLayout> line;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> fade;
    ID2D1DeviceContext* context = nullptr;
    bool dark = false;
    float textWidth = 0;
    double elapsed = 0;

    void setText(std::wstring text) {
        for (auto& c : text) if (c == L'\r' || c == L'\n') c = L' ';
        if (GetAccessibleName() == text) return;
        SetAccessibleName(text);
        elapsed = 0;
        line.Reset();
        textWidth = 0;
        const auto& fonts = CurrentFonts();
        if (SUCCEEDED(fonts.dw->CreateTextLayout(text.c_str(), UINT32(text.size()), fonts.caption,
                                                100000, 20, &line))) {
            DWRITE_TEXT_METRICS metrics{};
            line->GetMetrics(&metrics);
            textWidth = metrics.width;
        }
    }

    float overflow() const { return std::max(0.f, textWidth - Width(rect)); }

    float periodWidth() const { return textWidth + 32; }
    float offset() const {
        if (!Animations() || !overflow()) return 0;
        return float(std::fmod(elapsed * 26., periodWidth()));
    }

    bool Animating() const override {
        return Widget::Animating() || (Animations() && overflow() > 0 && ContinuousAnimation(rect));
    }

    void Tick(float dt) override {
        Widget::Tick(dt);
        // Preserve the clock while a wider variant fits the whole title.
        if (Animations() && overflow() > 0) elapsed += dt;
    }

    ID2D1Brush* titleBrush(const Painter& p, float shift) {
        const auto ink = p.pal->textPrimary;
        if (!overflow()) return p.Brush(ink);
        if (context != p.rt || dark != p.pal->dark) {
            fade.Reset();
            context = p.rt;
            dark = p.pal->dark;
        }
        // Fade the glyphs themselves, leaving the taskbar background transparent.
        constexpr float edge = .065f;
        if (!fade) {
            D2D1_GRADIENT_STOP stops[] = {{0, Fade(ink, 0)}, {edge, ink},
                                         {1-edge, ink}, {1, Fade(ink, 0)}};
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> colors;
            if (FAILED(p.rt->CreateGradientStopCollection(stops, 4, &colors)) ||
                FAILED(p.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(Point(0,0), Point(1,0)), colors.Get(), &fade)))
                return p.Brush(ink);
        }
        const float margin = Width(rect) * edge / (1 - 2*edge);
        fade->SetStartPoint(Point(rect.left - std::clamp(margin - shift, 0.f, margin), rect.top));
        fade->SetEndPoint(Point(rect.right + std::clamp(margin - (overflow()-shift), 0.f, margin), rect.top));
        return fade.Get();
    }

    void Paint(const Painter& p) override {
        if (!line || !p.IntersectsClip(rect)) return;
        const float shift = offset();
        auto draw = [&](float dx) {
            p.rt->DrawTextLayout(Point(rect.left-dx, (rect.top+rect.bottom)*.5f-10),
                                 line.Get(), titleBrush(p, dx), D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
        };
        p.PushClip(rect);
        if (shift < textWidth) draw(shift);
        // Enter from the right before the previous copy has fully left.
        if (shift > 0 && periodWidth() - shift < Width(rect)) draw(shift - periodWidth());
        p.PopClip();
    }
};

struct TransportIcon final : IconShape {
    PlaybackCommand action;
    explicit TransportIcon(PlaybackCommand value) : action(value) {}
    float Width(const Fonts&, TextFormat*) const override { return 10; }
    void Paint(const Painter& p, const RectF& box, const ColorF& ink, TextFormat*) const override {
        const float x = (box.left + box.right) * .5f, y = (box.top + box.bottom) * .5f;
        if (action == PlaybackCommand::Pause) {
            for (float dx : {-4.f, 1.f}) p.FillRound(Rect(x+dx, y-5, 3, 10), .7f, ink);
        } else if (action == PlaybackCommand::Play) {
            p.FillTriangle(Point(x-3.5f, y-5), Point(x+5, y), Point(x-3.5f, y+5), ink);
        } else {
            const float dir = action == PlaybackCommand::Previous ? -1.f : 1.f;
            p.FillTriangle(Point(x-5*dir, y-5), Point(x+3*dir, y), Point(x-5*dir, y+5), ink);
            p.FillRound(Rect(x+4*dir-1, y-5, 2, 10), .6f, ink);
        }
    }
};

struct SeekBar final : Widget {
    std::function<void(std::uint64_t, std::uint64_t)> commit;
    std::uint64_t item = 0, duration = 0, minimum = 0, maximum = 0;
    std::uint64_t position = 0, preview = 0;
    bool dragging = false;

    SeekBar() { SetAccessibleName(L"播放进度"); }
    void sync(const mediaRT::MediaInfo& value) {
        if (item != value.itemId || duration != value.duration || !value.canSeek())
            dragging = false;
        item = value.itemId;
        position = value.position;
        duration = value.duration;
        minimum = value.seekMin;
        maximum = value.seekMax;
        enabled = value.canSeek();
        visible = value.active && duration > 0;
        if (dragging) preview = std::clamp(preview, minimum, maximum);
    }

    bool HandCursor() const override { return enabled; }
    bool TracksPointer() const override { return dragging; }
    bool Dragging() const override { return dragging; }
    void OnPress(float x, float y, MouseButton button) override {
        if (button != MouseButton::Left || !enabled || !visible) return;
        dragging = true;
        OnDrag(x, y);
    }
    void OnDrag(float x, float) override {
        if (!dragging) return;
        const double ratio = std::clamp(double(x-rect.left) / std::max(1.f, Width(rect)), 0., 1.);
        preview = std::clamp(std::uint64_t(std::llround(ratio * duration)), minimum, maximum);
        Invalidate();
    }
    void OnPressCanceled() override {
        dragging = false;
        Invalidate();
    }
    void OnRelease(MouseButton button) override {
        if (!dragging) return;
        dragging = false;
        if (button == MouseButton::Left && enabled && visible && parent->visible && commit) {
            // Show the selection until the next authoritative worker snapshot.
            position = preview;
            commit(item, preview);
        }
        Invalidate();
    }

    void Paint(const Painter& p) override {
        if (!duration || Width(rect) <= 0) return;
        const float y = (rect.top + rect.bottom)*.5f;
        const float fraction = std::min(1.f, float(double(dragging ? preview : position) / duration));
        const float fill = Width(rect)*fraction;
        p.FillRound(Rect(rect.left, y-1.5f, Width(rect), 3), 1.5f, Fade(p.pal->textPrimary, .22f));
        if (fill > 0)
            p.FillRound(Rect(rect.left, y-1.5f, fill, 3), 1.5f, p.pal->accent);
        if (enabled && (hover || dragging))
            p.FillEllipse(rect.left+fill, y, 4, 4, p.pal->accent);
    }
};

struct LiveBadge final : Widget {
    bool paused = false;
    LiveBadge() { SetAccessibleName(L"直播"); }
    void Paint(const Painter& p) override {
        const float cy = (rect.top+rect.bottom)*.5f;
        auto ink = paused ? p.pal->textSecondary : p.pal->textPrimary;
        p.FillEllipse(rect.left+3,cy,3,3,paused ? ink : Rgb(p.pal->dark ? 0xff5264 : 0xe81135));
        p.Text(L"LIVE",{rect.left+10,rect.top,rect.right,rect.bottom},p.font->caption,ink);
    }
};

struct NowPlaying final : Widget {
    mediaRT::MediaInfo info;
    TitleRules titles;
    std::function<void(PlaybackCommand)> command;
    MediaTitle* title;
    SeekBar* progress;
    LiveBadge* live;
    Button *previous, *toggle, *next;

    NowPlaying() {
        title = Add(new MediaTitle);
        live = Add(new LiveBadge);
        live->visible = false;
        progress = Add(new SeekBar);
        progress->sync(info);
        auto button = [this](const wchar_t* label, PlaybackCommand action) {
            auto* control = Add(new Button(L"", ButtonStyle::Subtle, [this, action] {
                if (info.active && command) command(action);
            }));
            control->icon = std::make_shared<TransportIcon>(
                action == PlaybackCommand::TogglePlayPause ? PlaybackCommand::Play : action);
            control->SetAccessibleName(label);
            return control;
        };
        previous = button(L"上一首", PlaybackCommand::Previous);
        toggle = button(L"播放", PlaybackCommand::TogglePlayPause);
        next = button(L"下一首", PlaybackCommand::Next);
        SetAccessibleName(L"暂无媒体会话");
        SetLayout(new CustomLayout([this](Widget*, const Room&, const RectF& box) {
            const float mid = box.bottom * .5f;
            // Leave the button positions alone unless the narrow variant
            // needs a little extra space beside the transport controls.
            const float w = std::min(24.f, (box.right - (live->visible ? 54 : 36)) / 3);
            title->visible = info.active;
            title->rect = {8, std::max(0.f, mid-20), box.right-6, mid};
            float x = 4;
            for (auto* control : {previous, toggle, next}) {
                control->visible = info.active;
                control->rect = Rect(x, mid, w, std::min(20.f, mid));
                x += w + 2;
            }
            progress->rect = {next->rect.right + 6, mid, box.right - 6, next->rect.bottom};
            live->rect = {next->rect.right + 4, mid, box.right - 6, next->rect.bottom};
        }));
    }

    void setInfo(const mediaRT::MediaInfo& value, const TitleRules& rules = {}) {
        const bool showLive = value.isLive() && (value.status == mediaRT::PlaybackStatus::Playing ||
                                                 value.status == mediaRT::PlaybackStatus::Paused);
        if (value.active != info.active || live->visible != showLive) InvalidateLayout();
        live->visible = showLive;
        live->paused = value.status == mediaRT::PlaybackStatus::Paused;
        const bool restore = progress->position != value.position;
        progress->sync(value);
        if (info == value && titles == rules) {
            if (restore) progress->Invalidate();
            return;
        }
        if (titles != rules || info.active != value.active || info.title != value.title ||
            info.artist != value.artist || info.album != value.album) {
            titles = rules;
            title->setText(titles.label(value));
            SetAccessibleName(value.active ? L"媒体会话" : L"暂无媒体会话");
        }
        if (info.status != value.status) {
            const bool playing = value.status == mediaRT::PlaybackStatus::Playing;
            toggle->icon = std::make_shared<TransportIcon>(
                playing ? PlaybackCommand::Pause : PlaybackCommand::Play);
            toggle->SetAccessibleName(playing ? L"暂停" : L"播放");
        }
        previous->enabled = value.canPrevious;
        toggle->enabled = value.canPlayPause();
        next->enabled = value.canNext;
        info = value;
        Invalidate();
    }

    void Paint(const Painter& p) override {
        if (!info.active) {
            p.Text(L"暂无媒体会话", {rect.left+8, rect.top, rect.right, rect.bottom},
                   p.font->caption, p.pal->textSecondary);
            return;
        }
    }
};
} // namespace tray
