#pragma once
#include <micula/popup.h>

namespace tray {
// DWM paints the entire HWND. The manager also spans the transparent gap
// and taskbar, so only the visible panel gets a material window behind it.
class PanelAcrylic {
    HWND layer = nullptr;
    HWND content = nullptr;
    RECT last{};
    bool dark = false;

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        // DWM switches an inactive material to solid grey on resize.
        // Keep activation on the owner and keyboard handling on Micula.
        const auto popup = reinterpret_cast<HWND>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if (popup && ((msg == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE) ||
                      msg == WM_CLOSE || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST)))
            return SendMessageW(popup,msg,wp,lp);
        if (msg == WM_CLOSE) return 0;
        return DefWindowProcW(h,msg,wp,lp);
    }

    bool create(const RECT& bounds) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"TrayWidget.Acrylic";
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        layer = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP |
                                WS_EX_TOPMOST | WS_EX_TRANSPARENT,
                                wc.lpszClassName,L"",WS_POPUP,bounds.left,bounds.top,
                                bounds.right-bounds.left,bounds.bottom-bounds.top,
                                nullptr,nullptr,wc.hInstance,nullptr);
        if (!layer) return false;
        // This native owner receives keyboard focus instead of the Micula
        // popup. It never hosts text fields, so mirror Surface::ParkIme here.
        ImmAssociateContext(layer,nullptr);
        // Micula already draws the panel outline and animates the bounds.
        const COLORREF none = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(layer,DWMWA_BORDER_COLOR,&none,sizeof(none));
        const BOOL disable = TRUE;
        DwmSetWindowAttribute(layer,DWMWA_TRANSITIONS_FORCEDISABLED,&disable,sizeof(disable));
        return true;
    }

public:
    PanelAcrylic() = default;
    PanelAcrylic(const PanelAcrylic&) = delete;
    PanelAcrylic& operator=(const PanelAcrylic&) = delete;
    ~PanelAcrylic() {
        hide();
        if (layer) DestroyWindow(layer);
    }

    void hide() {
        if (!content) return;
        SetWindowLongPtrW(layer,GWLP_USERDATA,0);
        SetWindowLongPtrW(content,GWLP_HWNDPARENT,0);
        content = nullptr;
        ShowWindow(layer,SW_HIDE);
        // A hidden HWND can retain the Acrylic attribute but reopen with
        // a solid fill until resized. Release it while the layer is hidden.
        const DWORD none = micula::kDwmBackdropNone;
        DwmSetWindowAttribute(layer,micula::kDwmSystemBackdrop,&none,sizeof(none));
    }

    bool sync(const micula::Popup& popup, micula::RectF frame, bool opening = false) {
        if (!opening && !content) return false;
        POINT origin{};
        if (!popup.Shown() || !ClientToScreen(popup.hwnd,&origin)) {
            hide();
            return false;
        }
        const float s = popup.scale();
        const RECT bounds{origin.x+std::lround(frame.left*s),origin.y+std::lround(frame.top*s),
                          origin.x+std::lround(frame.right*s),origin.y+std::lround(frame.bottom*s)};
        if (!layer && !create(bounds)) return false;
        if (opening) {
            SetLastError(0);
            SetWindowLongPtrW(popup.hwnd,GWLP_HWNDPARENT,reinterpret_cast<LONG_PTR>(layer));
            if (GetLastError()) return false;
            content = popup.hwnd;
            SetWindowLongPtrW(layer,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(content));
        } else if (EqualRect(&last,&bounds) && dark == popup.pal.dark) return true;
        if (!SetWindowPos(layer,popup.hwnd,bounds.left,bounds.top,
                          bounds.right-bounds.left,bounds.bottom-bounds.top,
                          SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER)) {
            hide();
            return false;
        }
        if (opening) {
            SetForegroundWindow(layer);
            const MARGINS glass{-1,-1,-1,-1};
            if (FAILED(DwmExtendFrameIntoClientArea(layer,&glass))) {
                hide();
                return false;
            }
        }
        // Enable the material only after the owner has been activated.
        if (opening || dark != popup.pal.dark) {
            dark = popup.pal.dark;
            bool available = false;
            micula::ApplyBackdrop(layer,dark,&available,micula::kDwmBackdropAcrylic);
            if (!available) {
                hide();
                return false;
            }
        }
        last = bounds;
        return true;
    }
};
} // namespace tray
