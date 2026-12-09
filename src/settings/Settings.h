#pragma once
#include <d2d1.h>

#include <cstdint>
#include <string>
#include <vector>

// The user's choices. Defaults and value lists come from PLAN.md (locked design).
// Saved to settings.ini (SettingsFile); a missing or bad value falls back to its default.
namespace settings {

enum class Layout : uint8_t { Block, Bar };
enum class Effect : uint8_t { Shadow, Outline };
// Where the overlay sits: the four corners, then (M9) the middle of each edge.
enum class Corner : uint8_t {
    TopLeft, TopRight, BottomLeft, BottomRight, TopCenter, BottomCenter, MiddleLeft, MiddleRight
};
inline constexpr int kCornerCount = 8;

// The screen edge the settings drawer slides in from (M9). Top and bottom aren't designed yet.
enum class PanelEdge : uint8_t { Left, Right };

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

inline constexpr int kEdgePxMax = 64;
inline constexpr int kMonitorGame = -1;  // "Same as the game"

// A global hotkey: MOD_* flags (without MOD_NOREPEAT) and a virtual-key code. vk 0 = none.
struct Hotkey {
    uint32_t mods = 0;
    uint32_t vk = 0;
    bool operator==(const Hotkey&) const = default;
};

// A game whose anti-cheat might object (PLAN.md, "Anti-cheat"). Applies while its process runs.
struct ExcludedGame {
    std::wstring exe;        // file name, e.g. eldenring.exe; matched without regard to case
    bool hide = true;        // hide the overlay
    bool noCpuTemp = false;  // stop reading CPU temperature (acted on in M6)
    bool operator==(const ExcludedGame&) const = default;
};

enum class Action : uint8_t { ShowHide, SwitchLayout, Lock, OpenSettings, Count };
inline constexpr int kActionCount = static_cast<int>(Action::Count);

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
    int monitor = kMonitorGame;  // or 0 = primary, then left to right
    bool otherMonitorIfExclusive = true;
    bool sessionSummary = false;          // acted on in M7
    PanelEdge panelEdge = PanelEdge::Left;
    bool checkUpdates = true;  // M11: ask GitHub for a newer release once a day
    std::vector<ExcludedGame> excluded;

    // All on Alt+Shift (MOD_ALT | MOD_SHIFT = 0x0005). Global hotkeys take their keys from every
    // other app, and the Ctrl+Shift letters are common app shortcuts (VS Code's Command
    // Palette is Ctrl+Shift+P; another program held Ctrl+Shift+O on the dev machine). Ctrl+Alt
    // is AltGr on many keyboard layouts.
    Hotkey hotkeys[kActionCount] = {{0x0005, 'O'}, {0x0005, 'L'}, {0x0005, 'P'}, {0x0005, 'S'}};

    // Not saved: the overlay always starts visible, so a hide can't outlive a restart and
    // look like the overlay vanished.
    bool visible = true;

    Hotkey& HotkeyFor(Action a) { return hotkeys[static_cast<int>(a)]; }
    const Hotkey& HotkeyFor(Action a) const { return hotkeys[static_cast<int>(a)]; }

    int Strength() const { return effect == Effect::Shadow ? shadowStrength : outlineStrength; }
    int& Strength() { return effect == Effect::Shadow ? shadowStrength : outlineStrength; }
    bool Has(uint32_t s) const { return (stats & s) != 0; }
};

}  // namespace settings
