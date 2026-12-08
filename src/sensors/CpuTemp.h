#pragma once
#include <windows.h>

#include <cstdint>

// CPU temperature (Tctl) on AMD Zen CPUs through PawnIO, a signed driver the user installs
// once (https://pawnio.eu). The app loads PawnIO's AMDFamily17 module (built into the exe)
// and reads the CPU's temperature register through it. Windows gives no other way to read
// it.
namespace sensors {

// Why CPU temperature is or isn't being read.
enum class TempStatus : uint8_t {
    Off,           // not asked for
    Reading,
    Unsupported,   // not an AMD Zen CPU (family 17h to 1Ah)
    NotInstalled,  // PawnIO isn't installed
    NeedsAdmin,    // PawnIO's device opens only for administrators
    NotRunning,    // installed, but its driver isn't loaded yet (restart Windows)
    Failed,        // the driver refused the module or the read
};

// What can be told without opening the driver: Unsupported, NotInstalled or NeedsAdmin,
// else Reading (it should work). Cheap: CPUID, one registry read, the process token.
TempStatus ProbeCpuTemp();

class CpuTemp {
public:
    CpuTemp() = default;
    ~CpuTemp() { Close(); }
    CpuTemp(const CpuTemp&) = delete;
    CpuTemp& operator=(const CpuTemp&) = delete;

    bool Open();   // false: see Status()
    void Close();  // keeps Status()
    bool IsOpen() const { return device_ != INVALID_HANDLE_VALUE; }
    TempStatus Status() const { return status_; }

    // Tctl in whole °C, or NaN when another monitor held the bus this time. Returns false
    // if the read failed (Status() is Failed; reopen later).
    bool Sample(float& celsius);

private:
    void Release();

    HANDLE device_ = INVALID_HANDLE_VALUE;
    HANDLE pciMutex_ = nullptr;
    TempStatus status_ = TempStatus::Off;
};

}  // namespace sensors
