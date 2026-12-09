#pragma once
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "frames/FrameTracker.h"
#include "app/Snapshot.h"
#include "overlay/OverlayWindow.h"
#include "overlay/Renderer.h"
#include "sensors/SensorThread.h"
#include "settings/Settings.h"
#include "settings/SettingsDrawer.h"
#include "sys/Update.h"
#include "sys/Autostart.h"
#include "sys/Tray.h"
#include "ui/SummaryWindow.h"

namespace app {

// How this copy was started (see main.cpp).
struct StartOptions {
    bool installTask = false;   // elevated on request to set up Start with Windows
    bool openSettings = false;  // restarted from the settings drawer: open it again
};

// Owns the hidden controller window (tray, timers, hotkeys, broadcasts) and wires the
// pieces together.
class App : private settings::SettingsListener {
public:
    App() = default;
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool Init(HINSTANCE instance, const StartOptions& options);
    int Run();

private:
    static LRESULT CALLBACK ControllerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static void CALLBACK OnWinEvent(HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD);

    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnTrayEvent(WPARAM wp, LPARAM lp);
    void ShowTrayMenu(POINT pt);
    void OnMenuCommand(UINT id);
    void OnHotkey(int id);
    void SettingsChanged();
    void SaveNow();
    void RegisterHotkeys();
    void UnregisterHotkeys();
    void OpenSettings();
    settings::SettingsInfo Info() const;
    void UpdateGameMonitor();

    // Admin rights and Start with Windows (PLAN.md).
    void RestartElevated(bool installTask);   // one UAC prompt; this copy exits if accepted
    void NoteRecentGame();                    // the measured game, for Excluded games' Add menu
    void SetStartWithWindows(bool on);
    void OnSessionEnded(frames::SessionResult session);
    void RefreshAutostart();

    // Exclusive fullscreen and excluded games, checked from Tick.
    void CheckExclusive(ULONGLONG now);
    void CheckExcluded(ULONGLONG now);
    bool Hidden() const { return !settings_.visible || settings_.stats == 0 || !excludedHide_.empty(); }
    settings::CpuTemp CpuTempState() const;

    // settings::SettingsListener
    void OnSettingsEdited(bool hotkeysChanged) override;
    void OnHotkeyCapture(bool capturing) override;
    void OnSettingsClosed() override;
    void OnPanelMoved() override;
    void OnRestartAsAdmin() override;
    void OnStartWithWindows(bool on) override;
    void OnGetPawnIo() override;
    void OnPawnIoProgress(WPARAM stage, LPARAM value);
    void OnUpdate() override;
    void OnOpenReleasePage() override;
    void OnUpdateProgress(WPARAM stage, LPARAM value);
    void CheckForUpdate();      // starts the check helper, and the next check in a day
    void UpdateCheckTimer();    // the check timer follows the setting
    bool UpdateHelperRunning() const;
    uint32_t SensorStats() const;  // the stats the sensor thread should read
    void UpdateTimers();
    void Tick();
    void OnSensors();
    void PullFrames();
    bool WantFrames() const;
    std::wstring FrameStatusText() const;
    void Redraw(bool force);

    HMONITOR CurrentMonitor() const;
    POINT PlatePosition(HMONITOR monitor, SIZE plate, float scale) const;

    HINSTANCE instance_ = nullptr;
    HWND controller_ = nullptr;
    HWINEVENTHOOK foregroundHook_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool comInitialized_ = false;
    bool frameTimerOn_ = false;

    overlay::OverlayWindow overlay_;
    overlay::Renderer renderer_;
    sys::Tray tray_;
    std::vector<HMONITOR> monitors_;

    settings::Settings settings_;
    uint64_t settingsRev_ = 1;
    bool saveDue_ = false;  // a change not yet written to settings.ini
    bool hotkeyOk_[settings::kActionCount] = {};
    settings::SettingsDrawer drawer_;
    bool placeholder_ = false;  // settings open and no game: show sample frame stats

    // "Same as the game": the monitor of the game's window, rechecked when the game or the
    // foreground window changes, and every 2 s.
    HMONITOR gameMonitor_ = nullptr;
    uint32_t gameMonitorPid_ = 0;
    ULONGLONG gameMonitorAt_ = 0;
    bool gameMonitorStale_ = true;

    bool elevated_ = false;
    sys::autostart::Info autostart_;  // read when settings opens, and after a change
    std::vector<std::wstring> recentGames_;  // measured this session, newest first
    frames::Status lastStatus_ = frames::Status::Off;
    uint32_t lastPid_ = 0;
    HICON trayIcon_ = nullptr;

    // Session summaries (M7): sensor peaks per game while it is measured, and the last one.
    struct Peaks {
        float gpuTemp = kNA, cpuTemp = kNA, vramGB = kNA;
    };
    std::unordered_map<uint32_t, Peaks> peaks_;
    std::optional<ui::SessionSummary> lastSession_;
    ui::SummaryWindow summaryWindow_;

    // A game in exclusive fullscreen (SHQueryUserNotificationState), checked once a second.
    bool exclusive_ = false;
    HMONITOR exclusiveMonitor_ = nullptr;
    ULONGLONG exclusiveAt_ = 0;

    // An excluded game that hides the overlay is running (its exe name), checked every 2 s
    // while the list isn't empty.
    std::wstring excludedHide_;
    std::wstring excludedNoTemp_;  // the same for one that turns CPU temp off
    ULONGLONG excludedAt_ = 0;

    // CPU temperature through PawnIO (M6), and the Install PawnIO helper while it runs.
    sensors::TempStatus tempStatus_ = sensors::TempStatus::Off;
    HANDLE pawnIoHelper_ = nullptr;
    settings::PawnIoGet pawnIo_ = settings::PawnIoGet::Idle;
    int pawnIoPercent_ = 0;

    // Updates (M11): the check or download helper while it runs, and what it found.
    HANDLE updateHelper_ = nullptr;
    settings::UpdateGet update_ = settings::UpdateGet::None;
    sys::update::Version updateVersion_;
    int updatePercent_ = 0;
    bool updateTimerOn_ = false;
    Snapshot snapshot_;
    frames::FrameTracker frames_;
    frames::FrameValues frameInfo_;  // latest, for the tray menu
    uint64_t lastSummaryRev_ = 0, lastFrameTimesRev_ = 0;
    sensors::SensorThread sensors_;

    // What the base layer was last drawn from. Graph-only updates don't change it.
    struct BaseKey {
        uint64_t settingsRev = 0, valuesRev = 0;
        float scale = 0;
        HMONITOR monitor = nullptr;
        bool operator==(const BaseKey&) const = default;
    };
    BaseKey lastBase_;
    uint64_t lastFramesRev_ = 0;
    overlay::Scene scene_;
    std::vector<overlay::LineItem> lines_;
    POINT windowPos_{};

    // Optional timing log (set IDEOVERLAY_PROFILE=1): %TEMP%\ideOverlay-profile.log
    struct Profile {
        bool enabled = false;
        double windowStart = 0, baseMs = 0, graphMs = 0, sceneMs = 0, presentMs = 0;
        int baseCount = 0, graphCount = 0;
    } profile_;
    void ProfileRecord(bool base, double ms, double sceneMs, double presentMs);

    // Optional frame log for testing (set IDEOVERLAY_FRAMELOG to a file path).
    FILE* frameLog_ = nullptr;
};

}  // namespace app
