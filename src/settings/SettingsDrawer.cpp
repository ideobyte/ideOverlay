#include "settings/SettingsDrawer.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "imgui.h"

#include "app/AppInfo.h"
#include "settings/Hotkey.h"
#include "sys/GetPawnIo.h"
#include "sys/Monitors.h"
#include "sys/PickExe.h"
#include "ui/Widgets.h"

namespace settings {
namespace {

using namespace ui;
namespace st = stat;

// ---- Look (PLAN.md §2 "Settings drawer") ----
// Sizes are logical px (K() scales them).
// The whole drawer is drawn 30% larger than its logical sizes below (the mockup's
// sizes read small on a 1440p screen at 100%; 15% was still too small).
constexpr float kZoom = 1.3f;
// The visible drawer, sidebar included: wide enough for four equal stat columns between
// the label column and the right edge (350 cut them off).
constexpr float kWidth = 404;
constexpr float kRailW = 46;     // the sidebar a little larger again than the 15%
constexpr float kRailButton = 34;
constexpr float kRailIcon = 19;
constexpr float kRailLogo = 26;
constexpr float kPad = 18;       // inside the page
constexpr float kRow = 28;
constexpr float kRowGap = 6;
constexpr float kLabelW = 80;    // the label column; controls start after it
constexpr float kValueW = 44;    // numbers on the right edge
constexpr float kBody = 12.5f;   // label and control text
constexpr float kMonoSmall = 11.5f;
constexpr float kCornerOut = 12; // the window reaches this far past the screen edge
constexpr int kSlideMs = 170;
constexpr UINT_PTR kSlideTimer = 1;

constexpr ImU32 kBg = IM_COL32(0x16, 0x16, 0x16, 255);
constexpr ImU32 kRailBg = IM_COL32(0x12, 0x12, 0x12, 255);
constexpr ImU32 kCtl = IM_COL32(0x1E, 0x1E, 0x1E, 255);
constexpr ImU32 kChip = IM_COL32(0x2A, 0x2A, 0x2A, 255);
constexpr ImU32 kWhite = IM_COL32(0xEC, 0xEC, 0xEC, 255);
constexpr ImU32 kLabel = IM_COL32(0xA8, 0xA8, 0xA8, 255);
constexpr ImU32 kSegText = IM_COL32(0x8A, 0x8A, 0x8A, 255);
constexpr ImU32 kQuiet = IM_COL32(0x6A, 0x6A, 0x6A, 255);
constexpr ImU32 kOff = IM_COL32(0x5A, 0x5A, 0x5A, 255);
constexpr ImU32 kNeon = IM_COL32(0x00, 0xFF, 0x00, 255);
constexpr ImU32 kNeonWash = IM_COL32(0x00, 0xFF, 0x00, 31);   // a selected segment
constexpr ImU32 kEdgeLine = IM_COL32(0x00, 0xFF, 0x00, 89);   // the inner edge, 35%
constexpr ImU32 kTrackBg = IM_COL32(0x33, 0x33, 0x33, 255);
constexpr ImU32 kSpot = IM_COL32(0x2E, 0x2E, 0x2E, 255);
constexpr ImU32 kSpotHover = IM_COL32(0x3A, 0x3A, 0x3A, 255);
constexpr ImU32 kWash = IM_COL32(255, 255, 255, 13);          // hover
constexpr ImU32 kRailLine = IM_COL32(255, 255, 255, 13);
constexpr ImU32 kKnobOff = IM_COL32(0x8A, 0x8A, 0x8A, 255);
constexpr ImU32 kKnobOn = IM_COL32(0x0A, 0x0C, 0x10, 255);

ImU32 Rgb32(uint32_t rgb) { return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255); }

// Work a click asks for that mustn't run while ImGui draws (a UAC prompt, a file dialog,
// a restart): posted to the window and run from OnMessage.
constexpr UINT kMsgLater = WM_APP + 50;
enum LaterAction : WPARAM {
    kLaterRestartAdmin, kLaterStartOn, kLaterStartOff, kLaterBrowse, kLaterGetPawnIo, kLaterPawnIoSite,
    kLaterClose, kLaterRefit, kLaterUpdate, kLaterReleasePage
};

constexpr const char* kActionNames[kActionCount] = {"Show / hide", "Switch layout", "Lock to game",
                                                    "Open panel"};

struct StatGroup {
    const char* name;
    uint32_t color;
    uint32_t bits[4];
    const char* labels[4];
};
constexpr StatGroup kGroups[] = {
    {"frame", kLabelFrame, {st::Fps, st::FrameTime, st::Lows, st::Graph}, {"FPS", "Frame", "Lows", "Graph"}},
    {"gpu", kLabelGpu, {st::GpuUsage, st::GpuTemp, st::Vram, st::GpuClock}, {"Usage", "Temp", "VRAM", "Clock"}},
    {"cpu", kLabelCpu, {st::CpuUsage, st::CpuTemp, st::Cores, st::Ram}, {"Usage", "Temp", "Cores", "RAM"}},
};
constexpr uint32_t kPresets[] = {kPresetFpsOnly, kPresetEssentials, kPresetAll};
constexpr const char* kPresetNames[] = {"FPS", "Essentials", "All"};

// The corner picker's spots, left to right and top to bottom, and the position each sets.
struct Spot {
    float x, y;  // in the 132 x 74 screen
    Corner corner;
};
constexpr Spot kSpots[] = {
    {5, 5, Corner::TopLeft},       {55, 5, Corner::TopCenter},       {105, 5, Corner::TopRight},
    {5, 31.5f, Corner::MiddleLeft},                                   {105, 31.5f, Corner::MiddleRight},
    {5, 58, Corner::BottomLeft},   {55, 58, Corner::BottomCenter},   {105, 58, Corner::BottomRight},
};

// Segoe Fluent Icons (Windows 11) / Segoe MDL2 Assets (Windows 10).
constexpr uint32_t kIconOverlay = 0xF246;  // ViewDashboard
constexpr uint32_t kIconSettings = 0xE713; // Settings

bool SameExe(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

std::string Glyph(uint32_t cp) {
    std::string s;
    s += static_cast<char>(0xE0 | (cp >> 12));
    s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    s += static_cast<char>(0x80 | (cp & 0x3F));
    return s;
}

float LineH(float size) { return std::round(K(size) * 1.35f); }

// ---- Controls (each returns what was clicked; the caller has pushed the body font) ----

// [A | B | C] at its natural width; returns the index clicked, or -1.
int Seg(const char* id, const char* const* labels, int n, int selected, float x, float rowY) {
    ImGui::PushID(id);
    const float pad = K(11), in = K(2), h = K(26), y = std::round(rowY + (K(kRow) - h) / 2);
    float total = in;
    for (int i = 0; i < n; ++i) total += std::round(TextW(labels[i]) + 2 * pad) + in;
    Draw()->AddRectFilled({x, y}, {x + total, y + h}, kCtl, K(6));
    int clicked = -1;
    float cx = x + in;
    for (int i = 0; i < n; ++i) {
        const float w = std::round(TextW(labels[i]) + 2 * pad);
        ImGui::PushID(i);
        const Hit hit = Button("s", cx, y + in, w, h - 2 * in);
        ImGui::PopID();
        if (i == selected) Draw()->AddRectFilled({cx, y + in}, {cx + w, y + h - in}, kNeonWash, K(4));
        else if (hit.hovered) Draw()->AddRectFilled({cx, y + in}, {cx + w, y + h - in}, kWash, K(4));
        TextMid(cx + pad, y, h, labels[i], i == selected ? kNeon : hit.hovered ? kLabel : kSegText);
        if (hit.clicked) clicked = i;
        cx += w + in;
    }
    ImGui::PopID();
    return clicked;
}

float ChipW(const char* label) { return std::round(K(6 + 3 + 5 + 8) + TextW(label)); }

// A lit chip: on = a dark chip, white text and a tick in `color`; off = dim text only.
bool Chip(const char* id, const char* label, bool on, ImU32 color, float x, float y, float w,
          bool dim = false) {
    const float h = K(24);
    const Hit hit = Button(id, x, y, w, h);
    const ImU32 text = on ? kWhite : hit.hovered ? kSegText : kOff;
    if (on) {
        Draw()->AddRectFilled({x, y}, {x + w, y + h}, hit.hovered ? IM_COL32(0x30, 0x30, 0x30, 255) : kChip, K(5));
        const float ty = std::round(y + (h - K(11)) / 2);
        Draw()->AddRectFilled({x + K(6), ty}, {x + K(9), ty + K(11)}, Faded(color, !dim), K(1.5f));
    }
    TextMid(x + K(14), y, h, label, Faded(text, !dim));
    return hit.clicked;
}

bool Toggle(const char* id, bool on, float right, float rowY) {
    const float w = K(28), h = K(16), x = right - w, y = std::round(rowY + (K(kRow) - h) / 2);
    const Hit hit = Button(id, x, y, w, h);
    Draw()->AddRectFilled({x, y}, {x + w, y + h}, on ? kNeon : hit.hovered ? IM_COL32(0x3A, 0x3A, 0x3A, 255) : kTrackBg, h / 2);
    const float r = K(6), cx = on ? x + w - K(8) : x + K(8);
    Draw()->AddCircleFilled({cx, y + h / 2}, r, on ? kKnobOn : kKnobOff);
    return hit.clicked;
}

// A slider from x to x + w; returns true when the value changed. The wheel steps it too.
bool Slider(const char* id, int& v, int lo, int hi, int step, float x, float rowY, float w) {
    const float h = K(kRow), r = K(5.5f), track = K(3);
    const Hit hit = Button(id, x, rowY, w, h);
    const float x0 = x + r, x1 = x + w - r, cy = rowY + h / 2;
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
    Draw()->AddRectFilled({x0, cy - track / 2}, {x1, cy + track / 2}, kTrackBg, track / 2);
    Draw()->AddRectFilled({x0, cy - track / 2}, {kx, cy + track / 2}, kNeon, track / 2);
    Draw()->AddCircleFilled({kx, cy}, r, hit.held || hit.hovered ? IM_COL32_WHITE : kWhite);
    return changed;
}

bool SwatchDot(const char* id, uint32_t rgb, bool on, float x, float rowY) {
    const float d = K(15), y = std::round(rowY + (K(kRow) - d) / 2);
    const Hit hit = Button(id, x - K(3), y - K(3), d + K(6), d + K(6));
    const ImVec2 c{x + d / 2, y + d / 2};
    Draw()->AddCircleFilled(c, d / 2, Rgb32(rgb));
    if (on) Draw()->AddCircle(c, d / 2 + K(3.5f), kNeon, 0, K(2));
    else if (hit.hovered) Draw()->AddCircle(c, d / 2 + K(3.5f), kQuiet, 0, K(1));
    return hit.clicked;
}

// A key cap in the mono font, its right edge at `right`; returns its left edge.
float Cap(const char* text, float right, float rowY, ImU32 color, ImU32 border = 0) {
    const float w = std::round(TextW(text) + K(14)), h = K(20), x = right - w;
    const float y = std::round(rowY + (K(kRow) - h) / 2);
    Draw()->AddRectFilled({x, y}, {x + w, y + h}, kCtl, K(4));
    if (border) Draw()->AddRect({x, y}, {x + w, y + h}, border, K(4));
    TextMid(x + K(7), y, h, text, color);
    return x;
}

// A text button in quiet gray (× and "+ Add game").
bool QuietButton(const char* id, const char* text, float x, float rowY, float h) {
    const Hit hit = Button(id, x - K(4), rowY, TextW(text) + K(8), h);
    TextMid(x, rowY, h, text, hit.hovered ? kWhite : kQuiet);
    return hit.clicked;
}

}  // namespace

// ---- Window lifetime ----

SettingsDrawer::~SettingsDrawer() { CloseNow(); }

void SettingsDrawer::Open(HINSTANCE instance, Settings& settings, SettingsListener& listener,
                          const SettingsInfo& info, HMONITOR monitor) {
    info_ = info;
    if (hwnd_) {
        if (slide_ == Slide::Out) {
            reopen_ = false;
            StartSlide(Slide::In);
        }
        Raise();
        return;
    }
    // A click on the tray icon while the drawer is open first takes the focus from it (which
    // closes it), then asks to open it: that click means close.
    if (GetTickCount64() - closedByClickAt_ < 400) return;

    s_ = &settings;
    listener_ = &listener;
    inst_ = instance;
    monitor_ = monitor;
    if (!reopen_) page_ = Page::Overlay;
    reopen_ = false;
    capturing_ = -1;
    captureNote_.clear();
    popupOpen_ = closePopup_ = false;
    holdOpen_ = false;
    refitPending_ = false;
    scrollY_ = 0;

    monScale_ = sys::MonitorScale(monitor);
    monitorRect_ = sys::MonitorRect(monitor);
    edge_ = settings.panelEdge;
    const RECT& m = monitorRect_;
    // The window reaches past the screen edge so its outer rounded corners are out of
    // sight, unless another monitor is there.
    const POINT beyond{edge_ == PanelEdge::Left ? m.left - 1 : m.right, (m.top + m.bottom) / 2};
    neighbor_ = MonitorFromPoint(beyond, MONITOR_DEFAULTTONULL) != nullptr;
    zoom_ = FitZoom();
    Place();

    if (!CreatePanel(instance, app::kSettingsClass, std::wstring(app::kAppName) + L" settings", openRect_,
                     monScale_ * zoom_))
        return;
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    animate_ = animations != FALSE;

    listener_->OnPanelMoved();  // the overlay steps aside now
    MoveTo(animate_ ? 0.0f : 1.0f);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    PaintNow();
    if (animate_) StartSlide(Slide::In);
}

void SettingsDrawer::Close() {
    if (!hwnd_ || slide_ == Slide::Out) return;
    if (capturing_ >= 0) EndCapture();
    // Never closed while it draws (the × and the edge switch ask from inside a frame).
    if (!animate_) Later(kLaterClose);
    else StartSlide(Slide::Out);
}

void SettingsDrawer::CloseNow() {
    if (!hwnd_) return;
    if (picker_) {
        TerminateProcess(picker_, 0);  // its dialog belongs to this window
        CloseHandle(picker_);
        picker_ = nullptr;
    }
    if (capturing_ >= 0) EndCapture();
    KillTimer(hwnd_, kSlideTimer);
    slide_ = Slide::None;
    Destroy();
    if (listener_) {
        listener_->OnSettingsClosed();
        listener_->OnPanelMoved();
    }
    if (reopen_ && s_ && listener_) Open(inst_, *s_, *listener_, info_, monitor_);
}

void SettingsDrawer::Refresh(const SettingsInfo& info) {
    info_ = info;
    if (hwnd_) RequestFrames();
}

bool SettingsDrawer::Covers(RECT& r) const {
    if (!hwnd_) return false;
    r = openRect_;
    if (edge_ == PanelEdge::Left) r.left += ext_;
    else r.right -= ext_;
    return true;
}

ImU32 SettingsDrawer::ClearColor() const { return kBg; }

// ---- Size ----

float SettingsDrawer::FitZoom() const {
    const float h = static_cast<float>(monitorRect_.bottom - monitorRect_.top);
    const float need = std::max(need_[0], need_[1]) * monScale_;
    return need > 0 ? std::clamp(h / need, 1.0f, kZoom) : kZoom;
}

void SettingsDrawer::Place() {
    const float scale = monScale_ * zoom_;
    const RECT& m = monitorRect_;
    ext_ = neighbor_ ? 0 : static_cast<int>(std::lround(kCornerOut * scale));
    const int w = static_cast<int>(std::lround(kWidth * scale));
    openRect_ = edge_ == PanelEdge::Left ? RECT{m.left - ext_, m.top, m.left + w, m.bottom}
                                         : RECT{m.right - w, m.top, m.right + ext_, m.bottom};
}

// Changing the zoom resizes the window, so it waits until the frame is drawn (see Build).
void SettingsDrawer::Refit() {
    refitPending_ = false;
    if (!hwnd_) return;
    const float z = FitZoom();
    if (std::fabs(z - zoom_) < 0.02f) return;  // not worth a jump
    zoom_ = z;
    Place();
    SetPanelScale(monScale_ * zoom_);
    SetWindowPos(hwnd_, nullptr, 0, 0, openRect_.right - openRect_.left, openRect_.bottom - openRect_.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (slide_ == Slide::None) MoveTo(1.0f);  // a slide places it on its next step
    if (listener_) listener_->OnPanelMoved();
}

// ---- Sliding ----

void SettingsDrawer::StartSlide(Slide s) {
    // Turning around mid-slide goes back from where it is now.
    float done = 0;
    if (slide_ != Slide::None && slide_ != s) {
        const float t = std::min(1.0f, static_cast<float>(GetTickCount64() - slideStart_) / kSlideMs);
        done = 1.0f - t;
    } else if (slide_ == s) {
        return;
    }
    slide_ = s;
    slideStart_ = GetTickCount64() - static_cast<ULONGLONG>(done * kSlideMs);
    SetTimer(hwnd_, kSlideTimer, 8, nullptr);
    SlideStep();
}

void SettingsDrawer::SlideStep() {
    const float t = std::min(1.0f, static_cast<float>(GetTickCount64() - slideStart_) / kSlideMs);
    const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    if (slide_ == Slide::In) MoveTo(eased);
    else if (slide_ == Slide::Out) MoveTo(1.0f - eased);
    if (t < 1.0f) return;
    KillTimer(hwnd_, kSlideTimer);
    if (slide_ == Slide::Out) {
        CloseNow();
        return;
    }
    slide_ = Slide::None;
}

// Only the window moves: nothing is redrawn while it slides.
void SettingsDrawer::MoveTo(float t) {
    const int w = openRect_.right - openRect_.left, h = openRect_.bottom - openRect_.top;
    const int hidden = static_cast<int>(std::lround((1.0f - t) * w));
    const int x = edge_ == PanelEdge::Left ? openRect_.left - hidden : openRect_.left + hidden;
    SetWindowPos(hwnd_, nullptr, x, openRect_.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (!neighbor_) return;
    // Keep the moving drawer off the monitor next door.
    if (t >= 1.0f) {
        SetWindowRgn(hwnd_, nullptr, TRUE);
        return;
    }
    const int visibleFrom = std::clamp(static_cast<int>(monitorRect_.left - x), 0, w);
    const int visibleTo = std::clamp(static_cast<int>(monitorRect_.right - x), 0, w);
    SetWindowRgn(hwnd_, CreateRectRgn(visibleFrom, 0, visibleTo, h), TRUE);
}

// ---- Messages ----

bool SettingsDrawer::BeforeImGui(UINT msg, WPARAM wp, LPARAM, LRESULT& result) {
    if (capturing_ >= 0) {
        // Typing a new hotkey: the keys go to the capture, not to ImGui.
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            CaptureKey(static_cast<UINT>(wp));
            RequestFrames();
            result = 0;
            return true;
        }
        if (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR || msg == WM_SYSCHAR) {
            result = 0;
            return true;
        }
        return false;
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        if (popupOpen_) closePopup_ = true;
        else Close();
        RequestFrames();
        result = 0;
        return true;
    }
    return false;
}

void SettingsDrawer::OnDeactivate() {
    if (capturing_ >= 0) EndCapture();
    if (holdOpen_ || PickerRunning() || slide_ == Slide::Out) return;
    // A click outside the drawer closes it.
    closedByClickAt_ = GetTickCount64();
    Close();
}

bool SettingsDrawer::OnMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) {
    switch (msg) {
        case WM_TIMER:
            if (wp != kSlideTimer) return false;
            SlideStep();
            result = 0;
            return true;

        case kMsgLater:
            RunLater(wp);
            result = 0;
            return true;

        case WM_COPYDATA:  // the file picker's answer
            if (const std::wstring exe = sys::pickexe::FromCopyData(reinterpret_cast<const COPYDATASTRUCT*>(lp));
                !exe.empty()) {
                AddExcluded(exe);
                RequestFrames();
                result = TRUE;
            } else {
                result = FALSE;
            }
            return true;
    }
    return false;
}

void SettingsDrawer::Later(WPARAM action) { PostMessageW(hwnd_, kMsgLater, action, 0); }

void SettingsDrawer::RunLater(WPARAM action) {
    if (action == kLaterClose) {
        CloseNow();
        return;
    }
    if (action == kLaterRefit) {
        Refit();
        return;
    }
    // Each of these hands the focus to something else (a UAC prompt, a dialog, a browser):
    // the drawer stays open until it gets the focus back.
    holdOpen_ = true;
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
            if (PickerRunning()) break;
            if (picker_) CloseHandle(picker_);
            picker_ = sys::pickexe::StartPicker(hwnd_);
            break;
        case kLaterGetPawnIo:
            if (listener_) listener_->OnGetPawnIo();
            break;
        case kLaterPawnIoSite:
            sys::getpawnio::OpenSite();
            break;
        case kLaterUpdate:
            if (listener_) listener_->OnUpdate();
            break;
        case kLaterReleasePage:
            if (listener_) listener_->OnOpenReleasePage();
            break;
    }
    RequestFrames();
}

