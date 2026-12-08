// ideOverlay shim for Intel's PrecisionWaiter. PresentData only uses it to pace playback
// of recorded .etl files, which the overlay never does; a plain sleep is enough.
#pragma once
#include <windows.h>

#include "Qpc.h"  // the original pulls in the timestamp helpers PresentData uses

namespace pmon::util {

class PrecisionWaiter {
public:
    static constexpr double standardWaitBuffer = 0.001;
    PrecisionWaiter(double = standardWaitBuffer) noexcept {}
    PrecisionWaiter(const PrecisionWaiter&) = delete;
    PrecisionWaiter& operator=(const PrecisionWaiter&) = delete;
    double Wait(double seconds, bool = false) noexcept {
        if (seconds > 0) Sleep(static_cast<DWORD>(seconds * 1000.0));
        return seconds;
    }
};

}  // namespace pmon::util