#pragma once
#include "core/DrawTypes.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// The HUD and subtitle options that are plain data: crosshair choices, the colour-blind palettes, subtitle sizes
// and the helper that scales a part of the HUD about its anchor. No GL, no game state, so all of it is tested.

namespace carnage {

enum class CrosshairStyle : int { Cross = 0, Dot = 1, Off = 2 };
inline constexpr int kCrosshairStyleCount = 3;

struct CrosshairColor { const char* name; glm::vec3 rgb; };
inline constexpr int kCrosshairColorCount = 6;
inline const std::array<CrosshairColor, kCrosshairColorCount>& crosshairColors() {
    static const std::array<CrosshairColor, kCrosshairColorCount> k{{
        {"WHITE",   {1.00f, 1.00f, 1.00f}}, {"GREEN",   {0.25f, 1.00f, 0.35f}}, {"CYAN",    {0.20f, 0.90f, 1.00f}},
        {"YELLOW",  {1.00f, 0.90f, 0.20f}}, {"MAGENTA", {1.00f, 0.30f, 0.90f}}, {"RED",     {1.00f, 0.20f, 0.15f}},
    }};
    return k;
}
inline glm::vec3 crosshairRgb(int index) {
    return crosshairColors()[static_cast<std::size_t>(std::clamp(index, 0, kCrosshairColorCount - 1))].rgb;
}

// Everything the HUD draws that the player can change.
struct HudOptions {
    CrosshairStyle crosshair = CrosshairStyle::Cross;
    float          crosshairSize    = 1.0f;   // 0.5 .. 2
    float          crosshairOpacity = 1.0f;   // 0.1 .. 1 (1 = the original 85% white)
    int            crosshairColor   = 0;      // index into crosshairColors()
    bool           hitMarkers       = true;
    float          scale            = 1.0f;   // 0.75 .. 1.5, size of the HUD elements about their screen anchors
};

enum class ColorBlindMode : int { Off = 0, Deuteranopia = 1, Tritanopia = 2 };
inline constexpr int kColorBlindModeCount = 3;

// The HUD's accent colours. `crimson` and `amber` are the two the HUD is built on (warnings and damage, markers
// and highlights); `alert`, `damage` and `armor` are the three other hard-coded hues. Off is exactly what the
// HUD always used. The two safe sets move the pair that the condition confuses apart along an axis it can see:
//   deuteranopia (red-green): danger = vermillion, accent = sky blue (Okabe-Ito colours, which are luminance- and
//                             hue-separated for red-green deficiencies);
//   tritanopia (blue-yellow): danger stays red, accent = green-teal, armour = pink instead of blue.
// These are approximations, not a clinical simulation.
struct HudPalette {
    glm::vec4 crimson{0.902f, 0.224f, 0.275f, 1.0f};
    glm::vec4 amber{0.957f, 0.635f, 0.380f, 1.0f};
    glm::vec4 alert{1.0f, 0.15f, 0.1f, 1.0f};       // low health, kill marker, empty magazine
    glm::vec4 damage{0.8f, 0.02f, 0.02f, 1.0f};     // the damage vignette (alpha is applied by the HUD)
    glm::vec4 armor{0.35f, 0.6f, 1.0f, 1.0f};
    glm::vec4 empty{1.0f, 0.25f, 0.2f, 1.0f};       // an empty magazine
    bool operator==(const HudPalette&) const = default;
};

inline HudPalette paletteFor(ColorBlindMode m) {
    HudPalette p;
    switch (m) {
        case ColorBlindMode::Off: break;
        case ColorBlindMode::Deuteranopia:
            p.crimson = {0.835f, 0.369f, 0.000f, 1.0f};
            p.amber   = {0.337f, 0.706f, 0.914f, 1.0f};
            p.alert   = {1.000f, 0.450f, 0.050f, 1.0f};
            p.damage  = {0.850f, 0.350f, 0.000f, 1.0f};
            p.armor   = {0.350f, 0.600f, 1.000f, 1.0f};
            p.empty   = {1.000f, 0.550f, 0.150f, 1.0f};
            break;
        case ColorBlindMode::Tritanopia:
            p.crimson = {0.902f, 0.224f, 0.275f, 1.0f};
            p.amber   = {0.000f, 0.780f, 0.520f, 1.0f};
            p.alert   = {1.000f, 0.150f, 0.100f, 1.0f};
            p.damage  = {0.800f, 0.020f, 0.020f, 1.0f};
            p.armor   = {0.950f, 0.550f, 0.900f, 1.0f};
            p.empty   = {1.000f, 0.250f, 0.200f, 1.0f};
            break;
    }
    return p;
}

enum class SubtitleSize : int { Small = 0, Medium = 1, Large = 2 };
inline constexpr int kSubtitleSizeCount = 3;
// Height of one font pixel (NDC-y): Medium is the size subtitles always had.
constexpr float subtitlePixel(SubtitleSize s) {
    switch (s) {
        case SubtitleSize::Small: return 0.0055f;
        case SubtitleSize::Large: return 0.0105f;
        default:                  return 0.0075f;
    }
}

// Scales every rect from index `from` on about `anchor` (NDC) by `scale`, so a part of the HUD grows or shrinks
// but stays attached to its edge of the screen. The aspect correction is already in the rects, and scaling x and
// y by the same factor keeps their shapes. Non-finite or non-positive scales do nothing.
inline void scaleRects(std::vector<OverlayRect>& rects, std::size_t from, glm::vec2 anchor, float scale) {
    if (!std::isfinite(scale) || scale <= 0.0f || scale == 1.0f) return;
    for (std::size_t i = from; i < rects.size(); ++i) {
        rects[i].min = anchor + (rects[i].min - anchor) * scale;
        rects[i].max = anchor + (rects[i].max - anchor) * scale;
    }
}

} // namespace carnage
