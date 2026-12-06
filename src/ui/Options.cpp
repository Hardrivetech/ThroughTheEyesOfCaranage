#include "ui/Options.hpp"
#include "ui/Text.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace carnage::ui {

const char* tabLabel(Tab t) {
    switch (t) {
        case Tab::Gameplay:      return "GAMEPLAY";
        case Tab::Video:         return "VIDEO";
        case Tab::Graphics:      return "GRAPHICS";
        case Tab::Audio:         return "AUDIO";
        case Tab::Controls:      return "CONTROLS";
        case Tab::Accessibility: return "ACCESS";
    }
    return "";
}

namespace {

using Labels = std::vector<std::string>;

// Builds the table. Rows are appended in display order; the helpers pull each slider's range from the field
// registry so the screen and the settings file can never disagree about it.
struct Builder {
    std::vector<OptionRow> rows;
    Tab tab = Tab::Gameplay;

    void header(const char* label) {
        OptionRow r;
        r.tab = tab; r.kind = RowKind::Header; r.label = label;
        rows.push_back(std::move(r));
    }
    OptionRow& base(RowKind kind, const char* key, const char* label, const char* desc) {
        OptionRow r;
        r.tab = tab; r.kind = kind; r.label = label; r.desc = desc; r.key = key;
        r.field = key ? findField(key) : nullptr;
        rows.push_back(std::move(r));
        return rows.back();
    }
    OptionRow& slider(const char* key, const char* label, const char* desc, float step, Fmt fmt) {
        OptionRow& r = base(RowKind::Slider, key, label, desc);
        if (r.field) { r.lo = static_cast<float>(r.field->lo); r.hi = static_cast<float>(r.field->hi); }
        r.step = step; r.fmt = fmt;
        return r;
    }
    OptionRow& toggle(const char* key, const char* label, const char* desc) { return base(RowKind::Toggle, key, label, desc); }
    // A choice among the field's values 0..n-1 (an enum).
    OptionRow& choice(const char* key, const char* label, const char* desc, Labels labels) {
        OptionRow& r = base(RowKind::Choice, key, label, desc);
        for (std::size_t i = 0; i < labels.size(); ++i) r.values.push_back(static_cast<int>(i));
        r.labels = std::move(labels);
        return r;
    }
    // A choice among explicit stored values.
    OptionRow& choiceOf(const char* key, const char* label, const char* desc, Labels labels, std::vector<int> values) {
        OptionRow& r = base(RowKind::Choice, key, label, desc);
        r.labels = std::move(labels);
        r.values = std::move(values);
        return r;
    }
    void bind(Action a, const char* desc) {
        OptionRow& r = base(RowKind::Keybind, nullptr, kActionInfo[static_cast<std::size_t>(a)].label, desc);
        r.action = a;
    }
    // The two buttons that end every tab.
    void resetButtons() {
        header("RESET");
        OptionRow& a = base(RowKind::Button, nullptr, "RESET THIS TAB", "Puts every setting on this tab back to its default");
        a.button = ButtonId::ResetTab;
        OptionRow& b2 = base(RowKind::Button, nullptr, "RESET ALL SETTINGS", "Puts every setting in the game back to its default. Asks first");
        b2.button = ButtonId::ResetAll;
    }
};

const char* kBindDesc = "Click a binding, then press a key, mouse button or the wheel. ESC cancels. Keys in use swap";

} // namespace

