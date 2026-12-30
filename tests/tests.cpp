#include "settings.hpp"
#include "timeline.hpp"
#include "mediart.hpp"
#include <app.hpp>
#include <windows.h>
#include <iostream>
#include "usage.hpp"
#include "startup.hpp"

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #__VA_ARGS__ << '\n'; return 1; \
} } while (0)

int main() {
    using namespace mediaRT;
    using namespace tray;
    using enum Kind;
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    const auto folder = std::filesystem::current_path();
    const LoginShortcut testLink{folder/(L"test-startup-"+std::to_wstring(GetCurrentProcessId())+L".lnk"),
                                 folder/L"tray_tests.exe"};
    CHECK(testLink.enabled()==false && testLink.set(true) && testLink.set(true));
    CHECK(testLink.enabled()==true);
    const LoginShortcut other{testLink.link,folder/L"other.exe"};
    CHECK(!other.enabled().has_value() && !other.set(false) && !other.set(true));
    CHECK(testLink.enabled()==true && testLink.set(false) && testLink.set(false) && testLink.enabled()==false);
    CoUninitialize();

    Slots grid;
    CHECK(grid.placePanel(System,1) && grid.placePanel(Gpu,8) && grid.placePanel(Cpu,15) && grid.placePanel(Memory,33));
    CHECK(grid.encode()==L"network,media|system@1,gpu@8,cpu@15,memory@33");
    CHECK(Slots::parse(grid.encode())==grid);
    const auto fixed = grid;
    CHECK(!grid.placePanel(Cpu,6) && !grid.placePanel(Cpu,22) && !grid.placePanel(Cpu,36));
    CHECK(!grid.resize(Gpu,Variant::Large) && grid==fixed);
    grid.unplace(System);
    CHECK(grid.cells()[size_t(Gpu)]==8 && grid.resize(Gpu,Variant::Large));
    CHECK(grid.cells()[size_t(Gpu)]==6 && grid.cells()[size_t(Cpu)]==15);
    CHECK(grid.assign(0,Gpu) && grid.cells()[size_t(Network)]==6);
    CHECK(Slots::parse(grid.encode())==grid);
    for (auto invalid : {L"empty,empty|cpu@1,gpu@2",L"empty,empty|gpu@36",L"empty,empty|cpu@11",
                         L"empty,empty|gpu@-1",L"empty,empty|gpu@",L"empty,empty|cpu@0,gpu@x"})
        CHECK(Slots::parse(invalid)==Slots{});
    Slots offset{{},{}};
    CHECK(offset.assign(pin(0,1),Gpu) && Slots::parse(offset.encode())==offset);

    const auto oldPair = Slots::parse(L"network,media|c1;c1=l:gpu:vram-456");
    CHECK(oldPair.encode()==L"network,media|c1;c1=l:gpu:vram-456");
    CHECK(oldPair.spec(oldPair.panel.front()).resolved().first==Source{Measure::Engine,456});
    CHECK(CardSpec{{Measure::Dedicated,123},{Measure::Gpu}}.resolved().second==Source{Measure::Engine,123});
    CHECK(Slots::standard(Gpu).resolved().first.type==Measure::Gpu);
    Slots customLayout;
    const auto a = customLayout.nextCustom();
    const CardSpec dual{{Measure::Engine,456},{Measure::Dedicated,456}};
    CHECK(customLayout.setCard(a,dual) && customLayout.index(a)==1 && customLayout.span(a)==4);
    const auto b = customLayout.nextCustom();
    CHECK(customLayout.setCard(b,dual) && a!=b);
    CHECK(customLayout.setCard(b,{{Measure::Memory},{Measure::Paging}}));
    CHECK(customLayout.spec(a)==dual && customLayout.resize(b,Variant::Small));
    CHECK(customLayout.assign(0,a) && customLayout.has(a));
    CHECK(Slots::parse(customLayout.encode())==customLayout);
    auto styled = dual;
    styled.top = MetricStyle::Area;
    styled.bottom = MetricStyle::Bars;
    styled.combined = true;
    CHECK(customLayout.setCard(a,styled));
    auto combined = Slots::standard(System);
    combined.top = MetricStyle::Line;
    combined.combined = true;
    CHECK(customLayout.setCard(System,combined));
    CHECK(!customLayout.setCard(Network,combined));
    CHECK(customLayout.encode().find(L"~ab+")!=std::wstring::npos);
    CHECK(Slots::parse(customLayout.encode())==customLayout);
    customLayout.unplace(b);
    CHECK(Slots::parse(customLayout.encode())==customLayout && customLayout.available(b));
    customLayout.removeCard(b);
    CHECK(customLayout.nextCustom()==b && customLayout.size(b)==Variant::Medium);
    const auto legacy = L"network,media|c1@0,memory@12;system=m;memory=m~a;c1=m:gpu-456:vram-456~la+";
    auto editable = Slots::parse(legacy);
    CHECK(editable.encode()==legacy);
    CHECK(editable.setCard(Memory,styled) && !editable.single(Memory) && editable.span(Memory)==4);
    CHECK(editable.setCard(System,{{Measure::Paging}}) && editable.single(System));
    CHECK(Slots::parse(editable.encode())==editable);
    for (auto k : {Gpu,Cpu,Memory,System}) {
        editable.removeCard(k);
        CHECK(!editable.available(k) && !editable.used(k));
        CHECK(Slots::parse(editable.encode())==editable && editable.nextCustom()==b);
    }
    editable.removeCard(Network);
    editable.removeCard(Media);
    CHECK(editable.has(Network) && editable.has(Media) && editable.available(a));
    auto packedPair = Slots::parse(L"cpu+gpu@3,media|");
    CHECK(!packedPair.setCard(Cpu,dual) && packedPair.single(Cpu));
    for (auto invalid : {L"empty,c1|",L"empty,empty|c1;c1=m:",L"empty,empty|c1;c1=m:cpu:x",
                        L"empty,empty|gpu;gpu=off",L"empty,empty|;cpu=off;cpu=m",L"empty,empty|;media=off",
                        L"empty,empty|cpu;cpu=m~a+",L"empty,empty|cpu;cpu=m~dd",L"empty,empty|gpu;gpu=m~x",
                        L"empty,empty|media;media=l~a",L"empty,empty|system;system=l~a",
                        L"empty,empty|c1;c1=m:gpu-0",L"empty,empty|c1;c1=m:ram:page:cpu"})
        CHECK(Slots::parse(invalid)==Slots{});
    Slots many;
    for (int i=0; i<customCount; ++i) CHECK(many.setCard(many.nextCustom(),styled));
    CHECK(many.nextCustom()==Empty && Slots::parse(many.encode())==many);
    Slots slots;
    auto box = [&](int width,Kind k,bool active=true) {
        return arrangeSlots(width,slots,active).boxes[size_t(k)];
    };
    CHECK(box(448,Network,false) == SlotBox{0,204} && box(448,Media,false).width == 0);
    CHECK(box(448,Media) == SlotBox{204,204});
    CHECK(box(216,Network).width == 96 && box(216,Media).width == 120);
    CHECK(box(215,Network).width == 204 && !box(215,Media).width);
    CHECK(slots.assign(0,Media) && slots == Slots{{Media,Network}});
    CHECK(box(448,Network,false) == SlotBox{204,204});
    CHECK(slots.assign(1,System) && !slots.has(Network));
    CHECK(!slots.toggle(Network));
    CHECK(slots.toggle(Media) && slots.index(Network) == 0);
    CHECK(box(448,System,false) == SlotBox{204,204});
    CHECK(slots.assign(0,System) && slots == Slots{{System,Empty},{Network}});
    CHECK(slots.toggle(Network) && slots == Slots{{System,Network},{}});
    slots.toPanel(System,0);
    slots.toPanel(Network,0);
    CHECK(slots == Slots{{Empty,Empty},{Network,System}});
    CHECK(arrangeSlots(448,slots,true).total() == 0);
    slots.toPanel(System,0);
    CHECK(slots.encode() == L"empty,empty|system,network");
    CHECK(Slots::parse(slots.encode()) == slots);
    slots.unplace(System);
    CHECK(!slots.used(System));
    for (auto bad : {L"network",L"media,media",L"system,unknown",L"empty,empty",L"media,system,",L"system,media|media",L"system,system|"})
        CHECK(Slots::parse(bad) == Slots{});
    for (auto a : {Empty,Network,Media,System,Cpu,Memory,Gpu}) for (auto b : {Empty,Network,Media,System,Cpu,Memory,Gpu}) {
        if (a == b) continue;
        Slots pair{{a,b},{}};
        CHECK(Slots::parse(pair.encode()) == pair);
        for (int w = 0; w <= 700; ++w) for (bool active : {false,true}) {
            const auto size = arrangeSlots(w, pair, active);
            const auto boxes = editBoxes(w,pair,active);
            CHECK(size.offset >= 0 && size.offset + size.total() <= w);
            CHECK((size.total() != 0) == (w >= 96));
            for (auto k : catalog) {
                const auto cell = size.boxes[size_t(k)];
                if (!cell.width) continue;
                const int i = pair.find(k);
                CHECK(i>=0 && cell == boxes[i].part(0,pair.span(k)));
                CHECK(cell.width >= minimumWidth(k,pair) && cell.right() <= w);
            }
        }
    }

    Slots mixed;
    CHECK(mixed.resize(Network,Variant::Medium) && mixed.resize(Cpu,Variant::Small));
    CHECK(mixed.assign(pin(0,4),Cpu));
    CHECK(mixed.encode()==L"network+cpu@4,media|system;network=m;cpu=s");
    CHECK(Slots::parse(mixed.encode()) == mixed);
    const auto before = mixed;
    CHECK(!mixed.resize(Network,Variant::Large) && !mixed.resize(Cpu,Variant::Medium));
    CHECK(!mixed.assign(0,System) && mixed==before);
    const auto two = arrangeSlots(448,mixed,true);
    CHECK(two.boxes[size_t(Network)] == SlotBox{0,136});
    CHECK(two.boxes[size_t(Cpu)] == SlotBox{136,68});
    mixed.unplace(Network);
    CHECK(mixed.resize(Cpu,Variant::Medium) && mixed.find(Cpu)==pin(0,3));
    CHECK(mixed.resize(Cpu,Variant::Small) && mixed.find(Cpu)==pin(0,4));
    CHECK(mixed.resize(Cpu,Variant::Medium) && mixed.find(Cpu)==pin(0,3));
    CHECK(mixed.toggle(Gpu) && mixed.find(Gpu)==0);
    CHECK(mixed.assign(0,Cpu) && mixed.find(Gpu)==pin(0,3));
    mixed.unplace(Gpu);
    CHECK(mixed.resize(Cpu,Variant::Small) && mixed.resize(Gpu,Variant::Small));
    CHECK(mixed.resize(Memory,Variant::Small) && mixed.assign(pin(0,2),Gpu) && mixed.assign(pin(0,4),Memory));
    CHECK(Slots::parse(mixed.encode()) == mixed);
    for (auto bad : {L"cpu+gpu@2,media|",L"cpu@5,empty|",L"cpu++gpu,empty|",L"cpu,media|cpu",L"cpu,empty|;cpu=x"})
        CHECK(Slots::parse(bad) == Slots{});
    for (int w=96; w<=448; ++w) {
        const auto placement = arrangeSlots(w,mixed,true);
        const auto preview = editBoxes(w,mixed,true);
        int end = 0;
        for (auto k : {Cpu,Gpu,Memory,Media}) {
            const auto b = placement.boxes[size_t(k)];
            if (!b.width) continue;
            const int id = mixed.find(k);
            CHECK(b.left>=end && b.right()<=w && b.width>=minimumWidth(k,mixed));
            CHECK(b == preview[slotOf(id)].part(startOf(id),mixed.span(k)));
            end = b.right();
        }
    }
    wchar_t id1[] = L"pid_10_luid_0x0_0x1_phys_0_eng_0_engtype_3D";
    wchar_t id2[] = L"pid_20_luid_0x0_0x1_phys_0_eng_0_engtype_3D";
    wchar_t id3[] = L"pid_10_luid_0x0_0x2_phys_0_eng_0_engtype_3D";
    PDH_FMT_COUNTERVALUE_ITEM_W counters[] = {{id1,{}},{id2,{}},{id3,{}}};
    counters[0].FmtValue.doubleValue = 26;
    counters[1].FmtValue.doubleValue = 35;
    counters[2].FmtValue.doubleValue = 53;
    CHECK(gpuPercent(counters,3) == 61);
    CHECK(gpuPercent(counters,3,L"luid_0x0_0x1_phys_")==61);
    CHECK(gpuPercent(counters,3,L"luid_0x0_0x2_phys_")==53);
    counters[0].FmtValue.CStatus = PDH_CSTATUS_INVALID_DATA;
    CHECK(gpuPercent(counters,3) == 53);
    CHECK(gpuPercent(nullptr,0) == -1);
    LoadSampler monitor;
    monitor.enableCounters(true,true);
    monitor.sample();
    CHECK(monitor.data.memory.value >= 0 && monitor.data.memory.value <= 100);

    CHECK(milliseconds(-10000) == 0);
    CHECK(milliseconds(250000) == 25);
    const MediaRange stream(0,-10,0,-10,true);
    CHECK(stream.unbounded && !stream.duration && !stream.target(1000));
    CHECK(!MediaRange(0,0,0,0,false).unbounded && !MediaRange(0,-10,0,0,true).unbounded);
    CHECK(!MediaRange(0,-1,0,-1,false).unbounded && !MediaRange(1,-10,0,-10,true).unbounded);
    MediaInfo broadcast;
    broadcast.active = true;
    broadcast.title = L"Live at the concert · 直播回放";
    CHECK(!broadcast.isLive());
    broadcast.subtitle = L"正在直播";
    CHECK(broadcast.isLive());
    broadcast.duration = 34000;
    CHECK(!broadcast.isLive());
    const MediaRange bounded(10000000, 110000000, 30000000, 95000000, true);
    CHECK(bounded.duration == 10000 && bounded.minimum == 2000 && bounded.maximum == 8500);
    CHECK(bounded.position(60000000) == 5000 && bounded.position(-1) == 0);
    CHECK(bounded.target(5000) == 60000000);
    CHECK(bounded.target(0) == 30000000 && bounded.target(UINT64_MAX) == 95000000);
    CHECK(MediaRange(0, 1200000000, 0, 0, true).target(43210) == 432100000);
    CHECK(!MediaRange(0, 1200000000, 0, 0, false).target(43210));
    CHECK(!MediaRange(0, INT64_MAX, 0, 0, true).target(43210));
    CHECK(!MediaRange(0, 0, 0, 0, true).target(0));
    CHECK(!MediaRange(0, 100000000, 90000000, 10000000, true).target(0));
    Timeline t;
    CHECK(t.read(0, 1500, 100, 0, true) == 1500);
    CHECK(t.read(10000, 1500, 100, 0, true) == 11500);
    CHECK(t.read(11000, 1500, 101, 0, true) == 1500);
    CHECK(t.read(12000, 1500, 101, 0, true) == 1500);
    CHECK(t.read(13000, 2500, 102, 0, true) == 2500);
    CHECK(t.read(14000, 3500, 103, 0, true) == 3500);
    CHECK(t.read(15000, 3500, 103, 4000, true) == 4000);
    CHECK(t.read(18000, 3500, 103, 0, true) == 3500);
    CHECK(t.read(19000, 300, 104, 0, false) == 300);
    CHECK(t.read(22000, 300, 104, 0, false) == 300);

    namespace fs = std::filesystem;
    const auto path = fs::current_path() / (L"tray-test-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
    CHECK(!fs::exists(path));
    auto s = Settings::load(path);
    CHECK(s.slots == Slots{} && s.avoid && s.rules.size() == 2);
    CHECK(s.left == 6);
    CHECK(s.titles.clean(L"直播间 - 哔哩哔哩直播，二次元弹幕直播平台") == L"直播间");
    CHECK(s.titles.clean(L"直播间 - 昵称_A1 - 哔哩哔哩直播，二次元弹幕直播平台") == L"直播间");
    CHECK(s.titles.clean(L"直播间 - 哔哩哔哩直播") == L"直播间 - 哔哩哔哩直播");
    CHECK(s.titles.clean(L"演出（现场版）") == L"演出（现场版）");
    s.titles.entries = {{L"(", L"invalid"}, {LR"(\[HD\])", L""}, {LR"(^(\w+) - (\w+)$)", L"$2 · $1"}};
    CHECK(s.titles.clean(L"[HD]节目[HD] - 主播") == L"主播 · 节目");
    CHECK(s.rules[0].matches(L"CloudMusic.exe", L"DesktopLyricWnd", L""));
    CHECK(s.rules[1].matches(L"cloudmusic.exe", L"Other", L"桌面歌词"));
    CHECK(!s.rules[1].matches(L"other.exe", L"Other", L"桌面歌词"));
    CHECK(!s.rules[0].matches(L"cloudmusic.exe", L"Orpheus", L"播放器"));
    CHECK(WritePrivateProfileStringW(L"TrayWidget", L"Network", L"0", path.c_str()));
    CHECK(Settings::load(path).slots == Slots{{Media,Empty}});
    CHECK(WritePrivateProfileStringW(L"TrayWidget", L"Media", L"0", path.c_str()));
    CHECK(Settings::load(path).slots == Slots{{Network,Empty}});
    CHECK(fs::remove(path));
    s.slots = many;
    CHECK(s.save(path) && Settings::load(path).slots==many);
    s.slots = mixed;
    s.left = 64;
    s.maxWidth = 300;
    s.rules.push_back({L"test.exe", L"*test*", L"浮窗*"});
    CHECK(s.save(path));
    auto loaded = Settings::load(path);
    CHECK(loaded.slots == s.slots && loaded.left == 64 && loaded.maxWidth == 300);
    CHECK(loaded.rules.size() == 3);
    CHECK(loaded.titles == s.titles);
    CHECK(loaded.rules.back().matches(L"test.exe", L"Test001", L"浮窗一"));
    loaded.slots = Slots{{Empty,Network}};
    loaded.titles.entries.clear();
    loaded.maxWidth = 0;
    CHECK(loaded.save(path));
    loaded = Settings::load(path);
    CHECK(loaded.slots == Slots{{Empty,Network}} && loaded.maxWidth == 96);
    CHECK(loaded.titles.entries.empty());
    CHECK(fs::remove(path));

    scl2::event::application app;
    for (int i = 0; i < 3; ++i) {
        MediaSession session;
        if (i == 1) Sleep(1300);
        auto info = session.currentMediaInfo();
        CHECK(!info.duration || info.position <= info.duration);
        CHECK(!session.seekTo(0, 1000).get()); // Invalid id must never reach a player.
        std::cout << "Media session active = " << info.active
                  << ", previous = " << info.canPrevious << ", play/pause = " << info.canPlayPause()
                  << ", next = " << info.canNext
                  << ", default title rule matched = " << (TitleRules{}.clean(info.title) != info.title)
                  << ", title present = " << !info.title.empty()
                  << ", live = " << info.isLive() << ", unbounded = " << info.unbounded
                  << ", timeline present = " << (info.duration > 0) << '\n';
    }
    monitor.sample();
    for (int i=0; i<30 && monitor.data.gpu.value<0; ++i) { Sleep(100); monitor.sample(); }
    CHECK(monitor.data.cpu.value >= 0 && monitor.data.cpu.value <= 100);
    std::cout << "GPU engine load = " << monitor.data.gpu.value << " (-1 if unavailable)\n";
    std::cout << "Paging file = " << monitor.data.paging.value << "\n";
    for (auto& card : monitor.data.cards) {
        std::wcout << card.model << L" GPU = " << card.engine.value << L", VRAM = " << card.dedicated.value << L"\n";
    }
    monitor.enableCounters(false,false);
}
