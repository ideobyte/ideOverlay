#include "overlay/Effects.h"

#include <algorithm>
#include <cmath>

namespace overlay::fx {
namespace {

struct LayerSpec {
    float offset, blur, alpha;  // blur is the CSS blur radius (sigma = blur / 2)
};

// Three stacked shadows: a tight offset shadow plus two soft glows (mockup values).
void ShadowLayers(float s, float k, LayerSpec out[3]) {
    out[0] = {1.0f * k, (1.0f + 1.5f * s) * k, std::min(1.0f, 1.1f * s)};
    out[1] = {0.0f, (1.0f + 4.0f * s) * k, std::min(1.0f, 0.8f * s)};
    out[2] = {0.0f, (1.0f + s) * k, std::min(1.0f, 0.7f * s * s)};
}

float OutlineWidth(float s, float k) { return (0.6f + 0.9f * s) * k; }
float OutlineAlpha(float s) { return std::min(1.0f, 0.35f + 0.75f * s); }

// Box sizes whose passes approximate a Gaussian of the given sigma. Two passes are
// indistinguishable from three for a soft shadow and a third cheaper.
constexpr int kBoxPasses = 2;
void GaussBoxes(float sigma, int radii[kBoxPasses]) {
    const int n = kBoxPasses;
    const float wIdeal = std::sqrt(12.0f * sigma * sigma / n + 1.0f);
    int wl = static_cast<int>(std::floor(wIdeal));
    if (wl % 2 == 0) --wl;
    const int wu = wl + 2;
    const float mIdeal =
        (12.0f * sigma * sigma - n * wl * wl - 4.0f * n * wl - 3.0f * n) / (-4.0f * wl - 4.0f);
    const int m = static_cast<int>(std::lround(mIdeal));
    for (int i = 0; i < n; ++i) radii[i] = ((i < m ? wl : wu) - 1) / 2;
}

void BoxH(const float* src, float* dst, int w, int h, int r) {
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    for (int y = 0; y < h; ++y) {
        const float* s = src + static_cast<size_t>(y) * w;
        float* d = dst + static_cast<size_t>(y) * w;
        float sum = 0;
        for (int i = 0; i <= r && i < w; ++i) sum += s[i];
        for (int x = 0; x < w; ++x) {
            d[x] = sum * inv;
            if (x + r + 1 < w) sum += s[x + r + 1];
            if (x - r >= 0) sum -= s[x - r];
        }
    }
}

// Vertical pass walking rows (cache friendly) with one running sum per column.
void BoxV(const float* src, float* dst, int w, int h, int r) {
    thread_local std::vector<float> sums;
    sums.assign(static_cast<size_t>(w), 0.0f);
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    for (int i = 0; i <= r && i < h; ++i) {
        const float* row = src + static_cast<size_t>(i) * w;
        for (int x = 0; x < w; ++x) sums[x] += row[x];
    }
    for (int y = 0; y < h; ++y) {
        float* out = dst + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) out[x] = sums[x] * inv;
        if (y + r + 1 < h) {
            const float* add = src + static_cast<size_t>(y + r + 1) * w;
            for (int x = 0; x < w; ++x) sums[x] += add[x];
        }
        if (y - r >= 0) {
            const float* sub = src + static_cast<size_t>(y - r) * w;
            for (int x = 0; x < w; ++x) sums[x] -= sub[x];
        }
    }
}

// In-place Gaussian blur of buf using tmp as scratch.
void Blur(float* buf, float* tmp, int w, int h, float sigma) {
    if (sigma < 0.3f) return;
    int radii[kBoxPasses];
    GaussBoxes(sigma, radii);
    for (int r : radii) {
        if (r <= 0) continue;
        BoxH(buf, tmp, w, h, r);
        BoxV(tmp, buf, w, h, r);
    }
}

// One shadow layer: the content alpha shifted by (d, d) and blurred, into out (w*h).
// Wide blurs run at half resolution: they have no fine detail to lose, and it is
// four times fewer pixels.
void ShadowLayer(const float* a, int w, int h, int d, float sigma, float* out, float* tmp) {
    auto shifted = [&](int x, int y) -> float {
        const int sx = x - d, sy = y - d;
        return (sx < 0 || sy < 0 || sx >= w || sy >= h) ? 0.0f : a[static_cast<size_t>(sy) * w + sx];
    };

    if (sigma < 3.0f) {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) out[static_cast<size_t>(y) * w + x] = shifted(x, y);
        Blur(out, tmp, w, h, sigma);
        return;
    }

