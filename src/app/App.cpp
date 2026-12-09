#include "app/App.h"

#include <objbase.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/AppInfo.h"
#include "sys/AppIcon.h"
#include "overlay/Layout.h"
#include "settings/Hotkey.h"
#include "settings/SettingsFile.h"
#include "sys/Autostart.h"
#include "sys/Elevation.h"
#include "sys/GetPawnIo.h"
#include "sys/Monitors.h"

namespace app {
namespace {

namespace st = settings::stat;

constexpr UINT_PTR kTickTimer = 1;   // stats, topmost check
constexpr UINT kTickMs = 250;
constexpr UINT_PTR kFrameTimer = 2;  // frame-time graph, only while it's shown
constexpr UINT kFrameMs = 33;
constexpr UINT_PTR kSaveTimer = 3;   // writes settings.ini a moment after the last change
constexpr UINT_PTR kUpdateTimer = 4;  // the update check (M11): a minute after start, then daily
constexpr UINT kUpdateFirstMs = 60 * 1000;
constexpr UINT kUpdateEveryMs = 24 * 60 * 60 * 1000;
constexpr UINT kSaveMs = 1000;
constexpr ULONGLONG kGameMonitorMs = 2000;
constexpr ULONGLONG kExclusiveMs = 1000;  // exclusive-fullscreen check
constexpr ULONGLONG kExcludedMs = 2000;   // excluded-games check, only while the list has games

constexpr int kHotkeyBase = 1;  // hotkey id = kHotkeyBase + settings::Action

// Commands: the tray menu uses the first few; the ranges after them let test scripts
// change settings through WM_APP_COMMAND.
enum MenuId : UINT {
    kMenuExit = 1001,
    kMenuShowHide = 1002,
    kMenuLock = 1003,
    kMenuSettings = 1004,
    kMenuLastSession = 1005,
    kMenuUpdate = 1006,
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

constexpr int kStrengths[] = {0, 25, 50, 70, 85, 100};
constexpr int kBackgrounds[] = {0, 25, 50, 62, 75, 100};
constexpr int kEdges[] = {0, 8, 16, 32, 64};
constexpr uint32_t kPresets[] = {settings::kPresetFpsOnly, settings::kPresetEssentials,
                                 settings::kPresetAll};

// A session shorter than this (launchers, menus, a quick look) gets no summary.
constexpr double kMinSessionSeconds = 120;

// Shown while the settings window is open and no game runs, so every frame stat has a
// value to judge the look by (PLAN.md).
constexpr frames::FrameSummary kPlaceholder{144.0f, 6.9f, 118.0f, 96.0f};
std::vector<float> PlaceholderFrames() {
    std::vector<float> f(240);
    for (size_t i = 0; i < f.size(); ++i) {
        f[i] = 6.9f + 0.25f * static_cast<float>(std::sin(static_cast<double>(i) * 0.7));
        if (i % 60 == 37) f[i] = 11.5f;
    }
    f[170] = 17.0f;
    return f;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }  // ASCII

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
    drawer_.CloseNow();
    summaryWindow_.Close();
    if (updateHelper_) {
        // A check or download stops with the app; a running setup is what closed it.
        if (update_ != settings::UpdateGet::Installing && WaitForSingleObject(updateHelper_, 0) == WAIT_TIMEOUT)
            TerminateProcess(updateHelper_, 0);
        CloseHandle(updateHelper_);
    }
    if (pawnIoHelper_) {
        // A download stops with the app; an open installer is left to finish.
        if (pawnIo_ == settings::PawnIoGet::Downloading) TerminateProcess(pawnIoHelper_, 0);
        CloseHandle(pawnIoHelper_);
    }
    if (saveDue_) SaveNow();
    frames_.Stop();  // stops our ETW session so none is left behind
    sensors_.Stop();
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    if (controller_) UnregisterHotkeys();
    tray_.Remove();
    if (trayIcon_) DestroyIcon(trayIcon_);
    overlay_.Destroy();
    if (controller_) DestroyWindow(controller_);
    if (comInitialized_) CoUninitialize();
    if (frameLog_) fclose(frameLog_);
    g_app = nullptr;
}

bool App::Init(HINSTANCE instance, const StartOptions& options) {
    instance_ = instance;
    g_app = this;
    profile_.enabled = GetEnvironmentVariableW(L"IDEOVERLAY_PROFILE", nullptr, 0) > 0;
    wchar_t logPath[MAX_PATH];
    if (GetEnvironmentVariableW(L"IDEOVERLAY_FRAMELOG", logPath, MAX_PATH) > 0)
        _wfopen_s(&frameLog_, logPath, L"w");

    comInitialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    elevated_ = sys::IsElevated();
    // Restarted elevated to set up Start with Windows (see RestartElevated).
    if (options.installTask && elevated_) sys::autostart::Create(sys::ExePath());
    settings::Load(settings_);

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
    // Running elevated, Windows drops messages from unelevated processes unless allowed:
    // Explorer's TaskbarCreated (to re-add the tray icon) and a second launch's poke.
    if (elevated_) {
        ChangeWindowMessageFilterEx(controller_, taskbarCreatedMsg_, MSGFLT_ALLOW, nullptr);
        ChangeWindowMessageFilterEx(controller_, WM_APP_SECOND_INSTANCE, MSGFLT_ALLOW, nullptr);
    }
    trayIcon_ = sys::LoadAppIcon(instance, GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem()));
    tray_.Add(controller_, WM_APP_TRAY, trayIcon_ ? trayIcon_ : LoadIconW(nullptr, IDI_APPLICATION), kAppName);