bool SettingsDrawer::PickerRunning() const {
    return picker_ && WaitForSingleObject(picker_, 0) == WAIT_TIMEOUT;
}

void SettingsDrawer::AddExcluded(const std::wstring& exe) {
    if (!s_ || exe.empty()) return;
    for (const ExcludedGame& g : s_->excluded)
        if (SameExe(g.exe, exe)) return;
    s_->excluded.push_back({exe, /*hide=*/true, /*noCpuTemp=*/false});
    Edited();
}

// ---- Hotkey capture ----

bool SettingsDrawer::CaptureKey(UINT vk) {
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

void SettingsDrawer::EndCapture() {
    if (capturing_ < 0) return;
    capturing_ = -1;
    captureNote_.clear();
    if (listener_) listener_->OnHotkeyCapture(false);
}

void SettingsDrawer::Edited(bool hotkeys) {
    if (listener_) listener_->OnSettingsEdited(hotkeys);
}

// ---- The UI ----

float SettingsDrawer::Build() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kBg);
    ImGui::Begin("drawer", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    const float ext = static_cast<float>(ext_);
    const bool left = edge_ == PanelEdge::Left;
    // Left drawer: [past the edge][sidebar][page]|inner edge. Right: inner edge|[page][sidebar][past].
    const float railX = left ? ext : W - ext - K(kRailW);
    const float pageX = left ? ext + K(kRailW) : 0;
    const float pageW = W - ext - K(kRailW);
    Rail(railX, H);
    const float innerX = left ? W - K(1) : 0;
    Draw()->AddRectFilled({innerX, 0}, {innerX + K(1), H}, kEdgeLine);

    // The page scrolls only when it is taller than the screen even at zoom 1.
    const Page shown = page_;
    ImGui::PushFont(regular_, kBody);
    const float x = pageX + K(kPad), w = pageW - 2 * K(kPad);
    Draw()->PushClipRect({pageX, 0}, {pageX + pageW, H}, true);
    const float end = (page_ == Page::Overlay ? OverlayPage(x, K(16) - scrollY_, w)
                                              : SettingsPage(x, K(16) - scrollY_, w));
    Draw()->PopClipRect();
    ImGui::PopFont();

    const float contentH = end + scrollY_ + K(16);
    const float maxScroll = std::max(0.0f, contentH - H);
    const ImVec2 mouse = io.MousePos;
    if (maxScroll > 0 && io.MouseWheel != 0 && !ImGui::IsAnyItemHovered() && mouse.x >= pageX &&
        mouse.x < pageX + pageW)
        scrollY_ -= io.MouseWheel * K(kRow + kRowGap) * 2;
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScroll);
    if (maxScroll > 0) {  // a thin bar at the page's inner side shows where it is
        const float barH = std::max(K(24), H * H / contentH);
        const float barY = (H - barH) * scrollY_ / maxScroll;
        const float barX = left ? pageX + pageW - K(5) : pageX + K(2);
        Draw()->AddRectFilled({barX, barY + K(2)}, {barX + K(3), barY + barH - K(2)}, kTrackBg, K(1.5f));
    }

    // Measure the page in logical px; if the zoom has to change, do it after this frame.
    if (page_ == shown) {
        need_[static_cast<int>(shown)] = contentH / scale_;
        if (!refitPending_ && std::fabs(FitZoom() - zoom_) >= 0.02f) {
            refitPending_ = true;
            Later(kLaterRefit);
        }
    }

    ImGui::End();
    return H;
}

