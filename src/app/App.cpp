#include "app/App.h"

#include <objbase.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/AppInfo.h"
#include "overlay/Layout.h"
#include "sys/Monitors.h"

namespace app {
namespace {

namespace st = settings::stat;

constexpr UINT_PTR kTickTimer = 1;   // stats, topmost check
constexpr UINT kTickMs = 250;
constexpr UINT_PTR kFrameTimer = 2;  // frame-time graph, only while it's shown
constexpr UINT kFrameMs = 33;

enum HotkeyId : int { kHotkeyShowHide = 1, kHotkeySwitchLayout = 2, kHotkeyLock = 3 };

// Tray menu command ranges. The tray menu is a stand-in until the settings window (M4).
enum MenuId : UINT {
    kMenuExit = 1001,
    kMenuShowHide = 1002,
    kMenuLock = 1003,
    kMenuLayout = 1100,     // + Layout
    kMenuPreset = 1200,     // + 0..2
    kMenuStat = 1220,       // + bit index
    kMenuSize = 1300,       // + px
    kMenuColor = 1400,      // + index
    kMenuEffect = 1500,     // + Effect
    kMenuStrength = 1510,   // + index into kStrengths
    kMenuBackground = 1600, // + index into kBackgrounds
    kMenuCorner = 1700,     // + Corner
    kMenuEdge = 1710,       // + index into kEdges
    kMenuMonitor = 1720,    // + monitor index
};

constexpr int kSizes[] = {9, 10, 11, 12, 14, 16, 18, 20, 24, 28};
constexpr int kStrengths[] = {0, 25, 50, 70, 85, 100};
constexpr int kBackgrounds[] = {0, 25, 50, 62, 75, 100};
constexpr int kEdges[] = {0, 8, 16, 32, 64};
constexpr uint32_t kPresets[] = {settings::kPresetFpsOnly, settings::kPresetEssentials,
                                 settings::kPresetAll};
constexpr const wchar_t* kPresetNames[] = {L"FPS only", L"Essentials", L"All"};
constexpr const wchar_t* kStatNames[st::Count] = {
    L"FPS",       L"Frame time",          L"1% / 0.1% lows", L"Frame-time graph",
    L"GPU usage", L"GPU temperature",     L"VRAM",           L"GPU clock",
    L"CPU usage", L"CPU temperature",     L"Per-core bars",  L"RAM"};
constexpr const wchar_t* kCornerNames[] = {L"Top-left", L"Top-right", L"Bottom-left",
                                           L"Bottom-right"};

double NowMs() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

void Item(HMENU menu, UINT id, const std::wstring& text, bool checked) {
    AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : MF_UNCHECKED), id, text.c_str());
}
void Separator(HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); }
HMENU Submenu(HMENU parent, const wchar_t* text) {
    HMENU sub = CreatePopupMenu();
    AppendMenuW(parent, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), text);
    return sub;
}

App* g_app = nullptr;  // for the WinEvent hook, which has no user-data pointer

}  // namespace

App::~App() {
    frames_.Stop();  // stops our ETW session so none is left behind
    sensors_.Stop();
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    if (controller_) {
        UnregisterHotKey(controller_, kHotkeyShowHide);
        UnregisterHotKey(controller_, kHotkeySwitchLayout);
        UnregisterHotKey(controller_, kHotkeyLock);
    }
    tray_.Remove();
    overlay_.Destroy();
    if (controller_) DestroyWindow(controller_);
    if (comInitialized_) CoUninitialize();
    if (frameLog_) fclose(frameLog_);
    g_app = nullptr;
}