    // If another app already owns one, it won't fire; the settings window says so.
    RegisterHotkeys();

    // Re-assert topmost as soon as any window takes the foreground.
    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      &App::OnWinEvent, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    sensors_.SetWanted(SensorStats());
    sensors_.Start(controller_, WM_APP_SENSORS);
    frames_.SetWanted(WantFrames(), settings_.visible && settings_.Has(st::Graph) && settings_.stats != st::Fps);
    frames_.SetRecording(settings_.sessionSummary);
    frames_.Start(kEtwSessionName);

    Redraw(true);
    SetTimer(controller_, kTickTimer, kTickMs, nullptr);
    UpdateTimers();
    UpdateCheckTimer();
    if (options.openSettings) OpenSettings();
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
        g_app->gameMonitorStale_ = true;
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
            } else if (wp == kSaveTimer) {
                SaveNow();
            } else if (wp == kUpdateTimer) {
                CheckForUpdate();
            }
            return 0;

        case WM_HOTKEY:
            OnHotkey(static_cast<int>(wp));
            return 0;

        case WM_APP_TRAY:
            OnTrayEvent(wp, lp);
            return 0;

        case WM_APP_SECOND_INSTANCE:
            OpenSettings();
            return 0;

        case WM_DISPLAYCHANGE:
            monitors_ = sys::EnumerateMonitors();
            gameMonitorStale_ = true;
            drawer_.Refresh(Info());
            Redraw(true);
            return 0;

        case WM_APP_REDRAW:
            Redraw(true);
            return 0;

        case WM_APP_SENSORS:
            OnSensors();
            return 0;

        case WM_APP_PAWNIO:
            OnPawnIoProgress(wp, lp);
            return 0;

        case WM_APP_UPDATE:
            OnUpdateProgress(wp, lp);
            return 0;

        case WM_APP_COMMAND:
            if (wp != kMenuExit) OnMenuCommand(static_cast<UINT>(wp));
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTickTimer);
            KillTimer(hwnd, kFrameTimer);
            KillTimer(hwnd, kSaveTimer);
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
    } else if (event == NIN_SELECT || event == NIN_KEYSELECT) {
        OpenSettings();  // a left click (or Enter) on the icon
    }
}

