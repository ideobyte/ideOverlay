#pragma once
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "frames/FrameTracker.h"
#include "app/Snapshot.h"
#include "overlay/OverlayWindow.h"
#include "overlay/Renderer.h"
#include "sensors/SensorThread.h"
#include "settings/Settings.h"
#include "sys/Tray.h"

namespace app {

// Owns the hidden controller window (tray, timers, hotkeys, broadcasts) and wires the
// pieces together.
class App {
public:
    App() = default;
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool Init(HINSTANCE instance);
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
