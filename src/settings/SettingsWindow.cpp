#include "settings/SettingsWindow.h"

#include <delayimp.h>
#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "imgui.h"
#include "imgui_internal.h"  // GImGui->InputEventsQueue
#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_win32.h"

#include "app/AppInfo.h"
#include "settings/Hotkey.h"
#include "sys/GetPawnIo.h"
#include "sys/PickExe.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace settings {
namespace {

using Microsoft::WRL::ComPtr;
namespace st = stat;

// Colors and metrics from docs/design-mockup.html (logical px).
constexpr ImU32 kText = IM_COL32(0xEC, 0xEC, 0xEC, 255);
constexpr ImU32 kText2 = IM_COL32(0xA8, 0xA8, 0xA8, 255);
constexpr ImU32 kMuted = IM_COL32(0x7C, 0x7C, 0x7C, 255);
constexpr ImU32 kSurface = IM_COL32(0x26, 0x26, 0x26, 255);
constexpr ImU32 kNeutral = IM_COL32(0x1E, 0x1E, 0x1E, 255);
constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 23);
constexpr ImU32 kBorderStrong = IM_COL32(255, 255, 255, 51);
constexpr ImU32 kSelected = IM_COL32(255, 255, 255, 33);
constexpr ImU32 kHover = IM_COL32(255, 255, 255, 15);
constexpr ImU32 kAccent = IM_COL32(0x3B, 0x82, 0xF6, 255);
constexpr ImU32 kAccentHover = IM_COL32(0x60, 0x9A, 0xF8, 255);
constexpr ImU32 kTrack = IM_COL32(0x55, 0x55, 0x55, 255);
constexpr ImU32 kWarn = IM_COL32(0xFF, 0x8A, 0x80, 255);
constexpr ImU32 kAmber = IM_COL32(0xF0, 0xB4, 0x5A, 255);
constexpr ImU32 kAmberBg = IM_COL32(245, 180, 60, 31);

constexpr float kWidth = 720;
constexpr float kInitialHeight = 500;  // refitted to the content after the first frame
constexpr float kFont = 13;
constexpr float kSmall = 12;
constexpr float kControlH = 28;
constexpr float kRowGap = 12;
constexpr float kRadius = 8;
constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

// Work a click asks for that mustn't run while ImGui draws (a UAC prompt, a file dialog,
// a restart): posted to the window and run from Handle.
constexpr UINT kMsgLater = WM_APP + 50;
enum LaterAction : WPARAM {
    kLaterRestartAdmin, kLaterStartOn, kLaterStartOff, kLaterBrowse, kLaterGetPawnIo, kLaterPawnIoSite
};

constexpr const char* kActionNames[kActionCount] = {"Show / hide", "Switch layout",
                                                    "Lock to game", "Open settings"};

struct StatItem {
    uint32_t bit;
    const char* label;
};
struct StatGroup {
    const char* title;
    StatItem items[4];
};
constexpr StatGroup kGroups[] = {
    {"Frame", {{st::Fps, "FPS"}, {st::FrameTime, "Frame time"}, {st::Lows, "1% / 0.1% lows"}, {st::Graph, "Graph"}}},
    {"GPU", {{st::GpuUsage, "Usage"}, {st::GpuTemp, "Temperature"}, {st::Vram, "VRAM"}, {st::GpuClock, "Clock"}}},
    {"CPU and memory", {{st::CpuUsage, "CPU usage"}, {st::CpuTemp, "CPU temp"}, {st::Cores, "Per-core bars"}, {st::Ram, "RAM"}}},
};
constexpr uint32_t kPresets[] = {kPresetFpsOnly, kPresetEssentials, kPresetAll};
constexpr const char* kPresetNames[] = {"FPS only", "Essentials", "All"};

// ---- Drawing helpers. Positions are client pixels (one viewport at 0,0). ----

float g_k = 1.0f;  // display scale of the window being drawn
float K(float px) { return px * g_k; }

ImDrawList* Draw() { return ImGui::GetWindowDrawList(); }
float TextW(const char* t) { return ImGui::CalcTextSize(t).x; }
ImU32 Faded(ImU32 c, bool enabled) {
    return enabled ? c : (c & 0x00FFFFFF) | ((((c >> 24) & 0xFF) * 2 / 5) << 24);
}

void Text(float x, float y, const char* t, ImU32 c) { Draw()->AddText({x, y}, c, t); }
// Text centered vertically in a row of height h.
void TextMid(float x, float rowY, float h, const char* t, ImU32 c) {
    Text(x, std::round(rowY + (h - ImGui::GetFontSize()) * 0.5f), t, c);
}
void TextRight(float right, float rowY, float h, const char* t, ImU32 c) {
    TextMid(right - TextW(t), rowY, h, t, c);
}

struct Hit {
    bool clicked = false, hovered = false, held = false;
};
Hit Button(const char* id, float x, float y, float w, float h) {
    ImGui::SetCursorScreenPos({x, y});
    Hit r;
    r.clicked = ImGui::InvisibleButton(id, {std::max(w, 1.0f), std::max(h, 1.0f)});
    r.hovered = ImGui::IsItemHovered();
    r.held = ImGui::IsItemActive();
    return r;
}

// [A | B | C]: returns the index clicked, or -1. `selected` may be -1 (none lit).
int Segmented(const char* id, const char* const* labels, int n, int selected, float x, float y) {
    ImGui::PushID(id);
    const float pad = K(10), h = K(kControlH), r = K(kRadius);
    float total = 0;
    for (int i = 0; i < n; ++i) total += std::round(TextW(labels[i]) + 2 * pad);
    int clicked = -1;
    float cx = x;
    for (int i = 0; i < n; ++i) {
        const float w = std::round(TextW(labels[i]) + 2 * pad);
        ImGui::PushID(i);
        const Hit hit = Button("seg", cx, y, w, h);
        ImGui::PopID();
        const ImDrawFlags corners = n == 1 ? ImDrawFlags_RoundAll
                                    : i == 0 ? ImDrawFlags_RoundLeft
                                    : i == n - 1 ? ImDrawFlags_RoundRight
                                                 : ImDrawFlags_RoundNone;
        if (i == selected) Draw()->AddRectFilled({cx, y}, {cx + w, y + h}, kSelected, r, corners);
        else if (hit.hovered) Draw()->AddRectFilled({cx, y}, {cx + w, y + h}, kHover, r, corners);
        if (i > 0) Draw()->AddLine({cx, y + 1}, {cx, y + h - 1}, kBorder);
        TextMid(cx + pad, y, h, labels[i], i == selected ? kText : kText2);
        if (hit.clicked) clicked = i;
        cx += w;
    }
    Draw()->AddRect({x, y}, {x + total, y + h}, kBorderStrong, r);
    ImGui::PopID();
    return clicked;
}