    const int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
    thread_local std::vector<float> half, halfTmp;
    half.resize(static_cast<size_t>(w2) * h2);
    halfTmp.resize(half.size());
    for (int y = 0; y < h2; ++y) {
        for (int x = 0; x < w2; ++x) {
            half[static_cast<size_t>(y) * w2 + x] =
                0.25f * (shifted(2 * x, 2 * y) + shifted(2 * x + 1, 2 * y) +
                         shifted(2 * x, 2 * y + 1) + shifted(2 * x + 1, 2 * y + 1));
        }
    }
    Blur(half.data(), halfTmp.data(), w2, h2, sigma / 2.0f);
    for (int y = 0; y < h; ++y) {
        const float fy = std::clamp((y + 0.5f) * 0.5f - 0.5f, 0.0f, static_cast<float>(h2 - 1));
        const int y0 = static_cast<int>(fy), y1 = std::min(y0 + 1, h2 - 1);
        const float ty = fy - static_cast<float>(y0);
        const float* r0 = half.data() + static_cast<size_t>(y0) * w2;
        const float* r1 = half.data() + static_cast<size_t>(y1) * w2;
        float* o = out + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const float fx = std::clamp((x + 0.5f) * 0.5f - 0.5f, 0.0f, static_cast<float>(w2 - 1));
            const int x0 = static_cast<int>(fx), x1 = std::min(x0 + 1, w2 - 1);
            const float tx = fx - static_cast<float>(x0);
            const float top = r0[x0] + (r0[x1] - r0[x0]) * tx;
            const float bottom = r1[x0] + (r1[x1] - r1[x0]) * tx;
            o[x] = top + (bottom - top) * ty;
        }
    }
}

// Index offsets (in a padded buffer of row stride `stride`) for a ring of 8 points at
// whole-pixel distance d, plus an inner ring at d/2 for thick outlines.
int RingOffsets(int d, int stride, int* out) {
    if (d <= 0) return 0;
    int n = 0;
    auto ring = [&](int r) {
        const int diag = static_cast<int>(std::lround(r * 0.7071f));
        const int pts[8][2] = {{r, 0}, {-r, 0}, {0, r}, {0, -r},
                               {diag, diag}, {-diag, diag}, {diag, -diag}, {-diag, -diag}};
        for (const auto& p : pts) out[n++] = p[1] * stride + p[0];
    };
    ring(d);
    if (d >= 2) ring(d / 2);
    return n;
}

void Outline(float s, float k, const float* a, int w, int h, float* out,
             std::vector<float>& padded) {
    // Dilate the content with two whole-pixel rings around the width and blend between
    // them for the fractional part. Reads from a zero-padded copy: no bounds checks.
    const float t = OutlineWidth(s, k);
    const float alpha = OutlineAlpha(s);
    const int d0 = static_cast<int>(std::floor(t)), d1 = d0 + 1;
    const float frac = t - static_cast<float>(d0);
    const int pad = d1 + 1;
    const int pw = w + 2 * pad;
    padded.assign(static_cast<size_t>(pw) * (h + 2 * pad), 0.0f);
    for (int y = 0; y < h; ++y) {
        std::copy(a + static_cast<size_t>(y) * w, a + static_cast<size_t>(y + 1) * w,
                  padded.begin() + static_cast<ptrdiff_t>(y + pad) * pw + pad);
    }
    int off0[16], off1[16];
    const int n0 = RingOffsets(d0, pw, off0), n1 = RingOffsets(d1, pw, off1);
    for (int y = 0; y < h; ++y) {
        const float* row = padded.data() + static_cast<size_t>(y + pad) * pw + pad;
        float* o = out + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const float* c = row + x;
            float m0 = *c, m1 = *c;
            for (int i = 0; i < n0; ++i) m0 = std::max(m0, c[off0[i]]);
            for (int i = 0; i < n1; ++i) m1 = std::max(m1, c[off1[i]]);
            o[x] = (m0 + (m1 - m0) * frac) * alpha;
        }
    }
}

}  // namespace

