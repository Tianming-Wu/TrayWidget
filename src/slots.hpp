#pragma once
#include "metrics.hpp"
#include <algorithm>
#include <cmath>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tray {
enum class Kind { Empty, Network, Media, System, Cpu, Gpu, Memory };
inline constexpr int builtinCount = int(Kind::Memory);
// Keep enough independent IDs to fill all 48 grid units with two-unit cards.
inline constexpr int customCount = 24;
inline constexpr auto catalog = [] {
    std::array<Kind,builtinCount+customCount> ids{};
    for (int i=0; i<int(ids.size()); ++i) ids[i]=Kind(i+1);
    return ids;
}();
// Preserve the old named keys as stable IDs. Only defaults and persistence
// distinguish a preset from a user-created metric card.
inline constexpr bool numbered(Kind k) { return int(k)>builtinCount; }
inline constexpr bool metricCard(Kind k) { return k>=Kind::System; }
inline constexpr bool preset(Kind k) { return metricCard(k) && !numbered(k); }
inline constexpr const wchar_t* name(Kind kind) {
    if (numbered(kind)) return L"自定义组件";
    switch (kind) {
    case Kind::Network: return L"网速监控";
    case Kind::Media: return L"媒体会话";
    case Kind::System: return L"CPU 和内存";
    case Kind::Cpu: return L"CPU 占用率";
    case Kind::Gpu: return L"GPU 占用率";
    case Kind::Memory: return L"内存占用率";
    default: return L"空位";
    }
}
inline std::wstring key(Kind kind) {
    if (numbered(kind)) return L"c"+std::to_wstring(int(kind)-builtinCount);
    switch (kind) {
    case Kind::Network: return L"network";
    case Kind::Media: return L"media";
    case Kind::System: return L"system";
    case Kind::Cpu: return L"cpu";
    case Kind::Gpu: return L"gpu";
    case Kind::Memory: return L"memory";
    default: return L"empty";
    }
}

enum class Variant { Small, Medium, Large };
inline constexpr Variant defaultSize(Kind k) { return k>=Kind::Cpu ? Variant::Medium : Variant::Large; }
// Six units allow halves, thirds and a 2/3 + 1/3 pair without rounding
// each widget independently. The first two ids are the left edges.
inline constexpr int units = 6, pinCount = 2*units, slotWidth = 204;
inline constexpr int columns = 2*units, rows = 3;
inline constexpr int pin(int slot, int start) { return start*2+slot; }
inline constexpr int slotOf(int id) { return id%2; }
inline constexpr int startOf(int id) { return id/2; }
inline constexpr bool aligned(int start, int width) {
    return start >= 0 && start+width <= units;
}

