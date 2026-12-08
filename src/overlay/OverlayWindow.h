#pragma once
#include <windows.h>

namespace overlay {

// The click-through, always-on-top, never-focused layered window that shows the stats.
class OverlayWindow {
public:
    bool Create(HINSTANCE instance, HWND notifyWindow);
    void Destroy();
    void Show();
    void Hide();

    // Pushes a premultiplied-BGRA image (selected into srcDc) to the screen at `dst`.
    // With `dirty`, only that part of the image changed (position and size must be
    // unchanged), so Windows re-uploads just that rectangle.
    void Present(HDC srcDc, SIZE size, POINT dst, const RECT* dirty = nullptr);

    // Puts the window back on top of the topmost band. With force=false it only acts
    // when another window is actually above it.
    void ReassertTopmost(bool force);

    HWND Hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    HWND hwnd_ = nullptr;
    HWND notify_ = nullptr;  // controller window, told about DPI changes
};

}  // namespace overlay
