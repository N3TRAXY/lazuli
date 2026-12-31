#pragma once

#include <cstdint>
#include <string>

namespace cat {

// Cross-platform global pause-hotkey representation (zero OS headers required).
// Low 3 modifier bits intentionally match Win32 MOD_ALT / MOD_CONTROL / MOD_SHIFT;
// bit 3 (kHotkeyModCmd) is macOS Command (⌘) and is rejected on Windows.
inline constexpr uint32_t kHotkeyModAlt     = 1u; // Windows Alt / macOS Option (⌥)
inline constexpr uint32_t kHotkeyModCtrl    = 2u; // Windows Ctrl / macOS Control (⌃)
inline constexpr uint32_t kHotkeyModShift   = 4u; // Windows Shift / macOS Shift (⇧)
inline constexpr uint32_t kHotkeyModCmd     = 8u; // macOS Command (⌘) only
inline constexpr uint32_t kHotkeyModMaskWin = kHotkeyModAlt | kHotkeyModCtrl | kHotkeyModShift;
inline constexpr uint32_t kHotkeyModMaskMac = kHotkeyModMaskWin | kHotkeyModCmd;

// Bit 20 in persisted integer stores enabled state so toggling OFF preserves customized shortcut.
// Value 0 means "disabled with default shortcut (Alt+Q / ⌥Q)" — clean default for fresh & legacy configs.
inline constexpr uint32_t kHotkeyEnabledBit = 1u << 20;

// Canonical virtual-key codes (aligned with Win32 VK_* so Windows needs zero translation,
// and macOS translates via a small table in mac/mac_hotkey.h).
inline constexpr uint16_t kKeyBack      = 0x08;
inline constexpr uint16_t kKeyTab       = 0x09;
inline constexpr uint16_t kKeyReturn    = 0x0D;
inline constexpr uint16_t kKeyEscape    = 0x1B;
inline constexpr uint16_t kKeySpace     = 0x20;
inline constexpr uint16_t kKeyPageUp    = 0x21;
inline constexpr uint16_t kKeyPageDown  = 0x22;
inline constexpr uint16_t kKeyEnd       = 0x23;
inline constexpr uint16_t kKeyHome      = 0x24;
inline constexpr uint16_t kKeyLeft      = 0x25;
inline constexpr uint16_t kKeyUp        = 0x26;
inline constexpr uint16_t kKeyRight     = 0x27;
inline constexpr uint16_t kKeyDown      = 0x28;
inline constexpr uint16_t kKeyInsert    = 0x2D;
inline constexpr uint16_t kKeyDelete    = 0x2E;
inline constexpr uint16_t kKeyF1        = 0x70;
inline constexpr uint16_t kKeyF4        = 0x73;
inline constexpr uint16_t kKeyF12       = 0x7B;
inline constexpr uint16_t kKeyF19       = 0x82;
inline constexpr uint16_t kKeyF24       = 0x87;
inline constexpr uint16_t kKeyOem1      = 0xBA; // ;:
inline constexpr uint16_t kKeyOemPlus   = 0xBB; // =+
inline constexpr uint16_t kKeyOemComma  = 0xBC; // ,<
inline constexpr uint16_t kKeyOemMinus  = 0xBD; // -_
inline constexpr uint16_t kKeyOemPeriod = 0xBE; // .>
inline constexpr uint16_t kKeyOem2      = 0xBF; // /?
inline constexpr uint16_t kKeyOem3      = 0xC0; // `~
inline constexpr uint16_t kKeyOem4      = 0xDB; // [{
inline constexpr uint16_t kKeyOem5      = 0xDC; // \|
inline constexpr uint16_t kKeyOem6      = 0xDD; // ]}
inline constexpr uint16_t kKeyOem7      = 0xDE; // '"

struct HotkeySpec {
    uint32_t mods = 0; // bitmask of kHotkeyMod*
    uint16_t key  = 0; // canonical key code