void App::ShowTrayMenu(POINT pt) {
    const settings::Settings& s = settings_;
    auto keys = [&s](settings::Action a) {
        const settings::Hotkey& h = s.HotkeyFor(a);
        return h.vk ? L"\t" + Widen(settings::HotkeyText(h)) : std::wstring();
    };
    HMENU menu = CreatePopupMenu();
    // An update, at the top while there is one.
    const std::wstring newer = Widen(sys::update::Text(updateVersion_));
    switch (update_) {
        case settings::UpdateGet::None: break;
        case settings::UpdateGet::Available:
        case settings::UpdateGet::Failed:
            AppendMenuW(menu, MF_STRING, kMenuUpdate,
                        (sys::update::Installed() ? L"Update to " + newer + L"…"
                                                  : L"ideOverlay " + newer + L" is available…").c_str());
            Separator(menu);
            break;
        case settings::UpdateGet::Downloading:
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                        (L"Downloading " + newer + L"… " + std::to_wstring(updatePercent_) + L"%").c_str());
            Separator(menu);
            break;
        case settings::UpdateGet::Installing:
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, (L"Installing " + newer + L"…").c_str());
            Separator(menu);
            break;
    }
    AppendMenuW(menu, MF_STRING, kMenuSettings, (L"Settings…" + keys(settings::Action::OpenSettings)).c_str());
    SetMenuDefaultItem(menu, kMenuSettings, FALSE);
    Item(menu, kMenuShowHide, L"Show overlay" + keys(settings::Action::ShowHide), s.visible);
    Separator(menu);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, FrameStatusText().c_str());
    if (!excludedHide_.empty())
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, (L"Hidden: " + excludedHide_ + L" is excluded").c_str());
    if (!excludedNoTemp_.empty() && settings_.Has(st::CpuTemp))
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, (L"CPU temp off: " + excludedNoTemp_ + L" is excluded").c_str());
    Item(menu, kMenuLock, L"Lock to this game" + keys(settings::Action::Lock), frameInfo_.locked);
    if (lastSession_) AppendMenuW(menu, MF_STRING, kMenuLastSession, L"Last session summary\u2026");
    Separator(menu);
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
    if (id == kMenuUpdate) {
        OnUpdate();
        return;
    }
    if (id == kMenuSettings) {
        OpenSettings();
        return;
    }
    if (id == kMenuLastSession) {
        if (lastSession_) summaryWindow_.Show(instance_, *lastSession_, true);
        return;
    }
    if (id == kMenuShowHide) s.visible = !s.visible;
    else if (in(kMenuLayout, 2)) s.layout = static_cast<settings::Layout>(id - kMenuLayout);
    else if (in(kMenuPreset, 3)) s.stats = kPresets[id - kMenuPreset];
    else if (in(kMenuStat, st::Count)) s.stats ^= 1u << (id - kMenuStat);
    else if (in(kMenuSize, settings::kTextPxMax + 1)) s.textPx = std::max(settings::kTextPxMin, static_cast<int>(id - kMenuSize));
    else if (in(kMenuColor, settings::kValueColorCount)) s.valueColor = static_cast<int>(id - kMenuColor);
    else if (in(kMenuEffect, 2)) s.effect = static_cast<settings::Effect>(id - kMenuEffect);
    else if (in(kMenuStrength, std::size(kStrengths))) s.Strength() = kStrengths[id - kMenuStrength];
    else if (in(kMenuBackground, std::size(kBackgrounds))) s.background = kBackgrounds[id - kMenuBackground];
    else if (in(kMenuCorner, settings::kCornerCount)) s.corner = static_cast<settings::Corner>(id - kMenuCorner);
    else if (in(kMenuEdge, std::size(kEdges))) s.edgePx = kEdges[id - kMenuEdge];
    else if (in(kMenuMonitor, monitors_.size())) s.monitor = static_cast<int>(id - kMenuMonitor);
    else return;
    SettingsChanged();
}

void App::OnHotkey(int id) {
    switch (static_cast<settings::Action>(id - kHotkeyBase)) {
        case settings::Action::Lock:
            frames_.ToggleLock();
            return;
        case settings::Action::OpenSettings:
            // The hotkey opens the drawer and closes it again.
            if (drawer_.IsShown()) drawer_.Close();
            else OpenSettings();
            return;
        case settings::Action::ShowHide:
            settings_.visible = !settings_.visible;
            break;
        case settings::Action::SwitchLayout:
            settings_.layout = settings_.layout == settings::Layout::Block ? settings::Layout::Bar
                                                                           : settings::Layout::Block;
            break;
        default:
            return;
    }
    SettingsChanged();
}

void App::SettingsChanged() {
    excludedAt_ = 0;  // the excluded list may have changed: check on the next tick
    ++settingsRev_;
    sensors_.SetWanted(SensorStats());
    frames_.SetWanted(WantFrames(), settings_.visible && settings_.Has(st::Graph) && settings_.stats != st::Fps);
    frames_.SetRecording(settings_.sessionSummary);
    if (!settings_.sessionSummary) peaks_.clear();
    UpdateTimers();
    UpdateCheckTimer();
    Redraw(true);
    drawer_.Refresh(Info());
    // Written a moment after the last change, so dragging a slider is one save.
    saveDue_ = true;
    SetTimer(controller_, kSaveTimer, kSaveMs, nullptr);
}

