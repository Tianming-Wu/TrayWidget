#pragma once
#include "widgets.hpp"
#include "now_playing.hpp"
#include "metric_editor.hpp"
#include "slots.hpp"
#include "acrylic.hpp"
#include <micula/page_host.h>
#include <micula/toggle_switch.h>

namespace tray {
using namespace micula;

// The extra transparent part of this surface covers the two taskbar slots
// only while editing. All drag sources and targets then share one Surface.
struct WidgetManager final : Popup {
    static constexpr int cardWidth = 210, cardHeight = 48, gutter = 6, gap = 12, gridChrome = 80;
    static constexpr float settleSeconds = .18f;
    static constexpr int pitch = (cardWidth+gutter)/units, rowPitch = cardHeight+gutter;
    static constexpr int editWidth = columns*pitch-gutter+20, panelHeight = rows*rowPitch-gutter;
    static constexpr int actionSize = 22, actionPitch = cardHeight-actionSize;
    static constexpr int settingsWidth = 256, settingsHeight = 80;
    static constexpr int maxWidth = editWidth+actionPitch, taskbarWidth = 2*slotWidth;
    static constexpr float panelRadius = 8, cardRadius = 4;
    static constexpr int unused = -2, panel = -1; // non-negative destinations are pinned slots
    const wchar_t* ClassName() const override { return L"TrayWidget.Manager"; }

    Slots saved, draft;
    Kind selected = Kind::Empty;
    bool editing = false, saveError = false, configuring = false;
    std::function<std::optional<bool>()> readStartup;
    std::function<bool(bool)> setStartup, setAvoid;
    std::function<bool()> readAvoid;
    std::function<bool(const Slots&)> save;
    std::function<void()> editingChanged;
    Network* network = nullptr;
    NowPlaying* track = nullptr;
    LoadData load;

    static int countUnused(const Slots& plan) {
        return int(std::count_if(catalog.begin(),catalog.end(),[&](auto k){ return plan.available(k) && !plan.used(k); }));
    }
    motion::Track expansion;
    struct ReturnSize { int width, height; };
    std::optional<ReturnSize> restoring;
    // Subdivide the pitch including the gutter so halves and thirds line up.
    struct Grid {
        std::array<RectF,catalog.size()+1> boxes{};
        int x = 0, y = 0, width = 0;
        void put(Kind k,int cell,int span) {
            const int left = cell%columns*pitch, top = cell/columns*rowPitch;
            boxes[size_t(k)] = Rect(float(left),float(top),float(span*pitch-gutter),cardHeight);
            width = std::max(width,left+span*pitch-gutter);
            y = std::max(y,top);
        }
        void add(Kind k,int span) {
            if (x%columns+span > columns) x += columns-x%columns;
            put(k,x,span);
            x += span;
        }
        int height() const { return y+cardHeight; }
    };
    static Grid upperGrid(const Slots& plan, Kind gapKind = Kind::Empty) {
        Grid grid;
        const auto cells = plan.cells();
        for (auto k : plan.panel) grid.put(k == gapKind ? Kind::Empty : k,cells[size_t(k)],plan.span(k));
        return grid;
    }
    static constexpr int pageSize = 6;
    int shelfPage = 0;
    static int lastPage(const Slots& plan) { return std::max(0,countUnused(plan)-1)/pageSize; }
    static int pageOf(const Slots& plan,Kind kind) {
        int n = 0;
        for (auto k : catalog) {
            if (k==kind) break;
            if (plan.available(k) && !plan.used(k)) ++n;
        }
        return n/pageSize;
    }
    Grid lowerGrid(const Slots& plan, Kind gapKind = Kind::Empty, Kind replacement = Kind::Empty,int page = -1) const {
        Grid grid;
        if (page<0) page = std::min(shelfPage,lastPage(plan));
        int index = 0;
        for (auto k : catalog) if (plan.available(k) && !plan.used(k)) {
            if (index++/pageSize!=page) continue;
            const auto tile = k == gapKind ? replacement : k;
            grid.add(tile,plan.span(tile == Kind::Empty ? k : tile));
        }
        return grid;
    }
    struct NormalLayout { int width, actionRow; };
    NormalLayout homeLayout() const {
        const auto grid = upperGrid(saved);
        const int width = grid.width ? grid.width : cardWidth;
        // Prefer an outer corner, breaking equal distances toward the top.
        if (grid.width) {
            auto fits = [&](int row) {
                return std::none_of(grid.boxes.begin(),grid.boxes.end(),[&](RectF box) {
                    return box.top == row*rowPitch && box.right > width-actionPitch;
                });
            };
            for (int top=0, bottom=grid.y/rowPitch; top<=bottom; ++top,--bottom) {
                if (fits(top)) return {width+20,top};
                if (bottom!=top && fits(bottom)) return {width+20,bottom};
            }
        }
        return {width+20+actionPitch,0};
    }
    NormalLayout normalLayout() const { return configuring ? NormalLayout{settingsWidth,0} : homeLayout(); }
    int normalWidth() const { return normalLayout().width; }
    int homeHeight() const { return 8+upperGrid(saved).height(); }
    int normalHeight() const { return configuring ? settingsHeight : homeHeight(); }
    // Reserve both pages' bounds during a slide. Only the Acrylic frame
    // changes size each frame, keeping the swap chain and taskbar edge fixed.
    motion::Track settingsSlide;
    int windowWidth() const {
        if (editing) return maxWidth;
        return settingsSlide.Moving() ? std::max(homeLayout().width,settingsWidth) : normalWidth();
    }
    int gridHeight(const Slots& plan) const {
        return gridChrome + panelHeight + lowerGrid(plan).height();
    }
    // Reserve the largest possible editing canvas once. Moving the actual HWND
    // under capture would change pointer coordinates as rows appear.
    static constexpr int editExtent = 8+gridChrome+((pageSize+1)/2)*(cardHeight+gutter)
                                      -gutter+panelHeight+gap;
    int extent() const {
        if (editing) return editExtent;
        return 8+gap+(settingsSlide.Moving() ? std::max(homeHeight(),settingsHeight) : normalHeight());
    }

    struct Background final : Widget {
        bool acrylic = false;
        void Paint(const Painter& p) override {
            p.Shadow(rect,panelRadius,1,5,1,8,acrylic ? .032f : .068f);
            if (!acrylic) p.FillRound(rect,panelRadius,p.pal->windowBg);
            p.StrokeRound(rect,panelRadius,p.pal->cardStroke);
        }
    };

