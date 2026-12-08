#pragma once
#include <cstdint>
#include <string>

#include "imgui.h"

// The look and the drawing helpers shared by the app's ImGui windows (settings, session
// summary). Colors and metrics from docs/design-mockup.html, in logical px; positions are
// client pixels (one viewport at 0,0).
namespace ui {

inline constexpr ImU32 kText = IM_COL32(0xEC, 0xEC, 0xEC, 255);
inline constexpr ImU32 kText2 = IM_COL32(0xA8, 0xA8, 0xA8, 255);
inline constexpr ImU32 kMuted = IM_COL32(0x7C, 0x7C, 0x7C, 255);
inline constexpr ImU32 kSurface = IM_COL32(0x26, 0x26, 0x26, 255);
inline constexpr ImU32 kNeutral = IM_COL32(0x1E, 0x1E, 0x1E, 255);
inline constexpr ImU32 kBorder = IM_COL32(255, 255, 255, 23);
inline constexpr ImU32 kBorderStrong = IM_COL32(255, 255, 255, 51);
inline constexpr ImU32 kSelected = IM_COL32(255, 255, 255, 33);
inline constexpr ImU32 kHover = IM_COL32(255, 255, 255, 15);
inline constexpr ImU32 kAccent = IM_COL32(0x3B, 0x82, 0xF6, 255);
inline constexpr ImU32 kAccentHover = IM_COL32(0x60, 0x9A, 0xF8, 255);
inline constexpr ImU32 kTrack = IM_COL32(0x55, 0x55, 0x55, 255);
inline constexpr ImU32 kWarn = IM_COL32(0xFF, 0x8A, 0x80, 255);
inline constexpr ImU32 kAmber = IM_COL32(0xF0, 0xB4, 0x5A, 255);
inline constexpr ImU32 kAmberBg = IM_COL32(245, 180, 60, 31);

inline constexpr float kFont = 13;
inline constexpr float kSmall = 12;
inline constexpr float kControlH = 28;
inline constexpr float kRowGap = 12;
inline constexpr float kRadius = 8;

void SetScale(float k);  // display scale of the window being drawn
float K(float px);       // logical px to client px

ImDrawList* Draw();
float TextW(const char* t);
ImU32 Faded(ImU32 c, bool enabled);

void Text(float x, float y, const char* t, ImU32 c);
// Text centered vertically in a row of height h.
void TextMid(float x, float rowY, float h, const char* t, ImU32 c);
void TextRight(float right, float rowY, float h, const char* t, ImU32 c);

struct Hit {
    bool clicked = false, hovered = false, held = false;
};
Hit Button(const char* id, float x, float y, float w, float h);

// [A | B | C]: returns the index clicked, or -1. `selected` may be -1 (none lit).
int Segmented(const char* id, const char* const* labels, int n, int selected, float x, float y);
// A checkbox and its label; returns true when clicked (and enabled). `dim` draws it faded
// but leaves it clickable (a stat that can't be read right now).
bool Check(const char* label, bool value, float x, float y, bool enabled = true, bool dim = false);
// A slider; returns true when the value changed. The wheel steps it too.
bool Range(const char* id, int& v, int lo, int hi, int step, float x, float y, float w);
// A round color button with a ring when selected.
bool Swatch(const char* id, uint32_t rgb, bool on, float x, float y);
// A borderless icon button (the text-size reset).
bool IconButton(const char* id, const char* glyph, float x, float y);
// One key cap; returns its width.
float KeyCap(const char* text, float x, float y, ImU32 border = kBorderStrong);
float SmallLine();
// A small outlined button; returns true when clicked. Uses the current font.
bool OutlineButton(const char* label, float x, float y, float* width = nullptr);

std::string Utf8(const std::wstring& w);

}  // namespace ui
