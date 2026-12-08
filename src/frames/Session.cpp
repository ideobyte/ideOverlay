#include "frames/Session.h"

#include <algorithm>
#include <cmath>

namespace frames {
namespace {

constexpr double kMinMs = 0.25;          // 4,000 fps
constexpr double kStep = 1.005;          // each bucket 0.5% wider than the last
constexpr double kMaxFrameSeconds = 2.0; // a longer gap is a pause, as in FrameHistory
constexpr double kStutterMs = 50.0;
constexpr size_t kMaxSeconds = 48 * 3600;  // the chart stops growing after 48 h

double BucketMs(size_t i) { return kMinMs * std::pow(kStep, static_cast<double>(i) + 0.5); }

}  // namespace

SessionRecorder::SessionRecorder(uint32_t pid, std::wstring exe, double qpcFrequency) : freq_(qpcFrequency) {
    r_.pid = pid;
    r_.exe = std::move(exe);
    GetSystemTimeAsFileTime(&r_.start);
}

void SessionRecorder::Add(uint64_t qpc, uint64_t swapchain) {
    if (!firstQpc_) firstQpc_ = qpc;
    if (qpc >= firstQpc_) {
        const size_t second = static_cast<size_t>(static_cast<double>(qpc - firstQpc_) / freq_);
        if (second < kMaxSeconds) {
            if (second >= r_.perSecond.size()) r_.perSecond.resize(second + 1, 0);
            if (r_.perSecond[second] < UINT16_MAX) ++r_.perSecond[second];
        }
    }

    if (swapchain != swapchain_) {
        swapchain_ = swapchain;
        lastQpc_ = qpc;
        return;
    }
    if (qpc <= lastQpc_) return;
    const double ms = static_cast<double>(qpc - lastQpc_) * 1000.0 / freq_;
    lastQpc_ = qpc;
    if (ms > kMaxFrameSeconds * 1000.0) return;
    ++r_.frames;
    sumMs_ += ms;
    if (ms > kStutterMs) ++r_.stutters;
    const double index = std::log(std::max(ms, kMinMs) / kMinMs) / std::log(kStep);
    ++buckets_[std::min(kBuckets - 1, static_cast<size_t>(index))];
}

SessionResult SessionRecorder::Finish() const {
    SessionResult r = r_;
    GetSystemTimeAsFileTime(&r.end);
    r.playedSeconds = sumMs_ / 1000.0;
    if (r.frames == 0 || sumMs_ <= 0) return r;
    r.avgFps = static_cast<float>(1000.0 * static_cast<double>(r.frames) / sumMs_);
    // The 99th and 99.9th percentile frame times, as FPS (like the overlay's lows).
    auto percentile = [&](double p) {
        const uint64_t want = static_cast<uint64_t>(std::ceil(p * static_cast<double>(r.frames)));
        uint64_t seen = 0;
        for (size_t i = 0; i < kBuckets; ++i) {
            seen += buckets_[i];
            if (seen >= want) return BucketMs(i);
        }
        return BucketMs(kBuckets - 1);
    };
    r.low1 = static_cast<float>(1000.0 / percentile(0.99));
    r.low01 = static_cast<float>(1000.0 / percentile(0.999));
    return r;
}

}  // namespace frames
