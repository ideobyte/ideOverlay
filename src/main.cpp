#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <cwctype>

#include "app/App.h"
#include "app/AppInfo.h"
#include "sys/Autostart.h"
#include "sys/Elevation.h"
#include "sys/GetPawnIo.h"
#include "sys/PickExe.h"
#include "sys/Update.h"
#ifndef NDEBUG
#include <algorithm>
#include <cmath>
#include "ui/SummaryWindow.h"
#endif

namespace {

struct Args {
    bool autostart = false;   // started by the Start with Windows task
    bool installTask = false; // elevated on request: set up Start with Windows, then run
    bool removeTask = false;  // elevated on request: remove Start with Windows, then exit
    bool setupTask = false;   // from the installer (elevated): set up Start with Windows, then exit
    DWORD afterPid = 0;       // the copy this one replaces: wait for it to exit first
    HWND pickFor = nullptr;   // a file-picker helper for this settings window
    HWND pawnIoFor = nullptr; // a PawnIO download helper reporting to this window...
    UINT pawnIoMsg = 0;       // ...with this message
    HWND updateFor = nullptr; // an update helper reporting to this window (sys/Update.h)...
    UINT updateMsg = 0;       // ...with this message
    bool updateCheck = false; // ...that checks for a newer release
    LPARAM updateGet = 0;     // ...or downloads and installs this one (packed version)
    bool openSettings = false;
    bool demoSummary = false; // debug builds: show the session summary with made-up data
    bool demoFrameGen = false; // ...as a frame-gen session (--demo-summary-fg)
};

Args ParseArgs() {
    Args a;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return a;
    for (int i = 1; i < argc; ++i) {
        const wchar_t* s = argv[i];
        if (!wcscmp(s, sys::autostart::kArg)) a.autostart = true;
        else if (!wcscmp(s, app::kArgInstallTask)) a.installTask = true;
        else if (!wcscmp(s, app::kArgRemoveTask)) a.removeTask = true;
        else if (!wcscmp(s, app::kArgSetupTask)) a.setupTask = true;
        else if (!wcscmp(s, app::kArgOpenSettings)) a.openSettings = true;
        else if (!wcscmp(s, L"--demo-summary")) a.demoSummary = true;
        else if (!wcscmp(s, L"--demo-summary-fg")) a.demoSummary = a.demoFrameGen = true;
        else if (!wcscmp(s, sys::pickexe::kArg) && i + 1 < argc)
            a.pickFor = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
        else if (!wcscmp(s, sys::getpawnio::kArg) && i + 2 < argc) {
            a.pawnIoFor = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
            a.pawnIoMsg = wcstoul(argv[++i], nullptr, 10);
        }
        else if (!wcscmp(s, app::kArgAfter) && i + 1 < argc) a.afterPid = wcstoul(argv[++i], nullptr, 10);
        else if ((!wcscmp(s, sys::update::kCheckArg) && i + 2 < argc) ||
                 (!wcscmp(s, sys::update::kGetArg) && i + 3 < argc)) {
            const bool get = !wcscmp(s, sys::update::kGetArg);
            a.updateFor = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
            a.updateMsg = wcstoul(argv[++i], nullptr, 10);
            a.updateCheck = !get;
            if (get) a.updateGet = static_cast<LPARAM>(_wcstoui64(argv[++i], nullptr, 10));
        }
#ifndef NDEBUG
        else if (!wcscmp(s, sys::update::kSourceArg) && i + 1 < argc) sys::update::SetSource(argv[++i]);
#endif
    }
    LocalFree(argv);
    return a;
}

// Another copy is running: ask it to open settings. Returns true if one was found.
bool PokeRunningCopy(HANDLE& mutex) {
    if (!mutex || GetLastError() != ERROR_ALREADY_EXISTS) return false;
    if (HWND running = FindWindowW(app::kControllerClass, nullptr))
        PostMessageW(running, app::WM_APP_SECOND_INSTANCE, 0, 0);
    CloseHandle(mutex);
    mutex = nullptr;
    return true;
}

// Launched by hand without admin rights while Start with Windows is set up: start the
// task, which brings the app up elevated with no prompt, and step aside (PLAN.md).
bool HandOffToTask() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return false;
    const sys::autostart::State state = sys::autostart::Query().state;
    const bool ran = (state == sys::autostart::State::Ok || state == sys::autostart::State::Unknown) &&
                     sys::autostart::Run();
    CoUninitialize();
    return ran;
}

