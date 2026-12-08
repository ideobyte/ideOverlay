#include "app/FakeSource.h"

namespace app {
namespace {
constexpr size_t kGraphSamples = 240;
constexpr double kValuesEveryMs = 600.0;  // like the mockup's ticking FPS
}  // namespace

void FakeSource::Update(Snapshot& s, double now) {
    if (now - lastValuesMs_ >= kValuesEveryMs) {
        lastValuesMs_ = now;
        fps_ = static_cast<float>(std::uniform_int_distribution<int>(138, 146)(rng_));
        s.fps = fps_;
        s.frameMs = 1000.0f / fps_;
        s.low1 = 118;
        s.low01 = 96;
        s.gpuUsage = 97;
        s.gpuTemp = 64;
        s.vramUsedGB = 11.2f;
        s.vramTotalGB = 16;
        s.gpuClockMHz = 2790;
        s.gpuPowerW = 285;
        s.cpuUsage = 41;
        s.cpuTemp = 72;
        s.coreUsage = {70, 45, 90, 30, 55, 20, 38, 25};
        s.ramUsedGB = 14.8f;
        s.ramTotalGB = 32;
        ++s.valuesRev;
    }

    // Synthesize the frames that "happened" since the last call.
    if (lastFrameMs_ < 0 || now - lastFrameMs_ > 1000.0) lastFrameMs_ = now;
    const double frame = 1000.0 / fps_;
    std::uniform_real_distribution<float> noise(-0.04f, 0.04f);
    bool pushed = false;
    while (now - lastFrameMs_ >= frame) {
        lastFrameMs_ += frame;
        float ft = static_cast<float>(frame) * (1.0f + noise(rng_));
        if (lastFrameMs_ >= nextSpikeMs_) {
            ft *= std::uniform_real_distribution<float>(1.6f, 2.6f)(rng_);
            nextSpikeMs_ = lastFrameMs_ + std::uniform_real_distribution<double>(900, 2500)(rng_);
        }
        s.frameTimes.push_back(ft);
        pushed = true;
    }
    if (s.frameTimes.size() > kGraphSamples) {
        s.frameTimes.erase(s.frameTimes.begin(),
                           s.frameTimes.end() - static_cast<ptrdiff_t>(kGraphSamples));
    }
    if (pushed) ++s.frameTimesRev;
}

}  // namespace app
