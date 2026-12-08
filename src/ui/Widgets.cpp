#include "ui/Widgets.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace ui {

namespace {
float g_k = 1.0f;  // display scale of the window being drawn
}  // namespace

void SetScale(float k) { g_k = k; }
float K(float px) { return px * g_k; }

ImDrawList* Draw() { return ImGui::GetWindowDrawList(); }
float TextW(const char* t) { return ImGui::CalcTextSize(t).x; }
ImU32 Faded(ImU32 c, bool enabled) {
    return enabled ? c : (c & 0x00FFFFFF) | ((((c >> 24) & 0xFF) * 2 / 5) << 24);
}

void Text(float x, float y, const char* t, ImU32 c) { Draw()->AddText({x, y}, c, t); }
// Text centered vertically in a row of height h.
void TextMid(float x, float rowY, float h, const char* t, ImU32 c) {
    Text(x, std::round(rowY + (h - ImGui::GetFontSize()) * 0.5f), t, c);
}
void TextRight(float right, float rowY, float h, const char* t, ImU32 c) {
    TextMid(right - TextW(t), rowY, h, t, c);
}

Hit Button(const char* id, float x, float y, float w, float h) {
    ImGui::SetCursorScreenPos({x, y});
    Hit r;
    r.clicked = ImGui::InvisibleButton(id, {std::max(w, 1.0f), std::max(h, 1.0f)});
    r.hovered = ImGui::IsItemHovered();
    r.held = ImGui::IsItemActive();
    return r;
}

// [A | B | C]: returns the index clicked, or -1. `selected` may be -1 (none lit).
int Segmented(const char* id, const char* const* labels, int n, int selected, float x, float y) {
    ImGui::PushID(id);
    const float pad = K(10), h = K(kControlH), r = K(kRadius);
    float total = 0;
    for (int i = 0; i < n; ++i) total += std::round(TextW(labels[i]) + 2 * pad);
    int clicked = -1;
    float cx = x;
    for (int i = 0; i < n; ++i) {
        const float w = std::round(TextW(labels[i]) + 2 * pad);
        ImGui::PushID(i);
        const Hit hit = Button("seg", cx, y, w, h);
        ImGui::PopID();
        const ImDrawFlags corners = n == 1 ? ImDrawFlags_RoundAll
                                    : i == 0 ? ImDrawFlags_RoundLeft
                                    : i == n - 1 ? ImDrawFlags_RoundRight
                                                 : ImDrawFlags_RoundNone;
        if (i == selected) Draw()->AddRectFilled({cx, y}, {cx + w, y + h}, kSelected, r, corners);
        else if (hit.hovered) Draw()->AddRectFilled({cx, y}, {cx + w, y + h}, kHover, r, corners);
        if (i > 0) Draw()->AddLine({cx, y + 1}, {cx, y + h - 1}, kBorder);
        TextMid(cx + pad, y, h, labels[i], i == selected ? kText : kText2);
        if (hit.clicked) clicked = i;
        cx += w;
    }
    Draw()->AddRect({x, y}, {x + total, y + h}, kBorderStrong, r);
    ImGui::PopID();
    return clicked;
}

// A checkbox and its label; returns true when clicked (and enabled). `dim` draws it faded
// but leaves it clickable (a stat that can't be read right now).
bool Check(const char* label, bool value, float x, float y, bool enabled, bool dim) {
    const float box = K(14), gap = K(6);
    const float h = std::max(ImGui::GetFontSize(), box);
    const Hit hit = Button(label, x, y, box + gap + TextW(label), h);
    const bool clickable = enabled;
    enabled = enabled && !dim;  // from here on: how it looks
    const float by = std::round(y + (h - box) * 0.5f);
    if (value) {
        Draw()->AddRectFilled({x, by}, {x + box, by + box}, Faded(kAccent, enabled), K(3));
        const ImVec2 pts[] = {{x + box * 0.22f, by + box * 0.52f},
                              {x + box * 0.42f, by + box * 0.72f},
                              {x + box * 0.78f, by + box * 0.30f}};
        Draw()->AddPolyline(pts, 3, Faded(IM_COL32_WHITE, enabled), K(1.7f));
    } else {
        Draw()->AddRectFilled({x, by}, {x + box, by + box}, kNeutral, K(3));
        Draw()->AddRect({x, by}, {x + box, by + box},
                        Faded(hit.hovered && enabled ? kText2 : kBorderStrong, enabled), K(3));
    }
    TextMid(x + box + gap, y, h, label, Faded(kText, enabled));
    return hit.clicked && clickable;
}

