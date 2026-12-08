#include "sys/Monitors.h"

#include <shellscalingapi.h>

#include <algorithm>

namespace sys {

std::vector<HMONITOR> EnumerateMonitors() {
    std::vector<HMONITOR> list;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM user) -> BOOL {
            reinterpret_cast<std::vector<HMONITOR>*>(user)->push_back(m);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));

    auto isPrimary = [](HMONITOR m) {
        MONITORINFO mi{sizeof(mi)};
        return GetMonitorInfoW(m, &mi) && (mi.dwFlags & MONITORINFOF_PRIMARY);
    };
    std::stable_sort(list.begin(), list.end(), [&](HMONITOR a, HMONITOR b) {
        const bool pa = isPrimary(a), pb = isPrimary(b);
        if (pa != pb) return pa;
        return MonitorRect(a).left < MonitorRect(b).left;
    });
    if (list.empty()) list.push_back(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));
    return list;
}

float MonitorScale(HMONITOR monitor) {
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY))) dpiX = 96;
    return static_cast<float>(dpiX) / 96.0f;
}

RECT MonitorRect(HMONITOR monitor) {
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi)) return RECT{0, 0, 0, 0};
    return mi.rcMonitor;
}

}  // namespace sys