void App::SaveNow() {
    KillTimer(controller_, kSaveTimer);
    if (settings::Save(settings_)) saveDue_ = false;
    else SetTimer(controller_, kSaveTimer, 10 * kSaveMs, nullptr);  // try again later
}

void App::RegisterHotkeys() {
    UnregisterHotkeys();
    for (int i = 0; i < settings::kActionCount; ++i) {
        const settings::Hotkey& h = settings_.hotkeys[i];
        hotkeyOk_[i] = !h.vk || RegisterHotKey(controller_, kHotkeyBase + i, h.mods | MOD_NOREPEAT, h.vk);
    }
}

void App::UnregisterHotkeys() {
    for (int i = 0; i < settings::kActionCount; ++i) UnregisterHotKey(controller_, kHotkeyBase + i);
}

settings::SettingsInfo App::Info() const {
    settings::SettingsInfo info;
    info.monitorCount = static_cast<int>(std::max<size_t>(1, monitors_.size()));
    for (int i = 0; i < settings::kActionCount; ++i) info.hotkeyOk[i] = hotkeyOk_[i];
    info.elevated = elevated_;
    info.fpsNeedsAdmin = frameInfo_.status == frames::Status::NoAccess;
    info.cpuTemp = CpuTempState();
    info.tempNeedsAdmin = info.cpuTemp == settings::CpuTemp::NeedsAdmin && settings_.Has(st::CpuTemp);
    info.tempExcludedBy = excludedNoTemp_;
    info.pawnIo = pawnIo_;
    info.pawnIoPercent = pawnIoPercent_;
    switch (autostart_.state) {
        case sys::autostart::State::None: info.autostart = settings::Autostart::Off; break;
        case sys::autostart::State::Ok: info.autostart = settings::Autostart::On; break;
        case sys::autostart::State::OtherPath: info.autostart = settings::Autostart::OtherPath; break;
        case sys::autostart::State::Unknown: info.autostart = settings::Autostart::Unknown; break;
    }
    info.autostartPath = autostart_.path;
    if (frameInfo_.pid) info.game = frameInfo_.process;
    info.update = update_;
    info.updateVersion = sys::update::Text(updateVersion_);
    info.updatePercent = updatePercent_;
    info.installed = sys::update::Installed();
    for (const std::wstring& exe : recentGames_)
        info.recentGames.push_back({exe, frameInfo_.pid != 0 && exe == frameInfo_.process});
    return info;
}

void App::OpenSettings() {
    const bool wasOpen = drawer_.IsOpen();
    if (!wasOpen) {
        // A failed download offers the button again next time.
        if (pawnIo_ == settings::PawnIoGet::Failed) pawnIo_ = settings::PawnIoGet::Idle;
        // The task can change outside the app (Task Scheduler, another copy).
        autostart_ = sys::autostart::Query();
        CoFreeUnusedLibrariesEx(0, 0);
    }
    drawer_.Open(instance_, settings_, *this, Info(), CurrentMonitor());
    if (!wasOpen && drawer_.IsOpen()) {
        PullFrames();  // the sample frame stats, if no game runs
        Redraw(false);
    }
}

void App::OnSettingsEdited(bool hotkeysChanged) {
    if (hotkeysChanged) RegisterHotkeys();
    SettingsChanged();
}

void App::OnHotkeyCapture(bool capturing) {
    // While a new shortcut is typed, ours must not fire (or swallow the keys).
    if (capturing) UnregisterHotkeys();
    else RegisterHotkeys();
    drawer_.Refresh(Info());
}

void App::OnPanelMoved() { Redraw(true); }  // the overlay steps aside or comes back

void App::OnSettingsClosed() {
    if (saveDue_) SaveNow();
    PullFrames();  // back to real frame stats
    Redraw(false);
}

void App::OnRestartAsAdmin() { RestartElevated(/*installTask=*/false); }

void App::OnStartWithWindows(bool on) { SetStartWithWindows(on); }

uint32_t App::SensorStats() const {
    if (!settings_.visible) return 0;
    // An excluded game that turns CPU temp off: PawnIO is closed while it runs.
    return settings_.stats & ~(excludedNoTemp_.empty() ? 0u : static_cast<uint32_t>(st::CpuTemp));
}

