#include "overlay/Layout.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>

using Microsoft::WRL::ComPtr;

namespace overlay {
namespace {

namespace st = settings::stat;
using settings::Rgb;

// All spacing in em, taken from the locked mockup (PLAN.md, visual design).
constexpr float kPadX = 0.67f;
constexpr float kPadY = 0.33f;
constexpr float kRowH = 1.45f;
constexpr float kRowGap = 0.08f;
constexpr float kColGap = 0.83f;
constexpr float kRadius = 0.33f;
constexpr float kUnitSize = 0.92f;
constexpr float kSpanMinW = 7.0f;
constexpr float kSpanPad = 0.25f;
constexpr float kGraphH = 1.5f;
constexpr float kCoresH = 1.17f;
constexpr float kBarGap = 0.58f;
constexpr float kSepMargin = 0.67f;
constexpr float kBarGraphW = 4.67f, kBarGraphH = 1.17f;
constexpr float kBarCoresW = 2.5f, kBarCoresH = 0.92f;
constexpr float kCoreGap = 0.25f;

bool Ok(float v) { return !std::isnan(v); }

std::wstring Pad(std::wstring s, int width) {
    if (static_cast<int>(s.size()) < width) s.insert(0, width - s.size(), L' ');
    return s;
}
std::wstring Int(float v, int width = 0) {
    return Pad(Ok(v) ? std::to_wstring(std::lround(v)) : std::wstring(L"—"), width);
}
std::wstring Fix1(float v, int width = 0) {
    wchar_t buf[32];
    if (Ok(v)) swprintf_s(buf, L"%.1f", v);
    else wcscpy_s(buf, L"—");
    return Pad(buf, width);
}

struct Run {
    std::wstring text;
    D2D1_COLOR_F color;
    bool unit;
};
using Runs = std::vector<Run>;

struct Measured {
    ComPtr<IDWriteTextLayout> layout;
    float width = 0, height = 0, baseline = 0;
};

class Builder {
public:
    Builder(const settings::Settings& s, const app::Snapshot& d, float scale, SceneContext& ctx)
        : s_(s), d_(d), ctx_(ctx), em_(s.textPx * scale) {
        value_ = Rgb(settings::kValueColors[std::clamp(s.valueColor, 0,
                                                       settings::kValueColorCount - 1)].rgb);
        const uint32_t vrgb = settings::kValueColors[std::clamp(
                                  s.valueColor, 0, settings::kValueColorCount - 1)].rgb;
        // A label that would match the value color turns white (PLAN.md).
        auto label = [&](uint32_t rgb) { return Rgb(rgb == vrgb ? 0xFFFFFF : rgb); };
        frame_ = label(settings::kLabelFrame);
        gpu_ = label(settings::kLabelGpu);
        cpu_ = label(settings::kLabelCpu);
        unit_ = Rgb(settings::kUnit);
        ref_ = Measure({V(L"0")});
    }

    Scene Build() {
        scene_.radius = std::round(kRadius * em_);
        if (s_.stats == st::Fps) BuildFpsOnly();
        else if (s_.layout == settings::Layout::Bar) BuildBar();
        else BuildBlock();
        return std::move(scene_);
    }

private:
    float Em(float v) const { return v * em_; }
    Run V(std::wstring t) const { return Run{std::move(t), value_, false}; }
    Run U(std::wstring t) const { return Run{std::move(t), unit_, true}; }
    static Run L(std::wstring t, const D2D1_COLOR_F& c) { return Run{std::move(t), c, false}; }

    // FPS, and with frame generation the real rate after it in the units color: "238 (60)"
    // (PLAN.md, M8). The real rate keeps 3 digits' room, taken in front of the whole
    // value (unit-sized, so the width matches exactly), so the box only changes width
    // when frame gen turns on or off.
    Runs FpsValue(const wchar_t* lead = L"") const {
        if (!Ok(d_.realFps)) return {V(lead + Int(d_.fps, 3))};
        const std::wstring real = L"(" + Int(d_.realFps) + L")";
        Runs r;
        if (real.size() < 5) r.push_back(U(std::wstring(5 - real.size(), L' ')));
        r.push_back(V(lead + Int(d_.fps, 3)));
        r.push_back(U(L" " + real));
        return r;
    }

