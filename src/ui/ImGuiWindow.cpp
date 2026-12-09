#include "ui/ImGuiWindow.h"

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

#include "sys/AppIcon.h"
#include "ui/Widgets.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace ui {
namespace {

using Microsoft::WRL::ComPtr;

constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
// A thick frame with no non-client area: Windows still gives it rounded corners and a shadow.
constexpr DWORD kPanelStyle = WS_POPUP | WS_THICKFRAME;
constexpr DWORD kPanelExStyle = WS_EX_TOOLWINDOW | WS_EX_TOPMOST;

bool RegisterOnce(HINSTANCE instance, const wchar_t* className, WNDPROC proc) {
    WNDCLASSEXW existing{sizeof(existing)};
    if (GetClassInfoExW(instance, className, &existing)) return true;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = className;
    return RegisterClassExW(&wc) != 0;
}

std::string FontPath(const char* file) {
    char windows[MAX_PATH] = {};
    GetWindowsDirectoryA(windows, MAX_PATH);
    const std::string path = std::string(windows) + "\\Fonts\\" + file;
    return GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES ? std::string() : path;
}

// Fonts installed for one user only live under %LOCALAPPDATA%.
std::string UserFontPath(const char* file) {
    char local[MAX_PATH] = {};
    if (!GetEnvironmentVariableA("LOCALAPPDATA", local, MAX_PATH)) return {};
    const std::string path = std::string(local) + "\\Microsoft\\Windows\\Fonts\\" + file;
    return GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES ? std::string() : path;
}

}  // namespace

int ImGuiWindow::openCount_ = 0;

ImGuiWindow::~ImGuiWindow() { Destroy(); }

// ---- Window lifetime ----

bool ImGuiWindow::Create(HINSTANCE instance, const wchar_t* className, const std::wstring& title,
                         float width, float initialHeight, bool activate) {
    if (hwnd_) return true;
    panel_ = false;
    if (!RegisterOnce(instance, className, &ImGuiWindow::Proc)) return false;

    // Open on the monitor with the mouse (where the tray icon or the game is).
    POINT cursor{};
    GetCursorPos(&cursor);
    const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    scale_ = static_cast<float>(dpiX) / 96.0f;
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    RECT r{0, 0, static_cast<LONG>(S(width)), static_cast<LONG>(S(initialHeight))};
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpiX);
    const int w = r.right - r.left, h = r.bottom - r.top;
    const RECT& wa = mi.rcWork;
    const int x = wa.left + (wa.right - wa.left - w) / 2;
    const int y = wa.top + (wa.bottom - wa.top - h) / 3;

    if (!CreateWindowExW(0, className, title.c_str(), kStyle, x, y, w, h, nullptr, nullptr, instance,
                         this)) {
        hwnd_ = nullptr;
        return false;
    }
    // Dark title bar in the window's own surface color.
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const COLORREF caption = RGB(0x26, 0x26, 0x26);
    DwmSetWindowAttribute(hwnd_, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    instance_ = instance;
    SetIcons(GetDpiForWindow(hwnd_));

    if (!CreateDevice()) {
        const HWND failed = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(failed);
        return false;
    }
    ++openCount_;
    CreateTarget();
    SetupImGui();
    if (activate) {
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
    } else {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
    RequestFrames();
    return true;
}

bool ImGuiWindow::CreatePanel(HINSTANCE instance, const wchar_t* className, const std::wstring& title,
                              const RECT& rect, float scale) {
    if (hwnd_) return true;
    panel_ = true;
    if (!RegisterOnce(instance, className, &ImGuiWindow::Proc)) return false;
    scale_ = scale;
    if (!CreateWindowExW(kPanelExStyle, className, title.c_str(), kPanelStyle, rect.left, rect.top,
                         rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, instance, this)) {
        hwnd_ = nullptr;
        return false;
    }
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    const COLORREF noBorder = DWMWA_COLOR_NONE;  // the panel draws its own edge line
    DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder));
    instance_ = instance;
    if (!CreateDevice()) {
        const HWND failed = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(failed);
        return false;
    }
    ++openCount_;
    CreateTarget();
    SetupImGui();
    return true;
}

void ImGuiWindow::PaintNow() {
    if (!hwnd_) return;
    pendingFrames_ = std::max(pendingFrames_, 2);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
}

ImU32 ImGuiWindow::ClearColor() const { return kSurface; }

void ImGuiWindow::Destroy() {
    if (!hwnd_) return;
    if (imgui_) {
        ImGui::SetCurrentContext(imgui_);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(imgui_);
        imgui_ = nullptr;
        regular_ = semibold_ = mono_ = icons_ = nullptr;
    }
    rtv_.Reset();
    swap_.Reset();
    if (context_) {
        context_->ClearState();
        context_->Flush();
    }
    context_.Reset();
    device_.Reset();
    // The shader compiler (4 MB) only built ImGui's two shaders. Unmap it until next time,
    // once no other window might need it.
    if (--openCount_ == 0) __FUnloadDelayLoadedDLL2("D3DCOMPILER_47.dll");
    const HWND h = hwnd_;
    hwnd_ = nullptr;
    DestroyWindow(h);
    // The window no longer uses them once it is gone.
    if (smallIcon_) DestroyIcon(smallIcon_);
    if (bigIcon_) DestroyIcon(bigIcon_);
    smallIcon_ = bigIcon_ = nullptr;
}

