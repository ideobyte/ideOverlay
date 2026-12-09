#include "sys/Update.h"

#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "app/Version.h"
#include "sys/Elevation.h"
#include "sys/ReleaseKey.h"
#include "sys/ReleaseSig.h"

namespace sys::update {
namespace {

constexpr size_t kMaxJson = 1 << 20;      // GitHub's answer for one release
constexpr size_t kMaxSetup = 64u << 20;   // the setup is ~3 MB; anything far larger isn't ours
constexpr size_t kMaxSig = 4096;

std::wstring g_source;  // debug builds: a local folder instead of GitHub

// For testing: IDEOVERLAY_UPDATE_DRYRUN=1 does everything but run the setup.
bool DryRun() { return GetEnvironmentVariableW(L"IDEOVERLAY_UPDATE_DRYRUN", nullptr, 0) > 0; }

std::wstring Widen(const std::string& s) {
    std::wstring w(s.size(), L'\0');
    for (size_t i = 0; i < s.size(); ++i) w[i] = static_cast<wchar_t>(static_cast<unsigned char>(s[i]));
    return w;
}

struct Internet {
    HINTERNET h = nullptr;
    ~Internet() {
        if (h) WinHttpCloseHandle(h);
    }
};

// GET https://host/path into `out`. `status` gets the HTTP status (0 if there was none).
template <typename Progress>
bool Fetch(const wchar_t* host, const std::wstring& path, const wchar_t* headers, size_t maxSize,
           std::vector<uint8_t>& out, int& status, Progress progress) {
    status = 0;
    Internet session{WinHttpOpen(L"ideOverlay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) return false;
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Internet connect{WinHttpConnect(session.h, host, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connect.h) return false;
    Internet request{WinHttpOpenRequest(connect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.h) return false;
    // GitHub redirects downloads to its file host; never follow one to plain HTTP.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (!WinHttpSendRequest(request.h, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? -1L : 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return false;
    DWORD code = 0, size = sizeof(code);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX))
        return false;
    status = static_cast<int>(code);
    if (code != 200) return false;
    DWORD length = 0;
    size = sizeof(length);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &length, &size, WINHTTP_NO_HEADER_INDEX))
        length = 0;
    if (length > maxSize) return false;

    out.clear();
    out.reserve(length);
    int lastPercent = -1;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) return false;
        if (available == 0) break;
        if (out.size() + available > maxSize) return false;
        const size_t at = out.size();
        out.resize(at + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, out.data() + at, available, &read)) return false;
        out.resize(at + read);
        if (length) {
            const int percent = static_cast<int>(std::min<size_t>(100, out.size() * 100 / length));
            if (percent != lastPercent) {
                lastPercent = percent;
                progress(percent);
            }
        }
    }
    return !length || out.size() == length;
}

// A file from the debug source folder.
bool ReadLocal(const std::wstring& name, size_t maxSize, std::vector<uint8_t>& out) {
    const std::wstring path = g_source + L"\\" + name;
    const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && static_cast<uint64_t>(size.QuadPart) <= maxSize;
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) &&
                             read == out.size());
    }
    CloseHandle(f);
    return ok;
}

// `"tag_name": "v0.11.0"` from GitHub's answer.
bool TagName(const std::vector<uint8_t>& json, std::string& tag) {
    const std::string_view s(reinterpret_cast<const char*>(json.data()), json.size());
    size_t at = s.find("\"tag_name\"");
    if (at == std::string_view::npos) return false;
    at = s.find(':', at);
    if (at == std::string_view::npos) return false;
    at = s.find('"', at);
    if (at == std::string_view::npos) return false;
    const size_t end = s.find('"', at + 1);
    if (end == std::string_view::npos || end - at > 40) return false;
    tag = std::string(s.substr(at + 1, end - at - 1));
    return true;
}

// The key updates must be signed with. Debug builds may take a test key from
// IDEOVERLAY_UPDATE_TESTKEY (128 hex digits), so tests never need the real one.
const uint8_t* SigningKey() {
#ifndef NDEBUG
    static uint8_t test[releasesig::kKeySize];
    wchar_t hex[2 * releasesig::kKeySize + 2] = {};
    if (GetEnvironmentVariableW(L"IDEOVERLAY_UPDATE_TESTKEY", hex, static_cast<DWORD>(std::size(hex))) ==
        2 * releasesig::kKeySize) {
        for (size_t i = 0; i < releasesig::kKeySize; ++i) {
            unsigned v = 0;
            swscanf_s(hex + 2 * i, L"%2x", &v);
            test[i] = static_cast<uint8_t>(v);
        }
        return test;
    }
#endif
    return kReleaseKey;
}

