#include "settings/SettingsFile.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <charconv>
#include <string_view>

#include "app/AppInfo.h"
#include "settings/Hotkey.h"

namespace settings {
namespace {

namespace st = stat;

// Saved names, in the order the settings window lists them.
constexpr const char* kStatKeys[st::Count] = {
    "fps",       "frame_time", "lows",   "graph",     "gpu_usage", "gpu_temp",
    "vram",      "gpu_clock",  "cpu_usage", "cpu_temp", "cores",   "ram"};
constexpr const char* kColorKeys[] = {"white", "green", "amber", "yellow", "cyan", "magenta"};
constexpr const char* kCornerKeys[] = {"top-left", "top-right", "bottom-left", "bottom-right",
                                       "top-center", "bottom-center", "middle-left", "middle-right"};
constexpr const char* kPanelKeys[] = {"left", "right"};
constexpr const char* kActionKeys[kActionCount] = {"show_hide", "switch_layout", "lock",
                                                   "open_settings"};
static_assert(std::size(kColorKeys) == kValueColorCount);

constexpr char kExcludedSection[] = "excluded_games";

std::wstring FromUtf8(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string ToUtf8(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string_view Trim(std::string_view s);

// eldenring.exe=hide,no_cpu_temp. An empty value keeps the game listed with nothing applied.
void ApplyExcluded(Settings& s, std::string_view exe, std::string_view v) {
    if (exe.empty() || exe.find_first_of("\\/:") != std::string_view::npos) return;
    ExcludedGame g{FromUtf8(exe), false, false};
    while (!v.empty()) {
        const size_t comma = v.find(',');
        const std::string_view flag = Trim(v.substr(0, comma));
        if (flag == "hide") g.hide = true;
        else if (flag == "no_cpu_temp") g.noCpuTemp = true;
        if (comma == std::string_view::npos) break;
        v.remove_prefix(comma + 1);
    }
    for (const ExcludedGame& e : s.excluded)
        if (CompareStringOrdinal(e.exe.c_str(), -1, g.exe.c_str(), -1, TRUE) == CSTR_EQUAL) return;
    s.excluded.push_back(std::move(g));
}

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool Int(std::string_view v, int lo, int hi, int& out) {
    int n = 0;
    const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
    if (ec != std::errc() || end != v.data() + v.size() || n < lo || n > hi) return false;
    out = n;
    return true;
}

bool Bool(std::string_view v, bool& out) {
    if (v == "1" || v == "true" || v == "yes" || v == "on") out = true;
    else if (v == "0" || v == "false" || v == "no" || v == "off") out = false;
    else return false;
    return true;
}

template <size_t N>
bool Pick(std::string_view v, const char* const (&names)[N], int& out) {
    for (size_t i = 0; i < N; ++i) {
        if (v == names[i]) {
            out = static_cast<int>(i);
            return true;
        }
    }
    return false;
}

bool Stats(std::string_view v, uint32_t& out) {
    uint32_t stats = 0;
    while (!v.empty()) {
        const size_t comma = v.find(',');
        const std::string_view name = Trim(v.substr(0, comma));
        if (!name.empty()) {
            int i = 0;
            if (!Pick(name, kStatKeys, i)) return false;
            stats |= 1u << i;
        }
        if (comma == std::string_view::npos) break;
        v.remove_prefix(comma + 1);
    }
    out = stats;
    return true;
}

void Apply(Settings& s, std::string_view key, std::string_view v) {
    int i = 0;
    bool b = false;
    if (key == "layout") {
        if (v == "block") s.layout = Layout::Block;
        else if (v == "bar") s.layout = Layout::Bar;
    } else if (key == "stats") {
        Stats(v, s.stats);
    } else if (key == "text_px") {
        Int(v, kTextPxMin, kTextPxMax, s.textPx);
    } else if (key == "value_color") {
        if (Pick(v, kColorKeys, i)) s.valueColor = i;
    } else if (key == "effect") {
        if (v == "shadow") s.effect = Effect::Shadow;
        else if (v == "outline") s.effect = Effect::Outline;
    } else if (key == "shadow_strength") {
        Int(v, 0, 100, s.shadowStrength);
    } else if (key == "outline_strength") {
        Int(v, 0, 100, s.outlineStrength);
    } else if (key == "background") {
        Int(v, 0, 100, s.background);
    } else if (key == "corner") {
        if (Pick(v, kCornerKeys, i)) s.corner = static_cast<Corner>(i);
    } else if (key == "edge_px") {
        Int(v, 0, kEdgePxMax, s.edgePx);
    } else if (key == "monitor") {
        if (v == "game") s.monitor = kMonitorGame;
        else if (Int(v, 1, 16, i)) s.monitor = i - 1;
    } else if (key == "other_monitor_if_exclusive") {
        if (Bool(v, b)) s.otherMonitorIfExclusive = b;
    } else if (key == "session_summary") {
        if (Bool(v, b)) s.sessionSummary = b;
    } else if (key == "updates") {
        if (Bool(v, b)) s.checkUpdates = b;
    } else if (key == "panel") {
        if (Pick(v, kPanelKeys, i)) s.panelEdge = static_cast<PanelEdge>(i);
    } else if (Pick(key, kActionKeys, i)) {
        Hotkey h;
        if (ParseHotkey(v, h)) s.hotkeys[i] = h;
    }
}

std::string Render(const Settings& s) {
    std::string out;
    auto line = [&out](const char* key, const std::string& value) {
        out += key;
        out += '=';
        out += value;
        out += "\r\n";
    };
    std::string stats;
    for (int i = 0; i < st::Count; ++i) {
        if (!(s.stats & (1u << i))) continue;
        if (!stats.empty()) stats += ',';
        stats += kStatKeys[i];
    }

    out += "; ideOverlay settings. Saved by the app whenever you change something.\r\n";
    out += "; Safe to edit while the app is closed; a value it doesn't understand is ignored.\r\n";
    out += "\r\n[overlay]\r\n";
    line("layout", s.layout == Layout::Bar ? "bar" : "block");
    line("stats", stats);
    line("text_px", std::to_string(s.textPx));
    line("value_color", kColorKeys[std::clamp(s.valueColor, 0, kValueColorCount - 1)]);
    line("effect", s.effect == Effect::Outline ? "outline" : "shadow");
    line("shadow_strength", std::to_string(s.shadowStrength));
    line("outline_strength", std::to_string(s.outlineStrength));
    line("background", std::to_string(s.background));
    out += "\r\n[position]\r\n";
    line("corner", kCornerKeys[std::clamp(static_cast<int>(s.corner), 0, kCornerCount - 1)]);
    line("edge_px", std::to_string(s.edgePx));
    line("monitor", s.monitor == kMonitorGame ? "game" : std::to_string(s.monitor + 1));
    line("other_monitor_if_exclusive", s.otherMonitorIfExclusive ? "1" : "0");
    out += "\r\n[general]\r\n";
    line("session_summary", s.sessionSummary ? "1" : "0");
    line("updates", s.checkUpdates ? "1" : "0");
    line("panel", kPanelKeys[s.panelEdge == PanelEdge::Right ? 1 : 0]);
    out += "\r\n[hotkeys]\r\n";
    for (int i = 0; i < kActionCount; ++i) line(kActionKeys[i], HotkeyText(s.hotkeys[i]));
    out += "\r\n[";
    out += kExcludedSection;
    out += "]\r\n; game.exe=hide,no_cpu_temp (either, both, or nothing)\r\n";
    for (const ExcludedGame& g : s.excluded) {
        std::string flags = g.hide ? "hide" : "";
        if (g.noCpuTemp) flags += flags.empty() ? "no_cpu_temp" : ",no_cpu_temp";
        line(ToUtf8(g.exe).c_str(), flags);
    }
    return out;
}

}  // namespace

std::wstring SettingsPath() {
    PWSTR appData = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) {
        path = appData;
        path += L'\\';
        path += app::kAppName;
        path += L"\\settings.ini";
    }
    CoTaskMemFree(appData);
    return path;
}

bool Load(Settings& s) {
    const std::wstring path = SettingsPath();
    if (path.empty()) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::string text;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (1 << 20)) {
        text.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(f, text.data(), static_cast<DWORD>(text.size()), &read, nullptr)) read = 0;
        text.resize(read);
    }
    CloseHandle(f);

