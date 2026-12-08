#include "app/App.h"

#include <objbase.h>
#include <windowsx.h>

#include <cwchar>

#include "app/AppInfo.h"

namespace app {
namespace {

constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 250;
constexpr float kDefaultTextPx = 12.0f;  // at 100% scaling (PLAN.md: text size default)

enum MenuId : UINT { kMenuExit = 1001 };

App* g_app = nullptr;  // for the WinEvent hook, which has no user-data pointer

}  // namespace

App::~App() {
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    tray_.Remove();
    overlay_.Destroy();
    if (controller_) DestroyWindow(controller_);
    if (comInitialized_) CoUninitialize();
    g_app = nullptr;
}

bool App::Init(HINSTANCE instance) {
    instance_ = instance;
    g_app = this;

    comInitialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = &App::ControllerProc;
    wc.hInstance = instance;
    wc.lpszClassName = kControllerClass;
    if (!RegisterClassExW(&wc)) return false;

    // A hidden top-level window (not message-only) so it receives broadcasts
    // like TaskbarCreated and WM_DISPLAYCHANGE.
    controller_ = CreateWindowExW(0, kControllerClass, kAppName, WS_POPUP, 0, 0, 0, 0,
                                  nullptr, nullptr, instance, this);
    if (!controller_) return false;

    if (!renderer_.Init()) return false;
    if (!overlay_.Create(instance, controller_)) return false;

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    tray_.Add(controller_, WM_APP_TRAY, LoadIconW(nullptr, IDI_APPLICATION), kAppName);

    // Re-assert topmost as soon as any window takes the foreground.
    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      &App::OnWinEvent, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    Redraw(true);
    overlay_.Show();
    SetTimer(controller_, kTickTimer, kTickMs, nullptr);
    return true;
}

int App::Run() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK App::ControllerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    if (auto* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
        return self->HandleMessage(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void CALLBACK App::OnWinEvent(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) {
    if (event == EVENT_SYSTEM_FOREGROUND && g_app) {
        g_app->overlay_.ReassertTopmost(/*force=*/true);
    }
}

LRESULT App::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreatedMsg_ && taskbarCreatedMsg_ != 0) {
        // Explorer restarted: the tray icon is gone and must be added again.
        tray_.Readd();
        return 0;
    }

    switch (msg) {
        case WM_TIMER:
            if (wp == kTickTimer) Tick();
            return 0;

        case WM_APP_TRAY:
            OnTrayEvent(wp, lp);
            return 0;

        case WM_APP_SECOND_INSTANCE:
            // M4: open the settings window. For now just make sure we're visible.
            overlay_.ReassertTopmost(true);
            return 0;

        case WM_APP_REDRAW:
        case WM_DISPLAYCHANGE:
            Redraw(true);
            return 0;

        case WM_SETTINGCHANGE:
            if (wp == SPI_SETWORKAREA) Redraw(true);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTickTimer);
            controller_ = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void App::OnTrayEvent(WPARAM wp, LPARAM lp) {
    // NOTIFYICON_VERSION_4: LOWORD(lp) is the event, wp holds the anchor point.
    const UINT event = LOWORD(lp);
    if (event != WM_CONTEXTMENU && event != WM_RBUTTONUP) return;

    POINT pt{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"ideOverlay (M0)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");

    // Required so the menu closes when you click elsewhere.
    SetForegroundWindow(controller_);
    const UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                      pt.x, pt.y, controller_, nullptr);
    PostMessageW(controller_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd == kMenuExit) DestroyWindow(controller_);
}

void App::Tick() {
    overlay_.ReassertTopmost(/*force=*/false);
    Redraw(false);
}

void App::Redraw(bool force) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t buf[64];
    swprintf_s(buf, L"hello  %02u:%02u:%02u", t.wHour, t.wMinute, t.wSecond);
    std::wstring text = buf;

    const float px = kDefaultTextPx * overlay_.Scale();
    if (!force && text == lastText_ && px == lastPx_) return;  // nothing changed: no work

    SIZE size{};
    if (renderer_.RenderText(text, px, size)) {
        overlay_.Present(renderer_.Dc(), size);
        lastText_ = std::move(text);
        lastPx_ = px;
    }
}

}  // namespace app