settings::CpuTemp App::CpuTempState() const {
    if (!excludedNoTemp_.empty()) return settings::CpuTemp::Excluded;
    // While it is being read, the sensor thread knows best; otherwise check what can be
    // told without opening the driver.
    const sensors::TempStatus t = tempStatus_ != sensors::TempStatus::Off ? tempStatus_ : sensors::ProbeCpuTemp();
    switch (t) {
        case sensors::TempStatus::Unsupported: return settings::CpuTemp::Unsupported;
        case sensors::TempStatus::NotInstalled: return settings::CpuTemp::NotInstalled;
        case sensors::TempStatus::NeedsAdmin: return settings::CpuTemp::NeedsAdmin;
        case sensors::TempStatus::NotRunning: return settings::CpuTemp::NotRunning;
        case sensors::TempStatus::Failed: return settings::CpuTemp::Failed;
        default: return settings::CpuTemp::Ok;
    }
}

// ---- Updates (M11, sys/Update.h) ----

bool App::UpdateHelperRunning() const {
    return updateHelper_ && WaitForSingleObject(updateHelper_, 0) == WAIT_TIMEOUT;
}

void App::UpdateCheckTimer() {
    if (settings_.checkUpdates && !updateTimerOn_) {
        SetTimer(controller_, kUpdateTimer, kUpdateFirstMs, nullptr);
        updateTimerOn_ = true;
    } else if (!settings_.checkUpdates && updateTimerOn_) {
        KillTimer(controller_, kUpdateTimer);
        updateTimerOn_ = false;
        if (update_ == settings::UpdateGet::Available) update_ = settings::UpdateGet::None;
    }
}

void App::CheckForUpdate() {
    SetTimer(controller_, kUpdateTimer, kUpdateEveryMs, nullptr);
    if (!settings_.checkUpdates || UpdateHelperRunning()) return;
    if (update_ == settings::UpdateGet::Downloading || update_ == settings::UpdateGet::Installing) return;
    if (updateHelper_) CloseHandle(updateHelper_);
    updateHelper_ = sys::update::StartCheck(controller_, WM_APP_UPDATE);
}

void App::OnUpdate() {
    if (updateVersion_.Empty()) return;
    if (!sys::update::Installed()) {  // a portable copy: the release page, to download it by hand
        sys::update::OpenReleasePage(updateVersion_);
        return;
    }
    if (UpdateHelperRunning()) return;  // one at a time
    if (updateHelper_) CloseHandle(updateHelper_);
    if (saveDue_) SaveNow();
    updateHelper_ = sys::update::StartGet(controller_, WM_APP_UPDATE, updateVersion_);
    update_ = updateHelper_ ? settings::UpdateGet::Downloading : settings::UpdateGet::Failed;
    updatePercent_ = 0;
    drawer_.Refresh(Info());
}

void App::OnOpenReleasePage() { sys::update::OpenReleasePage(updateVersion_); }

void App::OnUpdateProgress(WPARAM stage, LPARAM value) {
    using namespace sys::update;
    const bool busy = update_ == settings::UpdateGet::Downloading || update_ == settings::UpdateGet::Installing;
    switch (stage) {
        case kNone:
            if (!busy && update_ != settings::UpdateGet::Failed) update_ = settings::UpdateGet::None;
            break;
        case kAvailable:
            if (busy) break;
            updateVersion_ = Unpack(value);
            if (update_ != settings::UpdateGet::Failed) update_ = settings::UpdateGet::Available;
            break;
        case kCheckFailed:
            break;  // offline or GitHub down: try again tomorrow, quietly
        case kProgress:
            update_ = settings::UpdateGet::Downloading;
            updatePercent_ = static_cast<int>(value);
            break;
        case kInstalling:
            update_ = settings::UpdateGet::Installing;  // the setup closes this copy shortly
            break;
        case kFailed:
            update_ = settings::UpdateGet::Failed;
            break;
        case kCancelled:
            update_ = settings::UpdateGet::Available;
            break;
    }
    drawer_.Refresh(Info());
}

void App::OnGetPawnIo() {
    if (pawnIoHelper_ && WaitForSingleObject(pawnIoHelper_, 0) == WAIT_TIMEOUT) return;  // one at a time
    if (pawnIoHelper_) CloseHandle(pawnIoHelper_);
    pawnIoHelper_ = sys::getpawnio::Start(controller_, WM_APP_PAWNIO);
    pawnIo_ = pawnIoHelper_ ? settings::PawnIoGet::Downloading : settings::PawnIoGet::Failed;
    pawnIoPercent_ = 0;
    drawer_.Refresh(Info());
}