    std::string_view rest(text);
    if (rest.starts_with("\xEF\xBB\xBF")) rest.remove_prefix(3);  // UTF-8 BOM, if an editor added one
    std::string_view section;
    while (!rest.empty()) {
        const size_t nl = rest.find('\n');
        const std::string_view raw = rest.substr(0, nl);
        rest.remove_prefix(nl == std::string_view::npos ? rest.size() : nl + 1);
        const std::string_view l = Trim(raw);
        if (l.empty() || l.front() == ';' || l.front() == '#') continue;
        if (l.front() == '[') {
            const size_t close = l.find(']');
            section = Trim(l.substr(1, close == std::string_view::npos ? l.size() - 1 : close - 1));
            continue;
        }
        const size_t eq = l.find('=');
        if (eq == std::string_view::npos) continue;
        // Game names are keys only in their own section, so a game can't clash with a setting.
        if (section == kExcludedSection) ApplyExcluded(s, Trim(l.substr(0, eq)), Trim(l.substr(eq + 1)));
        else Apply(s, Trim(l.substr(0, eq)), Trim(l.substr(eq + 1)));
    }
    return true;
}

bool Save(const Settings& s) {
    const std::wstring path = SettingsPath();
    if (path.empty()) return false;
    CreateDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str(), nullptr);

    const std::string text = Render(s);
    const std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                    written == text.size() && FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

}  // namespace settings
