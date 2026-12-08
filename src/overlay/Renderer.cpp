#include "overlay/Renderer.h"

#include <algorithm>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace overlay {
namespace {

// PLAN.md: Cascadia Mono, falling back to Consolas.
constexpr const wchar_t* kFontCandidates[] = {L"Cascadia Mono", L"Consolas"};

// M0 look: white text with a simple dark shadow on a translucent plate, so it's
// readable anywhere while we test. M1 brings the real design.
constexpr D2D1_COLOR_F kPlate{10 / 255.0f, 12 / 255.0f, 16 / 255.0f, 0.62f};
constexpr D2D1_COLOR_F kText{1.0f, 1.0f, 1.0f, 1.0f};
constexpr D2D1_COLOR_F kShadow{0.0f, 0.0f, 0.0f, 0.9f};

}  // namespace

Renderer::~Renderer() {
    if (memDc_) {
        if (oldBitmap_) SelectObject(memDc_, oldBitmap_);
        DeleteDC(memDc_);
    }
    if (dib_) DeleteObject(dib_);
}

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

    memDc_ = CreateCompatibleDC(nullptr);
    return memDc_ != nullptr && EnsureTarget();
}

bool Renderer::EnsureTarget() {
    if (target_) return true;
    // Software target: keeps the GPU driver out of our process (PLAN.md, overlay drawing).
    // 96 DPI so 1 DIP == 1 pixel; we do our own DPI scaling.
    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f,
        96.0f);
    if (FAILED(d2d_->CreateDCRenderTarget(&props, target_.GetAddressOf()))) return false;
    // ClearType can't work on a transparent surface.
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

bool Renderer::EnsureSurface(int width, int height) {
    if (width <= surfaceW_ && height <= surfaceH_ && dib_) return true;  // grow-only

    const int w = std::max(width, surfaceW_);
    const int h = std::max(height, surfaceH_);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib) return false;

    HGDIOBJ prev = SelectObject(memDc_, dib);
    if (!oldBitmap_) oldBitmap_ = prev;
    if (dib_) DeleteObject(dib_);
    dib_ = dib;
    surfaceW_ = w;
    surfaceH_ = h;
    return true;
}

bool Renderer::EnsureFormat(float px) {
    if (format_ && formatPx_ == px) return true;
    format_.Reset();
    if (FAILED(dwrite_->CreateTextFormat(family_.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                         px, L"en-us", format_.GetAddressOf())))
        return false;
    format_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    formatPx_ = px;
    return true;
}

bool Renderer::RenderText(const std::wstring& text, float px, SIZE& outSize) {
    if (!EnsureFormat(px) || !EnsureTarget()) return false;

    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                         format_.Get(), 4096.0f, 4096.0f,
                                         layout.GetAddressOf())))
        return false;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);

    // Padding 0.33em x 0.67em (PLAN.md, block layout).
    const float padY = std::round(px * 0.33f);
    const float padX = std::round(px * 0.67f);
    const int w = static_cast<int>(std::ceil(m.widthIncludingTrailingWhitespace + 2 * padX));
    const int h = static_cast<int>(std::ceil(m.height + 2 * padY));
    if (!EnsureSurface(w, h)) return false;

    const RECT bound{0, 0, w, h};
    if (FAILED(target_->BindDC(memDc_, &bound))) return false;

    ComPtr<ID2D1SolidColorBrush> brush;
    target_->BeginDraw();
    target_->Clear(D2D1::ColorF(0, 0, 0, 0));
    target_->CreateSolidColorBrush(kPlate, brush.GetAddressOf());
    const float radius = std::round(px * 0.33f);
    target_->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)),
                          radius, radius),
        brush.Get());
    brush->SetColor(kShadow);
    target_->DrawTextLayout(D2D1::Point2F(padX + 1, padY + 1), layout.Get(), brush.Get());
    brush->SetColor(kText);
    target_->DrawTextLayout(D2D1::Point2F(padX, padY), layout.Get(), brush.Get());
    const HRESULT hr = target_->EndDraw();

    if (hr == D2DERR_RECREATE_TARGET) {
        target_.Reset();  // rebuilt on the next frame
        return false;
    }
    if (FAILED(hr)) return false;

    outSize = SIZE{w, h};
    return true;
}

}  // namespace overlay
