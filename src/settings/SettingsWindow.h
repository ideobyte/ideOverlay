#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <string>

#include "settings/Settings.h"

struct ImGuiContext;
struct ImFont;

namespace settings {

// What the window tells the app.
class SettingsListener {
public:
    virtual void OnSettingsEdited(bool hotkeysChanged) = 0;  // apply now, save soon
    virtual void OnHotkeyCapture(bool capturing) = 0;         // pause global hotkeys while typing a new one
    virtual void OnSettingsClosed() = 0;

protected:
    ~SettingsListener() = default;
};

// Facts the window shows but doesn't own.
struct SettingsInfo {
    int monitorCount = 1;
    bool hotkeyOk[kActionCount] = {true, true, true, true};  // false: another app has it
};

// The settings window (PLAN.md, "Settings window (locked layout)"): Dear ImGui on a
// software (WARP) D3D11 device. Everything is created when it opens and destroyed when it
// closes, and it draws only in response to input, so it costs nothing while closed and
// next to nothing while open and idle.
class SettingsWindow {
public:
    SettingsWindow() = default;
    ~SettingsWindow();
    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    // Opens the window, or brings it to the front if it is open.
    void Open(HINSTANCE instance, Settings& settings, SettingsListener& listener,
              const SettingsInfo& info);
    void Close();
    bool IsOpen() const { return hwnd_ != nullptr; }

    // Settings changed elsewhere (a hotkey), or the facts it shows did.
    void Refresh(const SettingsInfo& info);

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT Handle(UINT msg, WPARAM wp, LPARAM lp);

    bool CreateDevice();
    void CreateTarget();
    void ResizeTarget();
    void SetupImGui();
    void ApplyScale();
    void RequestFrames(int n = 3);
    void RenderFrame();
    void FitHeight(float contentHeight);

    void Build();
    float ShowColumn(float x, float y, float w);
    float LookColumn(float x, float y, float w);
    float General(float y, float w);
    void HotkeyRow(int action, float x, float y, float labelW);
    bool CaptureKey(UINT vk);
    void EndCapture();
    void Edited(bool hotkeys = false);

    float S(float px) const { return px * scale_; }

    HWND hwnd_ = nullptr;
    Settings* s_ = nullptr;
    SettingsListener* listener_ = nullptr;
    SettingsInfo info_;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    ImGuiContext* imgui_ = nullptr;
    ImFont* regular_ = nullptr;
    ImFont* semibold_ = nullptr;

    float scale_ = 1.0f;
    int pendingFrames_ = 0;
    float contentHeight_ = 0;
    bool generalOpen_ = false;  // collapsed each time it opens (PLAN.md)
    int capturing_ = -1;        // the action waiting for new keys
    std::string captureNote_;   // why the last keys weren't taken
};

}  // namespace settings