struct Slots {
    std::array<Kind,pinCount> items{Kind::Network, Kind::Media};
    std::vector<Kind> panel{Kind::System};
    // Named factories avoid MSVC giving different member-initializer
    // lambdas the same linker symbol across the UI and INI reader.
    static constexpr std::array<Variant,catalog.size()+1> defaultSizes() {
        std::array<Variant,catalog.size()+1> result{};
        for (auto k : catalog) result[size_t(k)] = defaultSize(k);
        return result;
    }
    std::array<Variant,catalog.size()+1> sizes = defaultSizes();
    using Cells = std::array<int,catalog.size()+1>;
    std::optional<Cells> anchors;
    static constexpr CardSpec standard(Kind k) {
        if (k==Kind::System) return {{Measure::Cpu},{Measure::Memory}};
        if (k==Kind::Cpu) return {{Measure::Cpu}};
        if (k==Kind::Gpu) return {{Measure::Gpu}};
        if (k==Kind::Memory) return {{Measure::Memory}};
        return {};
    }
    static constexpr std::array<CardSpec,catalog.size()+1> defaultCards() {
        std::array<CardSpec,catalog.size()+1> cards{};
        for (auto k : catalog) cards[size_t(k)] = standard(k);
        return cards;
    }
    std::array<CardSpec,catalog.size()+1> definitions = defaultCards();
    CardSpec spec(Kind k) const { return definitions[size_t(k)]; }
    bool available(Kind k) const {
        return k!=Kind::Empty && (!metricCard(k) || spec(k).first.type!=Measure::None);
    }
    bool single(Kind k) const { return metricCard(k) && spec(k).single(); }
    Kind nextCustom() const {
        for (auto k : catalog) if (numbered(k) && !available(k)) return k;
        return Kind::Empty;
    }
    void removeCard(Kind k) {
        if (!metricCard(k)) return;
        unplace(k);
        definitions[size_t(k)] = {};
        sizes[size_t(k)] = defaultSize(k);
    }
    bool setCard(Kind k,CardSpec value) {
        if (!metricCard(k) || value.first.type==Measure::None ||
            (value.single() && (value.combined || value.bottom!=MetricStyle::Default))) return false;
        auto next = *this;
        next.definitions[size_t(k)] = value;
        if (index(k)>=0) {
            next.anchors = cells();
            if (!next.placePanel(k,(*next.anchors)[size_t(k)])) return false;
        } else if (int i=find(k); i>=0) {
            if (next.overlap(i,k)!=-1) return false;
        } else if (!available(k)) {
            for (int cell=0; cell<rows*columns; ++cell)
                if (next.placePanel(k,cell)) break;
        }
        *this = std::move(next);
        return true;
    }
    bool operator==(const Slots&) const = default;
    int find(Kind kind) const {
        for (int i=0; i<pinCount; ++i) if (items[i] == kind) return i;
        return -1;
    }
    bool has(Kind kind) const { return find(kind) >= 0; }
    int index(Kind kind) const {
        auto it = std::find(panel.begin(),panel.end(),kind);
        return it == panel.end() ? -1 : int(it-panel.begin());
    }
    bool used(Kind kind) const { return has(kind) || index(kind) >= 0; }
    Variant size(Kind k) const { return sizes[size_t(k)]; }
    int span(Kind k) const {
        if (size(k) == Variant::Large) return units;
        if (size(k) == Variant::Small) return single(k) ? 2 : 3;
        return single(k) ? 3 : 4;
    }
    bool idle(Kind k, bool active) const {
        return k == Kind::Media && !active && has(k) &&
            std::any_of(items.begin(),items.end(),[](Kind a){ return a != Kind::Empty && a != Kind::Media; });
    }
    Cells packed() const {
        Cells out{};
        int cell = 0;
        for (auto k : panel) {
            if (cell%columns+span(k) > columns) cell += columns-cell%columns;
            out[size_t(k)] = cell;
            cell += span(k);
        }
        return out;
    }
    Cells cells() const { return anchors ? *anchors : packed(); }
    void alignPanel(Cells positions) {
        std::sort(panel.begin(),panel.end(),[&](Kind a, Kind b) {
            return positions[size_t(a)] < positions[size_t(b)];
        });
        if (positions == packed()) anchors.reset();
        else anchors = positions;
    }
    bool fits(Kind k,int cell) const {
        if (cell < 0 || cell >= rows*columns || cell%columns+span(k)>columns) return false;
        const auto positions = cells();
        for (auto other : panel) if (other != k) {
            const int at = positions[size_t(other)];
            if (at < cell+span(k) && cell < at+span(other)) return false;
        }
        return true;
    }
    bool placePanel(Kind k,int cell) {
        if (!available(k) || !fits(k,cell)) return false;
        auto positions = cells();
        if (int i = find(k); i >= 0) items[i] = Kind::Empty;
        if (index(k)<0) panel.push_back(k);
        positions[size_t(k)] = cell;
        alignPanel(positions);
        return true;
    }
    bool swapPanel(Kind k,int cell) {
        if (index(k)<0) return false;
        auto positions = cells();
        for (auto other : panel) {
            if (other==k || positions[size_t(other)]!=cell || span(other)!=span(k)) continue;
            std::swap(positions[size_t(k)],positions[size_t(other)]);
            alignPanel(positions);
            return true;
        }
        return false;
    }
    void unplace(Kind kind) {
        if (auto i = find(kind); i >= 0) items[i] = Kind::Empty;
        if (index(kind)>=0) {
            auto positions = cells();
            positions[size_t(kind)] = 0;
            std::erase(panel,kind);
            alignPanel(positions);
        }
    }
    void toPanel(Kind kind, int at) {
        if (kind == Kind::Empty) return;
        unplace(kind);
        anchors.reset();
        panel.insert(panel.begin()+std::clamp(at,0,int(panel.size())),kind);
    }
    // Return the one widget that a drop would exchange with, or reject
    // the drop if it would overwrite more than one neighbour.
    int overlap(int id,Kind k) const {
        constexpr int invalid = -2;
        if (id < 0 || id >= pinCount || !aligned(startOf(id),span(k))) return invalid;
        int other = -1;
        for (int i=slotOf(id); i<pinCount; i+=2) {
            const auto a = items[i];
            if (a == Kind::Empty || a == k || startOf(i)+span(a) <= startOf(id) ||
                startOf(id)+span(k) <= startOf(i)) continue;
            if (other >= 0) return invalid;
            other = i;
        }
        return other;
    }
    int nearestFree(int old,Kind k) const {
        int best = -1, distance = 100;
        for (int i=slotOf(old); i<pinCount; i+=2) {
            const int d = std::abs(startOf(i)-startOf(old));
            if (d < distance && overlap(i,k) == -1) { best = i; distance = d; }
        }
        return best;
    }
    bool resize(Kind k, Variant value) {
        if (!available(k) || value < Variant::Small || value > Variant::Large) return false;
        auto next = *this;
        next.sizes[size_t(k)] = value;
        if (int old = find(k); old >= 0) {
            const bool atRight = startOf(old)>0 && startOf(old)+span(k)==units;
            const int anchor = atRight ? pin(slotOf(old),units-next.span(k)) : old;
            const int id = next.nearestFree(anchor,k);
            if (id < 0) return false;
            next.items[old] = Kind::Empty;
            next.items[id] = k;
        } else if (index(k)>=0) {
            // Grow in place, allowing the opposite edge to stay fixed at a neighbour.
            next.anchors = cells();
            const int origin = (*next.anchors)[size_t(k)];
            int low = std::max(origin/columns*columns,origin+span(k)-next.span(k));
            int high = origin;
            if (span(k)>next.span(k)) {
                low = high = (origin+span(k))%columns == 0 ? origin+span(k)-next.span(k) : origin;
            }
            while (high>=low && !next.fits(k,high)) --high;
            if (high<low || !next.placePanel(k,high)) return false;
        }
        *this = next;
        return true;
    }
    bool assign(int id, Kind k) {
        if (id < 0 || id >= pinCount || items[id] == k) return false;
        if (k == Kind::Empty) { items[id] = k; return true; }
        if (!available(k)) return false;
        const int other = overlap(id,k);
        if (other == -2) return false;
        auto next = *this;
        next.unplace(k);
        if (other >= 0) next.items[other] = Kind::Empty;
        next.items[id] = k;
        if (other >= 0) {
            const auto displaced = items[other];
            if (index(k)>=0 && !next.placePanel(displaced,cells()[size_t(k)])) return false;
            if (int from = find(k); from >= 0) {
                const int to = next.nearestFree(from,displaced);
                if (to < 0) return false;
                next.items[to] = displaced;
            }
        }
        *this = next;
        return true;
    }
    bool toggle(Kind k) {
        if (int i = find(k); i >= 0) return assign(i,Kind::Empty);
        for (int slot : {0,1}) {
            int i = nearestFree(slot,k);
            if (i >= 0) return assign(i,k);
        }
        return false;
    }

