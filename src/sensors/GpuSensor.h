#pragma once
#include <windows.h>

#include <cstdint>
#include <vector>

namespace sensors {

struct GpuValues {
    float usage, temp, vramUsedGB, vramTotalGB, clockMHz;  // NaN if unknown
};

// GPU stats from the Windows graphics kernel (D3DKMT), the same source as Task Manager.
// Works for any vendor and loads no vendor library, so it adds no memory. The GPU shown
// is the one with the most dedicated memory, which skips an integrated GPU.
class GpuSensor {
public:
    GpuSensor() = default;
    ~GpuSensor() { Close(); }
    GpuSensor(const GpuSensor&) = delete;
    GpuSensor& operator=(const GpuSensor&) = delete;

    bool Open();
    void Close();
    bool IsOpen() const { return adapter_ != 0; }

    // Call about once a second. Usage needs two samples, so the first one has none.
    // Returns false if the adapter went away (driver update, TDR): Close and reopen later.
    bool Sample(GpuValues& out);

private:
    UINT adapter_ = 0;  // D3DKMT_HANDLE
    LUID luid_{};
    ULONG segmentCount_ = 0;
    std::vector<ULONG> nodes_;  // the 3D and compute engines
    float vramTotalGB_ = 0;
    std::vector<int64_t> lastRunning_;  // per node
    LARGE_INTEGER lastTime_{};
    bool primed_ = false;
};

}  // namespace sensors