// A checkbox and its label; returns true when clicked (and enabled). `dim` draws it faded
// but leaves it clickable (a stat that can't be read right now).
bool Check(const char* label, bool value, float x, float y, bool enabled = true, bool dim = false) {
    const float box = K(14), gap = K(6);
    const float h = std::max(ImGui::GetFontSize(), box);
    const Hit hit = Button(label, x, y, box + gap + TextW(label), h);
    const bool clickable = enabled;
    enabled = enabled && !dim;  // from here on: how it looks
    const float by = std::round(y + (h - box) * 0.5f);
    if (value) {
        Draw()->AddRectFilled({x, by}, {x + box, by + box}, Faded(kAccent, enabled), K(3));
        const ImVec2 pts[] = {{x + box * 0.22f, by + box * 0.52f},
                              {x + box * 0.42f, by + box * 0.72f},
                              {x + box * 0.78f, by + box * 0.30f}};
        Draw()->AddPolyline(pts, 3, Faded(IM_COL32_WHITE, enabled), K(1.7f));
    } else {
        Draw()->AddRectFilled({x, by}, {x + box, by + box}, kNeutral, K(3));
        Draw()->AddRect({x, by}, {x + box, by + box},
                        Faded(hit.hovered && enabled ? kText2 : kBorderStrong, enabled), K(3));
    }
    TextMid(x + box + gap, y, h, label, Faded(kText, enabled));
    return hit.clicked && clickable;
}

// A slider; returns true when the value changed. The wheel steps it too.
bool Range(const char* id, int& v, int lo, int hi, int step, float x, float y, float w) {
    const float h = K(kControlH), r = K(7), track = K(4);
    const Hit hit = Button(id, x, y, w, h);
    const float x0 = x + r, x1 = x + w - r, cy = y + h * 0.5f;
    int nv = v;
    if (hit.held && x1 > x0) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0.0f, 1.0f);
        nv = lo + static_cast<int>(std::lround(t * (hi - lo) / step)) * step;
    } else if (hit.hovered && ImGui::GetIO().MouseWheel != 0) {
        nv = v + (ImGui::GetIO().MouseWheel > 0 ? step : -step);
    }
    nv = std::clamp(nv, lo, hi);
    const bool changed = nv != v;
    v = nv;
    const float kx = x0 + (x1 - x0) * static_cast<float>(v - lo) / static_cast<float>(hi - lo);
    Draw()->AddRectFilled({x0, cy - track / 2}, {x1, cy + track / 2}, kTrack, track / 2);
    Draw()->AddRectFilled({x0, cy - track / 2}, {kx, cy + track / 2}, kAccent, track / 2);
    Draw()->AddCircleFilled({kx, cy}, r, hit.held || hit.hovered ? kAccentHover : kAccent);
    return changed;
}

// A round color button with a ring when selected.
bool Swatch(const char* id, uint32_t rgb, bool on, float x, float y) {
    const float d = K(20);
    const Hit hit = Button(id, x, y, d, d);
    const ImVec2 c{x + d / 2, y + d / 2};
    Draw()->AddCircleFilled(c, d / 2, IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255));
    Draw()->AddCircle(c, d / 2, kBorderStrong, 0, K(1));
    if (on) Draw()->AddCircle(c, d / 2 + K(3.5f), kAccent, 0, K(2));
    return hit.clicked;
}

// A borderless icon button (the text-size reset).
bool IconButton(const char* id, const char* glyph, float x, float y) {
    const float s = K(26);
    const Hit hit = Button(id, x, y, s, s);
    if (hit.hovered) Draw()->AddRectFilled({x, y}, {x + s, y + s}, kHover, K(6));
    const ImVec2 t = ImGui::CalcTextSize(glyph);
    Text(std::round(x + (s - t.x) / 2), std::round(y + (s - t.y) / 2), glyph, kText2);
    return hit.clicked;
}

// One key cap; returns its width.
float KeyCap(const char* text, float x, float y, ImU32 border = kBorderStrong) {
    const float w = std::round(TextW(text) + K(12)), h = K(20);
    Draw()->AddRectFilled({x, y}, {x + w, y + h}, kNeutral, K(4));
    Draw()->AddRect({x, y}, {x + w, y + h}, border, K(4));
    TextMid(x + K(6), y, h, text, kText);
    return w;
}

float SmallLine() { return std::round(K(kSmall) * 1.35f); }

// A small outlined button (Restart as admin, Fix, + Add game); returns true when clicked.
// Uses the current font.
bool OutlineButton(const char* label, float x, float y, float* width = nullptr) {
    const float w = std::round(TextW(label) + K(20)), h = K(26);
    const Hit hit = Button(label, x, y, w, h);
    if (hit.hovered) Draw()->AddRectFilled({x, y}, {x + w, y + h}, kHover, K(kRadius));
    Draw()->AddRect({x, y}, {x + w, y + h}, kBorderStrong, K(kRadius));
    TextMid(x + K(10), y, h, label, kText);
    if (width) *width = w;
    return hit.clicked;
}

std::string Utf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0,
                                      nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '?');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr,
                            nullptr);
    return s;
}

bool SameExe(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

}  // namespace

// ---- Window lifetime ----

SettingsWindow::~SettingsWindow() { Close(); }