    Measured Measure(const Runs& runs) {
        std::wstring text;
        for (const Run& r : runs) text += r.text;
        Measured m;
        if (FAILED(ctx_.DWrite()->CreateTextLayout(text.c_str(),
                                                   static_cast<UINT32>(text.size()),
                                                   ctx_.Format(em_), 8192.0f, 8192.0f,
                                                   m.layout.GetAddressOf())))
            return m;
        UINT32 pos = 0;
        for (const Run& r : runs) {
            const DWRITE_TEXT_RANGE range{pos, static_cast<UINT32>(r.text.size())};
            m.layout->SetDrawingEffect(ctx_.Brush(r.color), range);
            if (r.unit) m.layout->SetFontSize(em_ * kUnitSize, range);
            pos += range.length;
        }
        DWRITE_TEXT_METRICS tm{};
        m.layout->GetMetrics(&tm);
        m.width = tm.widthIncludingTrailingWhitespace;
        m.height = tm.height;
        DWRITE_LINE_METRICS lm{};
        UINT32 lines = 0;
        if (SUCCEEDED(m.layout->GetLineMetrics(&lm, 1, &lines))) m.baseline = lm.baseline;
        return m;
    }

    void AddText(const Measured& m, float x, float baseline) {
        if (m.layout) scene_.texts.push_back({m.layout, D2D1::Point2F(x, baseline - m.baseline)});
    }

    void AddGraph(const D2D1_RECT_F& r) {
        scene_.graphs.push_back({r, std::max(1.0f, 1.3f * em_ / 12.0f), frame_});
    }

    void AddCores(const D2D1_RECT_F& r) {
        const auto& cores = d_.coreUsage;
        if (cores.empty()) return;
        const float n = static_cast<float>(cores.size());
        const float gap = Em(kCoreGap);
        const float bw = ((r.right - r.left) - gap * (n - 1)) / n;
        const float h = r.bottom - r.top;
        for (size_t i = 0; i < cores.size(); ++i) {
            const float x = r.left + static_cast<float>(i) * (bw + gap);
            const float bh = std::max(1.0f, std::clamp(cores[i], 0.0f, 100.0f) / 100.0f * h);
            scene_.rects.push_back({D2D1::RectF(x, r.bottom - bh, x + bw, r.bottom), cpu_});
        }
    }

    float RowBaseline(float rowTop) const {
        return rowTop + (Em(kRowH) - ref_.height) / 2 + ref_.baseline;
    }

    // ---- FPS only: just the number -------------------------------------------------
    void BuildFpsOnly() {
        Measured v = Measure(FpsValue());
        scene_.width = std::ceil(v.width + 2 * Em(kPadX));
        scene_.height = std::ceil(Em(kRowH) + 2 * Em(kPadY));
        AddText(v, Em(kPadX), RowBaseline(Em(kPadY)));
    }

    // ---- Block: label left, value right-aligned ----------------------------------------
    struct Row {
        enum Kind { Text, Graph, Cores } kind = Text;
        Measured label, value;
    };

    void TextRow(std::vector<Row>& rows, const wchar_t* label, const D2D1_COLOR_F& c,
                 const Runs& value) {
        rows.push_back({Row::Text, Measure({L(label, c)}), Measure(value)});
    }

    static void Join(Runs& out, const Runs& part, const Run& sep) {
        if (!out.empty()) out.push_back(sep);
        out.insert(out.end(), part.begin(), part.end());
    }

