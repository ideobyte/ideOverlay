#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "settings/Settings.h"

// Hotkeys as text ("Ctrl+Shift+O"), for settings.ini and the settings window.
namespace settings {

// The parts in order, for drawing as key caps: {"Ctrl", "Shift", "O"}. Empty if none.
std::vector<std::string> HotkeyParts(const Hotkey& h);

// "Ctrl+Shift+O", or "None".
std::string HotkeyText(const Hotkey& h);

// Reads HotkeyText's format; "None" or "" gives no hotkey. False if not understood.
bool ParseHotkey(std::string_view text, Hotkey& out);

// Why a key combination can't be a hotkey, or nullptr if it can. A global hotkey takes
// its keys away from every other app, so letters, digits and the like need Ctrl, Alt or
// Win (Shift alone would block typing capitals); F-keys, Pause and Scroll Lock may stand
// alone.
const char* HotkeyProblem(const Hotkey& h);

}  // namespace settings
