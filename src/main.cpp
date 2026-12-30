#include "widgets.hpp"
#include "now_playing.hpp"
#include "settings.hpp"
#include "taskbar.hpp"
#include "system_load.hpp"
#include "manager.hpp"
#include <app.hpp>
#include "startup.hpp"

namespace tray {
namespace fs = std::filesystem;
using mediaRT::PlaybackCommand;

struct Controller final : Window {
    static constexpr UINT iconMessage = WM_APP + 41;
    static constexpr UINT manageMessage = WM_APP + 42;
    const wchar_t* ClassName() const override { return L"TrayWidget.Controller"; }
    const wchar_t* Title() const override { return L"TrayWidget"; }

    fs::path file;
    Settings settings;
    std::unique_ptr<mediaRT::MediaSession> session;
    std::unique_ptr<TaskbarHost> strip;
    Network* network = nullptr;
    NowPlaying* track = nullptr;
    LoadSampler sampler;
    std::array<Widget*,catalog.size()+1> widgets{};
    WidgetManager manager;
    Placement placement;
    Slots placed;
    int available = 0;
    Timer refresh;
    bool menuOpen = false, iconAdded = false;
    const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    bool start(App& loop) {
        PWSTR base = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) return false;
        file = fs::path(base) / L"TrayWidget" / L"settings.ini";
        CoTaskMemFree(base);
        settings = Settings::load(file);
        showCommand = SW_HIDE;
        if (!Create(1, 1, false, nullptr)) return false;
        loop.Add(*this);
        manager.save = [this](const Slots& value) { return changeLayout(value); };
        manager.readStartup = [] { return LoginShortcut::currentUser().enabled(); };
        manager.setStartup = [](bool value) { return LoginShortcut::currentUser().set(value); };
        manager.readAvoid = [this] { return settings.avoid; };
        manager.setAvoid = [this](bool value) { return changeAvoid(value); };
        manager.editingChanged = [this] {
            update(false);
            if (strip && settings.slots.has(Kind::Media) && manager.track->info.itemId == track->info.itemId) {
                if (manager.editing) manager.track->title->elapsed = track->title->elapsed;
                else track->title->elapsed = manager.track->title->elapsed;
            }
        };
        update(true);
        refresh.Start(this, 1000, [this] { update(true); });
        return true;
    }

    void mount(HWND bar) {
        placement = {};
        strip = std::make_unique<TaskbarHost>();
        strip->contextMenu = [this](POINT at) {
            // A menu action may cause update() to replace the calling strip.
            Post(this, [this, at] { menu(at); });
        };
        strip->panelClick = [this](Widget* hit) {
            if (hit && !track->Holds(hit))
                Post(this,[this] {
                    if (manager.Shown()) manager.dismiss();
                    else manage();
                });
        };
        network = strip->Add(new Network);
        track = strip->Add(new NowPlaying);
        widgets[size_t(Kind::Network)] = network;
        widgets[size_t(Kind::Media)] = track;
        for (auto k : catalog) if (metricCard(k))
            widgets[size_t(k)] = strip->Add(new SystemLoad(sampler.data,k));
        track->command = [this](PlaybackCommand action) {
            if (session) session->sendCommand(action);
        };
        track->progress->commit = [this](std::uint64_t item, std::uint64_t ms) {
            if (session) session->seekTo(item, ms);
        };
        manager.track->command = track->command;
        manager.track->progress->commit = track->progress->commit;
        strip->SetLayout(new CustomLayout([this](Widget*, const Room&, const RectF& box) {
            for (auto k : catalog) {
                auto b = placement.boxes[size_t(k)];
                if (b.width) component(k)->rect = Rect(float(b.left-placement.offset),0,float(b.width),box.bottom);
            }
        }));
        if (!strip->attach(*app, bar)) strip.reset();
    }

    Widget* component(Kind kind) const {
        return widgets[size_t(kind)];
    }

    bool changeLayout(const Slots& value) {
        if (value == settings.slots) return true;
        Settings next = settings;
        next.slots = value;
        std::error_code ec;
        if (fs::exists(file,ec)) {
            const auto layout = value.encode();
            if (layout.empty() || !WritePrivateProfileStringW(L"TrayWidget",L"Layout",layout.c_str(),file.c_str()))
                return false;
        } else if (ec || !next.save(file)) return false;
        settings.slots = value;
        return true;
    }

