#pragma once
#include <windows.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace frames {

// One game's whole session, for the summary after it closes (PLAN.md, "Session summary").
struct SessionResult {
    uint32_t pid = 0;
    std::wstring exe;
    FILETIME start{}, end{};    // UTC
    double playedSeconds = 0;   // time with frames (pauses over 2 s left out)
    uint64_t frames = 0;
    float avgFps = 0, low1 = 0, low01 = 0;  // 0 when there were no frames
    uint32_t stutters = 0;      // frames that took over 50 ms
    std::vector<uint16_t> perSecond;  // frames in each second since the start
    // Frame generation seen for most of the session (PLAN.md, M8): avgFps stays the
    // rate frames were shown; realFps, the lows, stutters and perSecond are real frames.
    bool frameGen = false;
    float realFps = 0;
};

// Records one game's frames for its whole session in fixed memory: every frame time goes
// into one of ~1,800 log-spaced buckets from 0.25 ms to 2 s (each 0.5% wider than the
// last), which gives the session's lows to within 0.5% in 7 KB however long it runs, plus
// a count of frames per second for the chart (2 bytes a second).
class SessionRecorder {
public:
    SessionRecorder(uint32_t pid, std::wstring exe, double qpcFrequency);

    // A present on the game's main swapchain. A new swapchain (the game recreated it)
    // starts without a frame time, as a frame across two swapchains means nothing.
    // `groupStart`: the present begins a real frame (FrameHistory's grouping); `frameGen`:
    // frame generation is on right now.
    void Add(uint64_t qpc, uint64_t swapchain, bool groupStart, bool frameGen);

    SessionResult Finish() const;

private:
    static constexpr size_t kBuckets = 1810;
    // Frame times, per second counts and stutters, for every present or for real frames.
    struct Track {
        uint64_t frames = 0, lastQpc = 0;
        double sumMs = 0;
        uint32_t stutters = 0;
        std::vector<uint16_t> perSecond;
        std::array<uint32_t, kBuckets> buckets{};
        void Add(uint64_t qpc, uint64_t firstQpc, double freq);
    };
    double freq_;
    SessionResult r_;
    uint64_t firstQpc_ = 0, swapchain_ = 0, fgPresents_ = 0;
    Track presents_, real_;
};

}  // namespace frames
