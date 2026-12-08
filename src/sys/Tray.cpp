#include "sys/Tray.h"

#include <cwchar>

namespace sys {

bool Tray::Add(HWND owner, UINT callbackMsg, HICON icon, const wchar_t* tooltip) {
    data_ = NOTIFYICONDATAW{};
    data_.cbSize = sizeof(data_);
    data_.hWnd = owner;
    data_.uID = 1;
    data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data_.uCallbackMessage = callbackMsg;
    data_.hIcon = icon;
    wcsncpy_s(data_.szTip, tooltip, _TRUNCATE);
    return Readd();
}

bool Tray::Readd() {
    if (!data_.hWnd) return false;
    if (!Shell_NotifyIconW(NIM_ADD, &data_)) {
        // Already present (e.g. TaskbarCreated without an actual restart): update instead.
        if (!Shell_NotifyIconW(NIM_MODIFY, &data_)) return false;
    }
    data_.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data_);
    added_ = true;
    return true;
}

void Tray::Remove() {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &data_);
        added_ = false;
    }
}

}  // namespace sys