bool Signed(const std::vector<uint8_t>& setup, const std::vector<uint8_t>& sig, const Version& v) {
    uint8_t digest[32];
    return releasesig::Digest(setup.data(), setup.size(), Text(v), digest) &&
           releasesig::Verify(SigningKey(), digest, sig.data(), sig.size());
}

// The file as it is on disk now, through `file`.
bool FileSigned(HANDLE file, const std::vector<uint8_t>& sig, const Version& v) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || static_cast<uint64_t>(size.QuadPart) > kMaxSetup ||
        SetFilePointer(file, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
        return false;
    std::vector<uint8_t> data(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    return ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) && read == data.size() &&
           Signed(data, sig, v);
}

// A new, empty folder in %TEMP% for the setup.
std::wstring MakeFolder() {
    wchar_t temp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n == 0 || n >= MAX_PATH - 48) return {};
    const std::wstring dir = std::wstring(temp) + L"ideOverlay-update-" + std::to_wstring(GetCurrentProcessId()) +
                             L"-" + std::to_wstring(GetTickCount64());
    return CreateDirectoryW(dir.c_str(), nullptr) ? dir : std::wstring();
}

HANDLE StartHelper(const std::wstring& args) {
    std::wstring cmd = L"\"" + ExePath() + L"\" " + args;
    if (!g_source.empty()) cmd += std::wstring(L" ") + kSourceArg + L" \"" + g_source + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

std::wstring OwnerArgs(HWND owner, UINT message) {
    return std::to_wstring(reinterpret_cast<ULONG_PTR>(owner)) + L" " + std::to_wstring(message);
}

bool ValidOwner(HWND owner, UINT message) { return IsWindow(owner) && message >= WM_APP && message <= 0xBFFF; }

}  // namespace

Version Current() { return {IDEO_VERSION_MAJOR, IDEO_VERSION_MINOR, IDEO_VERSION_PATCH}; }

bool Parse(std::string_view text, Version& v) {
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.remove_prefix(1);
    int parts[3] = {};
    int part = 0;
    bool digit = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            parts[part] = parts[part] * 10 + (c - '0');
            if (parts[part] > 1023) return false;
            digit = true;
        } else if (c == '.' && digit && part < 2) {
            ++part;
            digit = false;
        } else {
            return false;  // "0.11.0-beta" and the like are not releases the app installs
        }
    }
    if (part != 2 || !digit) return false;
    v = {parts[0], parts[1], parts[2]};
    return true;
}

std::string Text(const Version& v) {
    return std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch);
}

LPARAM Pack(const Version& v) { return (static_cast<LPARAM>(v.major) << 20) | (v.minor << 10) | v.patch; }

Version Unpack(LPARAM packed) {
    return {static_cast<int>((packed >> 20) & 1023), static_cast<int>((packed >> 10) & 1023),
            static_cast<int>(packed & 1023)};
}

HANDLE StartCheck(HWND owner, UINT message) {
    return StartHelper(std::wstring(kCheckArg) + L" " + OwnerArgs(owner, message));
}

HANDLE StartGet(HWND owner, UINT message, const Version& v) {
    const HANDLE h =
        StartHelper(std::wstring(kGetArg) + L" " + OwnerArgs(owner, message) + L" " + std::to_wstring(Pack(v)));
    if (h) AllowSetForegroundWindow(GetProcessId(h));  // for a UAC prompt, if one is needed
    return h;
}

void RunCheck(HWND owner, UINT message) {
    if (!ValidOwner(owner, message)) return;
    std::vector<uint8_t> json;
    int status = 0;
    const bool got = !g_source.empty()
                         ? ReadLocal(L"latest.json", kMaxJson, json)
                         : Fetch(L"api.github.com", std::wstring(L"/repos/") + kRepo + L"/releases/latest",
                                 L"Accept: application/vnd.github+json\r\n", kMaxJson, json, status, [](int) {});
    if (!got) {
        // 404: the repo has no release yet, which is not a failure.
        PostMessageW(owner, message, status == 404 ? kNone : kCheckFailed, 0);
        return;
    }
    std::string tag;
    Version latest;
    if (!TagName(json, tag) || !Parse(tag, latest)) {
        PostMessageW(owner, message, kCheckFailed, 0);
        return;
    }
    if (Current() < latest) PostMessageW(owner, message, kAvailable, Pack(latest));
    else PostMessageW(owner, message, kNone, 0);
}

