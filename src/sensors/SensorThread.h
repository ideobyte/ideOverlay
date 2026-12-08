#pragma once
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "sensors/CpuTemp.h"

namespace sensors {

// One sample of everything the sensor thread reads. NaN means not available.
struct SensorValues {
    float gpuUsage, gpuTemp, vramUsedGB, vramTotalGB, gpuClockMHz;
    float cpuUsage;
    std::vector<float> coreUsage;  // per physical core
    float ramUsedGB, ramTotalGB;
    float cpuTemp;  // Tctl, whole °C
    TempStatus cpuTempStatus;  // Off while CPU temp isn't asked for
};

// Samples CPU, RAM and GPU once a second on its own thread, then posts `message` to
// `notify`. Only the sources behind shown stats run. A source that fails reads as NaN
// and is retried every 10 seconds; nothing here can take the overlay down.
class SensorThread {
public:
    SensorThread() = default;
    ~SensorThread() { Stop(); }
    SensorThread(const SensorThread&) = delete;
    SensorThread& operator=(const SensorThread&) = delete;

    bool Start(HWND notify, UINT message);
    void Stop();

    // settings::stat bits of the stats being shown (0 while the overlay is hidden).
    void SetWanted(uint32_t stats);

    SensorValues Latest();

    // Try sources that failed again now instead of within 10 s (PawnIO was just installed).
    void RetryNow();

private:
    void Run();

    HWND notify_ = nullptr;
    UINT message_ = 0;
    HANDLE wake_ = nullptr;  // stop, or wanted stats changed
    std::atomic<bool> stop_{false};
    std::atomic<uint32_t> wanted_{0};
    std::atomic<bool> retry_{false};
    std::thread thread_;

    std::mutex mutex_;
    SensorValues latest_{};
};

}  // namespace sensors