    // Each widget has one live subtree. In edit mode input stops at the tile,
    // so dragging over a media control can't send a playback command.
    struct Tile final : Widget {
        WidgetManager& owner;
        Kind kind;
        int area;
        Widget* live = nullptr;
        Tile(WidgetManager& o, Kind k, int location) : owner(o), kind(k), area(location) {
            if (kind == Kind::Empty) {
                SetAccessibleName(area == panel ? L"弹窗" : area == unused ? L"未使用的小组件" :
                                  area == 0 ? L"位置 1" : L"位置 2");
                return;
            }
            if (!metricCard(kind)) SetAccessibleName(name(kind));
            switch (kind) {
            case Kind::Network: live = o.network = Add(new Network); break;
            case Kind::Media: live = o.track = Add(new NowPlaying); break;
            default:
                if (metricCard(kind)) live = Add(new SystemLoad(o.load,kind));
                break;
            }
            SetLayout(new CustomLayout([this](Widget*,const Room&,const RectF& box) {
                live->rect = cardContent(box,area>=0);
            }));
        }

        const wchar_t* AccessibleName() const override { return live ? live->AccessibleLabel() : nullptr; }
        float PaintOpacity() const override { return owner.flying == this ? 0.f : opacity; }
        bool canDrag() const { return live && owner.editing && !owner.expansion.Moving(); }
        bool HandCursor() const override { return canDrag(); }
        float pressX = 0, pressY = 0;
        void OnClick() override {
            if (!owner.editing || owner.expansion.Moving()) return;
            if (owner.selected != Kind::Empty && owner.selected != kind && !live) {
                const int where = owner.destination(*this);
                if (where >= 0) owner.move(owner.selected,where);
            } else owner.selectCard(owner.selected == kind ? Kind::Empty : kind);
            owner.Invalidate();
        }
        void OnPress(float x, float y) override {
            pressX = x;
            pressY = y;
            if (!canDrag()) return;
            LocalDrag drag;
            drag.id = uint64_t(kind);
            drag.data = kind;
            drag.touch = TouchDrag::Handle;
            owner.stopFlight();
            owner.rise = 0;
            drag.sourceOnly = true;
            drag.relayout = true;
            drag.onUnhandledDrop = [this](const DragPosition& at) { owner.flyHome(*this,at); };
            // Preserve the exact grab point. Only the card material changes
            // with elevation, even while crossing an accepted drop target.
            drag.origin = owner.DrawnBox(live);
            drag.lift = true;
            drag.previewOpacity = 0;
            drag.desktopOverlay = true;
            drag.desktopFeedbackBounds = [this](const DragPosition& at) {
                auto box = owner.floating(at);
                return Rect(box.left-7,box.top-7,Width(box)+14,Height(box)+16);
            };
            drag.feedback = [this](const Painter& p, const DragPosition& at) {
                const auto box = owner.floating(at);
                p.Shadow(box,cardRadius,owner.rise,6,2,8,.075f);
                auto fill = Mix(p.pal->windowBg,p.pal->textPrimary,.045f);
                fill.a = 1;
                p.FillRound(box,cardRadius,Fade(fill,area >= 0 ? owner.rise : 1.f));
                paintLive(p,box);
                // The card can completely cover the target. Repeat the
                // discard cue on the desktop overlay, as in DspTool.
                if (overDelete(at)) {
                    p.FillRound(box,cardRadius,Fade(p.pal->windowBg,.88f));
                    p.StrokeRound(box,cardRadius,p.pal->bad,1.5f);
                    deleteLabel(p,box,Width(box)>108 ? L"松手以删除" : L"删除");
                }
            };
            ArmDrag(std::move(drag));
        }

        // Micula's desktop overlay has its own D2D context and origin.
        void paintLive(const Painter& p, RectF box) const {
            const auto transform = p.Save();
            const float x = (box.left+box.right-Width(live->rect))*.5f;
            const float y = (box.top+box.bottom-Height(live->rect))*.5f;
            p.PushClip(box);
            PaintTree(p,live,transform._31+x-live->rect.left,transform._32+y-live->rect.top);
            p.PopClip();
            p.Restore(transform);
        }

        std::optional<LocalDrop> QueryDrop(const LocalDrag& drag, const DragPosition& at) override {
            if (!live || !owner.editing || drag.visual != this) return {};
            const auto zone = owner.createCard->rect;
            if (metricCard(kind) && Inside(zone,at.pointer.x,at.pointer.y)) {
                LocalDrop discard{deleteId,zone,{(zone.left+zone.right)/2,(zone.top+zone.bottom)/2},{}};
                discard.commit = [this](const auto&,const auto&) {
                    auto next = owner.draft;
                    next.removeCard(kind);
                    owner.begin(next,false);
                };
                return discard;
            }
            const int id = owner.dropAt(kind,at.pointer,(at.preview.left+at.preview.right)*.5f);
            if (id < 0) return {};
            const auto r = owner.projectedBox(kind,id);
            LocalDrop offer{uint64_t(id),r,{(r.left+r.right)/2,(r.top+r.bottom)/2},{}};
            offer.commit = [this,id](const auto&,const DragPosition& pos) {
                owner.move(kind,id);
                owner.flyHome(*this,pos);
            };
            return offer;
        }

