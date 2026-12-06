#pragma once
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace carnage {

// Abstract gameplay actions. ESC (pause) is fixed; everything else, including the mouse buttons and the
// scroll wheel, can be bound.  New actions are appended so the order of the settings file never changes.
enum class Action : int {
    Forward, Back, Left, Right,
    Sprint, Crouch, CrouchAlt, Jump,
    Grab, ReloadRight, ReloadLeft, Respawn,
    LeftHandMod,  // hold + weapon slot = equip the left hand
    Weapon1, Weapon2, Weapon3, Weapon4, Weapon5,
    FireRight,    // right-hand weapon trigger (also swings a held object)
    FireLeft,     // left-hand weapon trigger
    WeaponNext,   // cycle the right-hand weapon (scroll wheel by default)
    WeaponPrev,
    Count
};
constexpr std::size_t kActionCount = static_cast<std::size_t>(Action::Count);

// A binding is one int: 0 = nothing, 1..348 = a GLFW key, kMouseBase + n = mouse button n (0 = left,
// 1 = right, 2 = middle, 3.. = side buttons), kWheelUp / kWheelDown = one notch of the scroll wheel.
// Key codes are GLFW's (stable across 3.x). They are spelled out here so this header, and the menu
// tests, don't depend on GLFW; main.cpp static_asserts the ones that matter.
namespace key {
constexpr int Space = 32, Num0 = 48, A = 65, Escape = 256, Enter = 257, Tab = 258, Backspace = 259, Delete = 261;
constexpr int Right = 262, Left = 263, Down = 264, Up = 265, PageUp = 266, PageDown = 267, Home = 268, End = 269;
constexpr int F1 = 290, F12 = 301;
constexpr int LeftShift = 340, LeftControl = 341, LeftAlt = 342;
constexpr int RightShift = 344, RightControl = 345, RightAlt = 346;
constexpr int Last = 348;
constexpr int MouseBase = 1000;                       // + GLFW_MOUSE_BUTTON_1 ... _8 (0..7)
constexpr int MouseLast = MouseBase + 7;
constexpr int WheelUp = 1100, WheelDown = 1101;
constexpr int MouseLeft = MouseBase, MouseRight = MouseBase + 1, MouseMiddle = MouseBase + 2;
} // namespace key

struct ActionInfo {
    const char* ini;    // key in the settings file (after the "bind_" prefix) and the prompt placeholder name
    const char* label;  // UI text
    int         def;    // default primary binding
    int         def2;   // default secondary binding (0 = none)
};

inline constexpr std::array<ActionInfo, kActionCount> kActionInfo{{
    {"forward",      "MOVE FORWARD",       'W',                 0},
    {"back",         "MOVE BACK",          'S',                 0},
    {"left",         "MOVE LEFT",          'A',                 0},
    {"right",        "MOVE RIGHT",         'D',                 0},
    {"sprint",       "SPRINT",             key::LeftShift,      0},
    {"crouch",       "CROUCH / SLIDE",     'C',                 0},
    {"crouch_alt",   "CROUCH ALT",         key::LeftControl,    0},
    {"jump",         "JUMP / VAULT",       key::Space,          0},
    {"grab",         "GRAB / THROW / USE", 'E',                 0},
    {"reload_right", "RELOAD RIGHT",       'R',                 0},
    {"reload_left",  "RELOAD LEFT",        'Q',                 0},
    {"respawn",      "RESPAWN",            'T',                 0},
    {"left_mod",     "LEFT HAND MODIFIER", key::LeftAlt,        0},
    {"weapon1",      "WEAPON 1 FISTS",     '1',                 0},
    {"weapon2",      "WEAPON 2 PISTOL",    '2',                 0},
    {"weapon3",      "WEAPON 3 SMG",       '3',                 0},
    {"weapon4",      "WEAPON 4 SHOTGUN",   '4',                 0},
    {"weapon5",      "WEAPON 5 ROCKET",    '5',                 0},
    {"fire_right",   "FIRE RIGHT HAND",    key::MouseLeft,      0},
    {"fire_left",    "FIRE LEFT HAND",     key::MouseRight,     0},
    {"weapon_next",  "NEXT WEAPON",        key::WheelDown,      0},
    {"weapon_prev",  "PREVIOUS WEAPON",    key::WheelUp,        0},
}};

// Keys the game itself listens to for its developer tools: the console (`), the dev menu (F3), the stats overlay
// (F4) and the shader reload (F5). Binding an action to one would make it do both things, so they cannot be bound.
constexpr bool isReservedKey(int k) { return k == 96 || k == key::F1 + 2 || k == key::F1 + 3 || k == key::F1 + 4; }
constexpr bool isBindableKey(int k) { return k > 0 && k <= key::Last && k != key::Escape && !isReservedKey(k); }
constexpr bool isMouseCode(int c) { return c >= key::MouseBase && c <= key::MouseLast; }
constexpr bool isWheelCode(int c) { return c == key::WheelUp || c == key::WheelDown; }
constexpr bool isBindableCode(int c) { return isBindableKey(c) || isMouseCode(c) || isWheelCode(c); }

enum class Slot : int { Primary = 0, Secondary = 1 };

enum class BindResult {
    Ok,         // bound; nothing else changed
    Unchanged,  // that slot already had it
    Swapped,    // another slot had it: the two exchanged bindings
    Moved,      // another (secondary) slot had it and was emptied, or the other action's secondary became its primary
    Refused,    // would leave an action with no binding at all
    Invalid,    // not a bindable code (Escape, 0, out of range)
};
struct BindOutcome {
    BindResult result = BindResult::Invalid;
    int        other  = -1;   // the action that lost / exchanged a binding (Swapped, Moved, Refused), else -1
    constexpr bool applied() const { return result == BindResult::Ok || result == BindResult::Swapped || result == BindResult::Moved; }
};

// Action -> up to two bindings (keyboard, mouse button, wheel). A plain value type: copyable,
// comparable, no globals. Invariants (kept by bind() and checked by valid()): every primary is a
// bindable code, every secondary is 0 or a bindable code, and no code appears twice.
class InputMap {
public:
    constexpr InputMap() { reset(); }

    constexpr void reset() {
        for (std::size_t i = 0; i < kActionCount; ++i) { primary_[i] = kActionInfo[i].def; secondary_[i] = kActionInfo[i].def2; }
    }
    constexpr void resetAction(std::size_t i) { primary_[i] = kActionInfo[i].def; secondary_[i] = kActionInfo[i].def2; }

    constexpr int key(Action a) const { return primary_[static_cast<std::size_t>(a)]; }
    constexpr int key(std::size_t i) const { return primary_[i]; }
    constexpr int secondary(Action a) const { return secondary_[static_cast<std::size_t>(a)]; }
    constexpr int secondary(std::size_t i) const { return secondary_[i]; }
    constexpr int slot(std::size_t i, Slot s) const { return s == Slot::Primary ? primary_[i] : secondary_[i]; }
    constexpr int weaponKey(std::size_t slotIndex) const {
        return primary_[static_cast<std::size_t>(Action::Weapon1) + slotIndex];
    }
    constexpr int weaponSecondary(std::size_t slotIndex) const {
        return secondary_[static_cast<std::size_t>(Action::Weapon1) + slotIndex];
    }

    // The action that has `code` in either slot, or -1.
    constexpr int actionUsing(int code) const {
        if (code == 0) return -1;
        for (std::size_t i = 0; i < kActionCount; ++i)
            if (primary_[i] == code || secondary_[i] == code) return static_cast<int>(i);
        return -1;
    }

    // Binds `code` to slot `s` of action `a`.
    //  * Nothing else uses it: just set.
    //  * Another slot uses it: the two exchange bindings (so nothing is left unbound or duplicated).
    //  * ...but if this slot is empty (a secondary), there is nothing to hand over: a conflicting
    //    secondary is simply emptied; a conflicting primary is replaced by its action's own secondary
    //    if it has one, otherwise the bind is Refused (it would leave that action with no binding).
    constexpr BindOutcome bind(Action a, Slot s, int code) {
        if (!isBindableCode(code)) return {BindResult::Invalid, -1};
        const std::size_t ai = static_cast<std::size_t>(a);
        int& mine = s == Slot::Primary ? primary_[ai] : secondary_[ai];
        if (mine == code) return {BindResult::Unchanged, -1};

        int* theirs = nullptr;
        std::size_t bi = 0;
        bool theirsPrimary = false;
        for (std::size_t i = 0; i < kActionCount && !theirs; ++i) {
            if (primary_[i] == code && !(i == ai && s == Slot::Primary)) { theirs = &primary_[i]; bi = i; theirsPrimary = true; }
            else if (secondary_[i] == code && !(i == ai && s == Slot::Secondary)) { theirs = &secondary_[i]; bi = i; }
        }
        if (!theirs) { mine = code; return {BindResult::Ok, -1}; }

        const int other = static_cast<int>(bi);
        if (mine != 0) {                       // hand our old binding over
            *theirs = mine;
            mine    = code;
            return {BindResult::Swapped, other};
        }
        if (!theirsPrimary) {                  // our slot is empty and theirs is a secondary: take it
            *theirs = 0;
            mine    = code;
            return {BindResult::Moved, other};
        }
        if (bi != ai && secondary_[bi] != 0) { // their primary goes; their secondary takes over
            primary_[bi]   = secondary_[bi];
            secondary_[bi] = 0;
            mine           = code;
            return {BindResult::Moved, other};
        }
        return {BindResult::Refused, other};
    }

    // Legacy single-slot API: bind the primary. False if nothing changed hands (invalid or refused).
    constexpr bool rebind(Action a, int k) {
        const BindOutcome o = bind(a, Slot::Primary, k);
        return o.applied() || o.result == BindResult::Unchanged;
    }
    constexpr void clearSecondary(Action a) { secondary_[static_cast<std::size_t>(a)] = 0; }

    // Used by the settings loader: sets without swapping, caller validates (see valid()).
    constexpr void setRaw(std::size_t i, int k) { primary_[i] = k; }
    constexpr void setRawSecondary(std::size_t i, int k) { secondary_[i] = k; }

    // The invariants above hold.
    constexpr bool valid() const {
        for (std::size_t i = 0; i < kActionCount; ++i) {
            if (!isBindableCode(primary_[i])) return false;
            if (secondary_[i] != 0 && !isBindableCode(secondary_[i])) return false;
            if (secondary_[i] == primary_[i]) return false;
            for (std::size_t j = i + 1; j < kActionCount; ++j) {
                if (primary_[i] == primary_[j] || primary_[i] == secondary_[j]) return false;
                if (secondary_[i] != 0 && (secondary_[i] == primary_[j] || secondary_[i] == secondary_[j])) return false;
            }
        }
        return true;
    }

    constexpr bool operator==(const InputMap&) const = default;

private:
    std::array<int, kActionCount> primary_{};
    std::array<int, kActionCount> secondary_{};
};

// Human-readable, upper-case name of a binding for the UI font ("" for unbound).
inline std::string keyName(int k) {
    if ((k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9')) return std::string(1, static_cast<char>(k));
    if (k >= key::F1 && k <= key::F12) return "F" + std::to_string(k - key::F1 + 1);
    if (isMouseCode(k)) {
        switch (k) {
            case key::MouseLeft:   return "LEFT CLICK";
            case key::MouseRight:  return "RIGHT CLICK";
            case key::MouseMiddle: return "MIDDLE CLICK";
            default:               return "MOUSE " + std::to_string(k - key::MouseBase + 1);
        }
    }
    switch (k) {
        case 0:                 return "";
        case key::WheelUp:      return "WHEEL UP";
        case key::WheelDown:    return "WHEEL DOWN";
        case key::Space:        return "SPACE";
        case key::Enter:        return "ENTER";
        case key::Tab:          return "TAB";
        case key::Backspace:    return "BACKSPACE";
        case key::Delete:       return "DELETE";
        case key::Right:        return "RIGHT";
        case key::Left:         return "LEFT";
        case key::Down:         return "DOWN";
        case key::Up:           return "UP";
        case key::PageUp:       return "PAGE UP";
        case key::PageDown:     return "PAGE DOWN";
        case key::Home:         return "HOME";
        case key::End:          return "END";
        case key::LeftShift:    return "L SHIFT";
        case key::RightShift:   return "R SHIFT";
        case key::LeftControl:  return "L CTRL";
        case key::RightControl: return "R CTRL";
        case key::LeftAlt:      return "L ALT";
        case key::RightAlt:     return "R ALT";
        case 39:  return "'";
        case 44:  return ",";
        case 45:  return "-";
        case 46:  return ".";
        case 47:  return "/";
        case 59:  return ";";
        case 61:  return "=";
        case 91:  return "[";
        case 93:  return "]";
        case 92:  return "\\";
        case 96:  return "`";
        default:  return "KEY " + std::to_string(k);
    }
}

} // namespace carnage
