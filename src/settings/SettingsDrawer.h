#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "settings/Settings.h"
#include "ui/ImGuiWindow.h"

namespace settings {

// What the drawer tells the app.
class SettingsListener {
public:
    virtual void OnSettingsEdited(bool hotkeysChanged) = 0;  // apply now, save soon
    virtual void OnHotkeyCapture(bool capturing) = 0;         // pause global hotkeys while typing a new one
    virtual void OnSettingsClosed() = 0;
    // The drawer opened or closed: the overlay steps aside or comes back.
    virtual void OnPanelMoved() = 0;
    // Each of these may restart the app elevated (one UAC prompt), so the drawer calls
    // them after a frame, never while drawing.
    virtual void OnRestartAsAdmin() = 0;
    virtual void OnStartWithWindows(bool on) = 0;  // on also fixes a task for an old copy
    virtual void OnGetPawnIo() = 0;  // download PawnIO's installer and open it
    virtual void OnUpdate() = 0;           // M11: download and install the update (portable: its page)
    virtual void OnOpenReleasePage() = 0;  // the update's page on GitHub

protected:
    ~SettingsListener() = default;
};

// Start with Windows as the drawer shows it (mirrors sys::autostart::State).
enum class Autostart { Off, On, OtherPath, Unknown };

// CPU temperature as the drawer shows it (mirrors sensors::TempStatus).
enum class CpuTemp { Ok, Unsupported, NotInstalled, NeedsAdmin, NotRunning, Failed, Excluded };

// The Install PawnIO button's progress.
enum class PawnIoGet { Idle, Downloading, Installing, Failed };

// An update as the drawer shows it (M11).
enum class UpdateGet { None, Available, Downloading, Installing, Failed };

struct RecentGame {
    std::wstring exe;
    bool running = false;
};

// Facts the drawer shows but doesn't own.
struct SettingsInfo {
    int monitorCount = 1;
    bool hotkeyOk[kActionCount] = {true, true, true, true};  // false: another app has it
    bool elevated = false;
    bool fpsNeedsAdmin = false;  // a frame stat is shown and can't be read without admin
    bool tempNeedsAdmin = false; // CPU temp is shown and can't be read without admin
    CpuTemp cpuTemp = CpuTemp::Ok;
    std::wstring tempExcludedBy;  // for Excluded: the game that turned it off
    PawnIoGet pawnIo = PawnIoGet::Idle;
    int pawnIoPercent = 0;
    Autostart autostart = Autostart::Off;
    std::wstring autostartPath;  // what the task starts, for OtherPath
    std::vector<RecentGame> recentGames;  // games measured this session, newest first
    std::wstring game;  // the game being measured now (exe name), or empty
    UpdateGet update = UpdateGet::None;
    std::string updateVersion;  // "0.11.0"
    int updatePercent = 0;
    bool installed = false;  // from the setup; a portable copy only links to the release page
};

// The settings drawer (PLAN.md §2 "Settings drawer", M9): a panel that slides in from the
// left or right edge of the overlay's monitor, with a sidebar of pages. On
// ui::ImGuiWindow, so it costs nothing while closed and draws only on input.
class SettingsDrawer : public ui::ImGuiWindow {
public:
    SettingsDrawer() = default;
    ~SettingsDrawer() override;

    // Opens on `monitor`, sliding in; if it is open, brings it to the front.
    void Open(HINSTANCE instance, Settings& settings, SettingsListener& listener,
              const SettingsInfo& info, HMONITOR monitor);
    void Close();     // slides out, then closes
    void CloseNow();  // no slide (the app is exiting)
    bool IsShown() const { return IsOpen() && slide_ != Slide::Out; }

    // Settings changed elsewhere (a hotkey), or the facts it shows did.
    void Refresh(const SettingsInfo& info);

    // The part of the screen the drawer covers, from opening until it has slid out.
    bool Covers(RECT& r) const;

private:
    enum class Slide { None, In, Out };
    enum class Page { Overlay, Settings };

    // ui::ImGuiWindow
    float Build() override;
    void OnCloseRequested() override { Close(); }
    bool BeforeImGui(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override;
    bool OnMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override;
    void OnDeactivate() override;
    void OnActivate() override { holdOpen_ = false; }
    ImU32 ClearColor() const override;

    float FitZoom() const;  // the largest zoom, up to kZoom, that fits the tallest page
    void Place();           // openRect_ and ext_ for the zoom
    void Refit();           // a page grew or shrank: change the zoom if it must
    void StartSlide(Slide s);
    void SlideStep();
    void MoveTo(float t);  // 0 = out of view, 1 = open

    void Rail(float x, float h);
    float Header(float x, float y, float w, const char* title, const std::string& status, bool live);
    float AdminNotice(float x, float y, float w);
    float Section(float x, float y, const char* name);
    float OverlayPage(float x, float y, float w);
    float SettingsPage(float x, float y, float w);
    float CpuTempRows(float x, float y, float w);
    float UpdateRows(float x, float y, float w);
    float HotkeyRows(float x, float y, float w);
    float ExcludedRows(float x, float y, float w);

    bool CaptureKey(UINT vk);
    void EndCapture();
    void Edited(bool hotkeys = false);
    void Later(WPARAM action);  // run after this frame (see OnMessage)
    void RunLater(WPARAM action);
    void AddExcluded(const std::wstring& exe);
    bool PickerRunning() const;

    Settings* s_ = nullptr;
    SettingsListener* listener_ = nullptr;
    SettingsInfo info_;
    HINSTANCE inst_ = nullptr;
    HMONITOR monitor_ = nullptr;

    Page page_ = Page::Overlay;
    int capturing_ = -1;        // the action waiting for new keys
    std::string captureNote_;   // why the last keys weren't taken
    HANDLE picker_ = nullptr;   // the Browse for an .exe helper, while it runs
    bool popupOpen_ = false;    // the Add game menu
    bool closePopup_ = false;
    float dragRest_ = 0;        // the strength number's drag, below one step

    // How large it draws: the monitor's scale times a zoom of 1 to kZoom, as large as the
    // tallest page allows (measured as it draws, in logical px). Past zoom 1 it scrolls.
    float monScale_ = 1.0f;
    float zoom_ = 1.0f;
    float need_[2] = {720, 640};  // first guesses, with the admin notice; replaced once drawn
    bool refitPending_ = false;
    float scrollY_ = 0;  // client px

    // Where it sits and how it moves.
    PanelEdge edge_ = PanelEdge::Left;
    RECT monitorRect_{};
    RECT openRect_{};   // the window when open (it may reach past the screen edge, see Open)
    int ext_ = 0;       // px of the window past the screen edge, hiding its outer corners
    bool neighbor_ = false;  // another monitor beyond that edge: clip the slide to this one
    bool animate_ = true;    // Windows' "Animation effects"
    Slide slide_ = Slide::None;
    ULONGLONG slideStart_ = 0;
    bool holdOpen_ = false;  // a UAC prompt or another program took the focus on purpose
    bool reopen_ = false;    // the edge changed: slide out, then in on the new side
    ULONGLONG closedByClickAt_ = 0;
};

}  // namespace settings
