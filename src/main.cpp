#include <windows.h>

#include "app/App.h"
#include "app/AppInfo.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    // Single instance: a second launch pokes the running copy and exits.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, app::kSingleInstanceMutex);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND running = FindWindowW(app::kControllerClass, nullptr)) {
            PostMessageW(running, app::WM_APP_SECOND_INSTANCE, 0, 0);
        }
        CloseHandle(mutex);
        return 0;
    }

    int exitCode = 1;
    {
        app::App application;
        if (application.Init(instance)) {
            exitCode = application.Run();
        }
    }

    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exitCode;
}