    void BuildBlock() {
        std::vector<Row> rows;
        if (s_.Has(st::Fps)) TextRow(rows, L"FPS", frame_, FpsValue());
        if (s_.Has(st::FrameTime))
            TextRow(rows, L"Frame", frame_, {V(Fix1(d_.frameMs, 4)), U(L" ms")});
        if (s_.Has(st::Lows))
            TextRow(rows, L"Lows", frame_, {V(Int(d_.low1)), U(L" / "), V(Int(d_.low01))});
        if (s_.Has(st::Graph)) rows.push_back({Row::Graph, {}, {}});

        Runs gpu;
        if (s_.Has(st::GpuUsage)) Join(gpu, {V(Int(d_.gpuUsage, 3)), U(L"%")}, V(L" "));
        if (s_.Has(st::GpuTemp)) Join(gpu, {V(Int(d_.gpuTemp)), U(L"°C")}, V(L" "));
        if (!gpu.empty()) TextRow(rows, L"GPU", gpu_, gpu);
        if (s_.Has(st::Vram))
            TextRow(rows, L"VRAM", gpu_,
                    {V(Fix1(d_.vramUsedGB)), U(L"/" + Int(d_.vramTotalGB) + L" GB")});
        if (s_.Has(st::GpuClock))
            TextRow(rows, L"Clock", gpu_,
                    {V(Int(d_.gpuClockMHz)), U(L" MHz")});

        Runs cpu;
        if (s_.Has(st::CpuUsage)) Join(cpu, {V(Int(d_.cpuUsage, 3)), U(L"%")}, V(L" "));
        if (s_.Has(st::CpuTemp)) Join(cpu, {V(Int(d_.cpuTemp)), U(L"°C")}, V(L" "));
        if (!cpu.empty()) TextRow(rows, L"CPU", cpu_, cpu);
        if (s_.Has(st::Cores)) rows.push_back({Row::Cores, {}, {}});
        if (s_.Has(st::Ram))
            TextRow(rows, L"RAM", cpu_,
                    {V(Fix1(d_.ramUsedGB)), U(L"/" + Int(d_.ramTotalGB) + L" GB")});

        float labelW = 0, valueW = 0;
        bool hasSpan = false;
        for (const Row& r : rows) {
            if (r.kind == Row::Text) {
                labelW = std::max(labelW, r.label.width);
                valueW = std::max(valueW, r.value.width);
            } else {
                hasSpan = true;
            }
        }
        float contentW = labelW + valueW + (valueW > 0 ? Em(kColGap) : 0);
        if (hasSpan) contentW = std::max(contentW, Em(kSpanMinW));

        const float left = Em(kPadX), right = left + contentW;
        float y = Em(kPadY);
        for (const Row& r : rows) {
            switch (r.kind) {
                case Row::Text: {
                    const float base = RowBaseline(y);
                    AddText(r.label, left, base);
                    AddText(r.value, right - r.value.width, base);
                    y += Em(kRowH);
                    break;
                }
                case Row::Graph:
                    y += Em(kSpanPad);
                    AddGraph(D2D1::RectF(left, y, right, y + Em(kGraphH)));
                    y += Em(kGraphH) + Em(kSpanPad);
                    break;
                case Row::Cores:
                    y += Em(kSpanPad);
                    AddCores(D2D1::RectF(left, y, right, y + Em(kCoresH)));
                    y += Em(kCoresH) + Em(kSpanPad);
                    break;
            }
            y += Em(kRowGap);
        }
        if (!rows.empty()) y -= Em(kRowGap);
        scene_.width = std::ceil(right + Em(kPadX));
        scene_.height = std::ceil(y + Em(kPadY));
    }

    // ---- Bar: one line, groups divided by thin separators ------------------------------
    struct Seg {
        enum Kind { Text, Graph, Cores, Gap, Sep } kind;
        Measured text;
    };

    float SegWidth(const Seg& g) const {
        switch (g.kind) {
            case Seg::Text: return g.text.width;
            case Seg::Graph: return Em(kBarGraphW);
            case Seg::Cores: return Em(kBarCoresW);
            case Seg::Gap: return Em(kBarGap);
            case Seg::Sep: return SepWidth() + 2 * Em(kSepMargin);
        }
        return 0;
    }
    float SepWidth() const { return std::max(1.0f, std::round(em_ / 12.0f)); }