int Margin(const Params& p) {
    const float s = std::clamp(p.strength, 0.0f, 1.0f);
    if (s <= 0) return 1;
    if (p.effect == settings::Effect::Outline)
        return static_cast<int>(std::ceil(OutlineWidth(s, p.k))) + 2;
    LayerSpec layers[3];
    ShadowLayers(s, p.k, layers);
    float reach = 0;
    for (const auto& l : layers) reach = std::max(reach, l.offset + 1.5f * l.blur);  // 3 sigma
    return static_cast<int>(std::ceil(reach)) + 1;
}

void Compute(const Params& p, const float* a, int w, int h, float* out,
             std::vector<float>& bufA, std::vector<float>& bufB) {
    const size_t n = static_cast<size_t>(w) * h;
    std::fill(out, out + n, 0.0f);
    const float s = std::clamp(p.strength, 0.0f, 1.0f);
    if (s <= 0) return;

    if (p.effect == settings::Effect::Outline) {
        Outline(s, p.k, a, w, h, out, bufA);
        return;
    }

    bufA.resize(n);
    bufB.resize(n);
    LayerSpec layers[3];
    ShadowLayers(s, p.k, layers);
    for (const auto& l : layers) {
        if (l.alpha <= 0.001f) continue;
        ShadowLayer(a, w, h, static_cast<int>(std::lround(l.offset)), l.blur / 2.0f, bufA.data(),
                    bufB.data());
        for (size_t i = 0; i < n; ++i) {
            const float v = std::clamp(bufA[i], 0.0f, 1.0f) * l.alpha;
            out[i] = 1.0f - (1.0f - out[i]) * (1.0f - v);
        }
    }
}