void App::OnPawnIoProgress(WPARAM stage, LPARAM value) {
    using namespace sys::getpawnio;
    switch (stage) {
        case kProgress:
            pawnIo_ = settings::PawnIoGet::Downloading;
            pawnIoPercent_ = static_cast<int>(value);
            break;
        case kInstalling:
            pawnIo_ = settings::PawnIoGet::Installing;
            break;
        case kDone:
        case kCancelled:
            // Installed or not, look again now: the note follows what is there.
            pawnIo_ = settings::PawnIoGet::Idle;
            sensors_.RetryNow();
            break;
        case kFailed:
            pawnIo_ = settings::PawnIoGet::Failed;
            break;
        default:
            return;
    }
    drawer_.Refresh(Info());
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
    const ULONGLONG now = GetTickCount64();
    CheckExclusive(now);
    CheckExcluded(now);
    PullFrames();
    if (settings_.monitor == settings::kMonitorGame) UpdateGameMonitor();
    Redraw(false);  // also moves or hides the overlay if one of the checks changed
}

void App::CheckExclusive(ULONGLONG now) {
    // Only matters when there is another monitor to move to.
    if (!settings_.otherMonitorIfExclusive || monitors_.size() < 2) {
        exclusive_ = false;
        return;
    }
    if (now - exclusiveAt_ < kExclusiveMs) return;
    exclusiveAt_ = now;
    QUERY_USER_NOTIFICATION_STATE state{};
    exclusive_ = SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
    // The game in exclusive fullscreen is the foreground window.
    exclusiveMonitor_ = exclusive_ ? MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY)
                                   : nullptr;
}

void App::CheckExcluded(ULONGLONG now) {
    std::wstring hide, noTemp;
    if (!settings_.excluded.empty()) {
        if (now - excludedAt_ < kExcludedMs) return;
        excludedAt_ = now;
        const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{sizeof(pe)};
            for (BOOL ok = Process32FirstW(snap, &pe); ok && (hide.empty() || noTemp.empty());
                 ok = Process32NextW(snap, &pe)) {
                for (const settings::ExcludedGame& g : settings_.excluded) {
                    if (CompareStringOrdinal(pe.szExeFile, -1, g.exe.c_str(), -1, TRUE) != CSTR_EQUAL) continue;
                    if (g.hide && hide.empty()) hide = g.exe;
                    if (g.noCpuTemp && noTemp.empty()) noTemp = g.exe;
                }
            }
            CloseHandle(snap);
        }
    }
    excludedHide_ = hide;
    if (noTemp != excludedNoTemp_) {
        excludedNoTemp_ = noTemp;
        sensors_.SetWanted(SensorStats());
        drawer_.Refresh(Info());
    }
}

void App::RestartElevated(bool installTask) {
    std::wstring args = std::wstring(kArgAfter) + L" " + std::to_wstring(GetCurrentProcessId());
    if (installTask) args += std::wstring(L" ") + kArgInstallTask;
    if (drawer_.IsOpen()) args += std::wstring(L" ") + kArgOpenSettings;
    if (saveDue_) SaveNow();
    const HANDLE child = sys::StartElevated(args);
    if (!child) return;  // the prompt was refused: carry on as we are
    CloseHandle(child);
    PostMessageW(controller_, WM_CLOSE, 0, 0);  // the new copy waits for us to exit
}

void App::SetStartWithWindows(bool on) {
    if (on) {
        if (!elevated_) {
            RestartElevated(/*installTask=*/true);  // sets it up, then runs elevated
            return;
        }
        sys::autostart::Create(sys::ExePath());
    } else if (!sys::autostart::Remove() && !elevated_) {
        if (const HANDLE helper = sys::StartElevated(kArgRemoveTask)) {
            WaitForSingleObject(helper, 5000);
            CloseHandle(helper);
        }
    }
    RefreshAutostart();
}

void App::RefreshAutostart() {
    autostart_ = sys::autostart::Query();
    CoFreeUnusedLibrariesEx(0, 0);  // Task Scheduler's DLLs aren't needed until next time
    drawer_.Refresh(Info());
}