        void Paint(const Painter& p) override {
            const auto& c = *p.pal;
            const float x = rect.left, y = rect.top, mid = (rect.top+rect.bottom)*.5f;
            const bool active = owner.selected != Kind::Empty && owner.selected == kind;

            if (area >= 0) {
                if (live) {
                    if (active || hover) p.FillRound(rect,cardRadius,Fade(c.textPrimary,active ? .13f : .075f));
                    return;
                }
                // Leave a small plus in every free run, even in a partly
                // filled slot. The background is input-only outside editing.
                int start = 0;
                for (int u=0; u<=units; ++u) {
                    const Kind occupant = u == units ? Kind::Empty : owner.display.items[pin(area,u)];
                    if (u < units && occupant == Kind::Empty) continue;
                    if (u-start >= 2) {
                        const float a = x+Width(rect)*start/units, b = x+Width(rect)*u/units;
                        const auto hole = Rect(a+2,y+3,b-a-4,Height(rect)-6);
                        p.FillRound(hole,cardRadius,Fade(c.textPrimary,hover ? .09f : .055f));
                        const float cx = (a+b)*.5f;
                        p.Line(cx-4,mid,cx+4,mid,c.textSecondary,1.25f);
                        p.Line(cx,mid-4,cx,mid+4,c.textSecondary,1.25f);
                    }
                    if (occupant != Kind::Empty) start = u+owner.display.span(occupant);
                }
                return;
            }
            if (!live) {
                const bool shelf = area == unused;
                const bool reserved = owner.vacantArea == area;
                const bool empty = !reserved && (shelf ? !countUnused(owner.display) : owner.display.panel.empty());
                if (shelf) {
                    p.Text(owner.saveError ? L"无法保存布局，请检查写入权限" : GetAccessibleName(),
                           Rect(x,y,Width(rect),22),p.font->caption,
                           owner.saveError ? Rgb(c.dark ? 0xff9999 : 0xb52020) : c.textSecondary);
                    if (!owner.saveError && !owner.LiftedWidget() && !metricCard(owner.selected)) {
                        const auto label = owner.selected == Kind::Empty ? L"点选可调整大小" : name(owner.selected);
                        const float w = p.MeasureWidth(label,p.font->caption);
                        p.Text(label,Rect(rect.right-w,y,w+1,22),p.font->caption,c.textSecondary);
                    }
                }
                const auto box = Rect(x,y+(shelf ? 26.f : 0.f),Width(rect),Height(rect)-(shelf ? 26.f : 0.f));
                if (active || empty) p.FillRound(box,cardRadius,active ? Fade(c.accent,.10f) : c.cardBg);
                if (!shelf && owner.editing) {
                    const auto ink = Fade(c.textPrimary,.18f*owner.expansion.value);
                    for (int i=0; i<rows*columns; ++i) {
                        const float cx = x+(i%columns+.5f)*pitch-gutter/2;
                        const float cy = y+i/columns*rowPitch+cardHeight/2;
                        if (cy<box.bottom && !(empty && i/columns==1)) p.FillRound(Rect(cx-1,cy-1,2,2),1,ink);
                    }
                }
                if (reserved) p.FillRound(owner.vacancy,cardRadius,Fade(c.textPrimary,.04f));
                if (empty) {
                    const auto label = !owner.editing ? L"点击右侧铅笔添加小组件" :
                        shelf ? L"拖到这里停用" : L"拖到这里添加";
                    const float w = p.MeasureWidth(label,p.font->caption);
                    p.Text(label,Rect(x+(Width(box)-w)/2,box.top,w+2,Height(box)),p.font->caption,c.textSecondary);
                }
                return;
            }
            p.FillRound(rect,cardRadius,active ? Fade(c.accent,.13f) :
                        hover && owner.editing ? c.controlBgHover : c.cardBg);
        }
    };

    // Sub-slot anchors precede the shelf and panel insertions.
    static constexpr int shelfId = pinCount, insertId = shelfId+1;
    static constexpr int deleteId = insertId+rows*columns;
    static bool overDelete(const DragPosition& at) {
        return at.target && at.target->accepted && at.target->id==deleteId;
    }
    static void deleteLabel(const Painter& p,RectF box,const wchar_t* label) {
        const Icon icon(glyph::kDelete);
        const float w = p.MeasureWidth(label,p.font->body);
        const float x = (box.left+box.right-w-22)*.5f;
        const auto area = Rect(x,box.top,16,Height(box));
        icon.Paint(p,icon.Centered(area,*p.font,p.font->icon),p.pal->bad,p.font->icon);
        p.Text(label,Rect(x+22,box.top,w+2,Height(box)),p.font->body,p.pal->bad);
    }
    struct DeleteZone final : Widget {
        bool hot = false;
        void Paint(const Painter& p) override {
            p.FillRound(rect,cardRadius,Fade(p.pal->bad,hot ? .18f : .045f));
            p.StrokeRound(rect,cardRadius,p.pal->bad,hot ? 2.f : 1.f);
            deleteLabel(p,rect,L"删除");
        }
    };
    DeleteZone* deleteZone;
    motion::Track deleteFade;
    Slots display;
    RectF vacancy{};
    int vacantArea = 0;
    struct Flow {
        RectF frame, panelBox, shelfBox;
        std::array<RectF,2> pins;
        std::array<RectF,catalog.size()+1> boxes{};
    };
    Flow geometry(const Slots& plan, float t, Kind held = Kind::Empty) const {
        // Project the destination, but don't compact the source grid until
        // release. A swap puts the displaced tile in the vacated cell.
        const bool holdPanel = held != Kind::Empty && draft.index(held) >= 0 &&
                               plan.panel.size() < draft.panel.size();
        const bool holdShelf = held != Kind::Empty && !draft.used(held) && plan.used(held);
        const auto upper = holdPanel ? upperGrid(draft,held) : upperGrid(plan);
        Kind replacement = Kind::Empty;
        if (holdShelf)
            for (auto k : catalog) if (draft.has(k) && !plan.used(k)) replacement = k;
        const bool toShelf = held!=Kind::Empty && draft.used(held) && !plan.used(held);
        const auto lower = holdShelf ? lowerGrid(draft,held,replacement) :
            lowerGrid(plan,Kind::Empty,Kind::Empty,toShelf ? pageOf(plan,held) : -1);
        const int height = gridChrome + panelHeight + lower.height();
        const float h = std::lerp(float(normalHeight()),float(restoring ? restoring->height : height),t);
        const float w = std::lerp(float(normalWidth()),float(restoring ? restoring->width : editWidth),t);
        const float y = topBar ? float((editing ? barHeight : 0)+gap) : editing ? extent()-gap-h : 8.f;
        constexpr float inset = panelRadius-cardRadius;
        const float left = 6+inset;
        Flow out;
        out.frame = Rect(6,y,w-12,h);
        out.panelBox = Rect(left,y+inset,
                            std::lerp(float(upper.width ? upper.width : cardWidth),editWidth-2*left,t),
                            std::lerp(float(upper.height()),float(panelHeight),t));
        out.shelfBox = Rect(left,out.panelBox.bottom+gutter,editWidth-2*left,26.f+lower.height());
        auto boxes = editBoxes(targetWidth,plan,track->info.active);
        const float pinY = topBar ? 0.f : float(extent());
        for (int i : {0,1})
            out.pins[i] = Rect(float(boxes[i].left),pinY,float(boxes[i].width),float(barHeight));
        for (int i=0; i<pinCount; ++i) {
            const auto k = plan.items[i];
            if (k == Kind::Empty) continue;
            const auto b = boxes[slotOf(i)].part(startOf(i),plan.span(k));
            out.boxes[size_t(k)] = Rect(float(b.left),pinY,float(b.width),float(barHeight));
        }
        // Kind::Empty carries the gap left by a lifted tile.
        auto place = [&](const Grid& grid,float top) {
            for (size_t i=0; i<grid.boxes.size(); ++i) {
                auto b = grid.boxes[i];
                if (Width(b)>0) out.boxes[i] = Rect(left+b.left,top+b.top,Width(b),Height(b));
            }
        };
        place(upper,out.panelBox.top);
        place(lower,out.shelfBox.top+26);
        return out;
    }

