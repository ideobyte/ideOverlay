#pragma once
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <vector>

#include "app/Snapshot.h"
#include "settings/Settings.h"

namespace overlay {

struct TextItem {
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;  // colors set as drawing effects
    D2D1_POINT_2F origin;
};

struct LineItem {
    std::vector<D2D1_POINT_2F> points;
    float width;
    D2D1_COLOR_F color;
};

struct RectItem {
    D2D1_RECT_F rect;
    D2D1_COLOR_F color;
};

// Where a frame-time graph goes. The line itself is drawn separately (BuildGraphLines)
// because it changes ~30 times a second while the rest changes ~4 times a second.
struct GraphSlot {
    D2D1_RECT_F rect;
    float lineWidth;
    D2D1_COLOR_F color;
};

// What to draw, in pixels, relative to the plate's top-left corner.
struct Scene {
    float width = 0;   // plate size
    float height = 0;
    float radius = 0;  // plate corner radius
    std::vector<TextItem> texts;
    std::vector<RectItem> rects;
    std::vector<GraphSlot> graphs;
};

// Supplied by the renderer: text formats and brushes live with its render target.
class SceneContext {
public:
    virtual IDWriteFactory* DWrite() = 0;
    virtual IDWriteTextFormat* Format(float px) = 0;
    virtual IUnknown* Brush(const D2D1_COLOR_F& color) = 0;

protected:
    ~SceneContext() = default;
};

// Lays out the block, bar or FPS-only view. `scale` is the monitor's display scale.
Scene BuildScene(const settings::Settings& s, const app::Snapshot& data, float scale,
                 SceneContext& ctx);

// The frame-time line for each graph slot. Normal frames sit around 40% height and
// spikes reach the top; points never leave the slot's rectangle.
void BuildGraphLines(const Scene& scene, const app::Snapshot& data, std::vector<LineItem>& out);

}  // namespace overlay