void SettingsDrawer::Rail(float x, float h) {
    const bool left = edge_ == PanelEdge::Left;
    const float w = K(kRailW);
    Draw()->AddRectFilled({x, 0}, {x + w, h}, kRailBg);
    const float lineX = left ? x + w - K(1) : x;
    Draw()->AddRectFilled({lineX, 0}, {lineX + K(1), h}, kRailLine);

    // The app icon: a dark tile with a white "i" and the overlay's green ring (res/app.ico).
    const float s = K(kRailLogo) / 64.0f, ix = std::round(x + (w - K(kRailLogo)) / 2), iy = K(16);
    auto P = [&](float gx, float gy) { return ImVec2{ix + gx * s, iy + gy * s}; };
    Draw()->AddRectFilled(P(0, 0), P(64, 64), IM_COL32(0x3A, 0x3A, 0x3A, 255), 14 * s);
    Draw()->AddRectFilled(P(2, 2), P(62, 62), kCtl, 12 * s);
    Draw()->AddRectFilled(P(13, 27), P(21, 51), kWhite, 2 * s);
    Draw()->AddCircleFilled(P(17, 17), 4.5f * s, kWhite);
    Draw()->AddCircle(P(40, 37), 11.5f * s, kNeon, 0, 7 * s);

    auto icon = [&](const char* id, uint32_t glyph, const char* name, Page page, float y) {
        const float b = K(kRailButton), bx = std::round(x + (w - b) / 2);
        const Hit hit = Button(id, bx, y, b, b);
        const bool on = page_ == page;
        if (on) {
            Draw()->AddRectFilled({bx, y}, {bx + b, y + b}, kChip, K(7));
            const float barX = left ? x : x + w - K(2);
            Draw()->AddRectFilled({barX, y + b / 2 - K(8)}, {barX + K(2), y + b / 2 + K(8)}, kNeon, K(1));
        }
        const ImU32 c = on ? kNeon : hit.hovered ? kLabel : kQuiet;
        if (icons_) {
            ImGui::PushFont(icons_, kRailIcon);
            const std::string g = Glyph(glyph);
            const ImVec2 t = ImGui::CalcTextSize(g.c_str());
            Text(std::round(bx + (b - t.x) / 2), std::round(y + (b - t.y) / 2), g.c_str(), c);
            ImGui::PopFont();
        } else {
            ImGui::PushFont(regular_, kBody);
            TextMid(bx + K(9), y, b, name[0] == 'O' ? "O" : "S", c);
            ImGui::PopFont();
        }
        if (hit.hovered) {
            ImGui::PushFont(regular_, 11.5f);
            ImGui::SetTooltip("%s", name);
            ImGui::PopFont();
        }
        if (hit.clicked && !on) {
            if (capturing_ >= 0) EndCapture();
            page_ = page;
            scrollY_ = 0;
        }
    };
    icon("page.overlay", kIconOverlay, "Overlay", Page::Overlay, K(16 + kRailLogo + 12));
    icon("page.settings", kIconSettings, "Settings", Page::Settings, h - K(14 + kRailButton));
    // An update waits on the settings page: a small green dot on its icon.
    if (info_.update == UpdateGet::Available || info_.update == UpdateGet::Failed) {
        const float b = K(kRailButton), bx = std::round(x + (w - b) / 2), by = h - K(14 + kRailButton);
        Draw()->AddCircleFilled({bx + b - K(7), by + K(7)}, K(3.5f), info_.update == UpdateGet::Failed ? kAmber : kNeon);
    }
}

