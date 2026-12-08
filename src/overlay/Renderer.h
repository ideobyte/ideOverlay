#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "overlay/Effects.h"
#include "overlay/Layout.h"

namespace overlay {

struct RenderStyle {
    float background = 0;  // plate opacity 0..1
    fx::Params effect{settings::Effect::Shadow, 0.7f, 1.0f};
};

// Software Direct2D renderer: draws into a premultiplied BGRA DIB that the overlay
// window presents with UpdateLayeredWindow. No GPU driver is loaded into the process.
//
// Two layers:
//  - Base (RenderBase): text, bars, separators and plate, with the text effect. Redrawn
//    only when a value or setting changes (a few times a second).
//  - Graphs (RenderGraphs): only the graph strips, redrawn ~30 times a second on top of a
//    saved copy of the base, so a graph update touches a few thousand pixels, not all.
class Renderer final : public SceneContext {
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Init();

    bool RenderBase(const Scene& scene, const RenderStyle& style);
    bool RenderGraphs(const std::vector<LineItem>& lines);

    HDC Dc() const { return image_.dc; }
    SIZE ImageSize() const { return SIZE{imageW_, imageH_}; }
    POINT PlateOffset() const { return POINT{margin_, margin_}; }  // plate's top-left in the image
    RECT GraphRect() const { return graphRect_; }                  // area RenderGraphs touches
    const std::wstring& FontFamily() const { return family_; }

    // Accumulated time spent in Direct2D drawing and in effects (for the profile log).
    struct Timings {
        double d2dMs = 0, effectMs = 0;
    };
    Timings TakeTimings() { return std::exchange(timings_, Timings{}); }

    // SceneContext
    IDWriteFactory* DWrite() override { return dwrite_.Get(); }
    IDWriteTextFormat* Format(float px) override;
    IUnknown* Brush(const D2D1_COLOR_F& color) override;

private:
    struct Surface {
        HDC dc = nullptr;
        HBITMAP dib = nullptr;
        HGDIOBJ old = nullptr;
        uint32_t* bits = nullptr;
        int w = 0, h = 0;  // allocated size; row stride is w
        bool Ensure(int width, int height);
        void Release();
    };

    bool EnsureTarget();
    bool EndDraw();
    // Effect + composite for a w*h block whose content alpha is in alpha_/content_,
    // onto dst (row stride dstStride).
    void ApplyEffect(uint32_t* dst, int dstStride, int w, int h);

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format_;
    float formatPx_ = 0.0f;
    std::wstring family_;
    std::vector<std::pair<uint32_t, Microsoft::WRL::ComPtr<ID2D1SolidColorBrush>>> brushes_;

    Surface image_;  // what the window shows
    int imageW_ = 0, imageH_ = 0, margin_ = 0;
    Timings timings_;
    RECT graphRect_{};
    RenderStyle style_;
    std::vector<uint32_t> base_;  // copy of the base layer (imageW_ * imageH_)

    std::vector<uint32_t> content_;
    std::vector<float> alpha_, effect_, scratchA_, scratchB_;
};

}  // namespace overlay
