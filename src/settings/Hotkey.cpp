#include "settings/Hotkey.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace settings {
namespace {

struct KeyName {
    uint32_t vk;
    const char* name;
};

// Keys with a name other than their character. Letters and digits are their character;
// F-keys are "F1".."F24". Punctuation is named by the US layout.
constexpr KeyName kNames[] = {
    {VK_SPACE, "Space"},        {VK_RETURN, "Enter"},        {VK_TAB, "Tab"},
    {VK_INSERT, "Insert"},      {VK_DELETE, "Delete"},       {VK_HOME, "Home"},
    {VK_END, "End"},            {VK_PRIOR, "PageUp"},        {VK_NEXT, "PageDown"},
    {VK_LEFT, "Left"},          {VK_RIGHT, "Right"},         {VK_UP, "Up"},
    {VK_DOWN, "Down"},          {VK_PAUSE, "Pause"},         {VK_SCROLL, "ScrollLock"},
    {VK_SNAPSHOT, "PrintScreen"},
    {VK_MULTIPLY, "NumMultiply"}, {VK_ADD, "NumAdd"},        {VK_SUBTRACT, "NumSubtract"},
    {VK_DECIMAL, "NumDecimal"}, {VK_DIVIDE, "NumDivide"},
    {VK_OEM_1, ";"},            {VK_OEM_PLUS, "="},          {VK_OEM_COMMA, ","},
    {VK_OEM_MINUS, "-"},        {VK_OEM_PERIOD, "."},        {VK_OEM_2, "/"},
    {VK_OEM_3, "`"},            {VK_OEM_4, "["},             {VK_OEM_5, "\\"},
    {VK_OEM_6, "]"},            {VK_OEM_7, "'"},
};

struct ModName {
    uint32_t mod;
    const char* name;
};
constexpr ModName kMods[] = {
    {MOD_CONTROL, "Ctrl"}, {MOD_ALT, "Alt"}, {MOD_SHIFT, "Shift"}, {MOD_WIN, "Win"}};

std::string KeyText(uint32_t vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num" + std::to_string(vk - VK_NUMPAD0);
    for (const KeyName& k : kNames)
        if (k.vk == vk) return k.name;
    char buf[16];
    snprintf(buf, sizeof(buf), "VK_%02X", vk);
    return buf;
}

bool SameText(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = static_cast<char>(x - 32);
        if (y >= 'a' && y <= 'z') y = static_cast<char>(y - 32);
        if (x != y) return false;
    }
    return true;
}

bool ParseKey(std::string_view t, uint32_t& vk) {
    if (t.size() == 1) {
        char c = t[0];
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            vk = static_cast<uint32_t>(c);
            return true;
        }
    }
    for (const KeyName& k : kNames) {
        if (SameText(t, k.name)) {
            vk = k.vk;
            return true;
        }
    }
    auto number = [&](std::string_view prefix, uint32_t base, int max) {
        if (t.size() <= prefix.size() || !SameText(t.substr(0, prefix.size()), prefix)) return false;
        const std::string digits(t.substr(prefix.size()));
        if (digits.find_first_not_of("0123456789") != std::string::npos) return false;
        const int n = atoi(digits.c_str());
        if (n < (base == VK_F1 ? 1 : 0) || n > max) return false;
        vk = base + static_cast<uint32_t>(n - (base == VK_F1 ? 1 : 0));
        return true;
    };
    if (number("F", VK_F1, 24) || number("Num", VK_NUMPAD0, 9)) return true;
    if (t.size() == 5 && SameText(t.substr(0, 3), "VK_")) {
        const std::string hex(t.substr(3));
        char* end = nullptr;
        const unsigned long v = strtoul(hex.c_str(), &end, 16);
        if (end && *end == 0 && v > 0 && v < 0xFF) {
            vk = static_cast<uint32_t>(v);
            return true;
        }
    }
    return false;
}

}  // namespace

std::vector<std::string> HotkeyParts(const Hotkey& h) {
    std::vector<std::string> parts;
    if (!h.vk) return parts;
    for (const ModName& m : kMods)
        if (h.mods & m.mod) parts.emplace_back(m.name);
    parts.push_back(KeyText(h.vk));
    return parts;
}

std::string HotkeyText(const Hotkey& h) {
    if (!h.vk) return "None";
    std::string text;
    for (const std::string& p : HotkeyParts(h)) {
        if (!text.empty()) text += '+';
        text += p;
    }
    return text;
}

bool ParseHotkey(std::string_view text, Hotkey& out) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty() || SameText(text, "None")) {
        out = {};
        return true;
    }
    Hotkey h;
    // Split on '+', but a trailing "+" key can't exist (no key is named "+"), so plain
    // splitting is enough.
    size_t start = 0;
    while (true) {
        const size_t plus = text.find('+', start);
        const std::string_view part = text.substr(start, plus == std::string_view::npos ? std::string_view::npos : plus - start);
        if (part.empty()) return false;
        const bool last = plus == std::string_view::npos;
        if (!last) {
            bool found = false;
            for (const ModName& m : kMods) {
                if (SameText(part, m.name)) {
                    h.mods |= m.mod;
                    found = true;
                }
            }
            if (!found) return false;
        } else {
            if (!ParseKey(part, h.vk)) return false;
            break;
        }
        start = plus + 1;
    }
    if (HotkeyProblem(h)) return false;
    out = h;
    return true;
}

const char* HotkeyProblem(const Hotkey& h) {
    if (!h.vk) return nullptr;
    const bool standalone = (h.vk >= VK_F1 && h.vk <= VK_F24) || h.vk == VK_PAUSE || h.vk == VK_SCROLL;
    if (!standalone && !(h.mods & (MOD_CONTROL | MOD_ALT | MOD_WIN)))
        return "Add Ctrl, Alt or Win: alone, this key would stop working everywhere else.";
    return nullptr;
}

}  // namespace settings