void SettingsWindow::Open(HINSTANCE instance, Settings& settings, SettingsListener& listener,
                          const SettingsInfo& info) {
    if (hwnd_) {
        info_ = info;
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        RequestFrames();
        return;
    }
    s_ = &settings;
    listener_ = &listener;
    info_ = info;
    generalOpen_ = false;
    capturing_ = -1;
    captureNote_.clear();

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &SettingsWindow::Proc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.lpszClassName = app::kSettingsClass;
        registered = RegisterClassExW(&wc) != 0;
        if (!registered) return;
    }

    // Open on the monitor with the mouse (where the tray icon or the game is).
    POINT cursor{};
    GetCursorPos(&cursor);
    const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    scale_ = static_cast<float>(dpiX) / 96.0f;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    RECT r{0, 0, static_cast<LONG>(S(kWidth)), static_cast<LONG>(S(kInitialHeight))};
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpiX);
    const int w = r.right - r.left, h = r.bottom - r.top;
    const RECT& wa = mi.rcWork;
    const int x = wa.left + (wa.right - wa.left - w) / 2;
    const int y = wa.top + (wa.bottom - wa.top - h) / 3;

    const std::wstring title = std::wstring(app::kAppName) + L" settings";
    if (!CreateWindowExW(0, app::kSettingsClass, title.c_str(), kStyle, x, y, w, h, nullptr,
                         nullptr, instance, this)) {
        hwnd_ = nullptr;
        return;
    }
    // Dark title bar in the window's own surface color.
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const COLORREF caption = RGB(0x26, 0x26, 0x26);
    DwmSetWindowAttribute(hwnd_, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;

    if (!CreateDevice()) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return;
    }
    CreateTarget();
    SetupImGui();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    RequestFrames();
}

void SettingsWindow::Close() {
    if (!hwnd_) return;
    if (picker_) {
        TerminateProcess(picker_, 0);  // its dialog belongs to this window
        CloseHandle(picker_);
        picker_ = nullptr;
    }
    if (capturing_ >= 0) EndCapture();
    if (imgui_) {
        ImGui::SetCurrentContext(imgui_);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(imgui_);
        imgui_ = nullptr;
        regular_ = semibold_ = nullptr;
    }
    rtv_.Reset();
    swap_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
    // The shader compiler (4 MB) only built ImGui's two shaders. Unmap it until next time.
    __FUnloadDelayLoadedDLL2("D3DCOMPILER_47.dll");
    const HWND h = hwnd_;
    hwnd_ = nullptr;
    DestroyWindow(h);
    if (listener_) listener_->OnSettingsClosed();
}

void SettingsWindow::Refresh(const SettingsInfo& info) {
    info_ = info;
    if (hwnd_) RequestFrames();
}

// ---- D3D11 (WARP) and ImGui ----

bool SettingsWindow::CreateDevice() {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    // WARP: software rendering, so no GPU driver is loaded into the process.
    return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels,
                                       static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                       &device_, nullptr, &context_));
}

void SettingsWindow::CreateTarget() {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))
        return;
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &d, nullptr, nullptr, &swap_)))
        return;
    factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
    ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))))
        device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_);
}

void SettingsWindow::ResizeTarget() {
    if (!swap_) return;
    context_->OMSetRenderTargets(0, nullptr, nullptr);  // a bound target blocks the resize
    rtv_.Reset();
    if (FAILED(swap_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0))) return;
    ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))))
        device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_);
}

void SettingsWindow::SetupImGui() {
    IMGUI_CHECKVERSION();
    imgui_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(imgui_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // nothing written to disk
    io.LogFilename = nullptr;

    char windows[MAX_PATH] = {};
    GetWindowsDirectoryA(windows, MAX_PATH);
    const std::string fonts = std::string(windows) + "\\Fonts\\";
    auto font = [&](const char* file, const ImFontConfig* cfg = nullptr) -> ImFont* {
        const std::string path = fonts + file;
        if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
        return io.Fonts->AddFontFromFileTTF(path.c_str(), kFont, cfg);
    };
    regular_ = font("segoeui.ttf");
    if (regular_) {
        ImFontConfig merge;
        merge.MergeMode = true;  // symbols such as ↺ that Segoe UI lacks
        font("seguisym.ttf", &merge);
    } else {
        regular_ = io.Fonts->AddFontDefault();
    }
    semibold_ = font("seguisb.ttf");
    if (!semibold_) semibold_ = regular_;
    io.FontDefault = regular_;

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(device_.Get(), context_.Get());
    ApplyScale();
}

void SettingsWindow::ApplyScale() {
    if (!imgui_) return;
    ImGui::SetCurrentContext(imgui_);
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    auto c = [](ImU32 u) { return ImGui::ColorConvertU32ToFloat4(u); };
    style.Colors[ImGuiCol_WindowBg] = c(kSurface);
    style.Colors[ImGuiCol_PopupBg] = c(kNeutral);
    style.Colors[ImGuiCol_Text] = c(kText);
    style.Colors[ImGuiCol_TextDisabled] = c(kMuted);
    style.Colors[ImGuiCol_Border] = c(kBorderStrong);
    style.Colors[ImGuiCol_FrameBg] = c(kSurface);
    style.Colors[ImGuiCol_FrameBgHovered] = c(IM_COL32(0x2E, 0x2E, 0x2E, 255));
    style.Colors[ImGuiCol_FrameBgActive] = c(IM_COL32(0x2E, 0x2E, 0x2E, 255));
    style.Colors[ImGuiCol_Button] = c(kSurface);
    style.Colors[ImGuiCol_ButtonHovered] = c(IM_COL32(0x2E, 0x2E, 0x2E, 255));
    style.Colors[ImGuiCol_ButtonActive] = c(IM_COL32(0x33, 0x33, 0x33, 255));
    style.Colors[ImGuiCol_Header] = c(kSelected);
    style.Colors[ImGuiCol_HeaderHovered] = c(kHover);
    style.Colors[ImGuiCol_HeaderActive] = c(kSelected);
    style.WindowBorderSize = 0;
    style.PopupBorderSize = 1;
    style.FrameBorderSize = 1;
    style.FrameRounding = kRadius;
    style.PopupRounding = 6;
    style.ItemSpacing = {8, 4};
    style.WindowPadding = {6, 6};
    style.FontSizeBase = kFont;
    style.ScaleAllSizes(scale_);
    style.FontScaleDpi = scale_;
}

void SettingsWindow::RequestFrames(int n) {
    pendingFrames_ = std::max(pendingFrames_, n);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void SettingsWindow::RenderFrame() {
    if (!imgui_ || !rtv_) return;
    ImGui::SetCurrentContext(imgui_);
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    Build();
    ImGui::Render();
    const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(kSurface);
    const float clear[4] = {bg.x, bg.y, bg.z, 1.0f};
    context_->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);
    context_->ClearRenderTargetView(rtv_.Get(), clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    swap_->Present(1, 0);
    FitHeight(contentHeight_);
    // ImGui takes queued input one button change per frame. Keep drawing until it has taken
    // all of it, or a quick click arriving with other input waits for the next mouse move.
    if (!GImGui->InputEventsQueue.empty()) RequestFrames(1);
}

void SettingsWindow::FitHeight(float contentHeight) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const LONG want = static_cast<LONG>(std::ceil(contentHeight));
    if (want == client.bottom || want <= 0) return;
    const UINT dpi = GetDpiForWindow(hwnd_);
    RECT r{0, 0, client.right, want};
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpi);
    RECT win{};
    GetWindowRect(hwnd_, &win);
    int top = win.top;
    // Growing (General opened) must not push the bottom off the screen.
    MONITORINFO mi{sizeof(mi)};
    if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi))
        top = std::max<int>(mi.rcWork.top, std::min<int>(top, mi.rcWork.bottom - (r.bottom - r.top)));
    SetWindowPos(hwnd_, nullptr, win.left, top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RequestFrames(2);
}