// The page name, one status line, and the × on the right.
float SettingsDrawer::Header(float x, float y, float w, const char* title, const std::string& status,
                             bool live) {
    ImGui::PushFont(mono_, 13.5f);
    Text(x, y, title, kWhite);
    ImGui::PopFont();
    ImGui::PushFont(mono_, 11);
    const float sy = y + K(19);
    float sx = x;
    if (live) {
        Text(sx, sy, "\xE2\x97\x8F", kNeon);  // ●
        sx += TextW("\xE2\x97\x8F ");
    }
    Text(sx, sy, status.c_str(), kQuiet);
    ImGui::PopFont();
    ImGui::PushFont(regular_, 16);
    if (QuietButton("close", "\xC3\x97", x + w - TextW("\xC3\x97"), y - K(4), K(24))) Close();
    ImGui::PopFont();
    return sy + LineH(11);
}

// Only while a stat that needs admin rights is shown and can't be read (FPS, CPU temp).
float SettingsDrawer::AdminNotice(float x, float y, float w) {
    if (!info_.fpsNeedsAdmin && !info_.tempNeedsAdmin) return y;
    y += K(16);
    const float pad = K(12), top = y;
    const char* lead = !info_.tempNeedsAdmin ? "FPS needs administrator rights."
                       : !info_.fpsNeedsAdmin ? "CPU temp needs administrator rights."
                                              : "FPS and CPU temp need admin rights.";
    float cy = y + pad;
    const float lines = (info_.autostart == Autostart::Off ? 2 : 1) * LineH(kBody) + K(8) + K(26);
    Draw()->AddRectFilled({x - K(6), top}, {x + w + K(6), top + pad * 2 + lines}, kAmberBg, K(6));
    Text(x + K(4), cy, lead, kAmber);
    cy += LineH(kBody);
    if (info_.autostart == Autostart::Off) {
        Text(x + K(4), cy, "Start with Windows fixes this for good.", kLabel);
        cy += LineH(kBody);
    }
    cy += K(8);
    if (OutlineButton("Restart as admin", x + K(4), cy)) Later(kLaterRestartAdmin);
    return top + pad * 2 + lines;
}