    std::wstring encode() const {
        std::wstring out;
        for (int slot : {0,1}) {
            if (slot) out += L',';
            bool first = true;
            for (int i=slot; i<pinCount; i+=2) if (items[i] != Kind::Empty) {
                if (!first) out += L'+';
                first = false;
                out += key(items[i]);
                if (startOf(i)) out += L"@"+std::to_wstring(startOf(i));
            }
            if (first) out += L"empty";
        }
        out += L'|';
        for (auto k : panel) {
            if (out.back() != L'|') out += L",";
            out += key(k);
            if (anchors) out += L"@"+std::to_wstring((*anchors)[size_t(k)]);
        }
        for (auto k : catalog) {
            const auto card = spec(k);
            if (!available(k)) {
                if (preset(k)) out += L";"+key(k)+L"=off";
                continue;
            }
            const auto defaults = standard(k);
            const bool sources = card.first!=defaults.first || card.second!=defaults.second;
            if (!sources && size(k)==defaultSize(k) && !card.styled()) continue;
            if (size(k)<Variant::Small || size(k)>Variant::Large ||
                size_t(card.top)>=styleCodes.size() || size_t(card.bottom)>=styleCodes.size()) return {};
            out += L';';
            out += key(k);
            out += L'=';
            out += L"sml"[int(size(k))];
            if (sources) {
                out += L":"+card.first.encode();
                if (!card.single()) out += L":"+card.second.encode();
            }
            if (card.styled()) {
                out += L'~';
                out += styleCodes[size_t(card.top)];
                if (!card.single()) out += styleCodes[size_t(card.bottom)];
                if (card.combined) out += L'+';
            }
        }
        return out;
    }

