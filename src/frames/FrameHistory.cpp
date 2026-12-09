#include "frames/FrameHistory.h"

#include <algorithm>
#include <cmath>

namespace frames {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
constexpr double kKeepSeconds = 10.0;
// A longer gap is a pause (minimised, loading screen with no presents), not a frame:
// recording it would wreck the lows for the next 10 seconds.
constexpr double kMaxFrameSeconds = 2.0;

// Frame generation (PLAN.md, M8). Measured with DLSS 2×: the generated
// and the real frame are presented ~1.1 ms apart (never over 3 ms), one pair per real
// frame; without frame gen no gap was under 3 ms.
constexpr double kGroupMs = 3.0;           // a present this soon after the last joins its group...
constexpr double kGroupShare = 0.25;       // ...if also under this share of the usual gap
constexpr double kTypicalWeight = 0.1;     // moving average of gaps of 3 ms or more
constexpr double kCheckSeconds = 0.25;     // how often frame gen on/off is re-evaluated
constexpr double kWindowSeconds = 2.0;     // over this long:
constexpr double kOnShortShare = 0.40;     //   on: at least this share of gaps are short,
constexpr double kOnSizeShare = 0.60;      //       and this share of groups have one size (2-4)
constexpr double kOffShortShare = 0.10;    //   off: fewer short gaps than this
constexpr int kMinGaps = 20;               // not enough presents to judge

}  // namespace

void FrameHistory::Add(uint64_t qpc) {
    startedGroup_ = false;
    auto startGroup = [&] {
        if (groupStart_ && qpc > groupStart_) {
            const double ms = static_cast<double>(qpc - groupStart_) * 1000.0 / freq_;
            if (ms <= kMaxFrameSeconds * 1000.0) real_.push_back({qpc, static_cast<float>(ms), groupSize_});
        }
        groupStart_ = qpc;
        groupSize_ = 1;
        startedGroup_ = true;
    };

    if (last_ == 0) {
        startGroup();
    } else if (qpc > last_) {
        const double ms = static_cast<double>(qpc - last_) * 1000.0 / freq_;
        if (ms <= kMaxFrameSeconds * 1000.0) {
            const bool inGroup = groupStart_ && typicalMs_ > 0 && ms < kGroupMs &&
                                 ms < kGroupShare * typicalMs_;
            frames_.push_back({qpc, static_cast<float>(ms), static_cast<uint8_t>(inGroup ? 1 : 0)});
            if (!inGroup) startGroup();
            else if (groupSize_ < UINT8_MAX) ++groupSize_;
            // The usual gap between groups, learned from gaps that can't be inside one.
            if (ms >= kGroupMs)
                typicalMs_ = typicalMs_ > 0
                    ? static_cast<float>((1 - kTypicalWeight) * typicalMs_ + kTypicalWeight * ms)
                    : static_cast<float>(ms);
        } else {
            groupStart_ = 0;  // after a pause: no real frame spans it either
            startGroup();
        }
    }
    if (qpc > last_) last_ = qpc;
    ++count_;

    const uint64_t keep = static_cast<uint64_t>(kKeepSeconds * freq_);
    while (!frames_.empty() && last_ - frames_.front().qpc > keep) frames_.pop_front();
    while (!real_.empty() && last_ - real_.front().qpc > keep) real_.pop_front();

    if (last_ - lastCheck_ >= static_cast<uint64_t>(kCheckSeconds * freq_)) {
        lastCheck_ = last_;
        UpdateFrameGen();
    }
}

// On when, over the last 2 s, enough gaps are short and the groups keep one size (2, 3 or
// 4 presents); off when short gaps all but stop. A stray double present or a loading
// screen can't flip it.
void FrameHistory::UpdateFrameGen() {
    const uint64_t window = static_cast<uint64_t>(kWindowSeconds * freq_);
    const uint64_t from = last_ - std::min(last_, window);
    int gaps = 0, shortGaps = 0;
    for (auto it = frames_.rbegin(); it != frames_.rend() && it->qpc > from; ++it) {
        ++gaps;
        shortGaps += it->extra;
    }
    if (gaps < kMinGaps) return;
    if (frameGen_) {
        if (shortGaps < kOffShortShare * gaps) frameGen_ = false;
        return;
    }
    if (frames_.front().qpc > from) return;  // less than 2 s of history yet
    if (shortGaps < kOnShortShare * gaps) return;
    int bySize[5] = {}, groups = 0;
    for (auto it = real_.rbegin(); it != real_.rend() && it->qpc > from; ++it) {
        ++groups;
        ++bySize[std::min<int>(it->extra, 4)];
    }
    const int steady = std::max({bySize[2], bySize[3], bySize[4]});
    if (groups > 0 && steady >= kOnSizeShare * groups) frameGen_ = true;
}

int FrameHistory::FramesInLastSecond() const {
    const uint64_t from = last_ - std::min(last_, static_cast<uint64_t>(freq_));
    int n = 0;
    for (auto it = frames_.rbegin(); it != frames_.rend() && it->qpc > from; ++it) ++n;
    return n;
}

bool FrameHistory::Sustained(int perSecond, int seconds) const {
    const uint64_t second = static_cast<uint64_t>(freq_);
    auto it = frames_.rbegin();
    for (int s = 1; s <= seconds; ++s) {
        const uint64_t span = second * static_cast<uint64_t>(s);
        if (last_ < span) return false;
        const uint64_t from = last_ - span;
        int n = 0;
        for (; it != frames_.rend() && it->qpc > from; ++it) ++n;
        if (n < perSecond) return false;
    }
    return true;
}

FrameSummary FrameHistory::Stats(const std::deque<Frame>& frames, uint64_t last, double freq,
                                 std::vector<float>& sorted) {
    FrameSummary s{kNA, kNA, kNA, kNA};
    if (frames.empty()) return s;

    const uint64_t from = last - std::min(last, static_cast<uint64_t>(freq));
    double sum = 0;
    int n = 0;
    for (auto it = frames.rbegin(); it != frames.rend() && it->qpc > from; ++it) {
        sum += it->ms;
        ++n;
    }
    if (n > 0 && sum > 0) {
        s.frameMs = static_cast<float>(sum / n);
        s.fps = static_cast<float>(1000.0 * n / sum);
    }

    sorted.resize(frames.size());
    for (size_t i = 0; i < frames.size(); ++i) sorted[i] = frames[i].ms;
    auto percentile = [&sorted](double p) {
        const size_t k = std::min(sorted.size() - 1,
                                  static_cast<size_t>(std::ceil(p * static_cast<double>(sorted.size()))) - 1);
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<ptrdiff_t>(k), sorted.end());
        return sorted[k];
    };
    const float p99 = percentile(0.99), p999 = percentile(0.999);
    if (p99 > 0) s.low1 = 1000.0f / p99;
    if (p999 > 0) s.low01 = 1000.0f / p999;
    return s;
}

FrameSummary FrameHistory::Summarize() const {
    FrameSummary s = Stats(frames_, last_, freq_, sorted_);
    if (frameGen_ && !real_.empty()) {
        const FrameSummary r = Stats(real_, last_, freq_, sorted_);
        s.realFps = r.fps;
        s.frameMs = r.frameMs;
        s.low1 = r.low1;
        s.low01 = r.low01;
    }
    return s;
}

void FrameHistory::Recent(size_t n, std::vector<float>& out) const {
    const std::deque<Frame>& src = frameGen_ ? real_ : frames_;
    out.clear();
    const size_t take = std::min(n, src.size());
    for (size_t i = src.size() - take; i < src.size(); ++i) out.push_back(src[i].ms);
}

}  // namespace frames
