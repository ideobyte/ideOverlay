#pragma once
#include <cstdint>
#include <vector>

#include "settings/Settings.h"

// Text effects computed on the CPU from the content's alpha channel. The overlay image is
// small (a few hundred pixels across), so this costs well under a millisecond and needs
// no GPU. Parameters mirror the locked mockup.
namespace overlay::fx {

// strength: 0..1. k: size factor (text size / 12 px, at least 1, times display scale).
struct Params {
    settings::Effect effect;
    float strength;
    float k;
};

// How far the effect can reach beyond the content, in pixels.
int Margin(const Params& p);

// Fills `out` (w*h) with the effect's alpha (0..1), drawn in black under the content.
void Compute(const Params& p, const float* contentAlpha, int w, int h, float* out,
             std::vector<float>& scratchA, std::vector<float>& scratchB);

// Anti-aliased polyline drawn over `content` (premultiplied BGRA, w*h), with its effect
// added into `effect` (w*h, 0..1, as Compute makes). Points are offset by (ox, oy) first.
// The effect comes from the distance to the line, not from a blur, so a graph update
// (~30 a second) costs a fraction of a full effect pass.
void StrokePolyline(const Params& p, const float* xy, size_t count, float width, float r,
                    float g, float b, float a, float ox, float oy, int w, int h,
                    uint32_t* content, float* effect, std::vector<float>& distance);

// dst (premultiplied BGRA, row stride in pixels) holds the background plate.
// Result: content over (black effect) over plate.
void Composite(uint32_t* dst, int dstStride, const uint32_t* content, const float* effect,
               int w, int h);

}  // namespace overlay::fx
