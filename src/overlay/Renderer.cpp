#include "overlay/Renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace overlay {
namespace {

// PLAN.md: Cascadia Mono, falling back to Consolas.
constexpr const wchar_t* kFontCandidates[] = {L"Cascadia Mono", L"Consolas"};

double NowMs() {
    static const double freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * 1000.0 / freq;
}

uint32_t Pack(const D2D1_COLOR_F& c) {
    auto b = [](float v) {
        return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255));
    };
    return (b(c.r) << 24) | (b(c.g) << 16) | (b(c.b) << 8) | b(c.a);
}

}  // namespace

// ---- Surface: a top-down 32-bit DIB selected into a memory DC -------------------------

bool Renderer::Surface::Ensure(int width, int height) {
    if (width <= w && height <= h && dib) return true;  // grow-only
    if (!dc) dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;

    const int nw = std::max(width, w), nh = std::max(height, h);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = nw;
    bi.bmiHeader.biHeight = -nh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* p = nullptr;
    HBITMAP nd = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
    if (!nd) return false;

    HGDIOBJ prev = SelectObject(dc, nd);
    if (!old) old = prev;
    if (dib) DeleteObject(dib);
    dib = nd;
    bits = static_cast<uint32_t*>(p);
    w = nw;
    h = nh;
    return true;
}

void Renderer::Surface::Release() {
    if (dc) {
        if (old) SelectObject(dc, old);
        DeleteDC(dc);
    }
    if (dib) DeleteObject(dib);
    *this = Surface{};
}

// ---- Renderer --------------------------------------------------------------------------

Renderer::~Renderer() { image_.Release(); }

bool Renderer::Init() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf())))
        return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()))))
        return false;

    ComPtr<IDWriteFontCollection> fonts;
    if (SUCCEEDED(dwrite_->GetSystemFontCollection(fonts.GetAddressOf()))) {
        for (const wchar_t* name : kFontCandidates) {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists) {
                family_ = name;
                break;
            }
        }
    }
    if (family_.empty()) family_ = L"Consolas";

    return image_.Ensure(1, 1) && EnsureTarget();
}

bool Renderer::EnsureTarget() {
    if (target_) return true;
    brushes_.clear();
    // Software target: keeps the GPU driver out of our process. 96 DPI so 1 DIP == 1 px;
    // we do our own DPI scaling.
    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    if (FAILED(d2d_->CreateDCRenderTarget(&props, target_.GetAddressOf()))) return false;
    // ClearType can't work on a transparent surface.
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

IDWriteTextFormat* Renderer::Format(float px) {
    if (format_ && formatPx_ == px) return format_.Get();
    format_.Reset();
    if (FAILED(dwrite_->CreateTextFormat(family_.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                         px, L"en-us", format_.GetAddressOf())))
        return nullptr;
    format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    formatPx_ = px;
    return format_.Get();
}

IUnknown* Renderer::Brush(const D2D1_COLOR_F& color) {
    const uint32_t key = Pack(color);
    for (auto& [k, brush] : brushes_)
        if (k == key) return brush.Get();
    if (!EnsureTarget()) return nullptr;
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(target_->CreateSolidColorBrush(color, brush.GetAddressOf()))) return nullptr;
    brushes_.emplace_back(key, brush);
    return brush.Get();
}

bool Renderer::EndDraw() {
    const HRESULT hr = target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        target_.Reset();  // rebuilt (with fresh brushes) on the next frame
        brushes_.clear();
        return false;
    }
    GdiFlush();  // make sure the pixels have landed in the DIB before the CPU reads them
    return SUCCEEDED(hr);
}

void Renderer::ApplyEffect(uint32_t* dst, int dstStride, int w, int h) {
    const double t0 = NowMs();
    const size_t n = static_cast<size_t>(w) * h;
    alpha_.resize(n);
    effect_.resize(n);
    for (size_t i = 0; i < n; ++i) alpha_[i] = static_cast<float>(content_[i] >> 24) / 255.0f;
    fx::Compute(style_.effect, alpha_.data(), w, h, effect_.data(), scratchA_, scratchB_);
    fx::Composite(dst, dstStride, content_.data(), effect_.data(), w, h);
    timings_.effectMs += NowMs() - t0;
}