    constexpr bool operator==(const HotkeySpec& o) const { return mods == o.mods && key == o.key; }
    constexpr bool operator!=(const HotkeySpec& o) const { return !(*this == o); }
};

// Default shortcut once enabled: Alt+Q on Windows / Option+Q (⌥Q) on macOS.
inline constexpr HotkeySpec kDefaultPauseHotkey{kHotkeyModAlt, 'Q'};

constexpr bool isModifierKey(uint16_t key) {
    // Win32 VK_SHIFT(0x10), VK_CONTROL(0x11), VK_MENU(0x12), VK_LWIN(0x5B), VK_RWIN(0x5C),
    // VK_LSHIFT..VK_RMENU (0xA0..0xA5)
    return key == 0x10 || key == 0x11 || key == 0x12 ||
           key == 0x5B || key == 0x5C ||
           (key >= 0xA0 && key <= 0xA5);
}

constexpr bool isFunctionKey(uint16_t key, bool macPlatform = false) {
    return key >= kKeyF1 && key <= (macPlatform ? kKeyF19 : kKeyF24);
}

// Explicit allowlist of clean, human-readable bindable keys (rejects CapsLock/NumLock/ScrollLock,
// VK_PROCESSKEY/IME keys, mouse buttons, PrintScreen, Apps/Menu, and unknown OEM codes).
constexpr bool isSupportedHotkeyKey(uint16_t key, bool macPlatform = false) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return true;
    if (isFunctionKey(key, macPlatform)) return true;
    switch (key) {
        case kKeyBack:
        case kKeyTab:
        case kKeyReturn:
        case kKeySpace:
        case kKeyPageUp:
        case kKeyPageDown:
        case kKeyEnd:
        case kKeyHome:
        case kKeyLeft:
        case kKeyUp:
        case kKeyRight:
        case kKeyDown:
        case kKeyDelete:
        case kKeyOem1:
        case kKeyOemPlus:
        case kKeyOemComma:
        case kKeyOemMinus:
        case kKeyOemPeriod:
        case kKeyOem2:
        case kKeyOem3:
        case kKeyOem4:
        case kKeyOem5:
        case kKeyOem6:
        case kKeyOem7:
            return true;
        case kKeyInsert:
            return !macPlatform;
        default:
            return false;
    }
}

// Regular keys must carry at least one modifier; F1..F24 (F1..F19 on macOS) may be used alone.
// Modifier-only keys, Escape, unsupported/IME/lock keys, Win combos, and critical OS shortcuts are rejected.
constexpr bool isValidHotkey(const HotkeySpec& hk, bool allowCmd = false) {
    if (!isSupportedHotkeyKey(hk.key, allowCmd)) return false;
    if (isModifierKey(hk.key) || hk.key == kKeyEscape) return false;
    uint32_t allowedMask = allowCmd ? kHotkeyModMaskMac : kHotkeyModMaskWin;
    if ((hk.mods & ~allowedMask) != 0) return false;
    if (!isFunctionKey(hk.key, allowCmd) && hk.mods == 0) return false;
    if (allowCmd) {
        if (hk.mods == kHotkeyModCmd &&
            (hk.key == 'Q' || hk.key == 'W' || hk.key == 'H' || hk.key == 'M' ||
             hk.key == kKeyTab || hk.key == kKeySpace)) {
            return false;
        }
    } else {
        // Protect critical Windows system shortcuts (Alt+F4, Alt+Tab, Ctrl+Alt+Delete)
        if (hk.mods == kHotkeyModAlt && (hk.key == kKeyF4 || hk.key == kKeyTab)) return false;
        if (hk.mods == (kHotkeyModCtrl | kHotkeyModAlt) && hk.key == kKeyDelete) return false;
    }
    return true;
}

constexpr uint32_t packStoredHotkey(bool enabled, const HotkeySpec& hk, bool allowCmd = false) {
    if (!isValidHotkey(hk, allowCmd)) return 0u;
    if (!enabled && hk == kDefaultPauseHotkey) return 0u;
    uint32_t mask = allowCmd ? kHotkeyModMaskMac : kHotkeyModMaskWin;
    return (enabled ? kHotkeyEnabledBit : 0u) | ((hk.mods & mask) << 16) | static_cast<uint32_t>(hk.key);
}

