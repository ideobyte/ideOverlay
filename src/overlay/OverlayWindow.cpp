#include "overlay/OverlayWindow.h"

#include <shellscalingapi.h>

#include <cmath>

#include "app/AppInfo.h"

namespace overlay {
namespace {

constexpr int kEdgeDistancePx = 8;  // at 100% scaling (PLAN.md: edge distance default)

constexpr DWORD kExStyle = WS_EX_TOPMOST      // above normal windows
                           | WS_EX_LAYERED      // per-pixel alpha via UpdateLayeredWindow
                           | WS_EX_TRANSPARENT  // mouse input passes through
                           | WS_EX_NOACTIVATE   // never takes focus
                           | WS_EX_TOOLWINDOW;  // not in taskbar or Alt-Tab

}  // namespace

bool OverlayWindow::Create(HINSTANCE instance, HWND notifyWindow) {
    notify_ = notifyWindow;

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &OverlayWindow::WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = app::kOverlayClass;
    wc.hCursor = nullptr;
    if (!RegisterClassExW(&wc)) return false;

    hwnd_ = CreateWindowExW(kExStyle, app::kOverlayClass, L"", WS_POPUP, 0, 0, 1, 1,
                            nullptr, nullptr, instance, this);
    return hwnd_ != nullptr;
}

void OverlayWindow::Destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void OverlayWindow::Show() {
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    ReassertTopmost(true);
}

void OverlayWindow::Present(HDC srcDc, SIZE size) {
    POINT dst = CornerPosition(size);
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, &dst, &size, srcDc, &src, 0, &blend, ULW_ALPHA);
}

void OverlayWindow::ReassertTopmost(bool force) {
    if (!hwnd_) return;
    if (!force) {
        // Is any visible window above us in z-order? If not, there's nothing to do.
        bool covered = false;
        for (HWND w = GetWindow(hwnd_, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) {
            if (IsWindowVisible(w)) {
                covered = true;
                break;
            }
        }
        if (!covered) return;
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

HMONITOR OverlayWindow::TargetMonitor() const {
    // M5 adds "same as the game" and explicit monitor choice; M0 uses the primary monitor.
    return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
}

float OverlayWindow::Scale() const {
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(TargetMonitor(), MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    return static_cast<float>(dpiX) / 96.0f;
}

POINT OverlayWindow::CornerPosition(SIZE size) const {
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(TargetMonitor(), &mi);
    // Full monitor rect, not the work area: games cover the taskbar.
    const RECT& r = mi.rcMonitor;
    const int edge = static_cast<int>(std::lround(kEdgeDistancePx * Scale()));
    return POINT{r.right - edge - size.cx, r.top + edge};  // top-right (PLAN.md default)
}

LRESULT CALLBACK OverlayWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_NCHITTEST:
            return HTTRANSPARENT;  // belt and braces on top of WS_EX_TRANSPARENT
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_DPICHANGED:
            if (self && self->notify_) PostMessageW(self->notify_, app::WM_APP_REDRAW, 0, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace overlay