    static RectF interpolate(RectF a, RectF b, float t) {
        return {std::lerp(a.left,b.left,t),std::lerp(a.top,b.top,t),
                std::lerp(a.right,b.right,t),std::lerp(a.bottom,b.bottom,t)};
    }
    motion::Track reflow{1};
    Flow startFlow{}, drawnFlow{}, goalFlow{};
    bool gridReady = false;
    // Hit testing always uses geometry(). Only the painted grid follows this
    // transition, so moving the pointer back mid-animation reverses smoothly.
    const Flow& arrangeGrid(const Flow& goal, const Tile* lifted) {
        const bool ready = editing && !expansion.Moving() && Animations();
        if (!ready || !gridReady) {
            reflow.Set(1);
        } else if (!SameRect(goal.frame,goalFlow.frame) ||
                   !SameRect(goal.panelBox,goalFlow.panelBox) ||
                   !std::equal(goal.boxes.begin()+1,goal.boxes.end(),goalFlow.boxes.begin()+1,SameRect)) {
            startFlow = drawnFlow;
            reflow.Set(0);
            reflow.To(1);
        }
        gridReady = ready;
        goalFlow = drawnFlow = goal;
        if (!reflow.Moving()) return drawnFlow;
        const float t = reflow.value;
        drawnFlow.frame = interpolate(startFlow.frame,goal.frame,t);
        drawnFlow.panelBox = interpolate(startFlow.panelBox,goal.panelBox,t);
        drawnFlow.shelfBox = interpolate(startFlow.shelfBox,goal.shelfBox,t);
        for (auto* tile : cards) {
            // The desktop overlay already interpolates to the final landing
            // box. Pinned previews must also use the exact taskbar widths.
            if (tile == flying || tile == lifted) continue;
            const auto i = size_t(tile->kind);
            auto inGrid = [i](const Flow& f) {
                return f.boxes[i].top >= f.frame.top && f.boxes[i].bottom <= f.frame.bottom;
            };
            if (inGrid(startFlow) && inGrid(goal))
                drawnFlow.boxes[i] = interpolate(startFlow.boxes[i],goal.boxes[i],t);
        }
        return drawnFlow;
    }

    int pinAt(Kind k,int slot,float x) const {
        const auto b = editBoxes(targetWidth,draft,track->info.active)[slot];
        const int width = draft.span(k);
        const float fraction = std::clamp((x-b.left)/b.width,0.f,.9999f);
        const int start = std::clamp(int(std::round(fraction*units-width*.5f)),0,units-width);
        const int id = pin(slot,start);
        auto next = draft;
        if (draft.find(k) != id && !next.assign(id,k)) return -1;
        return arrangeSlots(targetWidth,next,true).boxes[size_t(k)].width ? id : -1;
    }

    int destination(const Tile& tile) const {
        if (tile.area >= 0) return pinAt(selected,slotOf(tile.area),tile.pressX);
        if (tile.area == unused) return shelfId;
        return dropAt(selected,Point(tile.pressX,tile.pressY),tile.pressX);
    }

    Slots proposed(Kind k, int id) const {
        auto next = draft;
        if (id == shelfId) next.unplace(k);
        else if (id >= insertId) {
            if (!next.placePanel(k,id-insertId)) next.swapPanel(k,id-insertId);
        }
        else next.assign(id,k);
        return next;
    }
    RectF projectedBox(Kind k, int id) const {
        return geometry(proposed(k,id),1,k).boxes[size_t(k)];
    }

    // Resolve against the unchanged draft. A slot expanding or contracting
    // under the pointer must not continually change the drag destination.
    int dropAt(Kind k, PointF pt,float centerX) const {
        const auto base = geometry(draft,1);
        for (int i : {0,1}) if (Inside(base.pins[i],pt.x,pt.y)) return pinAt(k,i,centerX);
        const auto& grid = base.panelBox;
        if (pt.x < 0 || pt.x > editWidth-4) return -1;
        if (pt.y >= grid.top-10 && pt.y < grid.bottom+4) {
            const int row = std::clamp(int((pt.y-grid.top+gutter/2)/rowPitch),0,rows-1);
            const int col = std::clamp(int(std::round((centerX-grid.left+gutter/2)/pitch-draft.span(k)*.5f)),
                                       0,columns-draft.span(k));
            auto swapped = draft;
            if (swapped.swapPanel(k,row*columns+col)) return insertId+row*columns+col;
            // Keep existing neighbours fixed. When inserting onto a full row,
            // show the closest available run before committing anything.
            int best = -1, distance = INT_MAX;
            for (int cell=0; cell<rows*columns; ++cell) {
                const int d = columns*std::abs(row-cell/columns)+std::abs(col-cell%columns);
                if (d<distance && draft.fits(k,cell)) {
                    best = insertId+cell;
                    distance = d;
                }
            }
            return best;
        }
        if (draft.used(k) && pt.y >= base.shelfBox.top-4 && pt.y <= base.shelfBox.bottom+4)
            return shelfId;
        return -1;
    }

    struct Placeholder final : Widget {
        void Paint(const Painter& p) override {
            p.FillRound(rect,cardRadius,Fade(p.pal->accent,.16f));
            const float x = (rect.left+rect.right)/2, y = (rect.top+rect.bottom)/2;
            p.Line(x-5,y,x+5,y,p.pal->accent,1.5f);
            p.Line(x,y-5,x,y+5,p.pal->accent,1.5f);
        }
    };
    Placeholder* space;

