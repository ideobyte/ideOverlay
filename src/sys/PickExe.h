#pragma once
#include <windows.h>

#include <string>

// "Browse for an .exe…" for Excluded games. The Windows file dialog loads much of the
// shell into the process and leaves it there (measured: +10 MB private, +43 MB working
// set after it closes), so it runs in a short-lived copy of the app instead:
//   StartPicker(owner) starts `ideOverlay.exe --pick-exe <owner>`, which shows the
//   dialog and sends the chosen file name ("game.exe") back to `owner` as WM_COPYDATA.
namespace sys::pickexe {

inline constexpr wchar_t kArg[] = L"--pick-exe";
inline constexpr ULONG_PTR kCopyDataId = 0x1DE0E5E1;  // COPYDATASTRUCT::dwData

// Starts the helper; returns its process handle (the caller closes it), or nullptr.
HANDLE StartPicker(HWND owner);

// In the helper: shows the dialog and sends the result. Needs COM on this thread.
void RunPicker(HWND owner);

// In the owner: the file name from a WM_COPYDATA, or "" if it isn't ours or isn't valid.
std::wstring FromCopyData(const COPYDATASTRUCT* cds);

}  // namespace sys::pickexe