// ---- Messages ----

LRESULT CALLBACK SettingsWindow::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    // Typing a new hotkey: the keys go to the capture, not to ImGui.
    if (capturing_ >= 0) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            CaptureKey(static_cast<UINT>(wp));
            RequestFrames();
            return 0;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR || msg == WM_SYSCHAR) return 0;
    }

    if (imgui_) {
        ImGui::SetCurrentContext(imgui_);
        if (ImGui_ImplWin32_WndProcHandler(hwnd_, msg, wp, lp)) {
            RequestFrames();
            return TRUE;
        }
    }

    switch (msg) {
        case WM_MOUSEMOVE: case WM_MOUSELEAVE: case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: case WM_CHAR:
        case WM_SETFOCUS: case WM_KILLFOCUS:
            RequestFrames();
            break;

        case WM_SYSKEYDOWN:
            RequestFrames();
            break;

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && capturing_ >= 0) EndCapture();
            RequestFrames();
            break;

        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                ResizeTarget();
                RequestFrames();
            }
            return 0;

        case WM_DPICHANGED: {
            scale_ = static_cast<float>(HIWORD(wp)) / 96.0f;
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            ApplyScale();
            RequestFrames();
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            EndPaint(hwnd_, &ps);
            // Draw only while there is something to settle after input, then stop.
            if (pendingFrames_ > 0) {
                --pendingFrames_;
                RenderFrame();
                if (pendingFrames_ > 0 && hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_CLOSE:
            Close();
            return 0;

        case kMsgLater:
            RunLater(wp, lp);
            return 0;

        case WM_COPYDATA:  // the file picker's answer
            if (const std::wstring exe = sys::pickexe::FromCopyData(reinterpret_cast<const COPYDATASTRUCT*>(lp));
                !exe.empty()) {
                AddExcluded(exe);
                RequestFrames();
                return TRUE;
            }
            return FALSE;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void SettingsWindow::Later(WPARAM action, LPARAM arg) { PostMessageW(hwnd_, kMsgLater, action, arg); }

void SettingsWindow::RunLater(WPARAM action, LPARAM) {
    switch (action) {
        case kLaterRestartAdmin:
            if (listener_) listener_->OnRestartAsAdmin();
            break;
        case kLaterStartOn:
        case kLaterStartOff:
            if (listener_) listener_->OnStartWithWindows(action == kLaterStartOn);
            break;
        case kLaterBrowse:
            // One picker at a time; it runs in its own process (see sys/PickExe.h).
            if (picker_ && WaitForSingleObject(picker_, 0) == WAIT_TIMEOUT) break;
            if (picker_) CloseHandle(picker_);
            picker_ = sys::pickexe::StartPicker(hwnd_);
            break;
        case kLaterGetPawnIo:
            if (listener_) listener_->OnGetPawnIo();
            break;
        case kLaterPawnIoSite:
            sys::getpawnio::OpenSite();
            break;
    }
    RequestFrames();
}

void SettingsWindow::AddExcluded(const std::wstring& exe) {
    if (!s_ || exe.empty()) return;
    for (const ExcludedGame& g : s_->excluded)
        if (SameExe(g.exe, exe)) return;
    s_->excluded.push_back({exe, /*hide=*/true, /*noCpuTemp=*/false});
    Edited();
}

// ---- Hotkey capture ----

bool SettingsWindow::CaptureKey(UINT vk) {
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
        case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU:
            return false;  // waiting for the key itself
    }
    UINT mods = 0;
    if (GetKeyState(VK_CONTROL) < 0) mods |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) mods |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) < 0) mods |= MOD_SHIFT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= MOD_WIN;

    const int a = capturing_;
    if (!mods && vk == VK_ESCAPE) {
        EndCapture();
        return false;
    }
    if (!mods && (vk == VK_BACK || vk == VK_DELETE)) {
        s_->hotkeys[a] = {};
        EndCapture();
        Edited(true);
        return true;
    }
    const Hotkey h{mods, vk};
    if (vk == VK_F12) {
        captureNote_ = "F12 is reserved by Windows.";
        return false;
    }
    if (const char* problem = HotkeyProblem(h)) {
        captureNote_ = problem;
        return false;
    }
    for (int i = 0; i < kActionCount; ++i) {
        if (i != a && s_->hotkeys[i] == h) {
            captureNote_ = std::string("Already used for ") + kActionNames[i] + ".";
            return false;
        }
    }
    s_->hotkeys[a] = h;
    EndCapture();
    Edited(true);
    return true;
}