float SettingsDrawer::Section(float x, float y, const char* name) {
    y += K(22);
    ImGui::PushFont(mono_, kMonoSmall);
    Text(x, y, name, kQuiet);
    ImGui::PopFont();
    return y + LineH(kMonoSmall) + K(8);
}

float SettingsDrawer::OverlayPage(float x, float y, float w) {
    Settings& s = *s_;
    const float right = x + w, cx = x + K(kLabelW), row = K(kRow) + K(kRowGap);
    const float sliderR = right - K(kValueW) - K(10);
    char buf[32];
    auto label = [&](const char* t, float ry) { TextMid(x, ry, K(kRow), t, kLabel); };
    auto value = [&](const char* t, float ry) {
        ImGui::PushFont(mono_, kMonoSmall);
        TextRight(right, ry, K(kRow), t, kWhite);
        ImGui::PopFont();
    };

    std::string status = info_.game.empty() ? "No game" : Utf8(info_.game);
    if (info_.elevated) status += " \xC2\xB7 admin";
    y = Header(x, y, w, "overlay", status, !info_.game.empty());
    y = AdminNotice(x, y, w);

    // show
    y = Section(x, y, "show");
    label("Layout", y);
    const char* layouts[] = {"Block", "Bar"};
    if (const int i = Seg("layout", layouts, 2, static_cast<int>(s.layout), cx, y); i >= 0 &&
        i != static_cast<int>(s.layout)) {
        s.layout = static_cast<Layout>(i);
        Edited();
    }
    y += row;
    label("Preset", y);
    int preset = -1;
    for (int i = 0; i < 3; ++i)
        if (s.stats == kPresets[i]) preset = i;
    if (const int i = Seg("preset", kPresetNames, 3, preset, cx, y); i >= 0 && i != preset) {
        s.stats = kPresets[i];
        Edited();
    }
    y += row;

    // The stats as lit chips: four equal columns from the control column to the right
    // edge, like every other row.
    const float chipGap = K(4);
    const float colW = std::floor((right - cx - 3 * chipGap) / 4);
    const float chipH = K(24);
    const bool tempUnreadable = info_.cpuTemp != CpuTemp::Ok && info_.cpuTemp != CpuTemp::Excluded;
    y += K(1);
    for (const StatGroup& g : kGroups) {
        ImGui::PushFont(mono_, kMonoSmall);
        TextMid(x, y, chipH, g.name, Rgb32(g.color));
        ImGui::PopFont();
        float chipX = cx;
        for (int i = 0; i < 4; ++i) {
            const bool dim = g.bits[i] == st::CpuTemp && tempUnreadable;
            ImGui::PushID(static_cast<int>(g.bits[i]));
            if (Chip("stat", g.labels[i], s.Has(g.bits[i]), Rgb32(g.color), chipX, y, colW, dim)) {
                s.stats ^= g.bits[i];
                Edited();
            }
            if (dim && ImGui::IsItemHovered()) {
                ImGui::PushFont(regular_, 11.5f);
                ImGui::SetTooltip("CPU temp can't be read right now. Settings says why.");
                ImGui::PopFont();
            }
            ImGui::PopID();
            chipX += colW + chipGap;
        }
        y += chipH + K(5);
    }
    y -= K(5);

    // look
    y = Section(x, y, "look");
    label("Text size", y);
    if (Slider("size", s.textPx, kTextPxMin, kTextPxMax, 1, cx, y, sliderR - cx)) Edited();
    snprintf(buf, sizeof(buf), "%d px", s.textPx);
    value(buf, y);
    y += row;

    label("Values", y);
    for (int i = 0; i < kValueColorCount; ++i) {
        ImGui::PushID(i);
        if (SwatchDot("swatch", kValueColors[i].rgb, s.valueColor == i, cx + K(2) + i * K(27), y) &&
            s.valueColor != i) {
            s.valueColor = i;
            Edited();
        }
        ImGui::PopID();
    }
    y += row;

    label("Effect", y);
    const char* effects[] = {"Shadow", "Outline"};
    if (const int i = Seg("effect", effects, 2, static_cast<int>(s.effect), cx, y); i >= 0 &&
        i != static_cast<int>(s.effect)) {
        s.effect = static_cast<Effect>(i);
        Edited();
    }
    {
        // Strength, a number dragged left or right (each effect remembers its own).
        ImGui::PushFont(mono_, kMonoSmall);
        snprintf(buf, sizeof(buf), "%d%%", s.Strength());
        const float tw = TextW(buf), bx = right - tw - K(6);
        const Hit hit = Button("strength", bx, y + K(3), tw + K(6), K(kRow) - K(6));
        if (hit.hovered || hit.held) {
            Draw()->AddRectFilled({bx - K(2), y + K(3)}, {right + K(2), y + K(kRow) - K(3)}, kWash, K(4));
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            ImGui::SetTooltip("Drag to change");
        }
        int v = s.Strength();
        if (hit.held) {
            dragRest_ += ImGui::GetIO().MouseDelta.x / K(2);  // one step per 2 px
            const int steps = static_cast<int>(dragRest_);
            dragRest_ -= static_cast<float>(steps);
            v += steps;
        } else {
            dragRest_ = 0;
            if (hit.hovered && ImGui::GetIO().MouseWheel != 0) v += ImGui::GetIO().MouseWheel > 0 ? 5 : -5;
        }
        v = std::clamp(v, 0, 100);
        if (v != s.Strength()) {
            s.Strength() = v;
            Edited();
        }
        TextRight(right, y, K(kRow), buf, kWhite);
        ImGui::PopFont();
    }
    y += row;

    label("Background", y);
    if (Slider("background", s.background, 0, 100, 1, cx, y, sliderR - cx)) Edited();
    snprintf(buf, sizeof(buf), "%d%%", s.background);
    value(buf, y);
    y += row;

    // position
    y = Section(x, y, "position");
    const float mw = K(132), mh = K(74);
    TextMid(x, y, K(kRow), "Corner", kLabel);
    Draw()->AddRectFilled({cx, y}, {cx + mw, y + mh}, kCtl, K(5));
    for (int i = 0; i < 8; ++i) {
        const Spot& sp = kSpots[i];
        const float sx = cx + K(sp.x), sy = y + K(sp.y), sw = K(22), sh = K(11);
        ImGui::PushID(i);
        const Hit hit = Button("spot", sx - K(2), sy - K(2), sw + K(4), sh + K(4));
        ImGui::PopID();
        const bool on = s.corner == sp.corner;
        Draw()->AddRectFilled({sx, sy}, {sx + sw, sy + sh}, on ? kNeon : hit.hovered ? kSpotHover : kSpot, K(2));
        if (hit.clicked && !on) {
            s.corner = sp.corner;
            Edited();
        }
    }
    y += mh + K(kRowGap);

    label("Monitor", y);
    {
        // Game, then 1, 2, ... (and the saved one if it isn't connected now).
        const int count = std::max(info_.monitorCount, s.monitor + 1);
        std::vector<std::string> names{"Game"};
        for (int m = 0; m < count && m < 8; ++m) names.push_back(std::to_string(m + 1));
        std::vector<const char*> ptrs;
        for (const std::string& n : names) ptrs.push_back(n.c_str());
        const int selected = s.monitor == kMonitorGame ? 0 : s.monitor + 1;
        if (const int i = Seg("monitor", ptrs.data(), static_cast<int>(ptrs.size()), selected, cx, y);
            i >= 0 && i != selected) {
            s.monitor = i == 0 ? kMonitorGame : i - 1;
            Edited();
        }
        if (ImGui::IsMouseHoveringRect({cx, y}, {right, y + K(kRow)})) {
            ImGui::PushFont(regular_, 11.5f);
            ImGui::SetTooltip("Game: the monitor the game is on. 1 is the primary monitor.");
            ImGui::PopFont();
        }
    }
    y += row;

    label("Edge", y);
    if (Slider("edge", s.edgePx, 0, kEdgePxMax, 1, cx, y, sliderR - cx)) Edited();
    snprintf(buf, sizeof(buf), "%d px", s.edgePx);
    value(buf, y);
    y += row;
    return y;
}

