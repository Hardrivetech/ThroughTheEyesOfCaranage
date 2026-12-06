#pragma once
#include "core/GameplaySettings.hpp"
#include "core/HudSettings.hpp"
#include "core/InputMap.hpp"
#include "core/VideoSettings.hpp"

#include <span>
#include <string>
#include <string_view>

namespace carnage::ui {

// Every setting the player can change. Defaults are what the game was before the options screen grew: a
// default Settings behaves like the old build. Each field has an entry in settingFields() (Settings.cpp), which
// is the single list that saving, loading, clamping and the tests all use, and a row in the options table
// (ui/Options.cpp). A test checks that the two lists cover each other.
struct Settings {
    // Gameplay: mouse
    float sensitivity      = 1.0f;   // multiplier on the base mouse sensitivity, horizontal
    float sensitivityY     = 1.0f;   // vertical
    bool  invertY          = false;
    float mouseSmoothing   = 0.0f;   // 0 = off .. 1
    bool  rawMouse         = true;   // GLFW raw motion while the cursor is captured (where supported)
    // Gameplay: movement and camera
    ToggleMode sprintMode  = ToggleMode::Hold;
    ToggleMode crouchMode  = ToggleMode::Hold;
    float shake            = 1.0f;   // camera shake / feedback multiplier
    float flash            = 1.0f;   // muzzle-flash blind multiplier
    float headBob          = 1.0f;   // head bob multiplier
    // HUD
    float          hudScale         = 1.0f;
    CrosshairStyle crosshair        = CrosshairStyle::Cross;
    float          crosshairSize    = 1.0f;
    float          crosshairOpacity = 1.0f;
    int            crosshairColor   = 0;
    bool           tutorialPrompts  = true;
    bool           objectiveMarker  = true;
    bool           damageArcs       = true;
    bool           hitMarkers       = true;
    bool           showFps          = false;
    // Accessibility
    bool           subtitles          = true;
    SubtitleSize   subtitleSize       = SubtitleSize::Medium;
    float          subtitleBackground = 0.55f;
    ColorBlindMode colorBlind         = ColorBlindMode::Off;
    bool           reduceFlashing     = false;
    // Video
    float         fov     = 90.0f;   // base vertical FOV, degrees
    float         fovKick = 1.0f;    // speed FOV-kick multiplier
    VideoSettings video;
    // Audio
    float volume        = 0.8f;      // master 0..1
    float music         = 1.0f;      // menu music 0..1
    float sfx           = 1.0f;      // effects 0..1
    float voice         = 1.0f;      // spoken dialogue 0..1
    float ambience      = 1.0f;      // background beds (hum, wind, rotor) 0..1
    float duck          = 0.65f;     // how far dialogue pushes music and ambience down: 0 = not at all, 1 = silent
    bool  muteUnfocused = false;     // silence the game while its window is not in front
    // Controls
    InputMap keys;

    bool operator==(const Settings&) const = default;

    HudOptions hudOptions() const {
        HudOptions o;
        o.crosshair = crosshair; o.crosshairSize = crosshairSize; o.crosshairOpacity = crosshairOpacity;
        o.crosshairColor = crosshairColor; o.hitMarkers = hitMarkers; o.scale = hudScale;
        return o;
    }
};

// ---- the field registry ------------------------------------------------------------------------------------

enum class FieldType { Float, Int, Bool };

struct FieldDesc {
    const char* key;        // name in the settings file
    FieldType   type;
    double      lo, hi;     // allowed range (Bool: 0..1)
    double    (*get)(const Settings&);
    void      (*set)(Settings&, double);
};

// Every scalar setting (everything except the key bindings).
std::span<const FieldDesc> settingFields();
const FieldDesc*           findField(std::string_view key);

// ---- persistence ---------------------------------------------------------------------------------------------

inline constexpr int kSettingsVersion = 2;

// Forces every value into its allowed range (non-finite values go back to the default) and the bindings into a
// valid map. Idempotent. Called after loading and after every edit.
void clampSettings(Settings& s);

// The settings file: one "key value" per line, `settings_version` first. Unknown keys, lines that do not parse,
// out-of-range values and comments are tolerated (ignored or clamped); a file can be truncated anywhere or contain
// anything without crashing the loader.
std::string serializeSettings(const Settings& s);
void        parseSettings(Settings& s, std::string_view text);   // applies on top of `s`, then clampSettings

// False if the file cannot be opened (`s` is left alone). Reads at most 1 MiB.
bool loadSettings(Settings& s, const char* path);
// Writes to "<path>.tmp" and renames it over `path`, so a crash mid-write never leaves a half file.
// False if the temp file could not be written or moved into place (an existing file is then left untouched).
bool saveSettings(const Settings& s, const char* path);

} // namespace carnage::ui
