#pragma once
#include <windows.h>

namespace overlay {

// The click-through, always-on-top, never-focused layered window that shows the stats.
class OverlayWindow {
public:
    bool Create(HINSTANCE instance, HWND notifyWindow);
    void Destroy();
    void Show();

    // Pushes a premultiplied-BGRA image (selected into srcDc) to the screen at the corner.
    void Present(HDC srcDc, SIZE size);

    // Puts the window back on top of the topmost band. With force=false it only acts
    // when another window is actually above it.
    void ReassertTopmost(bool force);

    // Display scale of the monitor the overlay lives on (1.0 = 100%).
    float Scale() const;

    HWND Hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    HMONITOR TargetMonitor() const;
    POINT CornerPosition(SIZE size) const;

    HWND hwnd_ = nullptr;
    HWND notify_ = nullptr;  // controller window, told about DPI changes
};

}  // namespace overlay
