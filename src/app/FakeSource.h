#pragma once
#include <random>

#include "app/Snapshot.h"

namespace app {

// Placeholder numbers matching the mockup, used until real sensors (M2) and frame
// data (M3) exist. Produces a frame-time stream with occasional spikes for the graph.
class FakeSource {
public:
    void Update(Snapshot& s, double nowMs);

private:
    std::mt19937 rng_{12345};
    double lastValuesMs_ = -1e12;
    double lastFrameMs_ = -1.0;
    double nextSpikeMs_ = 0.0;
    float fps_ = 144.0f;
};

}  // namespace app