bool App::Init(HINSTANCE instance) {
    instance_ = instance;
    g_app = this;
    profile_.enabled = GetEnvironmentVariableW(L"IDEOVERLAY_PROFILE", nullptr, 0) > 0;
    wchar_t logPath[MAX_PATH];
    if (GetEnvironmentVariableW(L"IDEOVERLAY_FRAMELOG", logPath, MAX_PATH) > 0)
        _wfopen_s(&frameLog_, logPath, L"w");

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
    monitors_ = sys::EnumerateMonitors();

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    tray_.Add(controller_, WM_APP_TRAY, LoadIconW(nullptr, IDI_APPLICATION), kAppName);

    // PLAN.md default hotkeys. If another app already owns one, it simply won't fire.
    RegisterHotKey(controller_, kHotkeyShowHide, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'O');
    RegisterHotKey(controller_, kHotkeySwitchLayout, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'L');
    RegisterHotKey(controller_, kHotkeyLock, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'P');

    // Re-assert topmost as soon as any window takes the foreground.
    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      &App::OnWinEvent, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    sensors_.SetWanted(settings_.visible ? settings_.stats : 0);
    sensors_.Start(controller_, WM_APP_SENSORS);
    frames_.SetWanted(WantFrames(), settings_.visible && settings_.Has(st::Graph) && settings_.stats != st::Fps);
    frames_.Start(kEtwSessionName);

    Redraw(true);
    SetTimer(controller_, kTickTimer, kTickMs, nullptr);
    UpdateTimers();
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
            else if (wp == kFrameTimer) {
                PullFrames();
                Redraw(false);
            }
            return 0;

        case WM_HOTKEY:
            OnHotkey(static_cast<int>(wp));
            return 0;

        case WM_APP_TRAY:
            OnTrayEvent(wp, lp);
            return 0;

        case WM_APP_SECOND_INSTANCE:
            // M4: open the settings window. For now just make sure we're visible.
            overlay_.ReassertTopmost(true);
            return 0;

        case WM_DISPLAYCHANGE:
            monitors_ = sys::EnumerateMonitors();
            Redraw(true);
            return 0;

        case WM_APP_REDRAW:
            Redraw(true);
            return 0;

        case WM_APP_SENSORS:
            OnSensors();
            return 0;

        case WM_APP_COMMAND:
            if (wp != kMenuExit) OnMenuCommand(static_cast<UINT>(wp));
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTickTimer);
            KillTimer(hwnd, kFrameTimer);
            controller_ = nullptr;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void App::OnTrayEvent(WPARAM wp, LPARAM lp) {
    // NOTIFYICON_VERSION_4: LOWORD(lp) is the event, wp holds the anchor point.
    const UINT event = LOWORD(lp);
    if (event == WM_CONTEXTMENU || event == WM_RBUTTONUP) {
        ShowTrayMenu(POINT{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
    }
}

void App::ShowTrayMenu(POINT pt) {
    const settings::Settings& s = settings_;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"ideOverlay (test menu)");
    Separator(menu);
    Item(menu, kMenuShowHide, L"Show overlay\tCtrl+Shift+O", s.visible);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, FrameStatusText().c_str());
    Item(menu, kMenuLock, L"Lock to this game\tCtrl+Shift+P", frameInfo_.locked);

    HMENU layout = Submenu(menu, L"Layout");
    Item(layout, kMenuLayout + static_cast<UINT>(settings::Layout::Block), L"Block",
         s.layout == settings::Layout::Block);
    Item(layout, kMenuLayout + static_cast<UINT>(settings::Layout::Bar),
         L"Bar\tCtrl+Shift+L", s.layout == settings::Layout::Bar);

    HMENU stats = Submenu(menu, L"Stats");
    for (UINT i = 0; i < 3; ++i) Item(stats, kMenuPreset + i, kPresetNames[i], s.stats == kPresets[i]);
    Separator(stats);
    for (UINT i = 0; i < st::Count; ++i)
        Item(stats, kMenuStat + i, kStatNames[i], (s.stats & (1u << i)) != 0);

    HMENU size = Submenu(menu, L"Text size");
    for (int px : kSizes) {
        Item(size, kMenuSize + px,
             std::to_wstring(px) + L" px" + (px == settings::kTextPxDefault ? L" (default)" : L""),
             s.textPx == px);
    }

    HMENU color = Submenu(menu, L"Value color");
    for (int i = 0; i < settings::kValueColorCount; ++i)
        Item(color, kMenuColor + i, settings::kValueColors[i].name, s.valueColor == i);

    HMENU effect = Submenu(menu, L"Text effect");
    Item(effect, kMenuEffect + static_cast<UINT>(settings::Effect::Shadow), L"Drop shadow",
         s.effect == settings::Effect::Shadow);
    Item(effect, kMenuEffect + static_cast<UINT>(settings::Effect::Outline), L"Outline",
         s.effect == settings::Effect::Outline);
    Separator(effect);
    AppendMenuW(effect, MF_STRING | MF_GRAYED, 0,
                s.effect == settings::Effect::Shadow ? L"Shadow strength" : L"Outline strength");
    for (UINT i = 0; i < std::size(kStrengths); ++i)
        Item(effect, kMenuStrength + i, std::to_wstring(kStrengths[i]) + L"%",
             s.Strength() == kStrengths[i]);

    HMENU bg = Submenu(menu, L"Background");
    for (UINT i = 0; i < std::size(kBackgrounds); ++i)
        Item(bg, kMenuBackground + i, std::to_wstring(kBackgrounds[i]) + L"%",
             s.background == kBackgrounds[i]);

    HMENU pos = Submenu(menu, L"Position");
    for (UINT i = 0; i < 4; ++i)
        Item(pos, kMenuCorner + i, kCornerNames[i], static_cast<UINT>(s.corner) == i);
    Separator(pos);
    for (UINT i = 0; i < std::size(kEdges); ++i)
        Item(pos, kMenuEdge + i, L"Edge " + std::to_wstring(kEdges[i]) + L" px",
             s.edgePx == kEdges[i]);
    Separator(pos);
    for (UINT i = 0; i < monitors_.size(); ++i) {
        Item(pos, kMenuMonitor + i,
             L"Monitor " + std::to_wstring(i + 1) + (i == 0 ? L" (primary)" : L""),
             static_cast<UINT>(s.monitor) == i);
    }

    Separator(menu);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Settings window arrives in M4");
    Item(menu, kMenuExit, L"Exit", false);

    // Required so the menu closes when you click elsewhere.
    SetForegroundWindow(controller_);
    const UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                      pt.x, pt.y, controller_, nullptr);
    PostMessageW(controller_, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd) OnMenuCommand(cmd);
}

