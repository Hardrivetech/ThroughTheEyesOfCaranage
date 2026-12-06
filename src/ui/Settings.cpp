#include "ui/Settings.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <type_traits>

namespace carnage::ui {

namespace {

constexpr std::size_t kMaxFileBytes = 1u << 20;

// One registry entry. EXPR names the field as a function of `s`; the cast keeps enums and bools honest.
#define CARNAGE_FLOAT(KEY, EXPR, LO, HI) \
    {KEY, FieldType::Float, LO, HI, +[](const Settings& s) -> double { return static_cast<double>(EXPR); }, \
     +[](Settings& s, double v) { EXPR = static_cast<float>(v); }}
#define CARNAGE_BOOL(KEY, EXPR) \
    {KEY, FieldType::Bool, 0.0, 1.0, +[](const Settings& s) -> double { return (EXPR) ? 1.0 : 0.0; }, \
     +[](Settings& s, double v) { EXPR = v != 0.0; }}
#define CARNAGE_INT(KEY, EXPR, LO, HI) \
    {KEY, FieldType::Int, LO, HI, +[](const Settings& s) -> double { return static_cast<double>(static_cast<int>(EXPR)); }, \
     +[](Settings& s, double v) { EXPR = static_cast<std::remove_cvref_t<decltype(EXPR)>>(static_cast<int>(v)); }}

const FieldDesc kFields[] = {
    // Gameplay
    CARNAGE_FLOAT("sensitivity",      s.sensitivity,      0.2, 3.0),
    CARNAGE_FLOAT("sensitivity_y",    s.sensitivityY,     0.2, 3.0),
    CARNAGE_BOOL ("invert_y",         s.invertY),
    CARNAGE_FLOAT("mouse_smoothing",  s.mouseSmoothing,   0.0, 1.0),
    CARNAGE_BOOL ("raw_mouse",        s.rawMouse),
    CARNAGE_INT  ("sprint_mode",      s.sprintMode,       0, 1),
    CARNAGE_INT  ("crouch_mode",      s.crouchMode,       0, 1),
    CARNAGE_FLOAT("shake",            s.shake,            0.0, 1.5),
    CARNAGE_FLOAT("flash",            s.flash,            0.0, 1.5),
    CARNAGE_FLOAT("head_bob",         s.headBob,          0.0, 1.5),
    // HUD
    CARNAGE_FLOAT("hud_scale",        s.hudScale,         0.75, 1.5),
    CARNAGE_INT  ("crosshair_style",  s.crosshair,        0, kCrosshairStyleCount - 1),
    CARNAGE_FLOAT("crosshair_size",   s.crosshairSize,    0.5, 2.0),
    CARNAGE_FLOAT("crosshair_opacity", s.crosshairOpacity, 0.1, 1.0),
    CARNAGE_INT  ("crosshair_color",  s.crosshairColor,   0, kCrosshairColorCount - 1),
    CARNAGE_BOOL ("tutorial_prompts", s.tutorialPrompts),
    CARNAGE_BOOL ("objective_marker", s.objectiveMarker),
    CARNAGE_BOOL ("damage_arcs",      s.damageArcs),
    CARNAGE_BOOL ("hit_markers",      s.hitMarkers),
    CARNAGE_BOOL ("show_fps",         s.showFps),
    // Accessibility
    CARNAGE_BOOL ("subtitles",        s.subtitles),
    CARNAGE_INT  ("subtitle_size",    s.subtitleSize,     0, kSubtitleSizeCount - 1),
    CARNAGE_FLOAT("subtitle_bg",      s.subtitleBackground, 0.0, 1.0),
    CARNAGE_INT  ("color_blind",      s.colorBlind,       0, kColorBlindModeCount - 1),
    CARNAGE_BOOL ("reduce_flashing",  s.reduceFlashing),
    // Video
    CARNAGE_FLOAT("fov",              s.fov,              70.0, 110.0),
    CARNAGE_FLOAT("fov_kick",         s.fovKick,          0.0, 1.5),
    CARNAGE_INT  ("display_mode",     s.video.displayMode, 0, kDisplayModeCount - 1),
    CARNAGE_INT  ("res_width",        s.video.width,      kMinResolutionW, kMaxResolution),
    CARNAGE_INT  ("res_height",       s.video.height,     kMinResolutionH, kMaxResolution),
    CARNAGE_BOOL ("vsync",            s.video.vsync),
    CARNAGE_INT  ("fps_limit",        s.video.fpsLimit,   0, 100000),   // snapped to the offered limits by clamped()
    CARNAGE_FLOAT("brightness",       s.video.brightness, kMinBrightness, kMaxBrightness),
    // Graphics
    CARNAGE_FLOAT("render_scale",     s.video.renderScale, kMinRenderScale, kMaxRenderScale),
    CARNAGE_INT  ("msaa",             s.video.msaa,       0, 8),
    CARNAGE_INT  ("shadows",          s.video.shadows,    0, kShadowQualityCount - 1),
    CARNAGE_FLOAT("view_distance",    s.video.viewDistance, kMinViewDistance, kMaxViewDistance),
    CARNAGE_INT  ("anisotropy",       s.video.anisotropy, 0, 16),
    CARNAGE_FLOAT("film_grain",       s.video.grain,      0.0, 1.5),
    CARNAGE_FLOAT("chromatic_aberration", s.video.aberration, 0.0, 2.0),
    CARNAGE_FLOAT("vignette",         s.video.vignette,   0.0, 1.5),
    CARNAGE_BOOL ("speed_lines",      s.video.speedLines),
    // Audio
    CARNAGE_FLOAT("volume",           s.volume,           0.0, 1.0),
    CARNAGE_FLOAT("music",            s.music,            0.0, 1.0),
    CARNAGE_FLOAT("sfx",              s.sfx,              0.0, 1.0),
    CARNAGE_FLOAT("voice",            s.voice,            0.0, 1.0),
    CARNAGE_FLOAT("ambience",         s.ambience,         0.0, 1.0),
    CARNAGE_FLOAT("dialogue_ducking", s.duck,             0.0, 1.0),
    CARNAGE_BOOL ("mute_unfocused",   s.muteUnfocused),
};

#undef CARNAGE_FLOAT
#undef CARNAGE_BOOL
#undef CARNAGE_INT

// Value after range, rounding and the finite check.
double fitToField(const FieldDesc& f, double v, double fallback) {
    if (!std::isfinite(v)) v = fallback;
    v = std::clamp(v, f.lo, f.hi);
    if (f.type != FieldType::Float) v = std::clamp(std::round(v), f.lo, f.hi);
    return v;
}

std::string_view trim(std::string_view t) {
    const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; };
    while (!t.empty() && ws(t.front())) t.remove_prefix(1);
    while (!t.empty() && ws(t.back())) t.remove_suffix(1);
    return t;
}

// The whole token must be a finite number: "1.5abc", "nan" and "" are rejected.
bool parseNumber(std::string_view tok, double& out) {
    if (tok.empty() || tok.size() > 64) return false;
    if (tok.front() == '+') tok.remove_prefix(1);
    double v = 0.0;
    const auto [end, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v);
    if (ec != std::errc{} || end != tok.data() + tok.size() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

void applyBinding(Settings& s, std::string_view id, bool secondary, double v) {
    if (std::abs(v) > 1e6) return;
    const int code = static_cast<int>(std::lround(v));
    for (std::size_t i = 0; i < kActionCount; ++i) {
        if (id != kActionInfo[i].ini) continue;
        if (secondary) { if (code == 0 || isBindableCode(code)) s.keys.setRawSecondary(i, code); }
        else if (isBindableCode(code)) s.keys.setRaw(i, code);
    }
}

} // namespace

std::span<const FieldDesc> settingFields() { return kFields; }

const FieldDesc* findField(std::string_view key) {
    for (const FieldDesc& f : kFields)
        if (key == f.key) return &f;
    return nullptr;
}

void clampSettings(Settings& s) {
    static const Settings kDefaults{};
    for (const FieldDesc& f : kFields) f.set(s, fitToField(f, f.get(s), f.get(kDefaults)));
    s.video = clamped(s.video);
    if (!s.keys.valid()) s.keys.reset();   // a hand-edited file bound two actions to one key (or a bad code): defaults
}

std::string serializeSettings(const Settings& s) {
    std::string out = std::format("settings_version {}\n", kSettingsVersion);
    for (const FieldDesc& f : kFields) {
        const double v = f.get(s);
        switch (f.type) {
            case FieldType::Float: out += std::format("{} {}\n", f.key, static_cast<float>(v)); break;
            default:               out += std::format("{} {}\n", f.key, static_cast<long long>(std::llround(v))); break;
        }
    }
    for (std::size_t i = 0; i < kActionCount; ++i) {
        out += std::format("bind_{} {}\n", kActionInfo[i].ini, s.keys.key(i));
        out += std::format("bind2_{} {}\n", kActionInfo[i].ini, s.keys.secondary(i));
    }
    return out;
}

void parseSettings(Settings& s, std::string_view text) {
    while (!text.empty()) {
        const std::size_t nl = text.find('\n');
        std::string_view line = trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        if (line.empty() || line.front() == '#' || line.size() > 256) continue;

        const std::size_t sp = line.find_first_of(" \t");
        if (sp == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, sp);
        std::string_view       rest = trim(line.substr(sp));
        const std::size_t      end  = rest.find_first_of(" \t");
        const std::string_view tok  = end == std::string_view::npos ? rest : rest.substr(0, end);
        double v = 0.0;
        if (!parseNumber(tok, v)) continue;

        if (key.starts_with("bind2_")) applyBinding(s, key.substr(6), true, v);
        else if (key.starts_with("bind_")) applyBinding(s, key.substr(5), false, v);
        else if (const FieldDesc* f = findField(key)) f->set(s, fitToField(*f, v, f->get(s)));
        // settings_version and unknown keys: nothing to do (every older version's keys are still valid)
    }
    clampSettings(s);
}

bool loadSettings(Settings& s, const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::string text(kMaxFileBytes, '\0');
    f.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(f.gcount(), 0)));
    parseSettings(s, text);
    return true;
}

bool saveSettings(const Settings& s, const char* path) {
    namespace fs = std::filesystem;
    const std::string tmp = std::string(path) + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        const std::string text = serializeSettings(s);
        f.write(text.data(), static_cast<std::streamsize>(text.size()));
        f.flush();
        if (!f) { f.close(); std::error_code ec; fs::remove(tmp, ec); return false; }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) { fs::remove(tmp, ec); return false; }
    return true;
}

} // namespace carnage::ui
