// Unit test for M8 frame-gen grouping: FrameHistory and SessionRecorder on made-up present
// timings. Build and run: tools\build-tools.ps1, then tools\grouptest\grouptest.exe.
// With <csv> <HH:MM> it replays a recorded present log instead, e.g.
//   grouptest.exe <presents.csv> <HH:MM>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "frames/FrameHistory.h"
#include "frames/Session.h"

using namespace frames;
static const double F = 10'000'000.0;  // QPC ticks a second
static int fails = 0;

struct Feed {
    FrameHistory h{F};
    SessionRecorder rec{1, L"t.exe", F};
    double t = 1.0;  // seconds
    std::mt19937 rng{42};
    void Present() {
        const uint64_t q = static_cast<uint64_t>(t * F);
        h.Add(q);
        rec.Add(q, 1, h.StartedGroup(), h.FrameGen());
    }
    // `seconds` of real frames at `realFps`, each a group of `n` presents `burstMs` apart,
    // with +-jitter on the gap between groups. evenly: n presents spaced evenly instead.
    void Run(double seconds, double realFps, int n, double burstMs, double jitterMs = 0.3, bool evenly = false) {
        std::uniform_real_distribution<double> j(-jitterMs, jitterMs);
        const double end = t + seconds;
        while (t < end) {
            const double frame = 1.0 / realFps + j(rng) / 1000.0;
            for (int i = 0; i < n; ++i) {
                Present();
                if (i + 1 < n) t += evenly ? frame / n : burstMs / 1000.0;
            }
            t += evenly ? frame / n : frame - (n - 1) * burstMs / 1000.0;
        }
    }
};

static void Check(const char* name, bool ok, const FrameSummary& s) {
    printf("%-58s %s  fps=%6.1f real=%6.1f ms=%5.2f low1=%6.1f\n", name, ok ? "ok  " : "FAIL", s.fps, s.realFps,
           s.frameMs, s.low1);
    if (!ok) ++fails;
}
static bool Near(float v, double want, double tol) { return !std::isnan(v) && std::fabs(v - want) <= tol; }