    // After release the local drag overlay goes away. A short independent
    // flight keeps the live subtree visible even when released off the panel.
    Tile* flying = nullptr;
    Overlay overlay;
    motion::Track travel{1};
    RectF departure{};
    void stopFlight() {
        if (!flying) return;
        overlay.Close();
        flying = nullptr;
        travel.Set(1);
        Invalidate();
    }
    void flyHome(Tile& tile,const DragPosition& at) {
        if (!Animations()) return;
        departure = at.preview;
        flying = &tile;
        travel.Set(0);
        travel.To(1);
        Invalidate();
    }
    RectF flightBox() const {
        return interpolate(departure,DrawnBox(flying->live),travel.value);
    }
    void presentFlight() {
        if (!flying || !Shown()) return;
        const auto box = flightBox();
        POINT origin{};
        ClientToScreen(hwnd,&origin);
        const float s = scale();
        const LONG x = origin.x+std::lround((box.left-10)*s);
        const LONG y = origin.y+std::lround((box.top-10)*s);
        // Keep the backing bitmap stable while the card changes width.
        const RECT bounds{x,y,x+LONG(std::ceil((cardWidth+20)*s)),
                              y+LONG(std::ceil((std::max(48,barHeight)+22)*s))};
        if (!overlay.Present(hwnd,bounds,dpi,1,[&](auto& dc,auto& brush) {
            Painter p{&dc,&brush,&fonts,&pal};
            const float z = 1-travel.value;
            const auto r = Rect(10-3*z,10-3*z,Width(box)+6*z,Height(box)+6*z);
            p.Shadow(r,cardRadius,z,6,2,8,.075f);
            p.FillRound(r,cardRadius,Fade(pal.windowBg,flying->area >= 0 ? z : 1.f));
            // A compact meter expands its history from the right edge.
            // Never crop away its icon while the bounds interpolate.
            if (metricCard(flying->kind))
                static_cast<SystemLoad*>(flying->live)->paintAt(p,Rect(10,10,Width(box),Height(box)));
            else flying->paintLive(p,r);
        })) stopFlight();
    }

    float rise = 0;
    RectF floating(const DragPosition& at) const {
        const float pad = 3*rise;
        return Rect(at.preview.left-pad,at.preview.top-pad,Width(at.preview)+2*pad,Height(at.preview)+2*pad);
    }
    bool Animating() const override {
        if (!Shown()) return false;
        if (settingsSlide.Moving() || expansion.Moving() || reflow.Moving() || deleteFade.Moving() || flying) return true;
        return Popup::Animating();
    }
    void OnTick(float dt) override {
        Popup::OnTick(dt);
        if (settingsSlide.Moving()) {
            // PageHost fades the old page first and slides the new one in
            // after 120 ms. Resize between 30 and 210 ms so the frame does
            // not immediately cut through the outgoing switches or buttons.
            auto resize = [](float t) { return motion::InOut((t-.1f)/.6f); };
            if (!settingsSlide.Step(dt,.30f,resize) && Shown())
                Place(leftDip,originY(),windowWidth(),heightDip());
            layoutDirty = true;
            Invalidate();
        }
        if (deleteFade.Moving()) {
            deleteFade.Step(dt,.15f,motion::InOut);
            layoutDirty = true;
            Invalidate();
        }
        if (flying) {
            if (!travel.Step(dt,settleSeconds,motion::InOut)) stopFlight();
            Invalidate();
        }
        if (reflow.Moving()) {
            reflow.Step(dt,settleSeconds,motion::InOut);
            layoutDirty = true;
            Invalidate();
        }
        if (expansion.Moving()) {
            const bool moving = expansion.Step(dt,expansion.to ? .22f : .18f,motion::InOut);
            if (moving && restoring && expansion.value <= .5f && draft != saved)
                begin(saved,false);
            if (!moving) {
                if (expansion.to == 0) finishExit();
                else gear->visible = edit->visible = false;
            }
            layoutDirty = true;
            Invalidate();
        }
        if (const auto* at = DragState(); at && at->phase == DragPhase::Dragging)
            motion::Ramp(&rise,1.f,dt,.11f);
    }

    PanelAcrylic acrylic;
    Background* background;
    struct Viewport final : View { bool Clips() const override { return true; } };
    Viewport* viewport;
    PageHost* pages;
    View *home, *settings;
    std::array<Tile*,catalog.size()> cards;
    Tile *panelZone, *unusedZone;
    std::array<Tile*,2> targets;
    ToggleSwitch *startup, *avoid;
    MetricEditor* designer;
    Button *createCard, *editCard, *flipPage;
    Button *edit, *gear, *back, *pack, *reset, *cancel, *done;
    std::array<Button*,3> sizes{};
    int targetWidth = taskbarWidth, barHeight = 48, leftDip = 0, barTop = 0;
    bool topBar = false;
    RECT anchor{};

    struct ActionIcon final : IconShape {
        Icon glyph;
        explicit ActionIcon(Glyph value) : glyph(value) {}
        float Width(const Fonts&,TextFormat*) const override { return 13; }
        void Paint(const Painter& p,const RectF& box,const ColorF& ink,TextFormat* font) const override {
            const auto before = p.Save();
            p.Scale(13.f/16,13.f/16,(box.left+box.right)*.5f,(box.top+box.bottom)*.5f);
            glyph.Paint(p,glyph.Centered(box,*p.font,font),ink,font);
            p.Restore(before);
        }
    };