void SettingsWindow::EndCapture() {
    if (capturing_ < 0) return;
    capturing_ = -1;
    captureNote_.clear();
    if (listener_) listener_->OnHotkeyCapture(false);
}

void SettingsWindow::Edited(bool hotkeys) {
    if (listener_) listener_->OnSettingsEdited(hotkeys);
}

// ---- The UI ----

void SettingsWindow::Build() {
    g_k = scale_;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("settings", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();

    const float w = io.DisplaySize.x;
    const float half = std::floor(w / 2);
    const float y0 = AdminNotice(0, w);
    const float left = ShowColumn(0, y0, half);
    const float right = LookColumn(half, y0, w - half);
    const float top = std::max(left, right);
    Draw()->AddLine({half, y0}, {half, top}, kBorder);
    const float bottom = General(top, w);

    ImGui::End();
    contentHeight_ = bottom;  // the window is refitted after this frame is shown
}

// Only while a stat that needs admin rights is shown and can't be read (FPS, CPU temp).
float SettingsWindow::AdminNotice(float y, float w) {
    if (!info_.fpsNeedsAdmin && !info_.tempNeedsAdmin) return y;
    const float h = K(44), px = K(14);
    Draw()->AddRectFilled({0, y}, {w, y + h}, kAmberBg);
    Draw()->AddLine({0, y + h - 1}, {w, y + h - 1}, kBorder);
    const char* lead = !info_.tempNeedsAdmin ? "FPS needs administrator rights."
                       : !info_.fpsNeedsAdmin ? "CPU temp needs administrator rights."
                                              : "FPS and CPU temp need administrator rights.";
    TextMid(px, y, h, lead, kAmber);
    if (info_.autostart == Autostart::Off)
        TextMid(px + TextW(lead) + K(10), y, h, "Start with Windows fixes this for good.", kText2);
    ImGui::PushFont(regular_, kSmall);
    const char* label = "Restart as admin";
    const float bw = std::round(TextW(label) + K(20));
    if (OutlineButton(label, w - px - bw, y + (h - K(26)) / 2)) Later(kLaterRestartAdmin);
    ImGui::PopFont();
    return y + h;
}

float SettingsWindow::ShowColumn(float x, float y, float w) {
    Settings& s = *s_;
    const float px = x + K(16);
    const float cw = w - K(32);
    float cy = y + K(14);

    ImGui::PushFont(regular_, kSmall);
    Text(px, cy, "Show", kMuted);
    cy += SmallLine() + K(10);
    ImGui::PopFont();

    const float labelW = K(52), gap = K(12), cx = px + labelW + gap, h = K(kControlH);
    TextMid(px, cy, h, "Layout", kText2);
    const char* layouts[] = {"Block", "Bar"};
    if (const int i = Segmented("layout", layouts, 2, static_cast<int>(s.layout), cx, cy); i >= 0 &&
        i != static_cast<int>(s.layout)) {
        s.layout = static_cast<Layout>(i);
        Edited();
    }
    cy += h + K(kRowGap);

    TextMid(px, cy, h, "Preset", kText2);
    int preset = -1;
    for (int i = 0; i < 3; ++i)
        if (s.stats == kPresets[i]) preset = i;
    if (const int i = Segmented("preset", kPresetNames, 3, preset, cx, cy); i >= 0 && i != preset) {
        s.stats = kPresets[i];
        Edited();
    }
    cy += h;

    const float colW = (cw - K(10)) / 2;
    const float rowH = std::max(ImGui::GetFontSize(), K(14));
    for (const StatGroup& g : kGroups) {
        cy += K(14);
        ImGui::PushFont(regular_, kSmall);
        Text(px, cy, g.title, kMuted);
        cy += SmallLine() + K(6);
        ImGui::PopFont();
        for (int i = 0; i < 4; ++i) {
            const StatItem& it = g.items[i];
            const float ix = px + (i % 2) * (colW + K(10));
            const float iy = cy + (i / 2) * (rowH + K(5));
            // CPU temp is faded while it can't be read; the note below says why.
            const bool dim = it.bit == st::CpuTemp && info_.cpuTemp != CpuTemp::Ok &&
                             info_.cpuTemp != CpuTemp::Excluded;
            if (Check(it.label, s.Has(it.bit), ix, iy, true, dim)) {
                s.stats ^= it.bit;
                Edited();
            }
        }
        cy += 2 * rowH + K(5);
    }
    cy = CpuTempNote(px, cy, cw);
    return cy + K(14);
}

// Under CPU and memory: why CPU temp can't be read, and what to do about it. Admin rights
// are the banner's job.
float SettingsWindow::CpuTempNote(float x, float y, float w) {
    const char* text = nullptr;
    ImU32 color = kMuted;
    const char* button = nullptr;
    WPARAM action = 0;
    std::string owned;
    switch (info_.cpuTemp) {
        case CpuTemp::Ok:
        case CpuTemp::NeedsAdmin:
            return y;
        case CpuTemp::Excluded:
            owned = "CPU temp is off while " + Utf8(info_.tempExcludedBy) + " runs.";
            text = owned.c_str();
            break;
        case CpuTemp::Unsupported:
            text = "CPU temp isn't supported on this CPU.";
            break;
        case CpuTemp::NotRunning:
            text = "Restart Windows to finish installing PawnIO.";
            color = kAmber;
            break;
        case CpuTemp::Failed:
            text = "PawnIO is installed but couldn't read this CPU.";
            color = kAmber;
            break;
        case CpuTemp::NotInstalled:
            switch (info_.pawnIo) {
                case PawnIoGet::Idle:
                    text = "CPU temp needs PawnIO, a free driver.";
                    button = "Install PawnIO";
                    action = kLaterGetPawnIo;
                    break;
                case PawnIoGet::Downloading:
                    owned = "Downloading PawnIO\xE2\x80\xA6 " + std::to_string(info_.pawnIoPercent) + "%";
                    text = owned.c_str();
                    break;
                case PawnIoGet::Installing:
                    text = "Finish in the PawnIO installer.";
                    break;
                case PawnIoGet::Failed:
                    text = "Couldn't download PawnIO.";
                    color = kAmber;
                    button = "Open pawnio.eu";
                    action = kLaterPawnIoSite;
                    break;
            }
            break;
    }
    const float h = K(26);
    y += K(10);
    ImGui::PushFont(regular_, kSmall);
    TextMid(x, y, h, text, color);
    if (button) {
        const float bw = std::round(TextW(button) + K(20));
        if (OutlineButton(button, x + w - bw, y)) Later(action);
    } else if (info_.cpuTemp == CpuTemp::NotInstalled && info_.pawnIo == PawnIoGet::Downloading) {
        const float bw = K(110), by = std::round(y + h / 2 - K(2));
        const float fill = bw * static_cast<float>(std::clamp(info_.pawnIoPercent, 0, 100)) / 100.0f;
        Draw()->AddRectFilled({x + w - bw, by}, {x + w, by + K(4)}, kTrack, K(2));
        Draw()->AddRectFilled({x + w - bw, by}, {x + w - bw + fill, by + K(4)}, kAccent, K(2));
    }
    ImGui::PopFont();
    return y + h;
}

float SettingsWindow::LookColumn(float x, float y, float w) {
    Settings& s = *s_;
    const float px = x + K(16);
    const float right = x + w - K(16);
    float cy = y + K(14);
    const float labelW = K(76), gap = K(12), cx = px + labelW + gap, h = K(kControlH);
    const float valueW = K(44), icon = K(26), g8 = K(8);
    char buf[32];

    ImGui::PushFont(regular_, kSmall);
    Text(px, cy, "Look", kMuted);
    cy += SmallLine() + K(10);
    ImGui::PopFont();

    // Text size, with ↺ back to 12 px (space kept when hidden so nothing shifts).
    TextMid(px, cy, h, "Text size", kText2);
    const float sliderW = right - cx - g8 - valueW - g8 - icon;
    if (Range("size", s.textPx, kTextPxMin, kTextPxMax, 1, cx, cy, sliderW)) Edited();
    snprintf(buf, sizeof(buf), "%d px", s.textPx);
    TextRight(cx + sliderW + g8 + valueW, cy, h, buf, kText);
    if (s.textPx != kTextPxDefault &&
        IconButton("sizereset", "\xE2\x86\xBA", right - icon, cy + (h - icon) / 2)) {
        s.textPx = kTextPxDefault;
        Edited();
    }
    cy += h + K(kRowGap);

    TextMid(px, cy, h, "Value color", kText2);
    for (int i = 0; i < kValueColorCount; ++i) {
        ImGui::PushID(i);
        if (Swatch("swatch", kValueColors[i].rgb, s.valueColor == i, cx + i * (K(20) + g8),
                   cy + (h - K(20)) / 2) &&
            s.valueColor != i) {
            s.valueColor = i;
            Edited();
        }
        ImGui::PopID();
    }
    cy += h + K(kRowGap);

    TextMid(px, cy, h, "Effect", kText2);
    const char* effects[] = {"Shadow", "Outline"};
    if (const int i = Segmented("effect", effects, 2, static_cast<int>(s.effect), cx, cy); i >= 0 &&
        i != static_cast<int>(s.effect)) {
        s.effect = static_cast<Effect>(i);
        Edited();
    }
    cy += h + K(kRowGap);

    // Strength belongs to the chosen effect (each remembers its own).
    TextMid(px, cy, h, "Strength", kText2);
    if (Range("strength", s.Strength(), 0, 100, 5, cx, cy, sliderW)) Edited();
    snprintf(buf, sizeof(buf), "%d%%", s.Strength());
    TextRight(cx + sliderW + g8 + valueW, cy, h, buf, kText);
    cy += h + K(kRowGap);

    TextMid(px, cy, h, "Background", kText2);
    if (Range("background", s.background, 0, 100, 1, cx, cy, sliderW)) Edited();
    snprintf(buf, sizeof(buf), "%d%%", s.background);
    TextRight(cx + sliderW + g8 + valueW, cy, h, buf, kText);
    cy += h;

    cy += K(18);
    ImGui::PushFont(regular_, kSmall);
    Text(px, cy, "Position", kMuted);
    cy += SmallLine() + K(10);
    ImGui::PopFont();

    // Corner picker and edge distance.
    const float pickW = K(62), pickH = K(40);
    TextMid(px, cy, pickH, "Corner", kText2);
    Draw()->AddRectFilled({cx, cy}, {cx + pickW, cy + pickH}, kNeutral, K(5));
    Draw()->AddRect({cx, cy}, {cx + pickW, cy + pickH}, kBorderStrong, K(5));
    const float bw = K(14), bh = K(10), in = K(4);
    const ImVec2 spots[4] = {{cx + in, cy + in}, {cx + pickW - in - bw, cy + in},
                             {cx + in, cy + pickH - in - bh}, {cx + pickW - in - bw, cy + pickH - in - bh}};
    for (int i = 0; i < 4; ++i) {
        ImGui::PushID(i);
        const Hit hit = Button("corner", spots[i].x, spots[i].y, bw, bh);
        ImGui::PopID();
        const bool on = static_cast<int>(s.corner) == i;
        const ImVec2 b{spots[i].x + bw, spots[i].y + bh};
        Draw()->AddRectFilled(spots[i], b, on ? kAccent : hit.hovered ? kHover : kSurface, K(2));
        Draw()->AddRect(spots[i], b, on ? kAccent : kBorderStrong, K(2));
        if (hit.clicked && !on) {
            s.corner = static_cast<Corner>(i);
            Edited();
        }
    }
    const float ex = cx + pickW + K(14);
    TextMid(ex, cy, pickH, "Edge", kText2);
    const float edgeX = ex + TextW("Edge") + g8;
    const float edgeW = right - edgeX - g8 - valueW;
    if (Range("edge", s.edgePx, 0, kEdgePxMax, 1, edgeX, cy + (pickH - h) / 2, edgeW)) Edited();
    snprintf(buf, sizeof(buf), "%d px", s.edgePx);
    TextRight(right, cy, pickH, buf, kText);
    cy += pickH + K(kRowGap);

    // Monitor.
    TextMid(px, cy, h, "Monitor", kText2);
    auto monitorName = [&](int m) -> std::string {
        if (m == kMonitorGame) return "Same as the game";
        std::string n = "Monitor " + std::to_string(m + 1);
        if (m == 0) n += " (primary)";
        if (m >= info_.monitorCount) n += " (not connected)";
        return n;
    };
    ImGui::SetCursorScreenPos({cx, cy});
    ImGui::SetNextItemWidth(right - cx);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        {K(8), std::max(0.0f, (h - ImGui::GetFontSize()) / 2 - 1)});
    if (ImGui::BeginCombo("##monitor", monitorName(s.monitor).c_str())) {
        for (int m = kMonitorGame; m < info_.monitorCount; ++m) {
            if (ImGui::Selectable(monitorName(m).c_str(), s.monitor == m) && s.monitor != m) {
                s.monitor = m;
                Edited();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
    cy += h + K(kRowGap);

    if (Check("Other monitor if exclusive fullscreen", s.otherMonitorIfExclusive, cx, cy)) {
        s.otherMonitorIfExclusive = !s.otherMonitorIfExclusive;
        Edited();
    }
    cy += std::max(ImGui::GetFontSize(), K(14));
    return cy + K(14);
}

float SettingsWindow::General(float y, float w) {
    Settings& s = *s_;
    const float rowH = K(40);
    Draw()->AddLine({0, y}, {w, y}, kBorder);
    const Hit hit = Button("general", 0, y + 1, w, rowH - 1);
    if (hit.hovered) Draw()->AddRectFilled({0, y + 1}, {w, y + rowH}, kHover);
    if (hit.clicked) {
        generalOpen_ = !generalOpen_;
        if (!generalOpen_ && capturing_ >= 0) EndCapture();
    }

    // Chevron: › closed, pointing down when open.
    const float cx = K(18), cyMid = y + rowH / 2, a = K(3.5f);
    if (generalOpen_) {
        const ImVec2 p[] = {{cx - a, cyMid - a / 2}, {cx, cyMid + a / 2}, {cx + a, cyMid - a / 2}};
        Draw()->AddPolyline(p, 3, kText2, K(1.4f));
    } else {
        const ImVec2 p[] = {{cx - a / 2, cyMid - a}, {cx + a / 2, cyMid}, {cx - a / 2, cyMid + a}};
        Draw()->AddPolyline(p, 3, kText2, K(1.4f));
    }
    ImGui::PushFont(semibold_, kFont);
    TextMid(K(30), y, rowH, "General", kText);
    const float after = K(30) + TextW("General") + K(8);
    ImGui::PopFont();
    if (!generalOpen_) TextMid(after, y, rowH, "Startup, hotkeys, excluded games", kMuted);

    float cy = y + rowH;
    if (!generalOpen_) return cy;

    Draw()->AddLine({0, cy}, {w, cy}, kBorder);
    cy += K(14);
    const float px = K(16), colGap = K(24);
    const float colW = (w - K(32) - colGap) / 2;
    const float checkH = std::max(ImGui::GetFontSize(), K(14));

    // Left: startup. The session summary arrives in M7, so it is shown but not clickable.
    float ly = StartWithWindows(px, cy);
    if (Check("Show session summary after a game", s.sessionSummary, px, ly, false)) {
        s.sessionSummary = !s.sessionSummary;
        Edited();
    }
    ly += checkH + K(4);
    ImGui::PushFont(regular_, kSmall);
    Text(px + K(20), ly, "Arrives in M7", kMuted);
    ly += SmallLine();
    ImGui::PopFont();

    // Right: hotkeys.
    const float hx = px + colW + colGap;
    const float labelW = K(96);
    float ry = cy;
    for (int i = 0; i < kActionCount; ++i) {
        HotkeyRow(i, hx, ry, labelW);
        ry += K(20) + K(8);
    }
    ImGui::PushFont(regular_, kSmall);
    if (capturing_ >= 0) {
        if (!captureNote_.empty()) Text(hx, ry, captureNote_.c_str(), kWarn);
        else Text(hx, ry, "Press the new keys \xC2\xB7 Esc cancels \xC2\xB7 Backspace clears", kMuted);
    } else {
        Text(hx, ry, "Click a shortcut to change it", kMuted);
    }
    ry += SmallLine();
    ImGui::PopFont();

    return ExcludedGames(std::max(ly, ry) + K(16), w);
}

float SettingsWindow::StartWithWindows(float x, float y) {
    const bool on = info_.autostart != Autostart::Off;
    if (Check("Start with Windows", on, x, y)) Later(on ? kLaterStartOff : kLaterStartOn);
    y += std::max(ImGui::GetFontSize(), K(14)) + K(4);

    ImGui::PushFont(regular_, kSmall);
    const float tx = x + K(20);
    switch (info_.autostart) {
        case Autostart::Off:
            Text(tx, y, info_.elevated ? "Starts as admin when you log in, with no prompt"
                                       : "Asks for admin once, then restarts with FPS on",
                 kMuted);
            break;
        case Autostart::On:
            Text(tx, y, "Starts as admin when you log in", kMuted);
            break;
        case Autostart::Unknown:
            Text(tx, y, "Set up, but its details couldn't be read", kMuted);
            break;
        case Autostart::OtherPath: {
            // The task starts a copy somewhere else (this one was moved or rebuilt elsewhere).
            const std::string note = "Set up for a copy at " + Utf8(info_.autostartPath);
            const float clipRight = x + K(320);
            Draw()->PushClipRect({tx, y}, {clipRight, y + SmallLine()}, true);
            Text(tx, y, note.c_str(), kAmber);
            Draw()->PopClipRect();
            if (ImGui::IsMouseHoveringRect({tx, y}, {clipRight, y + SmallLine()}))
                ImGui::SetTooltip("%s", note.c_str());
            y += SmallLine() + K(6);
            if (OutlineButton("Fix", tx, y)) Later(kLaterStartOn);
            y += K(26) - SmallLine();
            break;
        }
    }
    y += SmallLine() + K(10);
    ImGui::PopFont();
    return y;
}

// Games the overlay steps aside for (anti-cheat that objects): full width under the columns.
float SettingsWindow::ExcludedGames(float y, float w) {
    Settings& s = *s_;
    const float px = K(16), right = w - K(16);
    const float checkH = std::max(ImGui::GetFontSize(), K(14));

    ImGui::PushFont(regular_, kSmall);
    Text(px, y, "Excluded games", kMuted);
    Text(px + TextW("Excluded games") + K(10), y,
         "For anti-cheat that objects. Applies while the game runs.", kMuted);
    y += SmallLine() + K(6);
    ImGui::PopFont();

    // Columns from the right: x, No CPU temp, Hide overlay; the name gets the rest.
    const float box = K(14) + K(6);
    const float xW = K(26);
    const float tempX = right - xW - K(14) - (box + TextW("No CPU temp"));
    const float hideX = tempX - K(18) - (box + TextW("Hide overlay"));
    const float rowH = K(32);
    int remove = -1;
    for (size_t i = 0; i < s.excluded.size(); ++i) {
        ExcludedGame& g = s.excluded[i];
        Draw()->AddLine({px, y}, {right, y}, kBorder);
        ImGui::PushID(static_cast<int>(i));
        const std::string name = Utf8(g.exe);
        Draw()->PushClipRect({px, y}, {hideX - K(12), y + rowH}, true);
        TextMid(px, y, rowH, name.c_str(), kText);
        Draw()->PopClipRect();
        const float cy = y + (rowH - checkH) / 2;
        if (Check("Hide overlay", g.hide, hideX, cy)) {
            g.hide = !g.hide;
            Edited();
        }
        if (Check("No CPU temp", g.noCpuTemp, tempX, cy)) {
            g.noCpuTemp = !g.noCpuTemp;
            Edited();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Stops reading CPU temperature while this game runs.\n"
                              "PawnIO itself stays installed and loaded by Windows.");
        if (IconButton("remove", "\xC3\x97", right - xW, y + (rowH - K(26)) / 2)) remove = static_cast<int>(i);
        ImGui::PopID();
        y += rowH;
    }
    if (remove >= 0) {
        s.excluded.erase(s.excluded.begin() + remove);
        Edited();
    }
    Draw()->AddLine({px, y}, {right, y}, kBorder);
    y += K(8);

    ImGui::PushFont(regular_, kSmall);
    float addW = 0;
    if (OutlineButton("+ Add game", px, y, &addW)) ImGui::OpenPopup("addgame");
    if (s.excluded.empty())
        TextMid(px + addW + K(12), y, K(26), "None yet", kMuted);
    // The button is at the bottom of the window, so the menu opens upwards.
    ImGui::SetNextWindowPos({px, y - K(4)}, ImGuiCond_Always, {0, 1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, K(4)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, {0, 0.5f});
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0x30, 0x30, 0x30, 255));
    if (ImGui::BeginPopup("addgame")) {
        const float itemW = K(280), itemH = K(26);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {K(12), 0});
        auto item = [&](const char* label, const char* note) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::PushID(label);
            const bool clicked = ImGui::Selectable("##item", false, 0, {itemW, itemH});
            ImGui::PopID();
            TextMid(at.x + K(12), at.y, itemH, label, kText);
            if (note) TextMid(at.x + K(12) + TextW(label) + K(6), at.y, itemH, note, kMuted);
            return clicked;
        };
        bool anyRecent = false;
        int id = 0;
        for (const RecentGame& r : info_.recentGames) {
            ++id;
            bool listed = false;
            for (const ExcludedGame& g : s.excluded) listed |= SameExe(g.exe, r.exe);
            if (listed) continue;
            if (!anyRecent) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::Dummy({itemW, itemH});
                TextMid(at.x + K(12), at.y, itemH, "Recent games", kMuted);
                anyRecent = true;
            }
            ImGui::PushID(id);
            if (item(Utf8(r.exe).c_str(), r.running ? "\xC2\xB7 running" : nullptr)) AddExcluded(r.exe);
            ImGui::PopID();
        }
        if (anyRecent) {
            ImGui::Dummy({itemW, K(4)});
            const ImVec2 at = ImGui::GetCursorScreenPos();
            Draw()->AddLine({at.x, at.y}, {at.x + itemW, at.y}, kBorder);
            ImGui::Dummy({itemW, K(4)});
        }
        if (item("Browse for an .exe\xE2\x80\xA6", nullptr)) Later(kLaterBrowse);
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    return y + K(26) + K(14);
}

