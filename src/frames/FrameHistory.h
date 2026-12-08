#pragma once
#include <cstdint>
#include <deque>
#include <vector>

namespace frames {

struct FrameSummary {
    float fps, frameMs, low1, low01;  // NaN when there is nothing to report
};

// Frame times of one swapchain over the last 10 seconds.
//
// Times come from the game's Present() calls (the rate it produces frames, which is
// what in-game counters and other overlays show). Windows are anchored at the newest
// present, not at "now": ETW hands events over up to a second late.
class FrameHistory {
public:
    explicit FrameHistory(double qpcFrequency) : freq_(qpcFrequency) {}

    void Add(uint64_t presentQpc);

    uint64_t LastQpc() const { return last_; }
    uint64_t Count() const { return count_; }  // frames ever added (a revision number)
    int FramesInLastSecond() const;

    // True if the newest `seconds` seconds of presents each hold at least `perSecond`
    // frames: a game renders steadily, while a desktop app presents in short bursts (an
    // opening animation, a caret blink).
    bool Sustained(int perSecond, int seconds) const;

    // FPS and frame time: mean over the last second. Lows: 99th and 99.9th percentile
    // frame time over the last 10 s, as FPS.
    FrameSummary Summarize() const;

    // The newest `n` frame times in ms, oldest first.
    void Recent(size_t n, std::vector<float>& out) const;

private:
    struct Frame {
        uint64_t qpc;
        float ms;
    };
    double freq_;
    std::deque<Frame> frames_;
    uint64_t last_ = 0, count_ = 0;
    mutable std::vector<float> sorted_;
};

}  // namespace frames