    static Slots parse(std::wstring_view text) {
        Slots result{{},{}};
        auto take = [](std::wstring_view& s,wchar_t delimiter) {
            const auto end = s.find(delimiter);
            auto token = s.substr(0,end);
            s = end == s.npos ? std::wstring_view{} : s.substr(end+1);
            return token;
        };
        auto kind = [](std::wstring_view token) {
            for (auto k : catalog) if (token == key(k)) return k;
            return Kind::Empty;
        };
        auto layout = take(text,L';');
        std::array<bool,catalog.size()+1> seen{};
        while (!text.empty()) {
            auto spec = take(text,L';');
            auto k = kind(take(spec,L'='));
            if (k==Kind::Empty || seen[size_t(k)]) return {};
            seen[size_t(k)] = true;
            if (preset(k) && spec==L"off") {
                result.removeCard(k);
                continue;
            }
            if (spec.ends_with(L'~')) return {};
            auto styles = spec;
            spec = take(styles,L'~');
            if (numbered(k) || (preset(k) && spec.find(L':')!=spec.npos)) {
                const auto size = take(spec,L':');
                if (spec.empty() || spec.back()==L':') return {};
                const auto first = Source::parse(take(spec,L':'));
                const auto second = spec.empty() ? std::optional<Source>(Source{}) : Source::parse(spec);
                if (!first || !second) return {};
                result.definitions[size_t(k)] = {*first,*second};
                spec = size;
            }
            if (!styles.empty()) {
                auto& card = result.definitions[size_t(k)];
                if (!card.single() && styles.ends_with(L'+')) {
                    card.combined = true;
                    styles.remove_suffix(1);
                }
                if (!metricCard(k) || styles.size()!=(card.single() ? 1u : 2u)) return {};
                for (size_t i=0; i<styles.size(); ++i) {
                    const auto id = styleCodes.find(styles[i]);
                    if (id==styleCodes.npos) return {};
                    (i ? card.bottom : card.top) = MetricStyle(id);
                }
            }
            const auto which = std::wstring_view(L"sml").find(spec);
            if (spec.size()!=1 || which > 2) return {};
            result.sizes[size_t(k)] = Variant(which);
        }
        if (layout.find(L'|') == layout.npos) return {};
        auto pins = take(layout,L'|');
        if (pins.find(L',') == pins.npos) return {};
        for (int slot : {0,1}) {
            auto list = slot ? pins : take(pins,L',');
            if (list == L"empty") continue;
            if (list.empty() || list.back()==L'+') return {};
            while (!list.empty()) {
                auto item = take(list,L'+');
                if (item.empty() || item.back()==L'@') return {};
                auto k = kind(take(item,L'@'));
                if (!result.available(k) || result.used(k) || (!item.empty() &&
                    (item.size()!=1 || item[0]<L'0' || item[0]>L'5'))) return {};
                int id = pin(slot,item.empty() ? 0 : item[0]-L'0');
                if (result.overlap(id,k) != -1) return {};
                result.items[id] = k;
            }
        }
        if (!layout.empty() && layout.back()==L',') return {};
        std::optional<bool> anchored;
        while (!layout.empty()) {
            auto token = take(layout,L',');
            const bool explicitCell = token.find(L'@') != token.npos;
            if (anchored && *anchored != explicitCell) return {};
            anchored = explicitCell;
            auto k = kind(take(token,L'@'));
            if (!result.available(k) || result.used(k)) return {};
            if (explicitCell) {
                if (token.empty() || token.size()>2) return {};
                int at = 0;
                for (auto c : token) {
                    if (c<L'0' || c>L'9') return {};
                    at = at*10 + (c-L'0');
                }
                if (!result.placePanel(k,at)) return {};
            } else {
                result.panel.push_back(k);
            }
        }
        const auto positions = result.cells();
        for (auto k : result.panel) if (positions[size_t(k)]>=rows*columns) return {};
        return result;
    }
};

