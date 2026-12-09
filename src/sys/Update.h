#pragma once
#include <windows.h>

#include <string>
#include <string_view>

// Updates from GitHub (PLAN.md M11). Like the PawnIO helper, the network work runs in a
// short-lived copy of the app, so WinHTTP and TLS never stay in the overlay's memory.
//   StartCheck runs `ideOverlay.exe --check-update <owner> <message>`: it asks GitHub for
//   the latest release and posts kNone, kAvailable (lParam: Pack(version)) or kCheckFailed.
//   StartGet runs `ideOverlay.exe --get-update <owner> <message> <packed version>`: it
//   downloads that release's setup and signature, checks the signature (sys/ReleaseSig.h),
//   and runs the setup silently. The setup closes the app, replaces it and starts it again.
namespace sys::update {

inline constexpr wchar_t kCheckArg[] = L"--check-update";
inline constexpr wchar_t kGetArg[] = L"--get-update";
// Debug builds: a local folder stands in for GitHub (latest.json and the release files).
inline constexpr wchar_t kSourceArg[] = L"--update-source";

// The public repo, owner/name. Releases are tagged "v<version>" and carry
// ideOverlay-setup-<version>.exe and ideOverlay-setup-<version>.exe.sig.
inline constexpr wchar_t kRepo[] = L"ideobyte/ideOverlay";

struct Version {
    int major = 0, minor = 0, patch = 0;
    bool operator<(const Version& o) const {
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        return patch < o.patch;
    }
    bool Empty() const { return !major && !minor && !patch; }
};
Version Current();
bool Parse(std::string_view text, Version& v);  // "0.11.0" or "v0.11.0"
std::string Text(const Version& v);              // "0.11.0"
LPARAM Pack(const Version& v);
Version Unpack(LPARAM packed);

enum Stage : WPARAM {
    kNone,         // checked: nothing newer
    kAvailable,    // checked: lParam is the newer version, Pack()ed
    kCheckFailed,  // couldn't ask (offline, GitHub down)
    kProgress,     // lParam: percent of the setup downloaded
    kInstalling,   // the signature matched; the setup is running
    kFailed,       // download failed, or the signature didn't match
    kCancelled,    // the Windows admin prompt was refused
};

// Start a helper; each returns its process handle (the caller closes it), or nullptr.
HANDLE StartCheck(HWND owner, UINT message);
HANDLE StartGet(HWND owner, UINT message, const Version& v);

// In the helper. RunGet needs COM on this thread (for ShellExecuteEx).
void RunCheck(HWND owner, UINT message);
void RunGet(HWND owner, UINT message, const Version& v);

// This copy came from the setup (it can update itself), not from the portable zip.
bool Installed();

// The release's page on GitHub (the latest release if `v` is empty), in the user's
// browser, never as administrator.
void OpenReleasePage(const Version& v);

void SetSource(const std::wstring& folder);  // debug builds: see kSourceArg

}  // namespace sys::update