std::vector<OptionRow> buildOptionRows(const OptionsContext& ctx) {
    Builder b;

    // ---- GAMEPLAY ---------------------------------------------------------------------------------------------
    b.tab = Tab::Gameplay;
    b.header("MOUSE");
    b.slider("sensitivity", "MOUSE SENSITIVITY X", "How fast the camera turns left and right", 0.05f, Fmt::Decimal2);
    b.slider("sensitivity_y", "MOUSE SENSITIVITY Y", "How fast the camera turns up and down", 0.05f, Fmt::Decimal2);
    b.toggle("invert_y", "INVERT Y AXIS", "Push the mouse up to look down");
    b.slider("mouse_smoothing", "MOUSE SMOOTHING", "Spreads mouse movement over a few milliseconds. 0 is off", 0.05f, Fmt::Percent);
    b.toggle("raw_mouse", "RAW MOUSE INPUT", "Reads the mouse without OS acceleration where supported. Applies in game");
    b.header("MOVEMENT");
    b.choice("sprint_mode", "SPRINT MODE", "Hold the key to sprint, or press it once and sprint until you stop moving", {"HOLD", "TOGGLE"});
    b.choice("crouch_mode", "CROUCH MODE", "Hold the key to crouch, or press it once to toggle. Jumping stands you up", {"HOLD", "TOGGLE"});
    b.header("CAMERA");
    b.slider("shake", "SCREEN SHAKE", "Strength of trauma shake and camera kick", 0.05f, Fmt::Percent);
    b.slider("flash", "MUZZLE FLASH", "Brightness of the blinding flash when firing", 0.05f, Fmt::Percent);
    b.slider("head_bob", "HEAD BOB", "How much the view bobs and sways while you run", 0.05f, Fmt::Percent);
    b.header("HUD");
    b.slider("hud_scale", "HUD SCALE", "Size of the on-screen interface, from 75% to 150%", 0.05f, Fmt::Percent);
    b.choice("crosshair_style", "CROSSHAIR", "The aiming reticle: four ticks, a single dot or nothing", {"CROSS", "DOT", "OFF"});
    OptionRow* ch = &b.slider("crosshair_size", "CROSSHAIR SIZE", "Size of the crosshair", 0.1f, Fmt::Percent);
    ch->enabled = [](const Settings& s) { return s.crosshair != CrosshairStyle::Off; };
    ch = &b.slider("crosshair_opacity", "CROSSHAIR OPACITY", "How solid the crosshair is", 0.05f, Fmt::Percent);
    ch->enabled = [](const Settings& s) { return s.crosshair != CrosshairStyle::Off; };
    {
        Labels names;
        for (const CrosshairColor& c : crosshairColors()) names.push_back(c.name);
        ch = &b.choice("crosshair_color", "CROSSHAIR COLOR", "Colour of the crosshair", std::move(names));
        ch->enabled = [](const Settings& s) { return s.crosshair != CrosshairStyle::Off; };
    }
    b.toggle("tutorial_prompts", "TUTORIAL PROMPTS", "Show the control hints that pop up while you learn the game");
    b.toggle("objective_marker", "OBJECTIVE MARKER", "Show the compass strip that points at the current objective");
    b.toggle("damage_arcs", "DAMAGE DIRECTION", "Show arcs around the crosshair where recent hits came from");
    b.toggle("hit_markers", "HIT MARKERS", "Show the X on the crosshair when you hit or kill something");
    b.resetButtons();

    // ---- VIDEO ------------------------------------------------------------------------------------------------
    b.tab = Tab::Video;
    b.header("DISPLAY");
    b.choice("display_mode", "DISPLAY MODE", "Windowed, a borderless window over the whole screen, or exclusive fullscreen",
             {"WINDOWED", "BORDERLESS WINDOW", "FULLSCREEN"});
    {
        std::vector<Resolution> list = ctx.resolutions.empty() ? buildResolutionList({}, 0, 0) : ctx.resolutions;
        OptionRow& r = b.base(RowKind::Choice, "res_width", "RESOLUTION", "Window size or fullscreen mode. Borderless always uses the whole screen");
        r.key2 = "res_height";
        for (const Resolution& res : list) r.labels.push_back(std::format("{} X {}", res.w, res.h));
        r.getIndex = [list](const Settings& s) { return static_cast<int>(nearestResolution(list, s.video.width, s.video.height)); };
        r.setIndex = [list](Settings& s, int i) {
            const Resolution& res = list[static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(list.size()) - 1))];
            s.video.width = res.w;
            s.video.height = res.h;
        };
        r.text = [list](const Settings& s) {
            if (s.video.displayMode == DisplayMode::Borderless) return std::string("NATIVE");
            return std::format("{} X {}", s.video.width, s.video.height);
        };
        r.enabled = [](const Settings& s) { return s.video.displayMode != DisplayMode::Borderless; };
    }
    b.toggle("vsync", "VSYNC", "Sync to the display refresh rate to stop tearing");
    {
        Labels l; std::vector<int> v;
        for (const int f : kFpsLimits) { l.push_back(f == 0 ? "UNLIMITED" : std::format("{} FPS", f)); v.push_back(f); }
        b.choiceOf("fps_limit", "FPS LIMIT", "Caps the frame rate to save power and heat. Works with or without VSync", std::move(l), std::move(v));
    }
    b.toggle("show_fps", "SHOW FPS COUNTER", "Shows the frame rate in the top corner of the screen");
    b.header("IMAGE");
    b.slider("brightness", "BRIGHTNESS", "Exposure of the picture. Raise it if dark areas are hard to read", 0.05f, Fmt::Percent);
    b.slider("fov", "FIELD OF VIEW", "Base vertical field of view in degrees", 1.0f, Fmt::Degrees);
    b.slider("fov_kick", "SPEED FOV KICK", "How much the view widens as you gain speed", 0.05f, Fmt::Percent);
    b.resetButtons();

    // ---- GRAPHICS ---------------------------------------------------------------------------------------------
    b.tab = Tab::Graphics;
    b.header("QUALITY");
    {
        OptionRow& r = b.base(RowKind::Choice, nullptr, "GRAPHICS PRESET", "Sets scale, anti-aliasing, shadows, distance and filtering together. CUSTOM = your own mix");
        r.labels = {"LOW", "MEDIUM", "HIGH", "ULTRA", "CUSTOM"};
        r.getIndex = [](const Settings& s) { return static_cast<int>(detectPreset(s.video)); };
        r.setIndex = [](Settings& s, int i) { s.video = withPreset(s.video, static_cast<GraphicsPreset>(std::clamp(i, 0, kGraphicsPresetCount - 1))); };
    }
    b.slider("render_scale", "RENDER SCALE", "Resolution of the 3D scene. Below 100% is faster, above is sharper. The HUD stays sharp", 0.05f, Fmt::Percent);
    {
        Labels l; std::vector<int> v;
        for (const int m : kMsaaLevels) {
            if (m > 1 && m > ctx.maxSamples) continue;
            l.push_back(m == 0 ? "OFF" : std::format("{}X", m)); v.push_back(m);
        }
        b.choiceOf("msaa", "ANTI-ALIASING", "Multisampling smooths jagged edges. Higher costs more GPU time", std::move(l), std::move(v));
    }
    {
        Labels l{"OFF"}; std::vector<int> v{0};
        constexpr std::array<const char*, 4> kNames{"LOW", "MEDIUM", "HIGH", "ULTRA"};
        constexpr std::array<int, 4> kNominal{1024, 2048, 4096, 8192};
        for (int q = 1; q < kShadowQualityCount; ++q) {
            const std::size_t i = static_cast<std::size_t>(q - 1);
            const int size = shadowMapSize(static_cast<ShadowQuality>(q), ctx.maxTextureSize);
            if (size != kNominal[i]) continue;   // this GPU cannot make a map that big
            l.push_back(std::format("{} ({})", kNames[i], size)); v.push_back(q);
        }
        b.choiceOf("shadows", "SHADOW QUALITY", "Size of the sun's shadow map. Off removes sun shadows entirely", std::move(l), std::move(v));
    }
    b.slider("view_distance", "VIEW DISTANCE", "How far you can see, as a share of what the level allows", 0.05f, Fmt::Percent);
    {
        Labels l; std::vector<int> v;
        for (const int a : kAnisoLevels) {
            if (a >= 2 && static_cast<float>(a) > ctx.maxAnisotropy) continue;
            l.push_back(a == 0 ? "OFF" : std::format("{}X", a)); v.push_back(a);
        }
        OptionRow& r = b.choiceOf("anisotropy", "TEXTURE FILTERING", "Keeps surface textures sharp at a slant, like floors and walls ahead of you", std::move(l), std::move(v));
        const bool supported = ctx.maxAnisotropy >= 2.0f;
        r.enabled = [supported](const Settings&) { return supported; };
    }
    b.header("POST-PROCESSING");
    b.slider("film_grain", "FILM GRAIN", "Strength of the animated noise over the picture", 0.05f, Fmt::Percent);
    b.slider("chromatic_aberration", "CHROMATIC ABERRATION", "Colour fringing at the edges, stronger when the camera shakes", 0.05f, Fmt::Percent);
    b.slider("vignette", "VIGNETTE", "Darkening of the screen corners", 0.05f, Fmt::Percent);
    b.toggle("speed_lines", "SPEED LINES", "The streaks at the screen edge when you move very fast");
    b.resetButtons();

    // ---- AUDIO ------------------------------------------------------------------------------------------------
    b.tab = Tab::Audio;
    b.header("VOLUME");
    b.slider("volume", "MASTER VOLUME", "Overall loudness of the game", 0.05f, Fmt::Percent);
    b.slider("music", "MUSIC VOLUME", "Loudness of the main menu music", 0.05f, Fmt::Percent);
    b.slider("sfx", "EFFECTS VOLUME", "Weapons, footsteps, impacts and vehicles", 0.05f, Fmt::Percent);
    b.slider("voice", "VOICE VOLUME", "Spoken dialogue: briefings and radio calls", 0.05f, Fmt::Percent);
    b.slider("ambience", "AMBIENCE VOLUME", "The background hum, wind and helicopter rotor beds", 0.05f, Fmt::Percent);
    b.header("MIXING");
    b.slider("dialogue_ducking", "DIALOGUE DUCKING", "How far music and ambience drop while someone speaks. 0 = not at all", 0.05f, Fmt::Percent);
    b.toggle("mute_unfocused", "MUTE WHEN UNFOCUSED", "Silence the game while its window is in the background");
    b.toggle("subtitles", "SUBTITLES", "Show the words of spoken cutscene dialogue");
    b.resetButtons();

    // ---- CONTROLS ---------------------------------------------------------------------------------------------
    b.tab = Tab::Controls;
    b.header("MOVEMENT");
    for (const Action a : {Action::Forward, Action::Back, Action::Left, Action::Right, Action::Sprint, Action::Crouch,
                           Action::CrouchAlt, Action::Jump})
        b.bind(a, kBindDesc);
    b.header("COMBAT");
    for (const Action a : {Action::FireRight, Action::FireLeft, Action::ReloadRight, Action::ReloadLeft, Action::LeftHandMod,
                           Action::Weapon1, Action::Weapon2, Action::Weapon3, Action::Weapon4, Action::Weapon5,
                           Action::WeaponNext, Action::WeaponPrev})
        b.bind(a, kBindDesc);
    b.header("OTHER");
    for (const Action a : {Action::Grab, Action::Respawn}) b.bind(a, kBindDesc);
    b.resetButtons();

    // ---- ACCESSIBILITY ----------------------------------------------------------------------------------------
    b.tab = Tab::Accessibility;
    b.header("SUBTITLES");
    b.toggle("subtitles", "SUBTITLES", "Show the words of spoken cutscene dialogue");
    OptionRow* r = &b.choice("subtitle_size", "SUBTITLE SIZE", "Size of the subtitle text", {"SMALL", "MEDIUM", "LARGE"});
    r->enabled = [](const Settings& s) { return s.subtitles; };
    r = &b.slider("subtitle_bg", "SUBTITLE BACKGROUND", "How dark the box behind the subtitles is", 0.05f, Fmt::Percent);
    r->enabled = [](const Settings& s) { return s.subtitles; };
    b.header("VISION");
    b.choice("color_blind", "COLOR-BLIND HUD", "Swaps the HUD's red and amber accents for colours that are easier to tell apart",
             {"OFF", "DEUTERANOPIA-SAFE", "TRITANOPIA-SAFE"});
    b.header("MOTION");
    b.toggle("reduce_flashing", "REDUCE FLASHING", "Limits muzzle flashes, damage flashes, the low-health pulse and flickering speed lines");
    b.resetButtons();

    return std::move(b.rows);
}

