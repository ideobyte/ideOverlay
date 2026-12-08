#pragma once
#include <windows.h>

#include <string>

#include "overlay/OverlayWindow.h"
#include "overlay/Renderer.h"
#include "sys/Tray.h"

namespace app {

// Owns the hidden controller window (tray, timers, broadcasts) and wires the pieces together.
class App {
public:
    App() = default;
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool Init(HINSTANCE instance);
    int Run();

private:
    static LRESULT CALLBACK ControllerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD);

    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnTrayEvent(WPARAM wp, LPARAM lp);
    void Tick();
    void Redraw(bool force);

    HINSTANCE instance_ = nullptr;
    HWND controller_ = nullptr;
    HWINEVENTHOOK foregroundHook_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool comInitialized_ = false;

    overlay::OverlayWindow overlay_;
    overlay::Renderer renderer_;
    sys::Tray tray_;

    std::wstring lastText_;
    float lastPx_ = 0.0f;
};

}  // namespace app
