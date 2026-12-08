#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <string>

namespace overlay {

// Software Direct2D renderer: draws into a premultiplied BGRA DIB that the overlay
// window presents with UpdateLayeredWindow. No GPU driver is loaded into the process.
// M0 draws one line of text; M1 replaces this with the block / bar layout engine.
class Renderer {
public:
    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool Init();

    // Renders the text sized to its content. outSize is the image size in pixels.
    bool RenderText(const std::wstring& text, float fontPx, SIZE& outSize);

    // Memory DC with the rendered image selected (valid after RenderText).
    HDC Dc() const { return memDc_; }

    const std::wstring& FontFamily() const { return family_; }

private:
    bool EnsureTarget();
    bool EnsureSurface(int width, int height);
    bool EnsureFormat(float px);

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format_;
    float formatPx_ = 0.0f;
    std::wstring family_;

    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBitmap_ = nullptr;
    int surfaceW_ = 0;
    int surfaceH_ = 0;
};

}  // namespace overlay