void SettingsWindow::HotkeyRow(int action, float x, float y, float labelW) {
    const Hotkey& hk = s_->hotkeys[action];
    const float h = K(20);
    TextMid(x, y, h, kActionNames[action], kText2);
    const float kx = x + labelW;

    ImGui::PushFont(regular_, kSmall);
    float width = 0;
    const std::vector<std::string> parts = HotkeyParts(hk);
    if (capturing_ == action) {
        width = KeyCap("Press keys\xE2\x80\xA6", kx, y, kAccent);
    } else if (parts.empty()) {
        width = KeyCap("None", kx, y);
    } else {
        for (const std::string& p : parts) width += KeyCap(p.c_str(), kx + width, y) + K(4);
        width -= K(4);
    }
    if (capturing_ != action && hk.vk && !info_.hotkeyOk[action])
        TextMid(kx + width + K(8), y, h, "In use by another app", kWarn);
    ImGui::PopFont();

    ImGui::PushID(action);
    const Hit hit = Button("hotkey", kx, y, std::max(width, K(60)), h);
    ImGui::PopID();
    if (hit.hovered && capturing_ != action)
        Draw()->AddRect({kx - K(2), y - K(2)}, {kx + width + K(2), y + h + K(2)}, kBorderStrong, K(5));
    if (hit.clicked) {
        if (capturing_ == action) {
            EndCapture();
        } else {
            if (capturing_ < 0 && listener_) listener_->OnHotkeyCapture(true);
            capturing_ = action;
            captureNote_.clear();
        }
    }
}

}  // namespace settings
