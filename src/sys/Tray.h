#pragma once
#include <windows.h>
#include <shellapi.h>

namespace sys {

// Notification-area icon. Uses a plain icon ID, not a GUID: GUID icons are tied to the
// exe path and silently fail to appear after the exe is moved.
class Tray {
public:
    bool Add(HWND owner, UINT callbackMsg, HICON icon, const wchar_t* tooltip);
    bool Readd();  // after Explorer restarts
    void Remove();

private:
    NOTIFYICONDATAW data_{};
    bool added_ = false;
};

}  // namespace sys