    void manage(bool customize = false) {
        if (menuOpen || manager.Shown()) return;
        update(false);
        HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (!bar || !strip) return;
        if (manager.open(*app,bar,settings.left,available,settings.slots,customize)) {
            update(false);
            if (customize && settings.slots.has(Kind::Media))
                manager.track->title->elapsed = track->title->elapsed;
        }
    }

    void update(bool sample) {
        if (menuOpen) return;
        const auto& slots = settings.slots;
        const bool editing = manager.Shown() && manager.editing;
        if ((editing || slots.used(Kind::Media)) && !session) session = std::make_unique<mediaRT::MediaSession>();
        if (!editing && !slots.used(Kind::Media)) session.reset();
        HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (manager.Shown()) {
            RECT rect{};
            if (!bar || !GetWindowRect(bar, &rect) || !EqualRect(&rect, &manager.anchor) ||
                dpiapi::ForWindow(bar) != manager.dpi) {
                manager.dismiss();
                return;
            }
        }
        if (strip && !strip->attached(bar)) strip.reset();
        if (bar && !strip) mount(bar);
        if (!strip) { fallbackIcon(bar != nullptr); return; }

        if (sample && (editing || slots.used(Kind::Network))) network->sampleTraffic();
        bool graphics = editing, paging = editing;
        for (auto k : catalog) if (metricCard(k) && slots.used(k)) {
            const auto spec = slots.spec(k);
            for (auto source : {spec.first,spec.second}) {
                graphics |= source.graphics();
                paging |= source.type==Measure::Paging;
            }
        }
        sampler.enableCounters(graphics,graphics || paging);
        if (sample) {
            sampler.sample();
            for (auto k : catalog) if (metricCard(k) && slots.has(k))
                component(k)->Invalidate();
        }
        const auto info = session ? session->currentMediaInfo() : mediaRT::MediaInfo{};
        if (manager.Shown()) manager.sync(*network,sampler.data,info,settings.titles);
        if (editing) {
            if (IsWindowVisible(strip->hwnd)) ShowWindow(strip->hwnd, SW_HIDE);
            return;
        }
        track->setInfo(info, settings.titles);
        RECT area{};
        GetClientRect(bar, &area);
        const UINT scale = dpiapi::ForWindow(bar);
        const int barWidth = MulDiv(area.right, 96, scale);
        available = std::min(settings.maxWidth, barWidth / 3 - settings.left);
        const auto next = arrangeSlots(available,slots,info.active);
        if (next != placement || slots != placed) {
            placement = next;
            placed = slots;
            for (auto k : catalog) component(k)->visible = placement.boxes[size_t(k)].width > 0;
            for (auto k : catalog) if (metricCard(k) && slots.has(k))
                static_cast<SystemLoad*>(component(k))->spec = slots.spec(k);
            network->numbersOnly = slots.size(Kind::Network) == Variant::Small;
            strip->layoutDirty = true;
            strip->Invalidate();
        }
        if (!placement.total() || area.bottom <= 0 || area.right <= area.bottom || settings.shouldHide()) {
            if (track->progress->Dragging()) track->progress->OnPressCanceled();
            if (IsWindowVisible(strip->hwnd)) ShowWindow(strip->hwnd, SW_HIDE);
            fallbackIcon(true);
            return;
        }
        fallbackIcon(!strip->position(settings.left, placement, area.bottom, scale));
    }

    // Keep the menu reachable while avoidance or a narrow taskbar hides the strip.
    void fallbackIcon(bool show) {
        if (iconAdded == show) return;
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof(data);
        data.hWnd = hwnd;
        data.uID = 1;
        data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        data.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        data.uCallbackMessage = iconMessage;
        wcscpy_s(data.szTip, L"TrayWidget · 单击打开面板，右键打开菜单");
        iconAdded = Shell_NotifyIconW(show ? NIM_ADD : NIM_DELETE, &data) && show;
    }

