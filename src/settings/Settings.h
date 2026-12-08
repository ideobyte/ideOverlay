#pragma once
#include <d2d1.h>

#include <cstdint>

// The user's choices. Defaults and value lists come from PLAN.md (locked design).
// Saving and loading arrive in M4; until then everything starts from defaults.
namespace settings {

enum class Layout : uint8_t { Block, Bar };
enum class Effect : uint8_t { Shadow, Outline };
enum class Corner : uint8_t { TopLeft, TopRight, BottomLeft, BottomRight };

namespace stat {
enum : uint32_t {
    Fps = 1u << 0,
    FrameTime = 1u << 1,
    Lows = 1u << 2,
    Graph = 1u << 3,
    GpuUsage = 1u << 4,
    GpuTemp = 1u << 5,
    Vram = 1u << 6,
    GpuClock = 1u << 7,
    CpuUsage = 1u << 8,
    CpuTemp = 1u << 9,
    Cores = 1u << 10,
    Ram = 1u << 11,
    Count = 12,
    All = (1u << 12) - 1,
};
}  // namespace stat

inline constexpr uint32_t kPresetFpsOnly = stat::Fps;
inline constexpr uint32_t kPresetEssentials = stat::Fps | stat::FrameTime | stat::Lows |
                                              stat::GpuUsage | stat::GpuTemp |
                                              stat::CpuUsage | stat::CpuTemp | stat::Ram;
inline constexpr uint32_t kPresetAll = stat::All;

struct NamedColor {
    const wchar_t* name;
    uint32_t rgb;
};

// Terminal-contrast value colors.
inline constexpr NamedColor kValueColors[] = {
    {L"White", 0xFFFFFF}, {L"Green", 0x00FF00}, {L"Amber", 0xFFB000},
    {L"Yellow", 0xFFFF00}, {L"Cyan", 0x00FFFF}, {L"Magenta", 0xFF00FF},
};
inline constexpr int kValueColorCount = sizeof(kValueColors) / sizeof(kValueColors[0]);

inline constexpr uint32_t kLabelFrame = 0x00FF00;  // FPS, Frame, Lows, graph
inline constexpr uint32_t kLabelGpu = 0x00FFFF;
inline constexpr uint32_t kLabelCpu = 0xFFB000;    // CPU, RAM, per-core bars
inline constexpr uint32_t kUnit = 0xC0C0C0;
inline constexpr uint32_t kPlate = 0x0A0C10;

inline constexpr int kTextPxMin = 9;
inline constexpr int kTextPxMax = 28;
inline constexpr int kTextPxDefault = 12;

inline D2D1_COLOR_F Rgb(uint32_t rgb, float alpha = 1.0f) {
    return D2D1_COLOR_F{((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f,
                        (rgb & 0xFF) / 255.0f, alpha};
}

struct Settings {
    Layout layout = Layout::Block;
    uint32_t stats = kPresetEssentials;
    int textPx = kTextPxDefault;  // at 100% display scaling
    int valueColor = 0;           // index into kValueColors
    Effect effect = Effect::Shadow;
    int shadowStrength = 70;   // 0..100, remembered per effect
    int outlineStrength = 70;  // 0..100
    int background = 0;        // plate opacity 0..100
    Corner corner = Corner::TopRight;
    int edgePx = 8;            // 0..64 at 100% scaling
    int monitor = 0;           // 0 = primary, then left to right (M5 adds "same as the game")
    bool visible = true;

    int Strength() const { return effect == Effect::Shadow ? shadowStrength : outlineStrength; }
    int& Strength() { return effect == Effect::Shadow ? shadowStrength : outlineStrength; }
    bool Has(uint32_t s) const { return (stats & s) != 0; }
};

}  // namespace settings