struct SlotBox {
    int left = 0, width = 0;
    int right() const { return left+width; }
    bool operator==(const SlotBox&) const = default;
    SlotBox part(int start,int span) const {
        const int x = width*start/units;
        return {left+x,width*(start+span)/units-x};
    }
};

inline int minimumWidth(Kind k, const Slots& slots) {
    return slots.single(k) ? 44 : k == Kind::Media ? 96 : 80;
}

// Partition the same two slots for the runtime strip and the editor. If
// there is only room for one, keep the other reachable in the editor.
inline std::array<SlotBox,2> editBoxes(int available,const Slots& slots,bool mediaActive) {
    std::array<int,2> need{96,96};
    std::array<bool,2> occupied{};
    for (int i=0; i<pinCount; ++i) {
        const auto k = slots.items[i];
        if (k == Kind::Empty || slots.idle(k,mediaActive)) continue;
        const int slot = slotOf(i);
        occupied[slot] = true;
        need[slot] = std::max(need[slot],minimumWidth(k,slots)*units/slots.span(k));
    }
    const int limit = std::clamp(available,96,slotWidth*2);
    if (limit >= std::max(216,need[0]+need[1])) {
        const int left = std::clamp(limit-std::min(slotWidth,std::max(120,need[1])),need[0],slotWidth);
        return {SlotBox{0,left},SlotBox{left,limit-left}};
    }
    const int w = std::min(limit,slotWidth);
    if (!occupied[0] && occupied[1]) return {SlotBox{w,slotWidth},SlotBox{0,w}};
    return {SlotBox{0,w},SlotBox{w,slotWidth}};
}

struct Placement {
    std::array<SlotBox,catalog.size()+1> boxes{};
    int offset = 0, width = 0;
    int total() const { return width; }
    bool operator==(const Placement&) const = default;
};

inline Placement arrangeSlots(int available,const Slots& slots,bool mediaActive) {
    Placement out;
    if (available < 96) return out;
    const auto boxes = editBoxes(available,slots,mediaActive);
    for (int i=0; i<pinCount; ++i) {
        const auto k = slots.items[i];
        if (k == Kind::Empty || slots.idle(k,mediaActive)) continue;
        const auto slot = boxes[slotOf(i)];
        const auto b = slot.part(startOf(i),slots.span(k));
        if (slot.right()>available || b.width<minimumWidth(k,slots)) continue;
        out.boxes[size_t(k)] = b;
        const int right = std::max(out.offset+out.width,b.right());
        out.offset = out.width ? std::min(out.offset,b.left) : b.left;
        out.width = right-out.offset;
    }
    return out;
}
} // namespace tray
