#include "sys/GetPawnIo.h"

#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "sys/Elevation.h"

namespace sys::getpawnio {
namespace {

// PawnIO 2.2.0 (15 March 2026), from its official releases. Pinned: a newer installer is
// used only after these are updated here, so the helper never runs a file it hasn't checked.
constexpr wchar_t kHost[] = L"github.com";
constexpr wchar_t kPath[] = L"/namazso/PawnIO.Setup/releases/download/2.2.0/PawnIO_setup.exe";
constexpr size_t kSize = 3410960;
constexpr uint8_t kSha256[32] = {  // 1f519a22e47187f70a1379a48ca604981c4fcf694f4e65b734aaa74a9fba3032
    0x1f, 0x51, 0x9a, 0x22, 0xe4, 0x71, 0x87, 0xf7, 0x0a, 0x13, 0x79, 0xa4, 0x8c, 0xa6, 0x04, 0x98,
    0x1c, 0x4f, 0xcf, 0x69, 0x4f, 0x4e, 0x65, 0xb7, 0x34, 0xaa, 0xa7, 0x4a, 0x9f, 0xba, 0x30, 0x32};
constexpr wchar_t kSite[] = L"https://pawnio.eu/";

// For testing: IDEOVERLAY_PAWNIO_DRYRUN=1 does everything but open the installer.
bool DryRun() { return GetEnvironmentVariableW(L"IDEOVERLAY_PAWNIO_DRYRUN", nullptr, 0) > 0; }

struct Internet {
    HINTERNET h = nullptr;
    ~Internet() {
        if (h) WinHttpCloseHandle(h);
    }
};

template <typename Progress>
bool Download(std::vector<uint8_t>& out, Progress progress) {
    Internet session{WinHttpOpen(L"ideOverlay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) return false;
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Internet connect{WinHttpConnect(session.h, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connect.h) return false;
    Internet request{WinHttpOpenRequest(connect.h, L"GET", kPath, nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.h) return false;
    // GitHub redirects to its download host; never follow one to plain HTTP.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return false;
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200)
        return false;

    out.clear();
    out.reserve(kSize);
    int lastPercent = -1;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) return false;
        if (available == 0) break;
        if (out.size() + available > kSize) return false;  // not the file we pinned
        const size_t at = out.size();
        out.resize(at + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, out.data() + at, available, &read)) return false;
        out.resize(at + read);
        const int percent = static_cast<int>(out.size() * 100 / kSize);
        if (percent != lastPercent) {
            lastPercent = percent;
            progress(percent);
        }
    }
    return out.size() == kSize;
}

bool Sha256(const uint8_t* data, size_t size, uint8_t (&hash)[32]) {
    return BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<uint8_t*>(data),
                                     static_cast<ULONG>(size), hash, sizeof(hash)));
}

bool Matches(const std::vector<uint8_t>& data) {
    uint8_t hash[32];
    return data.size() == kSize && Sha256(data.data(), data.size(), hash) &&
           std::memcmp(hash, kSha256, sizeof(hash)) == 0;
}

// The file as it is on disk now, through `file`.
bool FileMatches(HANDLE file) {
    std::vector<uint8_t> data(kSize + 1);
    DWORD read = 0;
    if (SetFilePointer(file, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
        !ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr))
        return false;
    data.resize(read);
    return Matches(data);
}

// A new, empty folder in %TEMP% for the installer.
std::wstring MakeFolder() {
    wchar_t temp[MAX_PATH];
    const DWORD n = GetTempPathW(MAX_PATH, temp);
    if (n == 0 || n >= MAX_PATH - 48) return {};
    const std::wstring dir = std::wstring(temp) + L"ideOverlay-PawnIO-" + std::to_wstring(GetCurrentProcessId()) +
                             L"-" + std::to_wstring(GetTickCount64());
    return CreateDirectoryW(dir.c_str(), nullptr) ? dir : std::wstring();
}

}  // namespace

HANDLE Start(HWND owner, UINT message) {
    std::wstring cmd = L"\"" + ExePath() + L"\" " + kArg + L" " +
                       std::to_wstring(reinterpret_cast<ULONG_PTR>(owner)) + L" " + std::to_wstring(message);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return nullptr;
    CloseHandle(pi.hThread);
    // Let the installer's window come to the front.
    AllowSetForegroundWindow(pi.dwProcessId);
    return pi.hProcess;
}

void Run(HWND owner, UINT message) {
    if (!IsWindow(owner) || message < WM_APP || message > 0xBFFF) return;
    auto post = [&](Stage stage, LPARAM value = 0) { PostMessageW(owner, message, stage, value); };

    std::vector<uint8_t> data;
    if (!Download(data, [&](int percent) { post(kProgress, percent); }) || !Matches(data)) {
        post(kFailed);
        return;
    }

    const std::wstring dir = MakeFolder();
    const std::wstring path = dir + L"\\PawnIO_setup.exe";
    bool written = false;
    if (!dir.empty()) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            written = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr) &&
                      wrote == data.size();
            CloseHandle(file);
        }
    }
    auto cleanUp = [&] {
        if (dir.empty()) return;
        DeleteFileW(path.c_str());
        RemoveDirectoryW(dir.c_str());
    };

    // Held open read-only from the check until the installer has started, so nothing can
    // change or replace the file in between.
    const HANDLE hold = written ? CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL, nullptr)
                                : INVALID_HANDLE_VALUE;
    if (hold == INVALID_HANDLE_VALUE || !FileMatches(hold)) {
        if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
        cleanUp();
        post(kFailed);
        return;
    }
    post(kInstalling);

    if (DryRun()) {
        CloseHandle(hold);
        cleanUp();
        post(kDone, 0);
        return;
    }

    // "open": Windows asks for admin rights if the installer needs them and we lack them.
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpFile = path.c_str();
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
    post(kDone, static_cast<LPARAM>(code));
}

void OpenSite() {
    if (IsElevated()) {
        // A browser started from here would run as administrator. Explorer hands the link
        // to the user's own (unelevated) shell instead.
        ShellExecuteW(nullptr, L"open", L"explorer.exe", kSite, nullptr, SW_SHOWNORMAL);
    } else {
        ShellExecuteW(nullptr, L"open", kSite, nullptr, nullptr, SW_SHOWNORMAL);
    }
}

}  // namespace sys::getpawnio
