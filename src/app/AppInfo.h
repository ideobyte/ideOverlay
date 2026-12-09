#pragma once
#include <windows.h>

#include "app/Version.h"

// Names in one place so the final app name is a one-line change.
namespace app {

inline constexpr wchar_t kAppName[] = L"ideOverlay";
inline constexpr char kVersionA[] = IDEO_VERSION_TEXT;
inline constexpr wchar_t kSingleInstanceMutex[] = L"Local\\ideOverlay.SingleInstance";
inline constexpr wchar_t kControllerClass[] = L"ideOverlay.Controller";
inline constexpr wchar_t kOverlayClass[] = L"ideOverlay.Overlay";
inline constexpr wchar_t kSettingsClass[] = L"ideOverlay.Settings";
inline constexpr wchar_t kSummaryClass[] = L"ideOverlay.Summary";
inline constexpr wchar_t kEtwSessionName[] = L"ideOverlay";  // our ETW session for frame data

// Command-line arguments for an elevated restart (see main.cpp). The task's own argument
// is sys::autostart::kArg.
inline constexpr wchar_t kArgInstallTask[] = L"--install-task";  // set up Start with Windows, then run
inline constexpr wchar_t kArgRemoveTask[] = L"--remove-task";    // remove it, then exit
inline constexpr wchar_t kArgSetupTask[] = L"--setup-task";      // set it up, then exit (the installer)
inline constexpr wchar_t kArgAfter[] = L"--after";               // <pid>: wait for that copy to exit
inline constexpr wchar_t kArgOpenSettings[] = L"--open-settings"; // open the settings drawer

inline constexpr UINT WM_APP_TRAY = WM_APP + 1;            // tray icon callback
inline constexpr UINT WM_APP_SECOND_INSTANCE = WM_APP + 2;  // another launch was attempted: open settings
inline constexpr UINT WM_APP_REDRAW = WM_APP + 3;           // force a redraw (DPI / display change)
inline constexpr UINT WM_APP_COMMAND = WM_APP + 4;          // run a tray-menu command (wParam = id); used by test scripts
inline constexpr UINT WM_APP_SENSORS = WM_APP + 5;          // the sensor thread has a new sample
inline constexpr UINT WM_APP_PAWNIO = WM_APP + 6;           // the PawnIO download helper (sys/GetPawnIo.h)
inline constexpr UINT WM_APP_UPDATE = WM_APP + 7;           // the update helper (sys/Update.h)

}  // namespace app