// Parses persisted line 15 / registry DWORD / NSUserDefaults integer.
// Returns true for valid values (including 0 = disabled default); on invalid input resets to disabled default & returns false.
inline bool parseStoredHotkey(long long raw, bool& outEnabled, HotkeySpec& outSpec, bool allowCmd = false) {
    if (raw == 0) {
        outEnabled = false;
        outSpec = kDefaultPauseHotkey;
        return true;
    }
    if (raw < 0 || raw > 0x1FFFFFLL) {
        outEnabled = false;
        outSpec = kDefaultPauseHotkey;
        return false;
    }
    uint32_t u = static_cast<uint32_t>(raw);
    bool en = (u & kHotkeyEnabledBit) != 0;
    HotkeySpec hk{(u >> 16) & 0xFu, static_cast<uint16_t>(u & 0xFFFFu)};
    if (!isValidHotkey(hk, allowCmd)) {
        outEnabled = false;
        outSpec = kDefaultPauseHotkey;
        return false;
    }
    outEnabled = en;
    outSpec = hk;
    return true;
}

inline std::string canonicalKeyLabelUtf8(uint16_t key, bool macStyle) {
    if (key >= 'A' && key <= 'Z') return std::string(1, static_cast<char>(key));
    if (key >= '0' && key <= '9') return std::string(1, static_cast<char>(key));
    if (key >= kKeyF1 && key <= kKeyF24) return "F" + std::to_string(key - kKeyF1 + 1);
    switch (key) {
        case kKeySpace:     return macStyle ? "Space" : "Space";
        case kKeyTab:       return macStyle ? "\xE2\x87\xA5" : "Tab";    // ⇥
        case kKeyReturn:    return macStyle ? "\xE2\x86\xA9" : "Enter";  // ↩
        case kKeyBack:      return macStyle ? "\xE2\x8C\xAB" : "Backspace"; // ⌫
        case kKeyDelete:    return macStyle ? "\xE2\x8C\xA6" : "Delete"; // ⌦
        case kKeyInsert:    return "Insert";
        case kKeyHome:      return macStyle ? "\xE2\x86\x96" : "Home";   // ↖
        case kKeyEnd:       return macStyle ? "\xE2\x86\x98" : "End";    // ↘
        case kKeyPageUp:    return macStyle ? "\xE2\x87\x9E" : "PageUp"; // ⇞
        case kKeyPageDown:  return macStyle ? "\xE2\x87\x9F" : "PageDown"; // ⇟
        case kKeyLeft:      return macStyle ? "\xE2\x86\x90" : "Left";   // ←
        case kKeyUp:        return macStyle ? "\xE2\x86\x91" : "Up";     // ↑
        case kKeyRight:     return macStyle ? "\xE2\x86\x92" : "Right";  // →
        case kKeyDown:      return macStyle ? "\xE2\x86\x93" : "Down";   // ↓
        case kKeyOem1:      return ";";
        case kKeyOemPlus:   return "=";
        case kKeyOemComma:  return ",";
        case kKeyOemMinus:  return "-";
        case kKeyOemPeriod: return ".";
        case kKeyOem2:      return "/";
        case kKeyOem3:      return "`";
        case kKeyOem4:      return "[";
        case kKeyOem5:      return "\\";
        case kKeyOem6:      return "]";
        case kKeyOem7:      return "'";
        default:            return "Key" + std::to_string(key);
    }
}

// Formats hotkey for display:
// - macStyle=false (Windows): "Ctrl+Alt+Shift+Q"
// - macStyle=true  (macOS):   "⌃⌥⇧⌘Q" (native Apple HIG modifier order)
inline std::string formatHotkeyUtf8(const HotkeySpec& hk, bool macStyle) {
    std::string out;
    if (macStyle) {
        if (hk.mods & kHotkeyModCtrl)  out += "\xE2\x8C\x83"; // ⌃
        if (hk.mods & kHotkeyModAlt)   out += "\xE2\x8C\xA5"; // ⌥
        if (hk.mods & kHotkeyModShift) out += "\xE2\x87\xA7"; // ⇧
        if (hk.mods & kHotkeyModCmd)   out += "\xE2\x8C\x98"; // ⌘
        out += canonicalKeyLabelUtf8(hk.key, true);
    } else {
        if (hk.mods & kHotkeyModCtrl)  out += "Ctrl+";
        if (hk.mods & kHotkeyModAlt)   out += "Alt+";
        if (hk.mods & kHotkeyModShift) out += "Shift+";
        out += canonicalKeyLabelUtf8(hk.key, false);
    }
    return out;
}

inline std::wstring formatHotkeyWide(const HotkeySpec& hk) {
    std::string u8 = formatHotkeyUtf8(hk, false);
    return std::wstring(u8.begin(), u8.end());
}

} // namespace cat