    bool OnAppMessage(UINT msg, WPARAM, LPARAM lp) override {
        if (msg == taskbarCreated) { iconAdded = false; return true; }
        if (msg == manageMessage) { manage(); return true; }
        if (msg != iconMessage) return false;
        if (lp == WM_LBUTTONUP) manage();
        if (lp == WM_RBUTTONUP) {
            POINT at{};
            GetCursorPos(&at);
            menu(at);
        }
        return true;
    }

    void OnClosed() override {
        refresh.Stop();
        fallbackIcon(false);
    }

    bool changeAvoid(bool value) {
        Settings next = settings;
        next.avoid = value;
        std::error_code ec;
        if (fs::exists(file,ec)) {
            if (!WritePrivateProfileStringW(L"TrayWidget",L"Avoid",value ? L"1" : L"0",file.c_str())) return false;
        } else if (ec || !next.save(file)) return false;
        settings.avoid = value;
        update(false);
        return true;
    }

    void menu(POINT at) {
        if (menuOpen) return;
        if (manager.Shown()) manager.dismiss();
        HMENU popup = CreatePopupMenu();
        if (!popup) return;
        menuOpen = true;
        enum : UINT { Open = 1, Manage, Avoid, Prev, Toggle, Next, Edit, Reload, Quit };
        auto check = [&](UINT id, const wchar_t* label, bool on, bool enabled = true) {
            AppendMenuW(popup, MF_STRING | (on ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id, label);
        };
        AppendMenuW(popup, MF_STRING, Open, L"打开小组件面板");
        AppendMenuW(popup, MF_STRING, Manage, L"编辑布局…");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        check(Avoid, L"应用避让", settings.avoid);
        const auto media = session ? session->currentMediaInfo() : mediaRT::MediaInfo{};
        if (media.active) {
            AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
            check(Prev, L"上一首", false, media.canPrevious);
            check(Toggle, L"播放 / 暂停", false, media.canPlayPause());
            check(Next, L"下一首", false, media.canNext);
        }
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, Edit, L"编辑配置…");
        AppendMenuW(popup, MF_STRING, Reload, L"重新加载配置");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, Quit, L"退出(&X)");
        const UINT command = TrackPopupMenuEx(popup, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON |
            TPM_BOTTOMALIGN, at.x, at.y, hwnd, nullptr);
        DestroyMenu(popup);
        menuOpen = false;
        switch (command) {
        case Open: manage(); return;
        case Manage: manage(true); return;
        case Quit: Close(); return;
        case Avoid:
            if (!changeAvoid(!settings.avoid)) MessageBoxW(hwnd,L"无法保存配置。",Title(),MB_ICONWARNING);
            return;
        case Prev: session->sendCommand(PlaybackCommand::Previous); return;
        case Toggle: session->sendCommand(PlaybackCommand::TogglePlayPause); return;
        case Next: session->sendCommand(PlaybackCommand::Next); return;
        case Reload: settings = Settings::load(file); update(false); return;
        case Edit: break;
        default: return;
        }
        // Preserve edits made since the last reload, including custom window rules.
        std::error_code ec;
        if (!fs::exists(file,ec) && (ec || !settings.save(file))) {
            MessageBoxW(hwnd, L"无法保存配置，请检查本地应用数据目录的写入权限。", Title(), MB_ICONWARNING);
        } else {
            ShellExecuteW(hwnd, L"open", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        update(false);
    }
};
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, wchar_t* args, int) {
    HANDLE instance = CreateMutexW(nullptr, FALSE, L"Local\\TrayWidget.SingleInstance");
    if (!instance) return 1;
    const bool manage = args && wcscmp(args, L"--manage") == 0;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (manage) {
            if (auto h = FindWindowW(L"TrayWidget.Controller", L"TrayWidget"))
                PostMessageW(h, tray::Controller::manageMessage, 0, 0);
        }
        CloseHandle(instance);
        return 0;
    }
    scl2::event::application events;
    micula::App loop;
    tray::Controller controller;
    int code = 1;
    if (controller.start(loop)) {
        if (manage) controller.manage();
        code = loop.Run();
    }
    CloseHandle(instance);
    return code;
}