namespace {
struct WindowSearch {
    DWORD pid;
    HWND best = nullptr;
    LONG bestArea = 0;
};
BOOL CALLBACK FindGameWindow(HWND hwnd, LPARAM lp) {
    auto* f = reinterpret_cast<WindowSearch*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != f->pid || !IsWindowVisible(hwnd) || IsIconic(hwnd) || GetWindow(hwnd, GW_OWNER))
        return TRUE;
    RECT r{};
    GetWindowRect(hwnd, &r);
    const LONG area = (r.right - r.left) * (r.bottom - r.top);
    if (area > f->bestArea) {
        f->best = hwnd;
        f->bestArea = area;
    }
    return TRUE;
}
}  // namespace

void App::UpdateGameMonitor() {
    const uint32_t pid = frameInfo_.pid;
    const ULONGLONG now = GetTickCount64();
    if (!gameMonitorStale_ && pid == gameMonitorPid_ && now - gameMonitorAt_ < kGameMonitorMs) return;
    gameMonitorStale_ = false;
    gameMonitorPid_ = pid;
    gameMonitorAt_ = now;

    HMONITOR m = nullptr;
    if (pid) {
        // The game's window: the foreground one if it is the game's, else its largest.
        HWND fg = GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid == pid) {
            m = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
        } else {
            WindowSearch f{pid};
            EnumWindows(&FindGameWindow, reinterpret_cast<LPARAM>(&f));
            if (f.best) m = MonitorFromWindow(f.best, MONITOR_DEFAULTTONULL);
        }
    }
    gameMonitor_ = m;  // nullptr: no game, so the primary monitor
}

bool App::WantFrames() const {
    // Session summaries record every game, shown or not.
    if (settings_.sessionSummary) return true;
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
    for (frames::SessionResult& ended : frames_.TakeEnded()) OnSessionEnded(std::move(ended));
    const frames::FrameValues& f = frameInfo_;
    if (f.status != lastStatus_ || f.pid != lastPid_) {
        lastStatus_ = f.status;
        lastPid_ = f.pid;
        NoteRecentGame();
        drawer_.Refresh(Info());  // the admin notice, the Add game menu
    }
    // With settings open and no game, sample values stand in so the look can be judged;
    // never when frames can't be read, so a sample can't pass for a reading.
    const bool placeholder = drawer_.IsOpen() && f.pid == 0 && f.status == frames::Status::Running;
    const bool switched = placeholder != placeholder_;
    placeholder_ = placeholder;

    if (f.summaryRev != lastSummaryRev_ || switched) {
        lastSummaryRev_ = f.summaryRev;
        const frames::FrameSummary& sum = placeholder ? kPlaceholder : f.summary;
        // Kept at the precision shown (whole FPS, 0.1 ms), so the overlay redraws only
        // when what it shows changes: a steady game costs almost nothing to display.
        bool changed = false;
        auto set = [&changed](float& dst, float src, float step) {
            if (!std::isnan(src)) src = std::round(src / step) * step;
            if (dst == src || (std::isnan(dst) && std::isnan(src))) return;
            dst = src;
            changed = true;
        };
        set(snapshot_.fps, sum.fps, 1.0f);
        set(snapshot_.realFps, sum.realFps, 1.0f);
        set(snapshot_.frameMs, sum.frameMs, 0.1f);
        set(snapshot_.low1, sum.low1, 1.0f);
        set(snapshot_.low01, sum.low01, 1.0f);
        if (changed) ++snapshot_.valuesRev;
        if (frameLog_ && !switched) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            fwprintf(frameLog_, L"%02d:%02d:%02d.%03d status=%d pid=%u name=%s locked=%d fps=%.1f real=%.1f ms=%.2f low1=%.1f low01=%.1f lag=%.0f\n",
                     t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, static_cast<int>(f.status), f.pid,
                     f.process.c_str(), f.locked ? 1 : 0, f.summary.fps, f.summary.realFps, f.summary.frameMs,
                     f.summary.low1, f.summary.low01, f.lagMs);
            fflush(frameLog_);
        }
    }
    if (f.framesRev != lastFrameTimesRev_ || switched) {
        lastFrameTimesRev_ = f.framesRev;
        if (placeholder) snapshot_.frameTimes = PlaceholderFrames();
        else snapshot_.frameTimes = f.frameTimes;
        ++snapshot_.frameTimesRev;
    }
}
void App::OnSessionEnded(frames::SessionResult session) {
    ui::SessionSummary summary;
    if (auto it = peaks_.find(session.pid); it != peaks_.end()) {
        summary.gpuTempPeak = it->second.gpuTemp;
        summary.cpuTempPeak = it->second.cpuTemp;
        summary.vramPeakGB = it->second.vramGB;
        peaks_.erase(it);
    }
    double minSeconds = kMinSessionSeconds;
#ifndef NDEBUG
    // Debug builds: IDEOVERLAY_MIN_SESSION=<seconds> for looking at the window without a long game.
    wchar_t env[16];
    if (GetEnvironmentVariableW(L"IDEOVERLAY_MIN_SESSION", env, 16) > 0) minSeconds = _wtof(env);
#endif
    if (!settings_.sessionSummary || session.playedSeconds < minSeconds) return;
    summary.session = std::move(session);
    lastSession_ = std::move(summary);
    summaryWindow_.Show(instance_, *lastSession_, false);
}