std::vector<std::size_t> rowsOfTab(const std::vector<OptionRow>& rows, Tab t) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].tab == t) out.push_back(i);
    return out;
}

bool rowEnabled(const OptionRow& r, const Settings& s) { return !r.enabled || r.enabled(s); }

float sliderValue(const OptionRow& r, const Settings& s) {
    return r.field ? static_cast<float>(r.field->get(s)) : r.lo;
}

float sliderNorm(const OptionRow& r, const Settings& s) {
    if (!(r.hi > r.lo)) return 0.0f;
    return std::clamp((sliderValue(r, s) - r.lo) / (r.hi - r.lo), 0.0f, 1.0f);
}

void setSlider(const OptionRow& r, Settings& s, float value) {
    if (!r.field || !std::isfinite(value)) return;
    const double lo = r.lo, step = r.step > 0.0f ? r.step : 0.01f;
    double v = std::clamp(static_cast<double>(value), static_cast<double>(r.lo), static_cast<double>(r.hi));
    v = lo + std::round((v - lo) / step) * step;
    v = std::clamp(std::round(v * 10000.0) / 10000.0, static_cast<double>(r.lo), static_cast<double>(r.hi));
    r.field->set(s, v);
    clampSettings(s);
}

void setSliderNorm(const OptionRow& r, Settings& s, float norm) {
    setSlider(r, s, r.lo + std::clamp(norm, 0.0f, 1.0f) * (r.hi - r.lo));
}

