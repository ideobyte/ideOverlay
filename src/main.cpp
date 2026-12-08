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

namespace {

struct Args {
    bool autostart = false;   // started by the Start with Windows task
    bool installTask = false; // elevated on request: set up Start with Windows, then run
    bool removeTask = false;  // elevated on request: remove Start with Windows, then exit
    DWORD afterPid = 0;       // the copy this one replaces: wait for it to exit first
    HWND pickFor = nullptr;   // a file-picker helper for this settings window
    HWND pawnIoFor = nullptr; // a PawnIO download helper reporting to this window...
    UINT pawnIoMsg = 0;       // ...with this message
    bool openSettings = false;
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
        else if (!wcscmp(s, app::kArgOpenSettings)) a.openSettings = true;
        else if (!wcscmp(s, sys::pickexe::kArg) && i + 1 < argc)
            a.pickFor = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
        else if (!wcscmp(s, sys::getpawnio::kArg) && i + 2 < argc) {
            a.pawnIoFor = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argv[++i], nullptr, 10)));
            a.pawnIoMsg = wcstoul(argv[++i], nullptr, 10);
        }
        else if (!wcscmp(s, app::kArgAfter) && i + 1 < argc) a.afterPid = wcstoul(argv[++i], nullptr, 10);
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

    // A helper that downloads and opens PawnIO's installer (sys/GetPawnIo.h); not the app.
    if (args.pawnIoFor) {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
            sys::getpawnio::Run(args.pawnIoFor, args.pawnIoMsg);
            CoUninitialize();
        }
        return 0;
    }

    // Started elevated by a copy that is about to exit: wait until it has, so its
    // single-instance lock and hotkeys are free.
    if (args.afterPid) {
        if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, args.afterPid)) {
            WaitForSingleObject(old, 10000);
            CloseHandle(old);
        }
    }

    if (args.removeTask) {
        bool ok = false;
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            ok = sys::autostart::Remove();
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
