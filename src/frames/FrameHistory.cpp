#include "frames/FrameHistory.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace frames {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
constexpr double kKeepSeconds = 10.0;
// A longer gap is a pause (minimised, loading screen with no presents), not a frame:
// recording it would wreck the lows for the next 10 seconds.
constexpr double kMaxFrameSeconds = 2.0;

}  // namespace

void FrameHistory::Add(uint64_t qpc) {
    if (last_ != 0 && qpc > last_) {
        const double seconds = static_cast<double>(qpc - last_) / freq_;
        if (seconds <= kMaxFrameSeconds) frames_.push_back({qpc, static_cast<float>(seconds * 1000.0)});
    }
    if (qpc > last_) last_ = qpc;
    ++count_;

    const uint64_t keep = static_cast<uint64_t>(kKeepSeconds * freq_);
    while (!frames_.empty() && last_ - frames_.front().qpc > keep) frames_.pop_front();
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

FrameSummary FrameHistory::Summarize() const {
    FrameSummary s{kNA, kNA, kNA, kNA};
    if (frames_.empty()) return s;

    const uint64_t from = last_ - std::min(last_, static_cast<uint64_t>(freq_));
    double sum = 0;
    int n = 0;
    for (auto it = frames_.rbegin(); it != frames_.rend() && it->qpc > from; ++it) {
        sum += it->ms;
        ++n;
    }
    if (n > 0 && sum > 0) {
        s.frameMs = static_cast<float>(sum / n);
        s.fps = static_cast<float>(1000.0 * n / sum);
    }

    sorted_.resize(frames_.size());
    for (size_t i = 0; i < frames_.size(); ++i) sorted_[i] = frames_[i].ms;
    auto percentile = [this](double p) {
        const size_t k = std::min(sorted_.size() - 1,
                                  static_cast<size_t>(std::ceil(p * static_cast<double>(sorted_.size()))) - 1);
        std::nth_element(sorted_.begin(), sorted_.begin() + static_cast<ptrdiff_t>(k), sorted_.end());
        return sorted_[k];
    };
    const float p99 = percentile(0.99), p999 = percentile(0.999);
    if (p99 > 0) s.low1 = 1000.0f / p99;
    if (p999 > 0) s.low01 = 1000.0f / p999;
    return s;
}

void FrameHistory::Recent(size_t n, std::vector<float>& out) const {
    out.clear();
    const size_t take = std::min(n, frames_.size());
    for (size_t i = frames_.size() - take; i < frames_.size(); ++i) out.push_back(frames_[i].ms);
}

}  // namespace frames
