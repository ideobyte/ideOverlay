#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>

struct ImGuiContext;
struct ImFont;
typedef unsigned int ImU32;

namespace ui {

// A window drawn with Dear ImGui on a software (WARP) D3D11 device: the settings window and
// the session summary. Everything is created when it opens and destroyed when it closes,
// and it draws only in response to input, so it costs nothing while closed and next to
// nothing while open and idle. Its height follows its content.
class ImGuiWindow {
public:
    ImGuiWindow() = default;
    virtual ~ImGuiWindow();
    ImGuiWindow(const ImGuiWindow&) = delete;
    ImGuiWindow& operator=(const ImGuiWindow&) = delete;

    bool IsOpen() const { return hwnd_ != nullptr; }

protected:
    // Creates and shows the window on the monitor with the mouse, `width` logical px wide.
    // `activate` false: shown on top but without taking the keyboard (a window nobody asked for).
    bool Create(HINSTANCE instance, const wchar_t* className, const std::wstring& title, float width,
                float initialHeight, bool activate = true);
    // A borderless panel (the settings drawer, M9): topmost, no taskbar button, client area
    // = the whole window, rounded corners and a shadow from Windows. Created hidden at
    // `rect` (screen px); the caller moves and shows it. Also loads the mono and icon fonts.
    bool CreatePanel(HINSTANCE instance, const wchar_t* className, const std::wstring& title,
                     const RECT& rect, float scale);
    void PaintNow();  // draw a frame right away (before showing a panel)
    void Destroy();  // nothing if closed; the window's own Close() calls it
    void Raise(bool activate = true);  // bring the open window to the front
    void RequestFrames(int n = 3);
    float S(float px) const { return px * scale_; }
    void SetPanelScale(float scale);  // a panel's new scale, from the next frame

    // Draws the content and returns its height (client px).
    virtual float Build() = 0;
    // WM_CLOSE (the title bar's ×, Alt+F4).
    virtual void OnCloseRequested() = 0;
    // Messages the window handles itself, before ImGui sees them / after the common ones.
    // Return true when handled, with the result in `result`.
    virtual bool BeforeImGui(UINT, WPARAM, LPARAM, LRESULT&) { return false; }
    virtual bool OnMessage(UINT, WPARAM, LPARAM, LRESULT&) { return false; }
    virtual void OnDeactivate() {}
    virtual void OnActivate() {}
    virtual ImU32 ClearColor() const;  // behind everything drawn

    HWND hwnd_ = nullptr;
    ImFont* regular_ = nullptr;
    ImFont* semibold_ = nullptr;
    ImFont* mono_ = nullptr;   // panels only: Cascadia Mono, else Consolas
    ImFont* icons_ = nullptr;  // panels only: Segoe Fluent Icons, else Segoe MDL2 Assets
    float scale_ = 1.0f;

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);

    bool CreateDevice();
    void CreateTarget();
    void ResizeTarget();
    void SetupImGui();
    void ApplyScale();
    void RenderFrame();
    void FitHeight(float contentHeight);
    void SetIcons(UINT dpi);  // the app icon at this DPI's small and large sizes

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    ImGuiContext* imgui_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HICON smallIcon_ = nullptr, bigIcon_ = nullptr;
    int pendingFrames_ = 0;
    bool panel_ = false;
    float contentHeight_ = 0;

    static int openCount_;  // windows open now, for unloading the shader compiler
};

}  // namespace ui