float SettingsDrawer::SettingsPage(float x, float y, float w) {
    Settings& s = *s_;
    const float right = x + w, row = K(kRow) + K(kRowGap);
    std::string status = "ideOverlay " + std::string(app::kVersionA);
    if (info_.elevated) status += " \xC2\xB7 admin";
    y = Header(x, y, w, "settings", status, false);
    y = AdminNotice(x, y, w);

    // program
    y = Section(x, y, "program");
    {
        const bool on = info_.autostart != Autostart::Off;
        TextMid(x, y, K(kRow), "Start with Windows", kWhite);
        if (Toggle("autostart", on, right, y)) Later(on ? kLaterStartOff : kLaterStartOn);
        if (ImGui::IsMouseHoveringRect({x, y}, {right, y + K(kRow)})) {
            ImGui::PushFont(regular_, 11.5f);
            ImGui::SetTooltip("%s", on ? "Starts as admin when you log in"
                                    : info_.elevated ? "Starts as admin when you log in, with no prompt"
                                                     : "Asks for admin once, then restarts with FPS on");
            ImGui::PopFont();
        }
        y += row;
        if (info_.autostart == Autostart::OtherPath || info_.autostart == Autostart::Unknown) {
            ImGui::PushFont(regular_, 11.5f);
            if (info_.autostart == Autostart::Unknown) {
                TextMid(x, y - K(kRowGap), K(18), "Set up, but its details couldn't be read", kQuiet);
                y += K(18);
            } else {
                // The task starts a copy somewhere else (this one was moved or rebuilt elsewhere).
                const std::string note = "Set up for a copy at " + Utf8(info_.autostartPath);
                const float fixW = TextW("Fix") + K(20);
                Draw()->PushClipRect({x, y}, {right - fixW - K(10), y + K(26)}, true);
                TextMid(x, y, K(26), note.c_str(), kAmber);
                Draw()->PopClipRect();
                if (ImGui::IsMouseHoveringRect({x, y}, {right - fixW - K(10), y + K(26)}))
                    ImGui::SetTooltip("%s", note.c_str());
                if (OutlineButton("Fix", right - fixW, y)) Later(kLaterStartOn);
                y += K(26) + K(kRowGap);
            }
            ImGui::PopFont();
        }
    }
    TextMid(x, y, K(kRow), "Summary after a game", kWhite);
    if (Toggle("summary", s.sessionSummary, right, y)) {
        s.sessionSummary = !s.sessionSummary;
        Edited();
    }
    if (ImGui::IsMouseHoveringRect({x, y}, {right, y + K(kRow)})) {
        ImGui::PushFont(regular_, 11.5f);
        ImGui::SetTooltip("When a game you played for 2 minutes or more closes");
        ImGui::PopFont();
    }
    y += row;
    TextMid(x, y, K(kRow), "Other monitor if exclusive fullscreen", kWhite);
    if (Toggle("exclusive", s.otherMonitorIfExclusive, right, y)) {
        s.otherMonitorIfExclusive = !s.otherMonitorIfExclusive;
        Edited();
    }
    y += row;
    TextMid(x, y, K(kRow), "Panel slides from", kWhite);
    {
        const char* edges[] = {"Left", "Right"};
        float segW = K(2);
        for (const char* e : edges) segW += std::round(TextW(e) + 2 * K(11)) + K(2);
        const int cur = static_cast<int>(s.panelEdge);
        if (const int i = Seg("panel", edges, 2, cur, right - segW, y); i >= 0 && i != cur) {
            s.panelEdge = static_cast<PanelEdge>(i);
            Edited();
            reopen_ = true;  // slide out, then in on the new side
            Close();
        }
    }
    y += row;
    TextMid(x, y, K(kRow), "Check for updates", kWhite);
    if (Toggle("updates", s.checkUpdates, right, y)) {
        s.checkUpdates = !s.checkUpdates;
        Edited();
    }
    if (ImGui::IsMouseHoveringRect({x, y}, {right, y + K(kRow)})) {
        ImGui::PushFont(regular_, 11.5f);
        ImGui::SetTooltip("Asks GitHub for a newer release once a day. Nothing else is sent.");
        ImGui::PopFont();
    }
    y += row;
    y = UpdateRows(x, y, w);
    y = CpuTempRows(x, y, w);

    // hotkeys
    y = Section(x, y, "hotkeys");
    y = HotkeyRows(x, y, w);

    // excluded games
    y = Section(x, y, "excluded games");
    return ExcludedRows(x, y, w);
}