void App::OnMenuCommand(UINT id) {
    settings::Settings& s = settings_;
    auto in = [id](UINT base, size_t count) { return id >= base && id < base + count; };

    if (id == kMenuExit) {
        DestroyWindow(controller_);
        return;
    }
    if (id == kMenuLock) {
        frames_.ToggleLock();
        return;
    }
    if (id == kMenuShowHide) s.visible = !s.visible;
    else if (in(kMenuLayout, 2)) s.layout = static_cast<settings::Layout>(id - kMenuLayout);
    else if (in(kMenuPreset, 3)) s.stats = kPresets[id - kMenuPreset];
    else if (in(kMenuStat, st::Count)) s.stats ^= 1u << (id - kMenuStat);
    else if (in(kMenuSize, settings::kTextPxMax + 1)) s.textPx = static_cast<int>(id - kMenuSize);
    else if (in(kMenuColor, settings::kValueColorCount)) s.valueColor = static_cast<int>(id - kMenuColor);
    else if (in(kMenuEffect, 2)) s.effect = static_cast<settings::Effect>(id - kMenuEffect);
    else if (in(kMenuStrength, std::size(kStrengths))) s.Strength() = kStrengths[id - kMenuStrength];
    else if (in(kMenuBackground, std::size(kBackgrounds))) s.background = kBackgrounds[id - kMenuBackground];
    else if (in(kMenuCorner, 4)) s.corner = static_cast<settings::Corner>(id - kMenuCorner);
    else if (in(kMenuEdge, std::size(kEdges))) s.edgePx = kEdges[id - kMenuEdge];
    else if (in(kMenuMonitor, monitors_.size())) s.monitor = static_cast<int>(id - kMenuMonitor);
    else return;
    SettingsChanged();
}

void App::OnHotkey(int id) {
    if (id == kHotkeyLock) {
        frames_.ToggleLock();
        return;
    }
    if (id == kHotkeyShowHide) settings_.visible = !settings_.visible;
    else if (id == kHotkeySwitchLayout)
        settings_.layout = settings_.layout == settings::Layout::Block ? settings::Layout::Bar
                                                                       : settings::Layout::Block;
    else return;
    SettingsChanged();
}

void App::SettingsChanged() {
    ++settingsRev_;
    sensors_.SetWanted(settings_.visible ? settings_.stats : 0);
    frames_.SetWanted(WantFrames(), settings_.visible && settings_.Has(st::Graph) && settings_.stats != st::Fps);
    UpdateTimers();
    Redraw(true);
}

void App::UpdateTimers() {
    // The graph needs ~30 redraws a second; everything else updates 4 times a second.
    const bool want = settings_.visible && settings_.Has(st::Graph) && settings_.stats != st::Fps;
    if (want && !frameTimerOn_) SetTimer(controller_, kFrameTimer, kFrameMs, nullptr);
    if (!want && frameTimerOn_) KillTimer(controller_, kFrameTimer);
    frameTimerOn_ = want;
}