    WidgetManager() {
        activates = false; // The Acrylic owner holds activation when available.
        background = Add(new Background);
        viewport = Add(new Viewport);
        pages = viewport->Add(new PageHost);
        pages->SetLayout(nullptr); // The popup arranges both pages in its own coordinates.
        home = pages->AddPage(new View);
        settings = pages->AddPage(new View);
        pages->Show(home,PageTransition::None);
        panelZone = home->Add(new Tile(*this,Kind::Empty,panel));
        unusedZone = home->Add(new Tile(*this,Kind::Empty,unused));
        for (int i : {0,1}) targets[i] = home->Add(new Tile(*this,Kind::Empty,i));
        space = home->Add(new Placeholder);
        space->enabled = false;
        for (size_t i=0; i<catalog.size(); ++i) cards[i] = home->Add(new Tile(*this,catalog[i],unused));
        designer = home->Add(new MetricEditor(load));
        designer->fits = [this](CardSpec spec) {
            auto next = draft;
            if (!next.setCard(designer->key,spec)) return false;
            return !draft.has(designer->key) || next.span(designer->key)==draft.span(designer->key) ||
                   fitsTaskbar(next,designer->key);
        };
        designer->close = [this](bool apply,bool remove) { finishDesign(apply,remove); };
        createCard = home->Add(new Button(L"＋ 新建",ButtonStyle::Subtle,[this] { design(draft.nextCustom()); }));
        createCard->SetTips(L"新建自定义组件");
        deleteZone = home->Add(new DeleteZone);
        deleteZone->enabled = false; // The drag source handles the drop.
        deleteZone->SetAccessibleName(L"删除指标卡片");
        editCard = home->Add(new Button(L"编辑指标",ButtonStyle::Subtle,[this] { design(selected); }));
        flipPage = home->Add(new Button(L"",ButtonStyle::Subtle,[this] {
            shelfPage = (shelfPage+1)%(lastPage(draft)+1);
            begin(draft,false);
        }));
        auto action = [](View* page,Glyph icon,const wchar_t* label,std::function<void()> run) {
            auto* button = page->Add(new Button(L"",ButtonStyle::Subtle,std::move(run)));
            button->icon = std::make_shared<ActionIcon>(icon);
            button->SetAccessibleName(label);
            button->SetTips(label);
            return button;
        };
        edit = action(home,glyph::kEdit,L"编辑布局",[this] { mode(true); });
        gear = action(home,glyph::kSettings,L"设置",[this] { configure(true); });
        back = action(settings,glyph::kChevronLeft,L"返回小组件",[this] { configure(false); });
        startup = settings->Add(new ToggleSwitch(L"登录时启动",false,[this](bool value) {
            if (!setStartup || !setStartup(value)) {
                startup->Set(!value,false);
                startup->SetLabel(L"登录时启动（失败）");
            } else startup->SetLabel(L"登录时启动");
        }));
        avoid = settings->Add(new ToggleSwitch(L"应用避让",false,[this](bool value) {
            if (!setAvoid || !setAvoid(value)) {
                avoid->Set(!value,false);
                avoid->SetLabel(L"应用避让（失败）");
            } else avoid->SetLabel(L"应用避让");
        }));
        pack = home->Add(new Button(L"自动排列",ButtonStyle::Subtle,[this] {
            if (!expansion.Moving()) {
                auto next = draft;
                next.anchors.reset();
                begin(next,false);
            }
        }));
        reset = home->Add(new Button(L"恢复默认",ButtonStyle::Subtle,[this] {
            if (expansion.Moving()) return;
            Slots defaults;
            for (auto k : catalog) if (numbered(k)) {
                defaults.definitions[size_t(k)] = draft.spec(k);
                defaults.sizes[size_t(k)] = draft.size(k);
            }
            begin(defaults);
        }));
        for (int i=0; i<3; ++i) {
            sizes[i] = home->Add(new Button(L"",ButtonStyle::Subtle,[this,i] {
                auto next = draft;
                if (!trySize(next,Variant(i))) return;
                stopFlight();
                draft = next;
                saveError = false;
                selectCard(selected);
            }));
        }
        cancel = home->Add(new Button(L"取消",ButtonStyle::Subtle,[this] { mode(false); }));
        done = home->Add(new Button(L"完成",ButtonStyle::Accent,[this] {
            if (expansion.Moving()) return;
            if (save && save(draft)) {
                saved = draft;
                mode(false);
            } else { saveError = true; Invalidate(); }
        }));
        SetLayout(new CustomLayout([this](Widget*,const Room&,const RectF& box) {
            if (editing) viewport->rect = pages->rect = home->rect = box;
            if (designer->visible) {
                // Measure the proposed card even if a neighbour blocks Apply.
                auto plan = draft;
                const auto k = designer->key;
                plan.definitions[size_t(k)] = designer->value;
                const int pinId = plan.find(k);
                designer->pinned = pinId>=0;
                const int span = plan.span(k);
                int width = span*pitch-gutter;
                if (designer->pinned) {
                    const auto slots = editBoxes(targetWidth,plan,track->info.active);
                    width = slots[slotOf(pinId)].part(startOf(pinId),span).width;
                }
                const int height = designer->pinned ? barHeight : cardHeight;
                designer->previewBox = Rect((cardWidth-width)*.5f,std::max(0,cardHeight-height)*.5f,
                                            float(width),float(height));
                const float y = topBar ? float(barHeight+gap) : float(extent()-gap-designer->height()-8);
                background->rect = Rect(6,y,editWidth-12,designer->height()+8);
                designer->rect = Rect(10,y+4,editWidth-20,designer->height());
                return;
            }
            // Only the proposed layout changes during a drag. The grabbed
            // subtree keeps its original dimensions and pointer offset.
            const auto* at = DragState();
            deleteZone->hot = at && overDelete(*at);
            const bool preview = at && at->target && at->target->accepted && !deleteZone->hot;
            auto* lifted = static_cast<Tile*>(LiftedWidget());
            const Kind source = lifted ? lifted->kind : Kind::Empty;
            const float deleting = metricCard(source) ? 1.f : 0.f;
            if (Animations()) deleteFade.To(deleting);
            else deleteFade.Set(deleting);
            display = preview ? proposed(source,int(at->target->id)) : draft;
            const float t = expansion.value;
            network->numbersOnly = display.size(Kind::Network) == Variant::Small;
            const auto goal = geometry(display,t,source);
            const Flow& flow = arrangeGrid(goal,lifted);
            vacancy = goal.boxes[size_t(preview ? Kind::Empty : source)];
            vacantArea = lifted && Width(vacancy) > 0 ? lifted->area : 0;
            if (vacantArea < 0) {
                // The source gap moves with its row if the other grid grows.
                const float dy = vacantArea == panel ? flow.panelBox.top-goal.panelBox.top :
                                                       flow.shelfBox.top-goal.shelfBox.top;
                vacancy.top += dy;
                vacancy.bottom += dy;
            }
            const float contentAlpha = restoring ? std::min(1.f,std::abs(t-.5f)*2.5f) : 1.f;
            const float fade = std::clamp((t-.65f)/.35f,0.f,1.f);
            background->rect = flow.frame;
            if (!editing) arrangePages(box);
            const auto normal = normalLayout();
            const float x = float(normal.width-10-actionSize), y = flow.panelBox.top+normal.actionRow*rowPitch;
            if (configuring) {
                back->rect = Rect(x,y,actionSize,actionSize);
                startup->rect = Rect(20,y,196,36);
                avoid->rect = Rect(20,y+36,196,36);
                return;
            }
            edit->rect = Rect(x,y,actionSize,actionSize);
            gear->rect = Rect(x,y+actionPitch,actionSize,actionSize);
            gear->opacity = edit->opacity = std::clamp(1-4*t,0.f,1.f);
            panelZone->rect = flow.panelBox;
            panelZone->opacity = contentAlpha;
            unusedZone->rect = flow.shelfBox;
            unusedZone->opacity = fade;
            const float actions = flow.frame.bottom-36;
            reset->rect = Rect(10,actions,80,32);
            pack->rect = Rect(94,actions,84,32);
            pack->enabled = draft.anchors.has_value();
            createCard->rect = Rect(182,actions,90,32);
            deleteZone->rect = createCard->rect;
            deleteZone->visible = editing && deleteFade.value>0;
            createCard->enabled = draft.nextCustom()!=Kind::Empty;
            createCard->visible = pack->visible = reset->visible = editing && selected == Kind::Empty;
            editCard->visible = editing && metricCard(selected) && !lifted;
            editCard->rect = Rect(flow.shelfBox.right-84,flow.shelfBox.top-1,84,24);
            flipPage->visible = editing && lastPage(draft)>0 && !lifted;
            flipPage->rect = Rect(174,flow.shelfBox.top-1,90,24);
            if (flipPage->visible) {
                const auto label = std::to_wstring(shelfPage+1)+L" / "+std::to_wstring(lastPage(draft)+1)+L"  ›";
                if (flipPage->GetLabel()!=label) flipPage->SetLabel(label);
            }
            editCard->opacity = flipPage->opacity = fade;
            float choiceX = 10;
            for (auto* button : sizes) {
                button->visible = editing && selected != Kind::Empty;
                button->opacity = 1-deleteFade.value;
                const float w = button->enabled ? 40.f : 114.f;
                button->rect = Rect(choiceX,actions,w,32);
                choiceX += w+2;
            }
            cancel->rect = Rect(flow.frame.right-156,actions,68,32);
            done->rect = Rect(flow.frame.right-80,actions,76,32);
            const float toolbar = std::clamp((t-.89f)/.11f,0.f,1.f);
            pack->opacity = reset->opacity = cancel->opacity = done->opacity = toolbar;
            createCard->opacity = toolbar*(1-deleteFade.value);
            deleteZone->opacity = toolbar*deleteFade.value;
            for (int i : {0,1}) {
                targets[i]->rect = flow.pins[i];
                targets[i]->opacity = t*contentAlpha;
            }
            space->visible = preview;
            if (preview) space->rect = flow.boxes[size_t(source)];
            for (auto* card : cards) {
                if (card == lifted) continue;
                const int slot = display.find(card->kind);
                card->area = slot >= 0 ? slot : display.index(card->kind) >= 0 ? panel : unused;
                card->rect = flow.boxes[size_t(card->kind)];
                card->visible = display.available(card->kind) && Width(card->rect)>0 &&
                                (editing || card->area==panel);
                if (metricCard(card->kind))
                    static_cast<SystemLoad*>(card->live)->spec = display.spec(card->kind);
                const bool idle = slot >= 0 && display.idle(card->kind,track->info.active);
                card->opacity = idle ? t : card->area == unused ? fade : contentAlpha;
            }
        }));
        begin({});
    }