// Below "Check for updates", while there is an update: what it is and what to do.
float SettingsDrawer::UpdateRows(float x, float y, float w) {
    if (info_.update == UpdateGet::None) return y;
    const float right = x + w, h = K(26), top = y - K(kRowGap);
    const std::string& v = info_.updateVersion;
    std::string text;
    ImU32 color = kNeon;
    const char* button = nullptr;
    WPARAM action = 0;
    switch (info_.update) {
        case UpdateGet::None: break;
        case UpdateGet::Available:
            text = v + " is available";
            button = info_.installed ? "Update" : "Download";
            action = info_.installed ? kLaterUpdate : kLaterReleasePage;
            break;
        case UpdateGet::Downloading:
            text = "Downloading " + v + "\xE2\x80\xA6 " + std::to_string(info_.updatePercent) + "%";
            color = kLabel;
            break;
        case UpdateGet::Installing:
            text = "Installing " + v + "\xE2\x80\xA6";
            color = kLabel;
            break;
        case UpdateGet::Failed:
            text = "Couldn't update to " + v + ".";
            color = kAmber;
            button = "Open the release page";
            action = kLaterReleasePage;
            break;
    }
    ImGui::PushFont(regular_, 11.5f);
    TextMid(x, top, h, text.c_str(), color);
    float buttonX = right;
    if (button) {
        buttonX = right - std::round(TextW(button) + K(20));
        if (OutlineButton(button, buttonX, top)) Later(action);
    } else if (info_.update == UpdateGet::Downloading) {
        const float bw = K(90), by = std::round(top + h / 2 - K(1.5f));
        const float fill = bw * static_cast<float>(std::clamp(info_.updatePercent, 0, 100)) / 100.0f;
        Draw()->AddRectFilled({right - bw, by}, {right, by + K(3)}, kTrackBg, K(1.5f));
        Draw()->AddRectFilled({right - bw, by}, {right - bw + fill, by + K(3)}, kNeon, K(1.5f));
    }
    if (info_.update == UpdateGet::Available) {
        // "What's new", the release notes on GitHub, beside the button.
        const char* notes = "What's new";
        const float nx = buttonX - K(12) - TextW(notes);
        if (QuietButton("notes", notes, nx, top, h)) Later(kLaterReleasePage);
    }
    ImGui::PopFont();
    return y + h;
}

// CPU temp: a short state on the right, and below it what to do when there is something.
float SettingsDrawer::CpuTempRows(float x, float y, float w) {
    const float right = x + w, row = K(kRow) + K(kRowGap);
    const char* state = "";
    ImU32 color = kLabel;
    bool dot = false;
    const char* note = nullptr;
    ImU32 noteColor = kQuiet;
    const char* button = nullptr;
    WPARAM action = 0;
    std::string owned, ownedNote;
    switch (info_.cpuTemp) {
        case CpuTemp::Ok: state = "PawnIO ready"; dot = true; break;
        case CpuTemp::NeedsAdmin: state = "needs admin rights"; color = kAmber; break;
        case CpuTemp::Unsupported: state = "not supported on this CPU"; color = kQuiet; break;
        case CpuTemp::Excluded:
            owned = "off while " + Utf8(info_.tempExcludedBy) + " runs";
            state = owned.c_str();
            color = kQuiet;
            break;
        case CpuTemp::NotRunning:
            state = "restart needed";
            color = kAmber;
            note = "Restart Windows to finish installing PawnIO.";
            noteColor = kAmber;
            break;
        case CpuTemp::Failed:
            state = "couldn't read";
            color = kAmber;
            note = "PawnIO is installed but couldn't read this CPU.";
            noteColor = kAmber;
            break;
        case CpuTemp::NotInstalled:
            state = "needs PawnIO";
            switch (info_.pawnIo) {
                case PawnIoGet::Idle:
                    note = "PawnIO is a free driver.";
                    button = "Install PawnIO";
                    action = kLaterGetPawnIo;
                    break;
                case PawnIoGet::Downloading:
                    ownedNote = "Downloading PawnIO\xE2\x80\xA6 " + std::to_string(info_.pawnIoPercent) + "%";
                    note = ownedNote.c_str();
                    break;
                case PawnIoGet::Installing:
                    note = "Finish in the PawnIO installer.";
                    break;
                case PawnIoGet::Failed:
                    note = "Couldn't download PawnIO.";
                    noteColor = kAmber;
                    button = "Open pawnio.eu";
                    action = kLaterPawnIoSite;
                    break;
            }
            break;
    }
    TextMid(x, y, K(kRow), "CPU temp", kWhite);
    ImGui::PushFont(mono_, kMonoSmall);
    const float sw = TextW(state);
    TextRight(right, y, K(kRow), state, color);
    if (dot) TextRight(right - sw - K(6), y, K(kRow), "\xE2\x97\x8F", kNeon);
    ImGui::PopFont();
    y += row;
    if (!note) return y;

    const float h = K(26);
    ImGui::PushFont(regular_, 11.5f);
    TextMid(x, y - K(kRowGap), h, note, noteColor);
    if (button) {
        const float bw = std::round(TextW(button) + K(20));
        if (OutlineButton(button, right - bw, y - K(kRowGap))) Later(action);
    } else if (info_.cpuTemp == CpuTemp::NotInstalled && info_.pawnIo == PawnIoGet::Downloading) {
        const float bw = K(90), by = std::round(y - K(kRowGap) + h / 2 - K(1.5f));
        const float fill = bw * static_cast<float>(std::clamp(info_.pawnIoPercent, 0, 100)) / 100.0f;
        Draw()->AddRectFilled({right - bw, by}, {right, by + K(3)}, kTrackBg, K(1.5f));
        Draw()->AddRectFilled({right - bw, by}, {right - bw + fill, by + K(3)}, kNeon, K(1.5f));
    }
    ImGui::PopFont();
    return y + h;
}