void RunGet(HWND owner, UINT message, const Version& v) {
    if (!ValidOwner(owner, message) || v.Empty()) return;
    auto post = [&](Stage stage, LPARAM value = 0) { PostMessageW(owner, message, stage, value); };

    const std::wstring name = L"ideOverlay-setup-" + Widen(Text(v)) + L".exe";
    const std::wstring base = std::wstring(L"/") + kRepo + L"/releases/download/v" + Widen(Text(v)) + L"/";
    std::vector<uint8_t> sig, setup;
    int status = 0;
    const bool got =
        !g_source.empty()
            ? ReadLocal(name + L".sig", kMaxSig, sig) && ReadLocal(name, kMaxSetup, setup)
            : Fetch(L"github.com", base + name + L".sig", nullptr, kMaxSig, sig, status, [](int) {}) &&
                  Fetch(L"github.com", base + name, nullptr, kMaxSetup, setup, status,
                        [&](int percent) { post(kProgress, percent); });
    if (!got || !Signed(setup, sig, v)) {
        post(kFailed);
        return;
    }

    const std::wstring dir = MakeFolder();
    const std::wstring path = dir + L"\\" + name;
    bool written = false;
    if (!dir.empty()) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                                        nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            written = WriteFile(file, setup.data(), static_cast<DWORD>(setup.size()), &wrote, nullptr) &&
                      wrote == setup.size();
            CloseHandle(file);
        }
    }
    auto cleanUp = [&] {
        if (dir.empty()) return;
        DeleteFileW(path.c_str());
        RemoveDirectoryW(dir.c_str());
    };

    // Held open read-only from the check until the setup has started, so nothing can change
    // or replace the file in between.
    const HANDLE hold = written ? CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL, nullptr)
                                : INVALID_HANDLE_VALUE;
    if (hold == INVALID_HANDLE_VALUE || !FileSigned(hold, sig, v)) {
        if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
        cleanUp();
        post(kFailed);
        return;
    }
    post(kInstalling);

    if (DryRun()) {
        CloseHandle(hold);
        cleanUp();
        return;
    }

    // Silent: the setup closes the app, replaces it and starts it again (installer/
    // ideOverlay.iss). Run as admin already (from the task), there is no prompt; otherwise
    // Windows asks once.
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpFile = path.c_str();
    info.lpParameters = L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-";
    info.nShow = SW_SHOWNORMAL;
    const bool started = ShellExecuteExW(&info) != FALSE;
    const DWORD error = started ? 0 : GetLastError();
    CloseHandle(hold);
    if (!started) {
        cleanUp();
        post(error == ERROR_CANCELLED ? kCancelled : kFailed);
        return;
    }
    DWORD code = 0;
    if (info.hProcess) {
        WaitForSingleObject(info.hProcess, INFINITE);
        GetExitCodeProcess(info.hProcess, &code);
        CloseHandle(info.hProcess);
    }
    cleanUp();
    if (code != 0) post(kFailed);  // the old copy is still running if the setup stopped early
}

bool Installed() {
    std::wstring dir = ExePath();
    dir.resize(dir.find_last_of(L'\\') + 1);
    return GetFileAttributesW((dir + L"unins000.dat").c_str()) != INVALID_FILE_ATTRIBUTES;
}

void OpenReleasePage(const Version& v) {
    const std::wstring url = std::wstring(L"https://github.com/") + kRepo + L"/releases/" +
                             (v.Empty() ? std::wstring(L"latest") : L"tag/v" + Widen(Text(v)));
    if (IsElevated()) {
        // A browser started from here would run as administrator. Explorer hands the link
        // to the user's own (unelevated) shell instead.
        ShellExecuteW(nullptr, L"open", L"explorer.exe", url.c_str(), nullptr, SW_SHOWNORMAL);
    } else {
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void SetSource(const std::wstring& folder) {
#ifndef NDEBUG
    g_source = folder;
#else
    (void)folder;
#endif
}

}  // namespace sys::update