void App::NoteRecentGame() {
    if (!frameInfo_.pid || frameInfo_.process.empty()) return;
    std::erase(recentGames_, frameInfo_.process);
    recentGames_.insert(recentGames_.begin(), frameInfo_.process);
    if (recentGames_.size() > 6) recentGames_.resize(6);
}

void App::OnSensors() {
    const sensors::SensorValues v = sensors_.Latest();
    if (v.cpuTempStatus != tempStatus_) {
        tempStatus_ = v.cpuTempStatus;
        drawer_.Refresh(Info());  // the note under CPU and memory, the admin banner
    }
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
    set(s.cpuTemp, v.cpuTemp);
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
    // Peaks for the session summary, while a game is measured.
    if (settings_.sessionSummary && frameInfo_.pid) {
        Peaks& p = peaks_[frameInfo_.pid];
        auto peak = [](float& dst, float v) {
            if (!std::isnan(v) && (std::isnan(dst) || v > dst)) dst = v;
        };
        peak(p.gpuTemp, v.gpuTemp);
        peak(p.cpuTemp, v.cpuTemp);
        peak(p.vramGB, v.vramUsedGB);
    }
}

HMONITOR App::CurrentMonitor() const {
    const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    HMONITOR m = primary;
    if (settings_.monitor == settings::kMonitorGame) {
        if (gameMonitor_) m = gameMonitor_;
    } else if (!monitors_.empty()) {
        m = monitors_[std::min(static_cast<size_t>(std::max(settings_.monitor, 0)), monitors_.size() - 1)];
    }
    // A game in exclusive fullscreen owns its monitor: show on another one (primary first).
    if (exclusive_ && m == exclusiveMonitor_) {
        for (HMONITOR other : monitors_)
            if (other != exclusiveMonitor_) return other;
    }
    return m;
}

POINT App::PlatePosition(HMONITOR monitor, SIZE plate, float scale) const {
    const RECT r = sys::MonitorRect(monitor);
    const int e = static_cast<int>(std::lround(settings_.edgePx * scale));
    const LONG left = r.left + e, right = r.right - e - plate.cx, midX = (r.left + r.right - plate.cx) / 2;
    const LONG top = r.top + e, bottom = r.bottom - e - plate.cy, midY = (r.top + r.bottom - plate.cy) / 2;
    POINT p{left, top};
    switch (settings_.corner) {
        case settings::Corner::TopLeft: p = {left, top}; break;
        case settings::Corner::TopRight: p = {right, top}; break;
        case settings::Corner::BottomLeft: p = {left, bottom}; break;
        case settings::Corner::BottomRight: p = {right, bottom}; break;
        case settings::Corner::TopCenter: p = {midX, top}; break;
        case settings::Corner::BottomCenter: p = {midX, bottom}; break;
        case settings::Corner::MiddleLeft: p = {left, midY}; break;
        case settings::Corner::MiddleRight: p = {right, midY}; break;
    }
    // While the settings drawer is open over it, the overlay draws beside the drawer, so
    // changes stay in view (PLAN.md, "Settings drawer").
    RECT d{};
    if (drawer_.Covers(d) && d.left < p.x + plate.cx && p.x < d.right && d.top < p.y + plate.cy &&
        p.y < d.bottom) {
        p.x = d.left <= r.left ? d.right + e : d.left - e - plate.cx;
    }
    return p;
}

void App::Redraw(bool force) {
    if (Hidden()) {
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
