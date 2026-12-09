#pragma once
#include <cstdint>
#include <limits>
#include <vector>

namespace app {

inline constexpr float kNA = std::numeric_limits<float>::quiet_NaN();

// Everything the overlay can show. NaN means "not available" and is drawn as a dash.
// Sources bump the revision counters when something visible changes, so the overlay
// only redraws when it has to.
struct Snapshot {
    // Frames (M3)
    float fps = kNA;
    float realFps = kNA;  // frame generation seen: real frames a second (M8), shown as "238 (60)"
    float frameMs = kNA;
    float low1 = kNA;   // 1% low, FPS
    float low01 = kNA;  // 0.1% low, FPS
    std::vector<float> frameTimes;  // recent frame times in ms, oldest first (graph)

    // GPU (M2)
    float gpuUsage = kNA;   // %
    float gpuTemp = kNA;    // °C
    float vramUsedGB = kNA;
    float vramTotalGB = kNA;
    float gpuClockMHz = kNA;

    // CPU and memory (M2, CPU temp in M6)
    float cpuUsage = kNA;  // %
    float cpuTemp = kNA;   // °C
    std::vector<float> coreUsage;  // % per physical core
    float ramUsedGB = kNA;
    float ramTotalGB = kNA;

    uint64_t valuesRev = 0;      // any number above changed
    uint64_t frameTimesRev = 0;  // frameTimes changed
};

}  // namespace app
