#pragma once
#include <cstdint>
#include <deque>
#include <limits>
#include <vector>

namespace frames {

struct FrameSummary {
    float fps, frameMs, low1, low01;  // NaN when there is nothing to report
    // Real (rendered) frames a second while frame generation is seen, else NaN. Then
    // frameMs and the lows are real frames too; fps stays the rate frames are shown.
    float realFps = std::numeric_limits<float>::quiet_NaN();
};

// Frame times of one swapchain over the last 10 seconds.
//
// Times come from the game's Present() calls (the rate it produces frames, which is
// what in-game counters and other overlays show). Windows are anchored at the newest
// present, not at "now": ETW hands events over up to a second late.
//
// Frame generation (PLAN.md, M8): generated frames are presented back to back with the
// real one, so presents arriving within 3 ms (and well inside the usual gap) are grouped,
// one group per real frame. When most gaps over the last 2 s are that short and the
// groups have a steady size, frame generation counts as on.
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
    // frame time over the last 10 s, as FPS. With frame generation on, everything but fps
    // comes from real frames.
    FrameSummary Summarize() const;

    // The newest `n` frame times in ms, oldest first (real frames with frame gen on).
    void Recent(size_t n, std::vector<float>& out) const;

    bool FrameGen() const { return frameGen_; }
    bool StartedGroup() const { return startedGroup_; }  // the last Add began a real frame

private:
    struct Frame {
        uint64_t qpc;
        float ms;        // since the previous present / group start
        uint8_t extra;   // presents: 1 if within a group; real frames: group size
    };
    void UpdateFrameGen();
    static FrameSummary Stats(const std::deque<Frame>& frames, uint64_t last, double freq,
                              std::vector<float>& scratch);

    double freq_;
    std::deque<Frame> frames_;  // every present
    std::deque<Frame> real_;    // one per group (real frame), extra = presents in the group
    uint64_t last_ = 0, count_ = 0;
    uint64_t groupStart_ = 0, lastCheck_ = 0;
    uint8_t groupSize_ = 0;
    float typicalMs_ = 0;       // usual gap between groups: moving average of gaps >= 3 ms
    bool frameGen_ = false, startedGroup_ = false;
    mutable std::vector<float> sorted_;
};

}  // namespace frames