// A slider; returns true when the value changed. The wheel steps it too.
bool Range(const char* id, int& v, int lo, int hi, int step, float x, float y, float w) {
    const float h = K(kControlH), r = K(7), track = K(4);
    const Hit hit = Button(id, x, y, w, h);
    const float x0 = x + r, x1 = x + w - r, cy = y + h * 0.5f;
    int nv = v;
    if (hit.held && x1 > x0) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0.0f, 1.0f);
        nv = lo + static_cast<int>(std::lround(t * (hi - lo) / step)) * step;
    } else if (hit.hovered && ImGui::GetIO().MouseWheel != 0) {
        nv = v + (ImGui::GetIO().MouseWheel > 0 ? step : -step);
    }
    nv = std::clamp(nv, lo, hi);
    const bool changed = nv != v;
    v = nv;
    const float kx = x0 + (x1 - x0) * static_cast<float>(v - lo) / static_cast<float>(hi - lo);
    Draw()->AddRectFilled({x0, cy - track / 2}, {x1, cy + track / 2}, kTrack, track / 2);
    Draw()->AddRectFilled({x0, cy - track / 2}, {kx, cy + track / 2}, kAccent, track / 2);
    Draw()->AddCircleFilled({kx, cy}, r, hit.held || hit.hovered ? kAccentHover : kAccent);
    return changed;
}

// A round color button with a ring when selected.
bool Swatch(const char* id, uint32_t rgb, bool on, float x, float y) {
    const float d = K(20);
    const Hit hit = Button(id, x, y, d, d);
    const ImVec2 c{x + d / 2, y + d / 2};
    Draw()->AddCircleFilled(c, d / 2, IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255));
    Draw()->AddCircle(c, d / 2, kBorderStrong, 0, K(1));
    if (on) Draw()->AddCircle(c, d / 2 + K(3.5f), kAccent, 0, K(2));
    return hit.clicked;
}

// A borderless icon button (the text-size reset).
bool IconButton(const char* id, const char* glyph, float x, float y) {
    const float s = K(26);
    const Hit hit = Button(id, x, y, s, s);
    if (hit.hovered) Draw()->AddRectFilled({x, y}, {x + s, y + s}, kHover, K(6));
    const ImVec2 t = ImGui::CalcTextSize(glyph);
    Text(std::round(x + (s - t.x) / 2), std::round(y + (s - t.y) / 2), glyph, kText2);
    return hit.clicked;
}

// One key cap; returns its width.
float KeyCap(const char* text, float x, float y, ImU32 border) {
    const float w = std::round(TextW(text) + K(12)), h = K(20);
    Draw()->AddRectFilled({x, y}, {x + w, y + h}, kNeutral, K(4));
    Draw()->AddRect({x, y}, {x + w, y + h}, border, K(4));
    TextMid(x + K(6), y, h, text, kText);
    return w;
}

float SmallLine() { return std::round(K(kSmall) * 1.35f); }

// A small outlined button (Restart as admin, Fix, + Add game); returns true when clicked.
// Uses the current font.
bool OutlineButton(const char* label, float x, float y, float* width) {
    const float w = std::round(TextW(label) + K(20)), h = K(26);
    const Hit hit = Button(label, x, y, w, h);
    if (hit.hovered) Draw()->AddRectFilled({x, y}, {x + w, y + h}, kHover, K(kRadius));
    Draw()->AddRect({x, y}, {x + w, y + h}, kBorderStrong, K(kRadius));
    TextMid(x + K(10), y, h, label, kText);
    if (width) *width = w;
    return hit.clicked;
}

std::string Utf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0,
                                      nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '?');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr,
                            nullptr);
    return s;
}
}  // namespace ui