    void arrangePages(RectF box) {
        auto& frame = background->rect;
        if (settingsSlide.Moving()) {
            const float t = settingsSlide.value;
            const float w = std::lerp(float(homeLayout().width),float(settingsWidth),t);
            const float h = std::lerp(float(homeHeight()),float(settingsHeight),t);
            frame = Rect(6,topBar ? float(gap) : extent()-gap-h,w-12,h);
        }
        // Clip both the incoming and outgoing page to the moving frame.
        // PageHost travels the full reserved width even for a narrow page.
        viewport->rect = Rect(frame.left+2,frame.top+2,Width(frame)-4,Height(frame)-4);
        pages->rect = Rect(-viewport->rect.left,-float((topBar ? gap : 8)+2),Width(box),Height(box));
        pages->Current()->rect = Rect(0,0,float(normalWidth()),float(8+normalHeight()+gap));
    }

    bool trySize(Slots& next,Variant value) const {
        if (!next.resize(selected,value)) return false;
        if (!draft.has(selected) || value == draft.size(selected)) return true;
        return fitsTaskbar(next,selected);
    }
    bool fitsTaskbar(const Slots& next,Kind changed) const {
        const auto before = arrangeSlots(targetWidth,draft,true);
        const auto after = arrangeSlots(targetWidth,next,true);
        for (auto k : catalog) {
            if ((k == changed || before.boxes[size_t(k)].width) && !after.boxes[size_t(k)].width)
                return false;
        }
        return true;
    }

    void design(Kind kind) {
        if (!editing || !metricCard(kind) || expansion.Moving()) return;
        stopFlight();
        designer->open(draft,kind);
        deleteZone->visible = false;
        for (auto* button : {createCard,editCard,flipPage,reset,pack,cancel,done}) button->visible = false;
        for (auto* button : sizes) button->visible = false;
        for (auto* tile : cards) tile->visible = false;
        for (auto* zone : targets) zone->visible = false;
        panelZone->visible = unusedZone->visible = space->visible = false;
        layoutDirty = true;
        Invalidate();
    }

    void finishDesign(bool apply,bool remove) {
        auto next = draft;
        const auto id = designer->key;
        if (apply) {
            if (remove) next.removeCard(id);
            else if (!designer->fits(designer->value) || !next.setCard(id,designer->value)) return;
        }
        const auto restore = apply ? (remove ? Kind::Empty : id) : selected;
        if (restore!=Kind::Empty && !next.used(restore)) shelfPage = pageOf(next,restore);
        gridReady = false;
        begin(next,false);
        selectCard(restore);
    }

    void selectCard(Kind k) {
        selected = k;
        if (k != Kind::Empty) {
            for (int i=0; i<3; ++i) {
                auto next = draft;
                auto* button = sizes[i];
                button->enabled = trySize(next,Variant(i));
                button->style = draft.size(k) == Variant(i) ? ButtonStyle::Accent : ButtonStyle::Subtle;
                std::wstring label(1,L"小中大"[i]);
                if (!button->enabled) label += L"（空间不足）";
                button->SetLabel(label);
            }
        }
        layoutDirty = true;
        Invalidate();
    }

    void move(Kind k, int id) {
        auto next = proposed(k,id);
        if (id==shelfId) shelfPage = pageOf(next,k);
        begin(next,false);
    }

    static void primeSwitch(ToggleSwitch* control,bool value) {
        control->Set(value,false);
        control->knob.Set(float(value));
        control->fill.Set(float(value));
        control->carry.Set(0);
    }
    void configure(bool enabled) {
        if (editing || configuring==enabled) return;
        if (enabled) {
            const auto state = readStartup ? readStartup() : std::nullopt;
            startup->enabled = state.has_value();
            startup->SetLabel(state ? L"登录时启动" : L"登录时启动（不可用）");
            primeSwitch(startup,state.value_or(false));
            avoid->SetLabel(L"应用避让");
            primeSwitch(avoid,readAvoid && readAvoid());
        }
        const bool slide = Animations() && pages->Current()->placed;
        configuring = enabled;
        if (slide) settingsSlide.To(float(enabled));
        else settingsSlide.Set(float(enabled));
        pages->Show(enabled ? settings : home,PageTransition::Slide,
                    enabled ? PageHost::FromRight : PageHost::FromLeft);
        if (Shown()) Place(leftDip,originY(),windowWidth(),heightDip());
    }