// Replays a recorded fg-check-presents.csv window (rows whose clock starts with `prefix`).
static int Replay(const char* path, const char* prefix) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") || !f) return 1;
    char line[512];
    FrameHistory h{F};
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, prefix, strlen(prefix)) != 0) continue;
        const char* c = strchr(line, ',');
        if (!c) continue;
        const double ms = atof(c + 1);
        h.Add(static_cast<uint64_t>(1e7 + ms * 1e4));
        ++n;
        if (n % 200 == 0) {
            auto s = h.Summarize();
            printf("  %s after %4d presents: fps=%6.1f real=%6.1f ms=%5.2f low1=%5.1f low01=%5.1f\n", prefix, n, s.fps,
                   s.realFps, s.frameMs, s.low1, s.low01);
        }
    }
    fclose(f);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3) return Replay(argv[1], argv[2]);
    {
        Feed f; f.Run(10, 60, 1, 0);
        auto s = f.h.Summarize();
        Check("60 fps, no frame gen: one number", std::isnan(s.realFps) && Near(s.fps, 60, 1), s);
    }
    {
        Feed f; f.Run(10, 51, 2, 1.1);
        auto s = f.h.Summarize();
        Check("DLSS 2x as measured (pairs 1.1 ms, 51 real)", Near(s.fps, 102, 2) && Near(s.realFps, 51, 1) && Near(s.frameMs, 19.6, 0.5), s);
    }
    {
        Feed f; f.Run(10, 60, 3, 1.0);
        auto s = f.h.Summarize();
        Check("3x, groups of 3", Near(s.fps, 180, 3) && Near(s.realFps, 60, 1), s);
    }
    {
        Feed f; f.Run(10, 60, 4, 1.0);
        auto s = f.h.Summarize();
        Check("4x, groups of 4", Near(s.fps, 240, 4) && Near(s.realFps, 60, 1), s);
    }
    {
        Feed f; f.Run(10, 150, 2, 1.0, 0.2);
        auto s = f.h.Summarize();
        Check("2x at 150 real (6.7 ms between pairs)", Near(s.realFps, 150, 3), s);
    }
    {
        Feed f; f.Run(10, 200, 2, 0.8, 0.2);
        auto s = f.h.Summarize();
        Check("2x at 200 real, pairs 0.8 ms (info: limit)", Near(s.realFps, 200, 4), s);
    }
    {
        Feed f; f.Run(10, 300, 1, 0, 0.6);
        auto s = f.h.Summarize();
        Check("300 fps jittery, no frame gen", std::isnan(s.realFps) && Near(s.fps, 300, 8), s);
    }
    {
        Feed f; f.Run(10, 60, 2, 0, 0.3, true);
        auto s = f.h.Summarize();
        Check("2x spaced evenly (not seen, one number)", std::isnan(s.realFps) && Near(s.fps, 120, 2), s);
    }
    {
        Feed f; f.Run(10, 240, 1, 0, 0.6);
        auto s = f.h.Summarize();
        Check("240 fps jittery, no frame gen", std::isnan(s.realFps) && Near(s.fps, 240, 5), s);
    }
    {
        // 60 fps with a stray double present (1 ms) every 30 frames.
        Feed f;
        for (int k = 0; k < 20; ++k) { f.Run(0.5, 60, 1, 0); f.Present(); f.t += 0.001; }
        auto s = f.h.Summarize();
        Check("60 fps with a stray double present twice a second", std::isnan(s.realFps), s);
    }
    {
        Feed f; f.Run(1.0, 51, 2, 1.1);
        auto s = f.h.Summarize();
        Check("only 1 s of frame gen yet: not on", std::isnan(s.realFps), s);
        f.Run(2.0, 51, 2, 1.1);
        s = f.h.Summarize();
        Check("after 3 s: on", Near(s.realFps, 51, 1.5), s);
    }
    {
        Feed f; f.Run(10, 51, 2, 1.1);
        f.Run(1.0, 44, 1, 0);
        auto s1 = f.h.Summarize();
        f.Run(2.0, 44, 1, 0);
        auto s2 = f.h.Summarize();
        Check("switched off: still on 1 s later", !std::isnan(s1.realFps), s1);
        Check("switched off: off 3 s later", std::isnan(s2.realFps) && Near(s2.fps, 44, 1), s2);
    }
    {
        // A loading screen: a 3 s pause, then frame gen again.
        Feed f; f.Run(10, 51, 2, 1.1); f.t += 3.0; f.Run(4, 51, 2, 1.1);
        auto s = f.h.Summarize();
        Check("pause then frame gen again", Near(s.realFps, 51, 1.5), s);
    }
    {
        // Session: 5 min DLSS 2x, then 1 min without.
        Feed f; f.Run(300, 51, 2, 1.1); f.Run(60, 44, 1, 0);
        SessionResult r = f.rec.Finish();
        const bool ok = r.frameGen && Near(r.avgFps, (300 * 102 + 60 * 44) / 360.0, 2) &&
                        Near(r.realFps, (300 * 51 + 60 * 44) / 360.0, 2) && r.perSecond.size() >= 359;
        printf("%-58s %s  avg=%.1f real=%.1f low1=%.1f low01=%.1f stutters=%u played=%.0f s, chart[10]=%u\n",
               "session: 5 min 2x then 1 min off", ok ? "ok  " : "FAIL", r.avgFps, r.realFps, r.low1, r.low01,
               r.stutters, r.playedSeconds, r.perSecond.size() > 10 ? r.perSecond[10] : 0);
        if (!ok) ++fails;
    }
    {
        Feed f; f.Run(120, 60, 1, 0);
        SessionResult r = f.rec.Finish();
        const bool ok = !r.frameGen && Near(r.avgFps, 60, 1) && r.realFps == 0 && r.perSecond.size() >= 119;
        printf("%-58s %s  avg=%.1f real=%.1f low1=%.1f chart[10]=%u\n", "session: 2 min without frame gen",
               ok ? "ok  " : "FAIL", r.avgFps, r.realFps, r.low1, r.perSecond[10]);
        if (!ok) ++fails;
    }
    printf("%s\n", fails ? "SOME FAILED" : "all passed");
    return fails;
}