void stepSlider(const OptionRow& r, Settings& s, int dir) {
    setSlider(r, s, sliderValue(r, s) + static_cast<float>(dir) * r.step);
}

bool toggleValue(const OptionRow& r, const Settings& s) { return r.field && r.field->get(s) != 0.0; }

void setToggle(const OptionRow& r, Settings& s, bool on) {
    if (!r.field) return;
    r.field->set(s, on ? 1.0 : 0.0);
    clampSettings(s);
}

int choiceIndex(const OptionRow& r, const Settings& s) {
    if (r.getIndex) return std::clamp(r.getIndex(s), 0, std::max(static_cast<int>(r.labels.size()) - 1, 0));
    if (!r.field || r.values.empty()) return 0;
    const int v = static_cast<int>(std::lround(r.field->get(s)));
    int best = 0;
    for (std::size_t i = 0; i < r.values.size(); ++i)
        if (absDiff(r.values[i], v) < absDiff(r.values[static_cast<std::size_t>(best)], v)) best = static_cast<int>(i);
    return best;
}

void setChoice(const OptionRow& r, Settings& s, int index) {
    if (r.labels.empty()) return;
    index = std::clamp(index, 0, static_cast<int>(r.labels.size()) - 1);
    if (r.setIndex) r.setIndex(s, index);
    else if (r.field && static_cast<std::size_t>(index) < r.values.size()) r.field->set(s, r.values[static_cast<std::size_t>(index)]);
    clampSettings(s);
}