#ifndef NDEBUG
// Debug builds: the session summary with a made-up 47-minute session (a pause, a dip, some
// stutters), for working on its look without playing a game.
void DemoSummary(HINSTANCE instance, bool frameGen) {
    ui::SessionSummary s;
    frames::SessionResult& r = s.session;
    r.exe = L"Cyberpunk2077.exe";
    GetSystemTimeAsFileTime(&r.end);
    const uint64_t end = (static_cast<uint64_t>(r.end.dwHighDateTime) << 32) | r.end.dwLowDateTime;
    const uint64_t start = end - 47ull * 60 * 10'000'000;
    r.start = {static_cast<DWORD>(start), static_cast<DWORD>(start >> 32)};
    for (int i = 0; i < 47 * 60; ++i) {
        double fps = 142 + 9 * std::sin(i / 40.0) + 4 * std::sin(i / 7.0);
        if (i >= 900 && i < 1080) fps = 0;                     // a 3-minute pause
        if (i >= 1700 && i < 1820) fps -= 45;                  // a heavy scene
        if (i % 377 == 0 && fps > 0) fps -= 60;                // a hitch
        r.perSecond.push_back(static_cast<uint16_t>(std::max(0.0, fps)));
    }
    r.playedSeconds = 44 * 60;
    r.frames = 375000;
    r.avgFps = 141.7f;
    r.low1 = 96.2f;
    r.low01 = 61.4f;
    r.stutters = 12;
    if (frameGen) {  // DLSS 4x at about 60 real frames
        r.frameGen = true;
        r.realFps = 59.6f;
        r.avgFps = 238.4f;
        r.low1 = 41.3f;
        r.low01 = 27.9f;
        for (uint16_t& v : r.perSecond) v = static_cast<uint16_t>(v * 60 / 142);
    }
    s.gpuTempPeak = 71;
    s.cpuTempPeak = 78;
    s.vramPeakGB = 9.4f;

    ui::SummaryWindow window;
    window.Show(instance, s, true);
    MSG msg;
    while (window.IsOpen() && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}
#endif

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const Args args = ParseArgs();

    // A helper that only shows the file dialog (sys/PickExe.h); not the app.
    if (args.pickFor) {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            sys::pickexe::RunPicker(args.pickFor);
            CoUninitialize();
        }
        return 0;
    }

    // A helper that checks for an update, or downloads and installs one (sys/Update.h).
    if (args.updateFor) {
        if (args.updateCheck) {
            sys::update::RunCheck(args.updateFor, args.updateMsg);
        } else if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
            sys::update::RunGet(args.updateFor, args.updateMsg, sys::update::Unpack(args.updateGet));
            CoUninitialize();
        }
        return 0;
    }

    // A helper that downloads and opens PawnIO's installer (sys/GetPawnIo.h); not the app.
    if (args.pawnIoFor) {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
            sys::getpawnio::Run(args.pawnIoFor, args.pawnIoMsg);
            CoUninitialize();
        }
        return 0;
    }

#ifndef NDEBUG
    if (args.demoSummary) {
        DemoSummary(instance, args.demoFrameGen);
        return 0;
    }
#endif

    // Started elevated by a copy that is about to exit: wait until it has, so its
    // single-instance lock and hotkeys are free.
    if (args.afterPid) {
        if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, args.afterPid)) {
            WaitForSingleObject(old, 10000);
            CloseHandle(old);
        }
    }

    if (args.removeTask || args.setupTask) {
        // The task runs this exe elevated, so only an elevated copy may set it up.
        if (args.setupTask && !sys::IsElevated()) return 2;
        bool ok = false;
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            ok = args.setupTask ? sys::autostart::Create(sys::ExePath()) : sys::autostart::Remove();
            CoUninitialize();
        }
        return ok ? 0 : 1;
    }

    // Single instance: a second launch pokes the running copy and exits.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, app::kSingleInstanceMutex);
    if (PokeRunningCopy(mutex)) return 0;

    if (!args.autostart && !args.installTask && !sys::IsElevated()) {
        // The task's copy must be able to take the lock.
        if (mutex) {
            ReleaseMutex(mutex);
            CloseHandle(mutex);
        }
        if (HandOffToTask()) return 0;
        mutex = CreateMutexW(nullptr, TRUE, app::kSingleInstanceMutex);
        if (PokeRunningCopy(mutex)) return 0;
    }

    int exitCode = 1;
    {
        app::App application;
        app::StartOptions options;
        options.installTask = args.installTask;
        options.openSettings = args.openSettings;
        if (application.Init(instance, options)) {
            exitCode = application.Run();
        }
    }

    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exitCode;
}
