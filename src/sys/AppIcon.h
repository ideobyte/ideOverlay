#pragma once
#include <windows.h>

#include "app/Resources.h"

namespace sys {

// The app icon at an exact pixel size, picked from res/app.ico (16-256 px). Not shared:
// the caller destroys it with DestroyIcon.
inline HICON LoadAppIcon(HINSTANCE instance, int px) {
    return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, px, px, 0));
}

}  // namespace sys