float SettingsDrawer::HotkeyRows(float x, float y, float w) {
    const float right = x + w, row = K(kRow) + K(kRowGap);
    for (int a = 0; a < kActionCount; ++a) {
        const Hotkey& hk = s_->hotkeys[a];
        TextMid(x, y, K(kRow), kActionNames[a], kWhite);
        ImGui::PushFont(mono_, 11);
        const bool capturing = capturing_ == a;
        const bool taken = !capturing && hk.vk && !info_.hotkeyOk[a];
        const std::string text = capturing ? "Press keys\xE2\x80\xA6" : HotkeyText(hk);
        const float capX = Cap(text.c_str(), right, y, capturing ? kNeon : taken ? kWarn : kWhite,
                               capturing ? kNeon : 0);
        ImGui::PopFont();
        ImGui::PushID(a);
        const Hit hit = Button("hotkey", capX, y, right - capX, K(kRow));
        ImGui::PopID();
        if (hit.hovered && !capturing) {
            ImGui::PushFont(regular_, 11.5f);
            ImGui::SetTooltip("%s", taken ? "In use by another app. Click to change it."
                                          : "Click to change");
            ImGui::PopFont();
        }
        if (hit.clicked) {
            if (capturing) {
                EndCapture();
            } else {
                if (capturing_ < 0 && listener_) listener_->OnHotkeyCapture(true);
                capturing_ = a;
                captureNote_.clear();
            }
        }
        y += row;
    }
    if (capturing_ >= 0) {
        ImGui::PushFont(regular_, 11.5f);
        if (!captureNote_.empty()) Text(x, y - K(2), captureNote_.c_str(), kWarn);
        else Text(x, y - K(2), "Esc cancels \xC2\xB7 Backspace clears", kQuiet);
        ImGui::PopFont();
        y += LineH(11.5f);
    }
    return y;
}

float SettingsDrawer::ExcludedRows(float x, float y, float w) {
    Settings& s = *s_;
    const float right = x + w, row = K(kRow) + K(kRowGap);
    int remove = -1;
    const float hideW = ChipW("Hide"), tempW = ChipW("No CPU temp"), xW = K(14);
    for (size_t i = 0; i < s.excluded.size(); ++i) {
        ExcludedGame& g = s.excluded[i];
        ImGui::PushID(static_cast<int>(i));
        const float xX = right - xW, tempX = xX - K(6) - tempW, hideX = tempX - K(4) - hideW;
        const float chipY = y + (K(kRow) - K(24)) / 2;
        ImGui::PushFont(mono_, 12);
        Draw()->PushClipRect({x, y}, {hideX - K(8), y + K(kRow)}, true);
        TextMid(x, y, K(kRow), Utf8(g.exe).c_str(), kWhite);
        Draw()->PopClipRect();
        ImGui::PopFont();
        if (Chip("hide", "Hide", g.hide, kNeon, hideX, chipY, hideW)) {
            g.hide = !g.hide;
            Edited();
        }
        if (Chip("notemp", "No CPU temp", g.noCpuTemp, Rgb32(kLabelCpu), tempX, chipY, tempW)) {
            g.noCpuTemp = !g.noCpuTemp;
            Edited();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::PushFont(regular_, 11.5f);
            ImGui::SetTooltip("Stops reading CPU temperature while this game runs.\n"
                              "PawnIO itself stays installed and loaded by Windows.");
            ImGui::PopFont();
        }
        ImGui::PushFont(regular_, 15);
        if (QuietButton("remove", "\xC3\x97", xX + K(2), y, K(kRow))) remove = static_cast<int>(i);
        ImGui::PopFont();
        ImGui::PopID();
        y += row;
    }
    if (remove >= 0) {
        s.excluded.erase(s.excluded.begin() + remove);
        Edited();
    }

    const float addY = y;
    if (QuietButton("add", "+ Add game", x, y, K(kRow))) ImGui::OpenPopup("addgame");
    if (s.excluded.empty()) {
        ImGui::PushFont(regular_, 11.5f);
        TextMid(x + TextW("+ Add game") + K(30), y, K(kRow), "For anti-cheat that objects", kQuiet);
        ImGui::PopFont();
    }
    y += row;

    // The Add game menu: games measured this session, then Browse.
    ImGui::SetNextWindowPos({x - K(4), addY + K(kRow)}, ImGuiCond_Always, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, K(4)});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, K(6));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, kChip);
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 23));
    popupOpen_ = false;
    if (ImGui::BeginPopup("addgame")) {
        popupOpen_ = true;
        if (closePopup_) ImGui::CloseCurrentPopup();
        const float itemW = w + K(8), itemH = K(28);
        auto item = [&](const char* label, const char* note, bool mono) {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::PushID(label);
            const bool clicked = ImGui::InvisibleButton("##item", {itemW, itemH});
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hovered) Draw()->AddRectFilled(at, {at.x + itemW, at.y + itemH}, kWash);
            ImGui::PushFont(mono ? mono_ : regular_, mono ? 12 : kBody);
            TextMid(at.x + K(12), at.y, itemH, label, kWhite);
            const float lw = TextW(label);
            ImGui::PopFont();
            if (note) TextMid(at.x + K(12) + lw + K(8), at.y, itemH, note, kNeon);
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
                ImGui::Dummy({itemW, K(24)});
                ImGui::PushFont(mono_, kMonoSmall);
                TextMid(at.x + K(12), at.y, K(24), "recent games", kQuiet);
                ImGui::PopFont();
                anyRecent = true;
            }
            ImGui::PushID(id);
            if (item(Utf8(r.exe).c_str(), r.running ? "\xE2\x97\x8F" : nullptr, true)) {
                AddExcluded(r.exe);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopID();
        }
        if (anyRecent) {
            ImGui::Dummy({itemW, K(4)});
            const ImVec2 at = ImGui::GetCursorScreenPos();
            Draw()->AddLine({at.x, at.y}, {at.x + itemW, at.y}, IM_COL32(255, 255, 255, 23));
            ImGui::Dummy({itemW, K(4)});
        }
        if (item("Browse for an .exe\xE2\x80\xA6", nullptr, false)) {
            Later(kLaterBrowse);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    closePopup_ = false;
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    return y;
}

}  // namespace settings