std::string valueText(const OptionRow& r, const Settings& s) {
    if (r.text) return r.text(s);
    switch (r.kind) {
        case RowKind::Slider: {
            const float v = sliderValue(r, s);
            switch (r.fmt) {
                case Fmt::Percent:  return std::format("{:.0f}%", v * 100.0f);
                case Fmt::Decimal1: return std::format("{:.1f}", v);
                case Fmt::Decimal2: return std::format("{:.2f}", v);
                case Fmt::Degrees:  return std::format("{:.0f} DEG", v);
                case Fmt::Int:      return std::format("{:.0f}", v);
            }
            return {};
        }
        case RowKind::Toggle: return toggleValue(r, s) ? "ON" : "OFF";
        case RowKind::Choice: return r.labels.empty() ? std::string{} : r.labels[static_cast<std::size_t>(choiceIndex(r, s))];
        default: return {};
    }
}

void resetRow(const OptionRow& r, Settings& s, const Settings& defaults) {
    for (const char* key : {r.key, r.key2}) {
        if (!key) continue;
        if (const FieldDesc* f = findField(key)) f->set(s, f->get(defaults));
    }
    clampSettings(s);
}

void resetTab(const std::vector<OptionRow>& rows, Tab t, Settings& s, const Settings& defaults) {
    if (t == Tab::Controls) s.keys = defaults.keys;
    for (const OptionRow& r : rows)
        if (r.tab == t && r.interactive() && r.kind != RowKind::Keybind) resetRow(r, s, defaults);
    clampSettings(s);
}

std::vector<std::string> wrapLines(std::string_view text, std::size_t maxChars) {
    std::vector<std::string> lines;
    if (maxChars == 0) return lines;
    std::string cur;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') ++i;
        std::size_t j = i;
        while (j < text.size() && text[j] != ' ') ++j;
        std::string word(text.substr(i, j - i));
        i = j;
        if (word.empty()) break;
        while (word.size() > maxChars) {   // a word longer than a line is cut
            if (!cur.empty()) { lines.push_back(cur); cur.clear(); }
            lines.push_back(word.substr(0, maxChars));
            word.erase(0, maxChars);
        }
        if (cur.empty()) cur = word;
        else if (cur.size() + 1 + word.size() <= maxChars) cur += " " + word;
        else { lines.push_back(cur); cur = word; }
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

float fitPx(std::string_view text, float px, float maxWidth, float aspect) {
    if (text.empty() || maxWidth <= 0.0f) return px;
    const float w = textWidth(text, px, aspect);
    return w <= maxWidth ? px : px * maxWidth / w;
}

TextBlock layoutDescription(std::string_view text, float aspect) {
    constexpr float kMaxPx = 0.0075f, kMinPx = 0.0048f;
    const float inner = 2.0f * layout::kRowX - 0.08f;
    TextBlock b;
    for (b.px = kMaxPx;; b.px *= 0.96f) {
        // Characters per line: the text is (6n - 1) font pixels wide.
        const std::size_t maxChars = static_cast<std::size_t>(std::max(8.0f, std::floor((inner * aspect / b.px + 1.0f) / 6.0f)));
        b.lines = wrapLines(text, maxChars);
        if (b.lines.size() <= 2 || b.px * 0.96f < kMinPx) break;
    }
    return b;
}

} // namespace carnage::ui