void StrokePolyline(const Params& p, const float* xy, size_t count, float width, float r,
                    float g, float b, float a, float ox, float oy, int w, int h,
                    uint32_t* content, float* effect, std::vector<float>& dist) {
    const float s = std::clamp(p.strength, 0.0f, 1.0f);
    const bool outline = p.effect == settings::Effect::Outline;
    const float hw = width / 2.0f;

    // Effect profiles across the stroke, as a function of distance from its centre line.
    // A Gaussian-blurred straight stroke is exactly 0.5 * (erf((hw - d) / (sigma * sqrt 2))
    // + erf((hw + d) / (sigma * sqrt 2))); a dilated one is a wider stroke.
    constexpr float kStep = 8.0f;  // table entries per pixel
    LayerSpec layers[3]{};
    float reach = hw + 1.0f;
    if (s > 0) {
        if (outline) {
            reach += OutlineWidth(s, p.k);
        } else {
            ShadowLayers(s, p.k, layers);
            for (const auto& l : layers) reach = std::max(reach, hw + 1.5f * l.blur);
        }
    }
    // The shadow's distances arrive squared (see below), so its tables are keyed by d^2:
    // fine steps near the line, where the profile changes fastest, and no square roots.
    const bool shadow = s > 0 && !outline;
    const float step = shadow ? kStep / 2.0f : kStep;  // entries per key unit
    const float maxKey = shadow ? reach * reach : reach;
    const int entries = static_cast<int>(std::ceil(maxKey * step)) + 2;
    thread_local std::vector<float> offsetTable, centreTable;
    offsetTable.assign(static_cast<size_t>(entries), 0.0f);
    centreTable.assign(static_cast<size_t>(entries), 0.0f);
    auto blurred = [hw](float d, float blur) {
        const float k = 1.0f / (blur / 2.0f * 1.41421356f);
        return std::clamp(0.5f * (std::erf((hw - d) * k) + std::erf((hw + d) * k)), 0.0f, 1.0f);
    };
    if (s > 0) {
        for (int i = 0; i < entries - 1; ++i) {
            const float key = static_cast<float>(i) / step;
            const float d = shadow ? std::sqrt(key) : key;
            if (outline) {
                centreTable[i] = std::clamp(hw + OutlineWidth(s, p.k) + 0.5f - d, 0.0f, 1.0f) *
                                 OutlineAlpha(s);
            } else {
                offsetTable[i] = blurred(d, layers[0].blur) * layers[0].alpha;
                const float v1 = blurred(d, layers[1].blur) * layers[1].alpha;
                const float v2 = blurred(d, layers[2].blur) * layers[2].alpha;
                centreTable[i] = 1.0f - (1.0f - v1) * (1.0f - v2);
            }
        }
    }
    const float edge = static_cast<float>(entries - 1) / step;  // keys at or past this are 0
    const float* const offsetT = offsetTable.data();
    const float* const centreT = centreTable.data();
    auto lookup = [step, entries](const float* t, float key) {
        const float fi = std::min(key * step, static_cast<float>(entries - 2));
        const int i = static_cast<int>(fi);
        return t[i] + (t[i + 1] - t[i]) * (fi - static_cast<float>(i));
    };

    // Exact distance to the polyline, near it: enough for the line and the outline.
    const float nearReach = hw + 1.5f + (s > 0 && outline ? OutlineWidth(s, p.k) : 0.0f);
    dist.assign(static_cast<size_t>(w) * h, 1e30f);
    for (size_t i = 0; i + 1 < count; ++i) {
        const float x0 = xy[2 * i] + ox, y0 = xy[2 * i + 1] + oy;
        const float x1 = xy[2 * i + 2] + ox, y1 = xy[2 * i + 3] + oy;
        const int bx0 = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - nearReach)));
        const int bx1 = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + nearReach)));
        const int by0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - nearReach)));
        const int by1 = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + nearReach)));
        const float dx = x1 - x0, dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        const float inv = len2 > 0 ? 1.0f / len2 : 0.0f;
        for (int y = by0; y <= by1; ++y) {
            float* row = dist.data() + static_cast<size_t>(y) * w;
            const float py = y + 0.5f - y0;
            for (int x = bx0; x <= bx1; ++x) {
                const float px = x + 0.5f - x0;
                const float t = std::clamp((px * dx + py * dy) * inv, 0.0f, 1.0f);
                const float ex = px - t * dx, ey = py - t * dy;
                row[x] = std::min(row[x], std::sqrt(ex * ex + ey * ey));
            }
        }
    }

    // The shadow reaches much further. Its distances come from a separable transform:
    // each pixel column holds the line's vertical span, and a lower envelope of parabolas
    // along each row turns that into the 2D distance (Felzenszwalb & Huttenlocher), in
    // time proportional to the pixel count instead of the reach squared.
    thread_local std::vector<float> shadowDist;  // squared
    if (shadow) {
        thread_local std::vector<float> lo, hi, fv, zv;
        thread_local std::vector<int> cols, vv;
        lo.assign(static_cast<size_t>(w), 1e30f);
        hi.assign(static_cast<size_t>(w), -1e30f);
        for (size_t i = 0; i + 1 < count; ++i) {
            float x0 = xy[2 * i] + ox, y0 = xy[2 * i + 1] + oy;
            float x1 = xy[2 * i + 2] + ox, y1 = xy[2 * i + 3] + oy;
            if (x1 < x0) {
                std::swap(x0, x1);
                std::swap(y0, y1);
            }
            const int c0 = std::max(0, static_cast<int>(std::floor(x0)));
            const int c1 = std::min(w - 1, static_cast<int>(std::floor(x1)));
            for (int c = c0; c <= c1; ++c) {
                const float xa = std::max(x0, static_cast<float>(c));
                const float xb = std::min(x1, static_cast<float>(c + 1));
                const float ya = x1 > x0 ? y0 + (xa - x0) / (x1 - x0) * (y1 - y0) : y0;
                const float yb = x1 > x0 ? y0 + (xb - x0) / (x1 - x0) * (y1 - y0) : y1;
                lo[c] = std::min(lo[c], std::min(ya, yb));
                hi[c] = std::max(hi[c], std::max(ya, yb));
            }
        }
        cols.clear();
        for (int c = 0; c < w; ++c)
            if (lo[c] <= hi[c]) cols.push_back(c);

        shadowDist.assign(static_cast<size_t>(w) * h, edge);
        fv.resize(static_cast<size_t>(w));
        zv.resize(cols.size() + 1);
        vv.resize(cols.size());
        for (int y = 0; y < h && !cols.empty(); ++y) {
            const float yc = y + 0.5f;
            for (int c : cols) {
                const float v = std::max(0.0f, std::max(lo[c] - yc, yc - hi[c]));
                fv[c] = v * v;
            }
            // Lower envelope of the parabolas (x - c)^2 + f(c).
            int k = 0;
            vv[0] = cols[0];
            zv[0] = -1e30f;
            zv[1] = 1e30f;
            for (size_t j = 1; j < cols.size(); ++j) {
                const int q = cols[j];
                float sx;
                for (;;) {
                    const int pv = vv[k];
                    sx = ((fv[q] + static_cast<float>(q) * q) - (fv[pv] + static_cast<float>(pv) * pv)) /
                         (2.0f * static_cast<float>(q - pv));
                    if (sx > zv[k]) break;  // zv[0] is -inf, so this stops at k == 0
                    --k;
                }
                ++k;
                vv[k] = q;
                zv[k] = sx;
                zv[k + 1] = 1e30f;
            }
            float* row = shadowDist.data() + static_cast<size_t>(y) * w;
            k = 0;
            for (int x = 0; x < w; ++x) {
                while (zv[k + 1] < static_cast<float>(x)) ++k;
                const float dxp = static_cast<float>(x - vv[k]);
                row[x] = dxp * dxp + fv[vv[k]];
            }
        }
    }

    const int off = shadow ? static_cast<int>(std::lround(layers[0].offset)) : 0;
    const float* effDist = shadow ? shadowDist.data() : dist.data();
    auto q = [](float v) { return static_cast<uint32_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            // Line, premultiplied, over whatever an earlier line left.
            const float al = std::clamp(hw + 0.5f - dist[i], 0.0f, 1.0f) * a;
            if (al > 0) {
                const uint32_t c = content[i];
                const float keep = 1.0f - al;
                content[i] = q(b * al + static_cast<float>(c & 0xFF) / 255.0f * keep) |
                             (q(g * al + static_cast<float>((c >> 8) & 0xFF) / 255.0f * keep) << 8) |
                             (q(r * al + static_cast<float>((c >> 16) & 0xFF) / 255.0f * keep) << 16) |
                             (q(al + static_cast<float>(c >> 24) / 255.0f * keep) << 24);
            }
            if (s <= 0) continue;
            const float d = effDist[i];
            float e = d < edge ? lookup(centreT, d) : 0.0f;
            if (off != 0) {
                const int sx = x - off, sy = y - off;
                if (sx >= 0 && sy >= 0 && sx < w && sy < h) {
                    const float ds = effDist[static_cast<size_t>(sy) * w + sx];
                    if (ds < edge) e = 1.0f - (1.0f - e) * (1.0f - lookup(offsetT, ds));
                }
            }
            e *= a;
            effect[i] = 1.0f - (1.0f - effect[i]) * (1.0f - e);
        }
    }
}

