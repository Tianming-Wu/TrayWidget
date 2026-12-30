#pragma once
#include <micula/micula.h>
#include <commctrl.h>
#include "slots.hpp"

namespace tray {
// Explorer owns the parent. Only the HWND created here changes style,
// visibility or position. The controller survives a lost parent.
struct TaskbarHost final : micula::Window {
    HWND bar = nullptr;
    std::function<void(POINT)> contextMenu;
    std::function<void(micula::Widget*)> panelClick;
    const wchar_t* ClassName() const override { return L"TrayWidget.Strip"; }
    const wchar_t* Title() const override { return L"TrayWidget"; }
    micula::RectF RootBox() const override { return {0, 0, ClientW(), ClientH()}; }
    micula::ColorF Backdrop() const override { return micula::Rgb(0, 0); }
    void PaintFurniture(const micula::Painter&) override {}

    static LRESULT CALLBACK childProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
        auto& host = *reinterpret_cast<TaskbarHost*>(data);
        switch (msg) {
        case WM_NCHITTEST: return HTCLIENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
        case WM_POINTERCAPTURECHANGED:
            // Micula clears capture before a normal release. A lost capture
            // instead needs to discard the preview before its release callback.
            if (host.capture && host.capture->Dragging()) host.capture->OnPressCanceled();
            break;
        case WM_LBUTTONUP:
            if (host.panelClick && host.capture) {
                auto* hit = host.HitTest(GET_X_LPARAM(lp)/host.scale(),GET_Y_LPARAM(lp)/host.scale());
                if (hit == host.capture) host.panelClick(hit);
            }
            break;
        case WM_RBUTTONDOWN: return 0;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU: {
            POINT at{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (msg == WM_RBUTTONUP) ClientToScreen(h, &at);
            else if (lp == -1) GetCursorPos(&at);
            if (host.contextMenu) host.contextMenu(at);
            return 0;
        }
        }
        return DefSubclassProc(h, msg, wp, lp);
    }

    bool attach(micula::App& loop, HWND parent) {
        showCommand = SW_HIDE;
        if (!Create(216, 48, false, nullptr)) return false;
        loop.Add(*this);
        bar = parent;
        SetLastError(0);
        if (!SetWindowLongPtrW(hwnd, GWL_STYLE, WS_CHILD | WS_CLIPSIBLINGS) && GetLastError()) return false;
        SetLastError(0);
        if (!SetParent(hwnd, bar) && GetLastError()) return false;
        return SetWindowSubclass(hwnd, childProc, 1, reinterpret_cast<DWORD_PTR>(this)) != FALSE;
    }

    bool attached(HWND parent) const {
        return alive && parent && bar == parent && GetParent(hwnd) == bar;
    }

    Placement clipped;
    UINT clipScale = 0;
    int clipHeight = 0;
    bool position(int left, const Placement& layout, int height, UINT scale) {
        const int x = MulDiv(left + layout.offset, scale, 96), w = MulDiv(layout.total(), scale, 96);
        // Interior holes belong to Explorer too. Keep them out of the HWND's
        // input region even when the strip spans widgets on both sides.
        if (clipped != layout || clipScale != scale || clipHeight != height) {
            int occupied = 0;
            for (const auto& box : layout.boxes) occupied += box.width;
            HRGN region = nullptr;
            if (occupied < layout.width) {
                region = CreateRectRgn(0,0,0,0);
                if (!region) return false;
                for (const auto& box : layout.boxes) if (box.width) {
                    HRGN part = CreateRectRgn(MulDiv(box.left-layout.offset,scale,96),0,
                                              MulDiv(box.right()-layout.offset,scale,96),height);
                    const bool ok = part && CombineRgn(region,region,part,RGN_OR) != ERROR;
                    if (part) DeleteObject(part);
                    if (!ok) { DeleteObject(region); return false; }
                }
            }
            if (!SetWindowRgn(hwnd,region,TRUE)) {
                if (region) DeleteObject(region);
                return false;
            }
            clipped = layout;
            clipScale = scale;
            clipHeight = height;
        }
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        MapWindowPoints(nullptr, bar, reinterpret_cast<POINT*>(&rect), 2);
        const bool first = !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE);
        if (dpi != scale) {
            dpi = scale;
            Resize();
            layoutDirty = true;
            Invalidate();
        }
        if (!first && rect.left == x && !rect.top && rect.right == x + w && rect.bottom == height)
            return true;
        return SetWindowPos(hwnd, HWND_TOP, x, 0, w, height, SWP_NOACTIVATE | SWP_SHOWWINDOW |
                            (first ? SWP_FRAMECHANGED : 0)) != FALSE;
    }

    ~TaskbarHost() override {
        if (hwnd && alive) DestroyWindow(hwnd);
    }
};
} // namespace tray
