#include "sensors/SensorThread.h"

#include <limits>

#include "sensors/CpuSensor.h"
#include "sensors/CpuTemp.h"
#include "sensors/GpuSensor.h"
#include "settings/Settings.h"

namespace sensors {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr ULONGLONG kIntervalMs = 1000;
constexpr ULONGLONG kRetryMs = 10000;

namespace st = settings::stat;
constexpr uint32_t kGpuStats = st::GpuUsage | st::GpuTemp | st::Vram | st::GpuClock;

void ReadMemory(float& used, float& total) {
    used = total = kNA;
    MEMORYSTATUSEX m{sizeof(m)};
    if (!GlobalMemoryStatusEx(&m)) return;
    used = static_cast<float>((m.ullTotalPhys - m.ullAvailPhys) / kGiB);
    // Show the installed amount (32 GB), not what is left after hardware reservations
    // (31.1 GB), like Task Manager's header does.
    ULONGLONG installedKB = 0;
    total = GetPhysicallyInstalledSystemMemory(&installedKB)
                ? static_cast<float>(installedKB * 1024.0 / kGiB)
                : static_cast<float>(m.ullTotalPhys / kGiB);
}

// Keeps a source open while it is wanted, and paces reopen attempts after a failure.
template <typename Source>
struct Slot {
    Source source;
    ULONGLONG retryAt = 0;

    // True if the source is open and ready to sample.
    bool Ready(bool wanted, ULONGLONG now) {
        if (!wanted) {
            if (source.IsOpen()) source.Close();
            retryAt = 0;
            return false;
        }
        if (source.IsOpen()) return true;
        if (now < retryAt) return false;
        if (source.Open()) return true;
        retryAt = now + kRetryMs;
        return false;
    }
    void Failed(ULONGLONG now) {
        source.Close();
        retryAt = now + kRetryMs;
    }
};

}  // namespace

bool SensorThread::Start(HWND notify, UINT message) {
    notify_ = notify;
    message_ = message;
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_) return false;
    stop_ = false;
    thread_ = std::thread([this] { Run(); });
    return true;
}

void SensorThread::Stop() {
    if (thread_.joinable()) {
        stop_ = true;
        SetEvent(wake_);
        thread_.join();
    }
    if (wake_) CloseHandle(wake_);
    wake_ = nullptr;
}

void SensorThread::SetWanted(uint32_t stats) {
    if (wanted_.exchange(stats) != stats && wake_) SetEvent(wake_);
}

void SensorThread::RetryNow() {
    retry_ = true;
    if (wake_) SetEvent(wake_);
}

SensorValues SensorThread::Latest() {
    std::lock_guard lock(mutex_);
    return latest_;
}

void SensorThread::Run() {
    SetThreadDescription(GetCurrentThread(), L"ideOverlay sensors");
    Slot<CpuSensor> cpu;
    Slot<GpuSensor> gpu;
    Slot<CpuTemp> temp;
    SensorValues v{};

    ULONGLONG next = GetTickCount64();
    while (!stop_) {
        const ULONGLONG now = GetTickCount64();
        const uint32_t wanted = wanted_;
        if (retry_.exchange(false)) cpu.retryAt = gpu.retryAt = temp.retryAt = 0;

        v = SensorValues{kNA, kNA, kNA, kNA, kNA, kNA, {}, kNA, kNA, kNA, TempStatus::Off};

        if (cpu.Ready((wanted & (st::CpuUsage | st::Cores)) != 0, now)) {
            if (!cpu.source.Sample((wanted & st::Cores) != 0, v.cpuUsage, v.coreUsage))
                cpu.Failed(now);
        }

        if (gpu.Ready((wanted & kGpuStats) != 0, now)) {
            GpuValues g{};
            if (gpu.source.Sample(g)) {
                v.gpuUsage = g.usage;
                v.gpuTemp = g.temp;
                v.vramUsedGB = g.vramUsedGB;
                v.vramTotalGB = g.vramTotalGB;
                v.gpuClockMHz = g.clockMHz;
            } else {
                gpu.Failed(now);
            }
        }

        if (wanted & st::Ram) ReadMemory(v.ramUsedGB, v.ramTotalGB);

        // PawnIO: opened only while CPU temp is shown, and closed (module unloaded) when not.
        const bool wantTemp = (wanted & st::CpuTemp) != 0;
        if (temp.Ready(wantTemp, now) && !temp.source.Sample(v.cpuTemp)) temp.Failed(now);
        if (wantTemp) v.cpuTempStatus = temp.source.Status();

        {
            std::lock_guard lock(mutex_);
            latest_ = v;
        }
        PostMessageW(notify_, message_, 0, 0);

        // Stay on a 1 s cadence; wake early if asked to stop or the shown stats change
        // (so a newly shown stat fills in right away).
        next += kIntervalMs;
        const ULONGLONG after = GetTickCount64();
        if (next <= after) next = after + kIntervalMs;
        if (WaitForSingleObject(wake_, static_cast<DWORD>(next - after)) == WAIT_OBJECT_0)
            next = GetTickCount64();
    }
}

}  // namespace sensors