bool Renderer::RenderBase(const Scene& scene, const RenderStyle& style) {
    if (!EnsureTarget()) return false;
    style_ = style;

    const int m = fx::Margin(style.effect);
    const int plateW = static_cast<int>(std::ceil(scene.width));
    const int plateH = static_cast<int>(std::ceil(scene.height));
    const int w = plateW + 2 * m, h = plateH + 2 * m;
    if (w <= 0 || h <= 0 || !image_.Ensure(w, h)) return false;

    const double t0 = NowMs();
    const RECT bound{0, 0, w, h};
    if (FAILED(target_->BindDC(image_.dc, &bound))) return false;

    // Pass 1: content only (no graphs), to get its alpha for the effect.
    target_->BeginDraw();
    target_->Clear(D2D1::ColorF(0, 0, 0, 0));
    target_->SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(m),
                                                         static_cast<float>(m)));
    auto* white = static_cast<ID2D1Brush*>(
        static_cast<ID2D1SolidColorBrush*>(Brush(D2D1::ColorF(1, 1, 1, 1))));
    for (const TextItem& t : scene.texts) target_->DrawTextLayout(t.origin, t.layout.Get(), white);
    for (const RectItem& r : scene.rects) {
        if (auto* brush = static_cast<ID2D1SolidColorBrush*>(Brush(r.color)))
            target_->FillRectangle(r.rect, brush);
    }
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    if (!EndDraw()) return false;

    content_.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        std::memcpy(&content_[static_cast<size_t>(y) * w],
                    image_.bits + static_cast<size_t>(y) * image_.w, static_cast<size_t>(w) * 4);
    }

    // Pass 2: the background plate (or nothing).
    if (style.background > 0) {
        target_->BeginDraw();
        target_->Clear(D2D1::ColorF(0, 0, 0, 0));
        if (auto* brush = static_cast<ID2D1SolidColorBrush*>(Brush(
                settings::Rgb(settings::kPlate, std::clamp(style.background, 0.0f, 1.0f))))) {
            const D2D1_RECT_F plate = D2D1::RectF(static_cast<float>(m), static_cast<float>(m),
                                                  static_cast<float>(m + plateW),
                                                  static_cast<float>(m + plateH));
            target_->FillRoundedRectangle(D2D1::RoundedRect(plate, scene.radius, scene.radius),
                                          brush);
        }
        if (!EndDraw()) return false;
    } else {
        for (int y = 0; y < h; ++y)
            std::memset(image_.bits + static_cast<size_t>(y) * image_.w, 0,
                        static_cast<size_t>(w) * 4);
    }
    timings_.d2dMs += NowMs() - t0;

    ApplyEffect(image_.bits, image_.w, w, h);

    // Keep a copy for the graph layer to draw over.
    base_.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        std::memcpy(&base_[static_cast<size_t>(y) * w], image_.bits + static_cast<size_t>(y) * image_.w,
                    static_cast<size_t>(w) * 4);
    }

    imageW_ = w;
    imageH_ = h;
    margin_ = m;

    // The area the graph layer may touch: every slot, grown by the effect's reach.
    graphRect_ = RECT{};
    for (const GraphSlot& g : scene.graphs) {
        const int grow = m + static_cast<int>(std::ceil(g.lineWidth));
        RECT r{static_cast<LONG>(std::floor(g.rect.left)) + m - grow,
               static_cast<LONG>(std::floor(g.rect.top)) + m - grow,
               static_cast<LONG>(std::ceil(g.rect.right)) + m + grow,
               static_cast<LONG>(std::ceil(g.rect.bottom)) + m + grow};
        if (IsRectEmpty(&graphRect_)) graphRect_ = r;
        else UnionRect(&graphRect_, &graphRect_, &r);
    }
    const RECT all{0, 0, w, h};
    IntersectRect(&graphRect_, &graphRect_, &all);
    return true;
}

bool Renderer::RenderGraphs(const std::vector<LineItem>& lines) {
    if (IsRectEmpty(&graphRect_) || imageW_ == 0) return true;
    if (!EnsureTarget()) return false;

    const int rx = graphRect_.left, ry = graphRect_.top;
    const int rw = graphRect_.right - rx, rh = graphRect_.bottom - ry;

    // Restore the base under the graph area.
    for (int y = 0; y < rh; ++y) {
        std::memcpy(image_.bits + static_cast<size_t>(ry + y) * image_.w + rx,
                    &base_[static_cast<size_t>(ry + y) * imageW_ + rx], static_cast<size_t>(rw) * 4);
    }

    // Rasterize the lines and their effect on the CPU: Direct2D's per-draw setup costs
    // more than the whole line does at this size, and a thin line's shadow or outline
    // has a closed form, so it needs no blur pass.
    const double t0 = NowMs();
    const size_t n = static_cast<size_t>(rw) * rh;
    content_.assign(n, 0u);
    effect_.assign(n, 0.0f);
    for (const LineItem& l : lines) {
        fx::StrokePolyline(style_.effect, &l.points[0].x, l.points.size(), l.width, l.color.r,
                           l.color.g, l.color.b, l.color.a, static_cast<float>(margin_ - rx),
                           static_cast<float>(margin_ - ry), rw, rh, content_.data(),
                           effect_.data(), scratchA_);
    }
    fx::Composite(image_.bits + static_cast<size_t>(ry) * image_.w + rx, image_.w,
                  content_.data(), effect_.data(), rw, rh);
    timings_.effectMs += NowMs() - t0;
    return true;
}

}  // namespace overlay