void App::Tick() {
    overlay_.ReassertTopmost(/*force=*/false);
    PullFrames();
    Redraw(false);
}

bool App::WantFrames() const {
    return settings_.visible &&
           (settings_.stats & (st::Fps | st::FrameTime | st::Lows | st::Graph)) != 0;
}

std::wstring App::FrameStatusText() const {
    switch (frameInfo_.status) {
        case frames::Status::Off: return L"FPS: off (no frame stat shown)";
        case frames::Status::Starting: return L"FPS: starting";
        case frames::Status::NoAccess: return L"FPS: needs administrator";
        case frames::Status::Failed: return L"FPS: ETW session failed, retrying";
        case frames::Status::Running: break;
    }
    if (!frameInfo_.pid) return L"FPS: waiting for a game";
    return L"FPS: " + frameInfo_.process + L" (" + std::to_wstring(frameInfo_.pid) + L")";
}

void App::PullFrames() {
    frameInfo_ = frames_.Latest();
    const frames::FrameValues& f = frameInfo_;
    if (f.summaryRev != lastSummaryRev_) {
        lastSummaryRev_ = f.summaryRev;
        // Kept at the precision shown (whole FPS, 0.1 ms), so the overlay redraws only
        // when what it shows changes: a steady game costs almost nothing to display.
        bool changed = false;
        auto set = [&changed](float& dst, float src, float step) {
            if (!std::isnan(src)) src = std::round(src / step) * step;
            if (dst == src || (std::isnan(dst) && std::isnan(src))) return;
            dst = src;
            changed = true;
        };
        set(snapshot_.fps, f.summary.fps, 1.0f);
        set(snapshot_.frameMs, f.summary.frameMs, 0.1f);
        set(snapshot_.low1, f.summary.low1, 1.0f);
        set(snapshot_.low01, f.summary.low01, 1.0f);
        if (changed) ++snapshot_.valuesRev;
        if (frameLog_) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            fwprintf(frameLog_, L"%02d:%02d:%02d.%03d status=%d pid=%u name=%s locked=%d fps=%.1f ms=%.2f low1=%.1f low01=%.1f lag=%.0f\n",
                     t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, static_cast<int>(f.status), f.pid,
                     f.process.c_str(), f.locked ? 1 : 0, f.summary.fps, f.summary.frameMs,
                     f.summary.low1, f.summary.low01, f.lagMs);
            fflush(frameLog_);
        }
    }
    if (f.framesRev != lastFrameTimesRev_) {
        lastFrameTimesRev_ = f.framesRev;
        snapshot_.frameTimes = f.frameTimes;
        ++snapshot_.frameTimesRev;
    }
}

void App::OnSensors() {
    const sensors::SensorValues v = sensors_.Latest();
    Snapshot& s = snapshot_;
    bool changed = false;
    auto set = [&changed](float& dst, float src) {
        if (dst == src || (std::isnan(dst) && std::isnan(src))) return;
        dst = src;
        changed = true;
    };
    set(s.gpuUsage, v.gpuUsage);
    set(s.gpuTemp, v.gpuTemp);
    set(s.vramUsedGB, v.vramUsedGB);
    set(s.vramTotalGB, v.vramTotalGB);
    set(s.gpuClockMHz, v.gpuClockMHz);
    set(s.cpuUsage, v.cpuUsage);
    set(s.ramUsedGB, v.ramUsedGB);
    set(s.ramTotalGB, v.ramTotalGB);
    if (s.coreUsage.size() != v.coreUsage.size()) {
        s.coreUsage = v.coreUsage;
        changed = true;
    } else {
        for (size_t i = 0; i < v.coreUsage.size(); ++i) set(s.coreUsage[i], v.coreUsage[i]);
    }
    if (changed) {
        ++s.valuesRev;
        Redraw(false);
    }
}

HMONITOR App::CurrentMonitor() const {
    if (monitors_.empty()) return MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    const size_t i = std::min(static_cast<size_t>(std::max(settings_.monitor, 0)),
                              monitors_.size() - 1);
    return monitors_[i];
}