    void BuildBar() {
        std::vector<std::vector<Seg>> groups;
        auto text = [&](const Runs& r) { return Seg{Seg::Text, Measure(r)}; };
        auto join = [&](std::vector<Seg>& g, Seg seg) {
            if (!g.empty()) g.push_back({Seg::Gap, {}});
            g.push_back(std::move(seg));
        };

        std::vector<Seg> frame;
        if (s_.Has(st::Fps)) {
            Runs fps{L(L"FPS", frame_)};
            for (Run& r : FpsValue(L" ")) fps.push_back(std::move(r));
            join(frame, text(fps));
        }
        if (s_.Has(st::Lows))
            join(frame, text({L(L"1%", frame_), V(L" " + Int(d_.low1, 3) + L" "),
                              L(L"0.1%", frame_), V(L" " + Int(d_.low01, 3))}));
        if (s_.Has(st::FrameTime)) join(frame, text({V(Fix1(d_.frameMs, 4)), U(L"ms")}));
        if (s_.Has(st::Graph)) join(frame, {Seg::Graph, {}});
        if (!frame.empty()) groups.push_back(std::move(frame));

        Runs gpu;
        if (s_.Has(st::GpuUsage)) Join(gpu, {V(Int(d_.gpuUsage, 3)), U(L"%")}, V(L" "));
        if (s_.Has(st::GpuTemp)) Join(gpu, {V(Int(d_.gpuTemp)), U(L"°")}, V(L" "));
        if (s_.Has(st::Vram))
            Join(gpu, {V(Fix1(d_.vramUsedGB)), U(L"/" + Int(d_.vramTotalGB) + L"G")}, V(L" "));
        if (s_.Has(st::GpuClock))
            Join(gpu, {V(Int(d_.gpuClockMHz)), U(L"MHz")}, V(L" "));
        if (!gpu.empty()) {
            gpu.insert(gpu.begin(), {L(L"GPU", gpu_), V(L" ")});
            groups.push_back({text(gpu)});
        }

        Runs cpu;
        if (s_.Has(st::CpuUsage)) Join(cpu, {V(Int(d_.cpuUsage, 3)), U(L"%")}, V(L" "));
        if (s_.Has(st::CpuTemp)) Join(cpu, {V(Int(d_.cpuTemp)), U(L"°")}, V(L" "));
        if (!cpu.empty() || s_.Has(st::Cores)) {
            std::vector<Seg> g;
            if (cpu.empty()) cpu.push_back(L(L"CPU", cpu_));
            else cpu.insert(cpu.begin(), {L(L"CPU", cpu_), V(L" ")});
            g.push_back(text(cpu));
            if (s_.Has(st::Cores)) join(g, {Seg::Cores, {}});
            groups.push_back(std::move(g));
        }

        if (s_.Has(st::Ram))
            groups.push_back({text({L(L"RAM", cpu_), V(L" " + Fix1(d_.ramUsedGB)),
                                    U(L"/" + Int(d_.ramTotalGB) + L"G")})});

        std::vector<Seg> line;
        for (auto& g : groups) {
            if (!line.empty()) line.push_back({Seg::Sep, {}});
            for (auto& seg : g) line.push_back(std::move(seg));
        }

        const float base = RowBaseline(Em(kPadY));
        float x = Em(kPadX);
        for (const Seg& g : line) {
            const float w = SegWidth(g);
            switch (g.kind) {
                case Seg::Text: AddText(g.text, x, base); break;
                case Seg::Graph:
                    AddGraph(D2D1::RectF(x, base + Em(0.17f) - Em(kBarGraphH), x + w,
                                         base + Em(0.17f)));
                    break;
                case Seg::Cores:
                    AddCores(D2D1::RectF(x, base + Em(0.08f) - Em(kBarCoresH), x + w,
                                         base + Em(0.08f)));
                    break;
                case Seg::Sep: {
                    const float sx = x + Em(kSepMargin);
                    scene_.rects.push_back(
                        {D2D1::RectF(sx, base + Em(0.08f) - Em(0.92f), sx + SepWidth(),
                                     base + Em(0.08f)),
                         D2D1::ColorF(1, 1, 1, 0.6f)});
                    break;
                }
                case Seg::Gap: break;
            }
            x += w;
        }
        scene_.width = std::ceil(x + Em(kPadX));
        scene_.height = std::ceil(Em(kRowH) + 2 * Em(kPadY));
    }

    const settings::Settings& s_;
    const app::Snapshot& d_;
    SceneContext& ctx_;
    float em_;
    D2D1_COLOR_F value_{}, frame_{}, gpu_{}, cpu_{}, unit_{};
    Measured ref_;
    Scene scene_;
};

}  // namespace

Scene BuildScene(const settings::Settings& s, const app::Snapshot& data, float scale,
                 SceneContext& ctx) {
    if (s.stats == 0) return {};
    return Builder(s, data, scale, ctx).Build();
}

void BuildGraphLines(const Scene& scene, const app::Snapshot& data, std::vector<LineItem>& out) {
    out.clear();
    const auto& ft = data.frameTimes;
    if (ft.size() < 2 || scene.graphs.empty()) return;

    std::vector<float> sorted(ft);
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const float top = std::max(sorted[sorted.size() / 2], 0.01f) * 2.5f;

    for (const GraphSlot& g : scene.graphs) {
        const D2D1_RECT_F& r = g.rect;
        const float h = r.bottom - r.top, w = r.right - r.left;
        // One point per pixel column, keeping the slowest frame in each column so a
        // spike is never averaged away.
        const int cols = std::max(2, static_cast<int>(std::lround(w)));
        LineItem line{{}, g.lineWidth, g.color};
        line.points.reserve(static_cast<size_t>(cols));
        for (int c = 0; c < cols; ++c) {
            const size_t i0 = ft.size() * static_cast<size_t>(c) / static_cast<size_t>(cols);
            size_t i1 = ft.size() * static_cast<size_t>(c + 1) / static_cast<size_t>(cols);
            if (i1 <= i0) i1 = i0 + 1;
            float worst = 0;
            for (size_t i = i0; i < i1 && i < ft.size(); ++i) worst = std::max(worst, ft[i]);
            const float x = r.left + w * static_cast<float>(c) / static_cast<float>(cols - 1);
            const float y = r.bottom - std::clamp(worst / top, 0.0f, 1.0f) * h;
            line.points.push_back(D2D1::Point2F(x, y));
        }
        out.push_back(std::move(line));
    }
}

}  // namespace overlay
