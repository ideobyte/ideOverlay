#pragma once
#include <windows.h>

// "Install PawnIO" in settings. A short-lived copy of the app (so WinHTTP and the shell
// never load into the overlay) downloads PawnIO's official installer, checks it against
// the SHA-256 pinned below, and opens it. Nothing installs without the user going through
// PawnIO's own installer.
//   Start(owner, message) runs `ideOverlay.exe --get-pawnio <owner> <message>`, which
//   posts `message` to `owner` with a Stage as wParam (and a percent or exit code as lParam).
namespace sys::getpawnio {

inline constexpr wchar_t kArg[] = L"--get-pawnio";

enum Stage : WPARAM {
    kProgress,    // lParam: percent downloaded
    kInstalling,  // verified; PawnIO's installer is open
    kDone,        // the installer closed (lParam: its exit code)
    kFailed,      // download failed or the file didn't match
    kCancelled,   // the Windows admin prompt was refused
};

// Starts the helper; returns its process handle (the caller closes it), or nullptr.
HANDLE Start(HWND owner, UINT message);

// In the helper. Needs COM on this thread (for ShellExecuteEx).
void Run(HWND owner, UINT message);

// Opens https://pawnio.eu in the browser, never as administrator.
void OpenSite();

}  // namespace sys::getpawnio