void ImGuiWindow::SetIcons(UINT dpi) {
    HICON sm = sys::LoadAppIcon(instance_, GetSystemMetricsForDpi(SM_CXSMICON, dpi));
    HICON lg = sys::LoadAppIcon(instance_, GetSystemMetricsForDpi(SM_CXICON, dpi));
    if (sm) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(sm));
    if (lg) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(lg));
    if (sm) {
        if (smallIcon_) DestroyIcon(smallIcon_);
        smallIcon_ = sm;
    }
    if (lg) {
        if (bigIcon_) DestroyIcon(bigIcon_);
        bigIcon_ = lg;
    }
}

void ImGuiWindow::Raise(bool activate) {
    if (!hwnd_) return;
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, activate ? SW_RESTORE : SW_SHOWNOACTIVATE);
    if (activate) SetForegroundWindow(hwnd_);
    else SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    RequestFrames();
}

// ---- D3D11 (WARP) and ImGui ----

bool ImGuiWindow::CreateDevice() {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    // WARP: software rendering, so no GPU driver is loaded into the process. Without its
    // worker threads: they outlive the device (16 threads and 2.6 MB left after the window
    // closed, against 2 threads and 1.4 MB; measured in M7), and a small window drawn on
    // demand doesn't need them.
    const UINT flags = D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
    return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels,
                                       static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                       &device_, nullptr, &context_));
}

void ImGuiWindow::CreateTarget() {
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

void ImGuiWindow::ResizeTarget() {
    if (!swap_) return;
    context_->OMSetRenderTargets(0, nullptr, nullptr);  // a bound target blocks the resize
    rtv_.Reset();
    if (FAILED(swap_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0))) return;
    ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back))))
        device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_);
}

void ImGuiWindow::SetupImGui() {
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
    if (panel_) {
        auto file = [&](const std::string& path) -> ImFont* {
            return path.empty() ? nullptr : io.Fonts->AddFontFromFileTTF(path.c_str(), kFont);
        };
        // The overlay's font: Cascadia Mono when installed, else Consolas.
        mono_ = file(FontPath("CascadiaMono.ttf"));
        if (!mono_) mono_ = file(UserFontPath("CascadiaMono.ttf"));
        if (!mono_) mono_ = file(FontPath("consola.ttf"));
        if (!mono_) mono_ = regular_;
        icons_ = file(FontPath("SegoeIcons.ttf"));            // Windows 11
        if (!icons_) icons_ = file(FontPath("segmdl2.ttf"));  // Windows 10, same code points
    }

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(device_.Get(), context_.Get());
    ApplyScale();
}

void ImGuiWindow::ApplyScale() {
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

void ImGuiWindow::SetPanelScale(float scale) {
    scale_ = scale;
    ApplyScale();
    RequestFrames();
}

void ImGuiWindow::RequestFrames(int n) {
    pendingFrames_ = std::max(pendingFrames_, n);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void ImGuiWindow::RenderFrame() {
    if (!imgui_ || !rtv_) return;
    ImGui::SetCurrentContext(imgui_);
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    SetScale(scale_);
    contentHeight_ = Build();
    if (!hwnd_) return;  // a click in Build closed the window
    ImGui::Render();
    const ImVec4 bg = ImGui::ColorConvertU32ToFloat4(ClearColor());
    const float clear[4] = {bg.x, bg.y, bg.z, 1.0f};
    context_->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);
    context_->ClearRenderTargetView(rtv_.Get(), clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    swap_->Present(1, 0);
    if (!panel_) FitHeight(contentHeight_);
    // ImGui takes queued input one button change per frame. Keep drawing until it has taken
    // all of it, or a quick click arriving with other input waits for the next mouse move.
    if (!GImGui->InputEventsQueue.empty()) RequestFrames(1);
}

void ImGuiWindow::FitHeight(float contentHeight) {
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

LRESULT CALLBACK ImGuiWindow::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<ImGuiWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<ImGuiWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ImGuiWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT result = 0;
    if (BeforeImGui(msg, wp, lp, result)) return result;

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
        case WM_SYSKEYDOWN:
            RequestFrames();
            break;

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) OnDeactivate();
            else OnActivate();
            RequestFrames();
            break;

        case WM_NCCALCSIZE:
            if (panel_ && wp) return 0;  // the client area is the whole window
            break;

        case WM_NCHITTEST:
            if (panel_) return HTCLIENT;  // no resizing from the thick frame
            break;

        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                ResizeTarget();
                RequestFrames();
            }
            return 0;

        case WM_DPICHANGED: {
            // A panel keeps the place and scale it was given: it belongs to one monitor, and
            // only crosses into the next one while it slides.
            if (panel_) return 0;
            scale_ = static_cast<float>(HIWORD(wp)) / 96.0f;
            SetIcons(HIWORD(wp));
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
            OnCloseRequested();
            return 0;

        default:
            if (OnMessage(msg, wp, lp, result)) return result;
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace ui