POINT App::PlatePosition(HMONITOR monitor, SIZE plate, float scale) const {
    const RECT r = sys::MonitorRect(monitor);
    const int e = static_cast<int>(std::lround(settings_.edgePx * scale));
    switch (settings_.corner) {
        case settings::Corner::TopLeft: return {r.left + e, r.top + e};
        case settings::Corner::TopRight: return {r.right - e - plate.cx, r.top + e};
        case settings::Corner::BottomLeft: return {r.left + e, r.bottom - e - plate.cy};
        case settings::Corner::BottomRight: return {r.right - e - plate.cx, r.bottom - e - plate.cy};
    }
    return {r.left + e, r.top + e};
}

void App::Redraw(bool force) {
    if (!settings_.visible || settings_.stats == 0) {
        overlay_.Hide();
        lastBase_ = {};
        return;
    }

    const HMONITOR monitor = CurrentMonitor();
    const float scale = sys::MonitorScale(monitor);
    const BaseKey key{settingsRev_, snapshot_.valuesRev, scale, monitor};
    const bool full = force || !(key == lastBase_);
    const bool graphShown = settings_.Has(st::Graph) && settings_.stats != st::Fps;
    const bool graphDirty = graphShown && (full || snapshot_.frameTimesRev != lastFramesRev_);
    if (!full && !graphDirty) return;  // nothing visible changed: no work

    const double t0 = NowMs();
    double sceneMs = 0;

    if (full) {
        scene_ = overlay::BuildScene(settings_, snapshot_, scale, renderer_);
        sceneMs = NowMs() - t0;
        overlay::RenderStyle style;
        style.background = static_cast<float>(settings_.background) / 100.0f;
        style.effect.effect = settings_.effect;
        style.effect.strength = static_cast<float>(settings_.Strength()) / 100.0f;
        style.effect.k = std::max(1.0f, static_cast<float>(settings_.textPx) / 12.0f) * scale;
        if (!renderer_.RenderBase(scene_, style)) {
            lastBase_ = {};
            return;
        }
    }
    if (graphShown) {
        overlay::BuildGraphLines(scene_, snapshot_, lines_);
        renderer_.RenderGraphs(lines_);
        lastFramesRev_ = snapshot_.frameTimesRev;
    }

    const double p0 = NowMs();
    if (full) {
        const SIZE plate{static_cast<LONG>(std::ceil(scene_.width)),
                         static_cast<LONG>(std::ceil(scene_.height))};
        const POINT platePos = PlatePosition(monitor, plate, scale);
        const POINT off = renderer_.PlateOffset();
        windowPos_ = POINT{platePos.x - off.x, platePos.y - off.y};
        overlay_.Present(renderer_.Dc(), renderer_.ImageSize(), windowPos_);
        overlay_.Show();
        lastBase_ = key;
    } else {
        const RECT dirty = renderer_.GraphRect();
        overlay_.Present(renderer_.Dc(), renderer_.ImageSize(), windowPos_, &dirty);
    }

    if (profile_.enabled) ProfileRecord(full, NowMs() - t0, sceneMs, NowMs() - p0);
}

void App::ProfileRecord(bool base, double ms, double sceneMs, double presentMs) {
    Profile& p = profile_;
    (base ? p.baseMs : p.graphMs) += ms;
    ++(base ? p.baseCount : p.graphCount);
    p.sceneMs += sceneMs;
    p.presentMs += presentMs;
    const double now = NowMs();
    if (p.windowStart == 0) p.windowStart = now;
    if (now - p.windowStart < 5000) return;

    const overlay::Renderer::Timings t = renderer_.TakeTimings();
    wchar_t path[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, path);
    if (n > 0 && n < MAX_PATH - 32) {
        wcscat_s(path, L"ideOverlay-profile.log");
        FILE* f = nullptr;
        if (_wfopen_s(&f, path, L"a") == 0 && f) {
            const double secs = (now - p.windowStart) / 1000.0;
            fwprintf(f,
                     L"base %3d x %6.3f ms | graph %3d x %6.3f ms | per second: layout %.2f, "
                     L"d2d %.2f, effects %.2f, present %.2f ms\n",
                     p.baseCount, p.baseCount ? p.baseMs / p.baseCount : 0.0, p.graphCount,
                     p.graphCount ? p.graphMs / p.graphCount : 0.0, p.sceneMs / secs,
                     t.d2dMs / secs, t.effectMs / secs, p.presentMs / secs);
            fclose(f);
        }
    }
    p = Profile{true, now};
}

}  // namespace app
