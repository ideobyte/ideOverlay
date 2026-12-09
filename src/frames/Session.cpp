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

void SessionRecorder::Track::Add(uint64_t qpc, uint64_t firstQpc, double freq) {
    if (qpc >= firstQpc) {
        const size_t second = static_cast<size_t>(static_cast<double>(qpc - firstQpc) / freq);
        if (second < kMaxSeconds) {
            if (second >= perSecond.size()) perSecond.resize(second + 1, 0);
            if (perSecond[second] < UINT16_MAX) ++perSecond[second];
        }
    }
    if (lastQpc == 0) {  // the first frame, or the first on a new swapchain
        lastQpc = qpc;
        return;
    }
    if (qpc <= lastQpc) return;
    const double ms = static_cast<double>(qpc - lastQpc) * 1000.0 / freq;
    lastQpc = qpc;
    if (ms > kMaxFrameSeconds * 1000.0) return;
    ++frames;
    sumMs += ms;
    if (ms > kStutterMs) ++stutters;
    const double index = std::log(std::max(ms, kMinMs) / kMinMs) / std::log(kStep);
    ++buckets[std::min(kBuckets - 1, static_cast<size_t>(index))];
}

void SessionRecorder::Add(uint64_t qpc, uint64_t swapchain, bool groupStart, bool frameGen) {
    if (!firstQpc_) firstQpc_ = qpc;
    if (swapchain != swapchain_) {
        swapchain_ = swapchain;
        presents_.lastQpc = 0;
        real_.lastQpc = 0;
    }
    presents_.Add(qpc, firstQpc_, freq_);
    if (groupStart) real_.Add(qpc, firstQpc_, freq_);
    if (frameGen) ++fgPresents_;
}

SessionResult SessionRecorder::Finish() const {
    SessionResult r = r_;
    GetSystemTimeAsFileTime(&r.end);
    r.playedSeconds = presents_.sumMs / 1000.0;
    // Frame generation for most of the session: the lows, stutters and chart are real
    // frames, like the overlay while it's on.
    r.frameGen = fgPresents_ * 2 > presents_.frames && real_.frames > 0 && real_.sumMs > 0;
    const Track& t = r.frameGen ? real_ : presents_;
    r.perSecond = t.perSecond;
    r.frames = presents_.frames;
    r.stutters = t.stutters;
    if (presents_.frames == 0 || presents_.sumMs <= 0) return r;
    r.avgFps = static_cast<float>(1000.0 * static_cast<double>(presents_.frames) / presents_.sumMs);
    if (r.frameGen) r.realFps = static_cast<float>(1000.0 * static_cast<double>(real_.frames) / real_.sumMs);
    // The 99th and 99.9th percentile frame times, as FPS (like the overlay's lows).
    auto percentile = [&](double p) {
        const uint64_t want = static_cast<uint64_t>(std::ceil(p * static_cast<double>(t.frames)));
        uint64_t seen = 0;
        for (size_t i = 0; i < kBuckets; ++i) {
            seen += t.buckets[i];
            if (seen >= want) return BucketMs(i);
        }
        return BucketMs(kBuckets - 1);
    };
    r.low1 = static_cast<float>(1000.0 / percentile(0.99));
    r.low01 = static_cast<float>(1000.0 / percentile(0.999));
    return r;
}

}  // namespace frames
