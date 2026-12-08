#pragma once
#include <windows.h>

#include <vector>

namespace sys {

// Connected monitors: the primary first, then the rest from left to right.
std::vector<HMONITOR> EnumerateMonitors();

// Display scale of a monitor (1.0 = 100%).
float MonitorScale(HMONITOR monitor);

// Full monitor rectangle in virtual-screen pixels (not the work area: games cover the taskbar).
RECT MonitorRect(HMONITOR monitor);

}  // namespace sys