void Composite(uint32_t* dst, int stride, const uint32_t* content, const float* effect, int w,
               int h) {
    for (int y = 0; y < h; ++y) {
        uint32_t* row = dst + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const uint32_t d = row[x], c = content[i];
            const float e = effect[i];
            if (c == 0 && e < 0.5f / 255.0f) continue;  // would round back to d
            float db = static_cast<float>(d & 0xFF), dg = static_cast<float>((d >> 8) & 0xFF);
            float dr = static_cast<float>((d >> 16) & 0xFF), da = static_cast<float>(d >> 24);
            // Black effect over the plate.
            db *= 1 - e;
            dg *= 1 - e;
            dr *= 1 - e;
            da = e * 255.0f + da * (1 - e);
            // Content (premultiplied) over that.
            const float ca = static_cast<float>(c >> 24) / 255.0f;
            db = static_cast<float>(c & 0xFF) + db * (1 - ca);
            dg = static_cast<float>((c >> 8) & 0xFF) + dg * (1 - ca);
            dr = static_cast<float>((c >> 16) & 0xFF) + dr * (1 - ca);
            da = static_cast<float>(c >> 24) + da * (1 - ca);
            auto q = [](float v) { return static_cast<uint32_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
            row[x] = q(db) | (q(dg) << 8) | (q(dr) << 16) | (q(da) << 24);
        }
    }
}

}  // namespace overlay::fx