    void mode(bool enabled) {
        if (configuring || settingsSlide.Moving() || enabled == editing || expansion.to == float(enabled)) return;
        stopFlight();
        if (Animations()) expansion.To(enabled ? 1.f : 0.f);
        else expansion.Set(enabled ? 1.f : 0.f);
        if (enabled) {
            editing = true;
            begin(saved);
            if (editingChanged) editingChanged();
        } else if (!expansion.Moving()) finishExit();
        else {
            if (draft != saved) restoring = ReturnSize{editWidth,gridHeight(draft)};
            selected = Kind::Empty;
            gear->visible = edit->visible = true;
            layoutDirty = true;
            Invalidate();
        }
    }

    void finishExit() {
        restoring.reset();
        editing = false;
        begin(saved);
        if (editingChanged) editingChanged();
    }

    void BeforeDraw() override {
        // This surface owns the transition. A second, implicit layout glide
        // would lag behind the panel edge and move widgets after a drop.
        PlaceSubtree(content.get());
        background->acrylic = acrylic.sync(*this,background->rect);
        presentFlight();
    }

    void begin(Slots value, bool resize = true) {
        stopFlight();
        designer->visible = editCard->visible = createCard->visible = flipPage->visible = false;
        shelfPage = resize ? 0 : std::min(shelfPage,lastPage(value));
        if (resize) {
            gridReady = false;
            deleteFade.Set(0);
            deleteZone->visible = false;
        }
        draft = value;
        selected = Kind::Empty;
        saveError = false;
        panelZone->visible = true;
        gear->visible = edit->visible = !editing || expansion.Moving();
        pack->visible = reset->visible = cancel->visible = done->visible = unusedZone->visible = editing;
        for (auto* zone : targets) zone->visible = editing;
        for (auto* card : cards) {
            const int pinned = draft.find(card->kind);
            card->area = pinned >= 0 ? pinned : draft.index(card->kind) >= 0 ? panel : unused;
            card->visible = draft.available(card->kind) && (editing || card->area == panel);
            card->live->enabled = !editing;
        }
        layoutDirty = true;
        if (resize && Shown()) Place(leftDip,originY(),windowWidth(),heightDip());
        Invalidate();
    }
    int originY() const { return barTop + (topBar ? (editing ? 0 : barHeight) : -extent()); }
    int heightDip() const { return extent() + (editing ? barHeight : 0); }

    void sync(const Network& net, const LoadData& system, const mediaRT::MediaInfo& info,
              const TitleRules& rules) {
        network->send = net.send;
        network->receive = net.receive;
        auto copySeries = [](ChartSeries& to, const ChartSeries& from) {
            to.SetData({from.Data().begin(),from.Data().end()},false);
        };
        copySeries(*network->up,*net.up);
        copySeries(*network->down,*net.down);
        network->plot->yAxis.range = net.plot->yAxis.range;
        network->plot->ScrollTo(net.sample,false);
        load = system;
        if (designer->visible) designer->refresh();
        track->setInfo(info,rules);
        layoutDirty = true;
        Invalidate();
    }

    bool open(App& loop, HWND bar, int left, int available, Slots initial, bool customize) {
        if (!GetWindowRect(bar,&anchor)) return false;
        const auto scaleDpi = dpiapi::ForWindow(bar);
        auto dip = [&](int px) { return MulDiv(px,96,scaleDpi); };
        const int w = dip(anchor.right-anchor.left), h = dip(anchor.bottom-anchor.top);
        if (w <= h || w < maxWidth) return false;
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(bar,MONITOR_DEFAULTTOPRIMARY),&monitor);
        topBar = anchor.top <= monitor.rcMonitor.top;
        targetWidth = std::clamp(available,0,taskbarWidth);
        barHeight = h;
        leftDip = dip(anchor.left) + std::min(left,w-maxWidth);
        barTop = dip(anchor.top);
        saved = initial;
        configuring = false;
        settingsSlide.Set(0);
        pages->Show(nullptr,PageTransition::None);
        pages->Show(home,PageTransition::None);
        editing = customize;
        expansion.Set(editing ? 1.f : 0.f);
        begin(initial);
        Arrive();
        if (!hwnd) {
            if (!Show(leftDip,originY(),windowWidth(),heightDip(),scaleDpi)) return false;
            loop.Add(*this);
        } else {
            dpi = scaleDpi;
            Place(leftDip,originY(),windowWidth(),heightDip());
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);
        }
        background->acrylic = acrylic.sync(*this,geometry(draft,expansion.value).frame,true);
        if (!background->acrylic) SetForegroundWindow(hwnd);
        Invalidate();
        return Shown();
    }

    void dismiss() {
        stopFlight();
        if (track->progress->Dragging()) track->progress->OnPressCanceled();
        CancelCapture();
        if (hwnd && GetCapture() == hwnd) ReleaseCapture();
        expansion.Set(0);
        restoring.reset();
        if (Shown()) Hide();
        // Only editing hands the taskbar's live controls to the popup.
        // An ordinary dismissal must not restore a stale preview clock.
        if (std::exchange(editing,false) && editingChanged) editingChanged();
    }

    bool OnHitTest(POINT pt, LRESULT& result) override {
        if (capture || !ScreenToClient(hwnd,&pt)) return false;
        const float x = pt.x/scale(), y = pt.y/scale();
        if (Inside(background->rect,x,y) ||
            (editing && !designer->visible && (Inside(targets[0]->rect,x,y) || Inside(targets[1]->rect,x,y))))
            return false;
        result = HTTRANSPARENT;
        return true;
    }

    bool OnMessage(UINT msg, WPARAM wp, LPARAM) override {
        if (msg == WM_SHOWWINDOW && !wp) acrylic.hide();
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE && DragState()) {
            if (auto* lifted = LiftedWidget()) flyHome(*static_cast<Tile*>(lifted),*DragState());
            CancelCapture();
            return true;
        }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE && designer->visible) { finishDesign(false,false); return true; }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE && configuring) { configure(false); return true; }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE && editing) { mode(false); return true; }
        if (msg == WM_CLOSE || (msg == WM_KEYDOWN && wp == VK_ESCAPE) ||
            (msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)) {
            dismiss();
            return true;
        }
        return false;
    }
};
} // namespace tray
