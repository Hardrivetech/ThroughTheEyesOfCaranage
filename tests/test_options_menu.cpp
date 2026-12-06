#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "ui/Menu.hpp"
#include "ui/Options.hpp"
#include "ui/Text.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

using namespace carnage;
using namespace carnage::ui;
using Catch::Approx;

namespace {

constexpr float kAspect = 16.0f / 9.0f;
constexpr float kAspects[] = {4.0f / 3.0f, 16.0f / 10.0f, 16.0f / 9.0f, 21.0f / 9.0f};

struct TempIni {
    std::string path;
    explicit TempIni(const std::string& name) : path("carnage_test_menu_" + name + ".ini") { cleanup(); }
    ~TempIni() { cleanup(); }
    void cleanup() const {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::remove(path + ".tmp", ec);
    }
};

MenuInput idle(glm::vec2 cursor = {9.0f, 9.0f}) {
    MenuInput in;
    in.cursor = cursor;
    return in;
}
MenuInput pressKey(bool MenuInput::*field) {
    MenuInput in = idle();
    in.*field = true;
    return in;
}
MenuInput clickAt(glm::vec2 p) {
    MenuInput in = idle(p);
    in.clicked = true;
    in.held = true;
    return in;
}
MenuInput codePress(int code) {
    MenuInput in = idle();
    in.key = code;
    return in;
}
MenuInput escKey() {
    MenuInput in = idle();
    in.esc = true;
    in.key = key::Escape;
    return in;
}

MenuAction step(Menu& m, const MenuInput& in, float aspect = kAspect) { return m.update(in, aspect); }
void       press(Menu& m, bool MenuInput::*field, int times = 1) {
    for (int i = 0; i < times; ++i) (void)step(m, pressKey(field));
}

// A menu on its settings screen (reached from the main menu with the keyboard), saving to nowhere.
Menu openOptions(const std::string& savePath = "") {
    Menu m;
    m.setSavePath(savePath);
    (void)step(m, pressKey(&MenuInput::down));       // NEW GAME -> SETTINGS (CONTINUE and SELECT LEVEL are disabled)
    (void)step(m, pressKey(&MenuInput::confirm));
    REQUIRE(m.screen() == Screen::Options);
    return m;
}

std::vector<std::size_t> tabRows(const Menu& m) { return rowsOfTab(m.optionRows(), m.tab()); }
const OptionRow&         rowAt(const Menu& m, std::size_t pos) { return m.optionRows()[tabRows(m)[pos]]; }
const OptionRow&         focused(const Menu& m) { return rowAt(m, m.optionFocus()); }

// Moves the keyboard focus to the row with this label (on the current tab).
void focusOn(Menu& m, const std::string& label) {
    press(m, &MenuInput::home);
    for (int i = 0; i < 200 && focused(m).label != label; ++i) press(m, &MenuInput::down);
    REQUIRE(focused(m).label == label);
}

glm::vec2 rowCentre(const Menu& m, std::size_t pos, float x) {
    return {x, layout::rowCenterY(static_cast<int>(pos) - m.optionScroll())};
}

const OptionRow* findRow(const std::vector<OptionRow>& rows, Tab tab, const std::string& label) {
    for (const OptionRow& r : rows)
        if (r.tab == tab && r.label == label) return &r;
    return nullptr;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// The table
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Every saved setting has a row on the options screen, and every row edits a real setting", "[options][settings]") {
    const std::vector<OptionRow> rows = buildOptionRows({});
    std::set<std::string> reachable;
    for (const OptionRow& r : rows) {
        if (r.key) {
            INFO(r.label);
            CHECK(findField(r.key) != nullptr);
            CHECK(r.field == findField(r.key));
            reachable.insert(r.key);
        }
        if (r.key2) { CHECK(findField(r.key2) != nullptr); reachable.insert(r.key2); }
    }
    for (const FieldDesc& f : settingFields()) {
        INFO(f.key);
        CHECK(reachable.count(f.key) == 1);   // nothing is saved without a way to change it ...
    }
    for (const OptionRow& r : rows) {         // ... and no row is a UI-only placeholder
        if (r.kind == RowKind::Slider || r.kind == RowKind::Toggle) { INFO(r.label); CHECK(r.field != nullptr); }
        if (r.kind == RowKind::Choice) { INFO(r.label); CHECK((r.field != nullptr || (r.getIndex && r.setIndex))); }
    }
}

TEST_CASE("The options table is well formed", "[options]") {
    const std::vector<OptionRow> rows = buildOptionRows({});
    std::set<Tab> tabs;
    for (const OptionRow& r : rows) tabs.insert(r.tab);
    CHECK(tabs.size() == static_cast<std::size_t>(kTabCount));
    for (int t = 0; t < kTabCount; ++t) {
        const Tab tab = static_cast<Tab>(t);
        const auto idx = rowsOfTab(rows, tab);
        INFO(tabLabel(tab));
        REQUIRE(idx.size() > 4);
        CHECK(rows[idx.front()].kind == RowKind::Header);                     // every tab starts with a section header
        CHECK(rows[idx.back()].kind == RowKind::Button);                      // and ends with its reset buttons
        CHECK(rows[idx.back()].button == ButtonId::ResetAll);
        CHECK(rows[idx[idx.size() - 2]].button == ButtonId::ResetTab);
        for (const char c : std::string(tabLabel(tab))) CHECK(hasGlyph(c));
        std::size_t usable = 0;
        for (const std::size_t i : idx) usable += rows[i].interactive() ? 1 : 0;
        CHECK(usable >= 3);
    }
    // Every action has exactly one binding row.
    for (std::size_t a = 0; a < kActionCount; ++a) {
        int n = 0;
        for (const OptionRow& r : rows)
            if (r.kind == RowKind::Keybind && r.action == static_cast<Action>(a)) { ++n; CHECK(r.tab == Tab::Controls); }
        INFO(kActionInfo[a].ini);
        CHECK(n == 1);
    }
    // Text can be drawn, every row says what it does, sliders have a range and a step.
    for (const OptionRow& r : rows) {
        INFO(r.label);
        CHECK_FALSE(r.label.empty());
        for (const char c : r.label) CHECK(hasGlyph(c));
        if (r.kind == RowKind::Header) continue;
        CHECK_FALSE(r.desc.empty());
        for (const char c : r.desc) CHECK(hasGlyph(c));
        for (const std::string& l : r.labels) for (const char c : l) CHECK(hasGlyph(c));
        if (r.kind == RowKind::Slider) {
            REQUIRE(r.field != nullptr);
            CHECK(r.lo == Approx(static_cast<float>(r.field->lo)));           // the screen and the file agree on the range
            CHECK(r.hi == Approx(static_cast<float>(r.field->hi)));
            CHECK(r.step > 0.0f);
            CHECK(r.step <= (r.hi - r.lo) / 4.0f);
        }
        if (r.kind == RowKind::Choice) {
            CHECK(r.labels.size() >= 2);
            if (!r.getIndex) CHECK(r.values.size() == r.labels.size());
        }
    }
}

TEST_CASE("Every slider, toggle and choice really edits its setting, and reset puts it back", "[options][settings]") {
    const std::vector<OptionRow> rows = buildOptionRows({});
    const Settings def;
    for (const OptionRow& r : rows) {
        INFO(r.label);
        Settings s;
        switch (r.kind) {
            case RowKind::Slider: {
                setSlider(r, s, r.lo);
                CHECK(sliderValue(r, s) == Approx(r.lo).margin(1e-4));
                CHECK(sliderNorm(r, s) == Approx(0.0f).margin(1e-4));
                setSlider(r, s, r.hi);
                CHECK(sliderValue(r, s) == Approx(r.hi).margin(1e-4));
                CHECK(sliderNorm(r, s) == Approx(1.0f).margin(1e-4));
                setSlider(r, s, 1e9f);                                       // clamped, not rejected
                CHECK(sliderValue(r, s) == Approx(r.hi).margin(1e-4));
                setSlider(r, s, std::nanf(""));                              // ignored
                CHECK(sliderValue(r, s) == Approx(r.hi).margin(1e-4));
                setSlider(r, s, r.lo);
                stepSlider(r, s, +1);
                CHECK(sliderValue(r, s) == Approx(r.lo + r.step).margin(1e-4));
                stepSlider(r, s, -1);
                stepSlider(r, s, -1);                                        // does not go below the minimum
                CHECK(sliderValue(r, s) == Approx(r.lo).margin(1e-4));
                setSliderNorm(r, s, 0.5f);
                CHECK(sliderValue(r, s) == Approx(r.lo + 0.5f * (r.hi - r.lo)).margin(r.step));
                CHECK_FALSE(valueText(r, s).empty());
                resetRow(r, s, def);
                CHECK(sliderValue(r, s) == Approx(sliderValue(r, def)).margin(1e-6));
                break;
            }
            case RowKind::Toggle: {
                const bool before = toggleValue(r, s);
                setToggle(r, s, !before);
                CHECK(toggleValue(r, s) == !before);
                CHECK(valueText(r, s) == (!before ? "ON" : "OFF"));
                resetRow(r, s, def);
                CHECK(toggleValue(r, s) == toggleValue(r, def));
                break;
            }
            case RowKind::Choice: {
                if (r.getIndex) break;                                       // the preset and resolution rows are tested below
                for (std::size_t i = 0; i < r.labels.size(); ++i) {
                    setChoice(r, s, static_cast<int>(i));
                    CHECK(choiceIndex(r, s) == static_cast<int>(i));
                    CHECK(valueText(r, s) == r.labels[i]);
                    CHECK(static_cast<int>(std::lround(r.field->get(s))) == r.values[i]);
                }
                setChoice(r, s, 99);                                         // out of range: the last choice
                CHECK(choiceIndex(r, s) == static_cast<int>(r.labels.size()) - 1);
                setChoice(r, s, -5);
                CHECK(choiceIndex(r, s) == 0);
                resetRow(r, s, def);
                CHECK(r.field->get(s) == r.field->get(def));
                break;
            }
            default: break;
        }
    }
}

TEST_CASE("The choices offered follow what the GPU supports", "[options][video]") {
    OptionsContext limited;
    limited.maxSamples = 4;
    limited.maxTextureSize = 4096;
    limited.maxAnisotropy = 8.0f;
    const auto rows = buildOptionRows(limited);
    const OptionRow* msaa = findRow(rows, Tab::Graphics, "ANTI-ALIASING");
    const OptionRow* shadows = findRow(rows, Tab::Graphics, "SHADOW QUALITY");
    const OptionRow* aniso = findRow(rows, Tab::Graphics, "TEXTURE FILTERING");
    REQUIRE((msaa && shadows && aniso));
    CHECK(msaa->labels == std::vector<std::string>{"OFF", "2X", "4X"});
    CHECK(std::count(shadows->labels.begin(), shadows->labels.end(), "ULTRA (8192)") == 0);
    CHECK(std::count(shadows->labels.begin(), shadows->labels.end(), "HIGH (4096)") == 1);
    CHECK(aniso->labels == std::vector<std::string>{"OFF", "4X", "8X"});
    CHECK(rowEnabled(*aniso, Settings{}));

    OptionsContext none;
    none.maxSamples = 0;
    none.maxTextureSize = 1024;
    none.maxAnisotropy = 0.0f;
    const auto bare = buildOptionRows(none);
    CHECK(findRow(bare, Tab::Graphics, "ANTI-ALIASING")->labels == std::vector<std::string>{"OFF"});
    CHECK(findRow(bare, Tab::Graphics, "SHADOW QUALITY")->labels.size() == 2);   // OFF and LOW (1024): the bigger sizes are not offered
    CHECK(findRow(bare, Tab::Graphics, "TEXTURE FILTERING")->labels == std::vector<std::string>{"OFF"});
    CHECK_FALSE(rowEnabled(*findRow(bare, Tab::Graphics, "TEXTURE FILTERING"), Settings{}));

    // A setting beyond what this GPU offers (a file from another machine) still shows the nearest choice.
    Settings s;
    s.video.msaa = 8;
    CHECK(choiceIndex(*msaa, s) == 2);
}

TEST_CASE("The graphics preset row sets the quality fields and shows CUSTOM after any change", "[options][video][preset]") {
    const auto rows = buildOptionRows({});
    const OptionRow* preset = findRow(rows, Tab::Graphics, "GRAPHICS PRESET");
    const OptionRow* scale = findRow(rows, Tab::Graphics, "RENDER SCALE");
    const OptionRow* msaa = findRow(rows, Tab::Graphics, "ANTI-ALIASING");
    REQUIRE((preset && scale && msaa));
    Settings s;
    CHECK(valueText(*preset, s) == "HIGH");
    for (int i = 0; i < 4; ++i) {
        setChoice(*preset, s, i);
        CHECK(choiceIndex(*preset, s) == i);
        CHECK(s.video == withPreset(Settings{}.video, static_cast<GraphicsPreset>(i)));
    }
    setChoice(*preset, s, 0);                                        // LOW
    CHECK(valueText(*preset, s) == "LOW");
    CHECK(s.video.msaa == 0);
    stepSlider(*scale, s, +1);                                       // nudge one field
    CHECK(valueText(*preset, s) == "CUSTOM");
    setChoice(*preset, s, 4);                                        // choosing CUSTOM changes nothing
    const VideoSettings kept = s.video;
    CHECK(s.video == kept);
    CHECK(valueText(*preset, s) == "CUSTOM");
    setChoice(*msaa, s, 2);
    CHECK(valueText(*preset, s) == "CUSTOM");
    setChoice(*preset, s, 2);                                        // HIGH again
    CHECK(valueText(*preset, s) == "HIGH");
    // The preset leaves display and taste settings alone.
    s.video.vsync = true; s.video.fpsLimit = 60; s.video.grain = 0.2f;
    setChoice(*preset, s, 3);
    CHECK(s.video.vsync);
    CHECK(s.video.fpsLimit == 60);
    CHECK(s.video.grain == Approx(0.2f));
}

TEST_CASE("Rows are disabled when their setting does not apply", "[options]") {
    const auto rows = buildOptionRows({});
    const OptionRow* res = findRow(rows, Tab::Video, "RESOLUTION");
    const OptionRow* size = findRow(rows, Tab::Gameplay, "CROSSHAIR SIZE");
    const OptionRow* sub = findRow(rows, Tab::Accessibility, "SUBTITLE SIZE");
    REQUIRE((res && size && sub));
    Settings s;
    CHECK_FALSE(rowEnabled(*res, s));                                // borderless uses the whole screen
    CHECK(valueText(*res, s) == "NATIVE");
    s.video.displayMode = DisplayMode::Windowed;
    CHECK(rowEnabled(*res, s));
    CHECK(valueText(*res, s) == "1920 X 1080");
    s.video.displayMode = DisplayMode::Fullscreen;
    CHECK(rowEnabled(*res, s));
    CHECK(rowEnabled(*size, s));
    s.crosshair = CrosshairStyle::Off;
    CHECK_FALSE(rowEnabled(*size, s));
    CHECK(rowEnabled(*sub, s));
    s.subtitles = false;
    CHECK_FALSE(rowEnabled(*sub, s));
}

TEST_CASE("The resolution row picks from the monitor's list", "[options][video][display]") {
    OptionsContext ctx;
    ctx.resolutions = {{1280, 720}, {1920, 1080}, {2560, 1440}};
    const auto rows = buildOptionRows(ctx);
    const OptionRow* res = findRow(rows, Tab::Video, "RESOLUTION");
    REQUIRE(res != nullptr);
    CHECK(res->labels == std::vector<std::string>{"1280 X 720", "1920 X 1080", "2560 X 1440"});
    Settings s;
    s.video.displayMode = DisplayMode::Windowed;
    CHECK(choiceIndex(*res, s) == 1);
    setChoice(*res, s, 2);
    CHECK(s.video.width == 2560);
    CHECK(s.video.height == 1440);
    setChoice(*res, s, 0);
    CHECK(s.video.width == 1280);
    s.video.width = 1234; s.video.height = 777;                       // a size that is not in the list: nearest shown, real one printed
    CHECK(valueText(*res, s) == "1234 X 777");
    CHECK(choiceIndex(*res, s) == 0);
}

TEST_CASE("Resetting a tab resets only that tab", "[options][settings]") {
    const auto rows = buildOptionRows({});
    Settings s;
    s.sensitivity = 2.5f; s.hudScale = 1.4f; s.volume = 0.1f; s.video.vsync = true; s.fov = 100.0f; s.subtitles = false;
    REQUIRE(s.keys.rebind(Action::Jump, 'K'));
    resetTab(rows, Tab::Gameplay, s, Settings{});
    CHECK(s.sensitivity == Approx(1.0f));
    CHECK(s.hudScale == Approx(1.0f));
    CHECK(s.volume == Approx(0.1f));                                  // another tab
    CHECK(s.video.vsync);
    CHECK(s.keys.key(Action::Jump) == 'K');
    resetTab(rows, Tab::Controls, s, Settings{});
    CHECK(s.keys == InputMap{});
    CHECK(s.volume == Approx(0.1f));
    resetTab(rows, Tab::Audio, s, Settings{});
    CHECK(s.volume == Approx(Settings{}.volume));
    CHECK(s.subtitles);                                               // the subtitles toggle is on the Audio tab too, so it went back with it
    s.subtitles = false;
    resetTab(rows, Tab::Accessibility, s, Settings{});
    CHECK(s.subtitles);
    CHECK(s.fov == Approx(100.0f));
    resetTab(rows, Tab::Video, s, Settings{});
    CHECK(s.fov == Approx(90.0f));
    CHECK_FALSE(s.video.vsync);
}

TEST_CASE("Description wrapping", "[options]") {
    CHECK(wrapLines("ONE TWO THREE", 7) == std::vector<std::string>{"ONE TWO", "THREE"});
    CHECK(wrapLines("ONE TWO THREE", 100) == std::vector<std::string>{"ONE TWO THREE"});
    CHECK(wrapLines("  SPACED   OUT  ", 20) == std::vector<std::string>{"SPACED OUT"});
    CHECK(wrapLines("ABCDEFGHIJ", 4) == std::vector<std::string>{"ABCD", "EFGH", "IJ"});
    CHECK(wrapLines("", 10).empty());
    CHECK(wrapLines("ANYTHING", 0).empty());
    CHECK(fitPx("HELLO", 0.01f, 10.0f, 1.0f) == Approx(0.01f));
    const float fitted = fitPx("A LONG LABEL", 0.01f, 0.2f, 1.78f);
    CHECK(fitted < 0.01f);
    CHECK(textWidth("A LONG LABEL", fitted, 1.78f) <= 0.2f + 1e-5f);
}

// ---------------------------------------------------------------------------------------------------------------
// The screen: keyboard, scrolling, mouse
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Up and Down move through the settings and keep the focused row on screen", "[options][menu]") {
    Menu m = openOptions();
    const int visible = layout::visibleRows();
    REQUIRE(m.tabRowCount() > static_cast<std::size_t>(visible));      // Gameplay needs scrolling
    CHECK(focused(m).label == "MOUSE SENSITIVITY X");                  // the first setting, under its header
    CHECK(m.optionScroll() == 0);

    std::size_t last = m.optionFocus();
    for (std::size_t i = 0; i < m.tabRowCount() + 5; ++i) {
        press(m, &MenuInput::down);
        CHECK(m.optionFocus() >= last);
        CHECK(focused(m).interactive());                                // headers are skipped
        CHECK(static_cast<int>(m.optionFocus()) >= m.optionScroll());
        CHECK(static_cast<int>(m.optionFocus()) < m.optionScroll() + visible);
        last = m.optionFocus();
    }
    CHECK(focused(m).button == ButtonId::ResetAll);                    // stops at the last row
    CHECK(m.optionScroll() == static_cast<int>(m.tabRowCount()) - visible);

    for (std::size_t i = 0; i < m.tabRowCount() + 5; ++i) {
        press(m, &MenuInput::up);
        CHECK(static_cast<int>(m.optionFocus()) >= m.optionScroll());
        CHECK(static_cast<int>(m.optionFocus()) < m.optionScroll() + visible);
    }
    CHECK(focused(m).label == "MOUSE SENSITIVITY X");
    CHECK(m.optionScroll() == 0);                                      // the section header scrolls back into view
}

TEST_CASE("Home, End, Page Up and Page Down jump", "[options][menu]") {
    Menu m = openOptions();
    const int visible = layout::visibleRows();
    press(m, &MenuInput::end);
    CHECK(focused(m).button == ButtonId::ResetAll);
    press(m, &MenuInput::home);
    CHECK(focused(m).label == "MOUSE SENSITIVITY X");
    CHECK(m.optionScroll() == 0);
    press(m, &MenuInput::pageDown);
    CHECK(static_cast<int>(m.optionFocus()) >= visible - 3);
    CHECK(focused(m).interactive());
    const std::size_t afterOne = m.optionFocus();
    press(m, &MenuInput::pageDown, 10);
    CHECK(focused(m).button == ButtonId::ResetAll);                    // clamps at the end
    press(m, &MenuInput::pageUp);
    CHECK(m.optionFocus() < m.tabRowCount() - 1);
    press(m, &MenuInput::pageUp, 10);
    CHECK(focused(m).label == "MOUSE SENSITIVITY X");
    CHECK(afterOne > 3);
}

TEST_CASE("The mouse wheel scrolls the rows and clamps at both ends", "[options][menu]") {
    Menu m = openOptions();
    const int maxScroll = static_cast<int>(m.tabRowCount()) - layout::visibleRows();
    REQUIRE(maxScroll > 0);
    MenuInput down = idle({0.2f, 0.0f});
    down.scroll = -1.0f;                                               // one notch down
    (void)step(m, down);
    CHECK(m.optionScroll() == 2);
    down.scroll = -100.0f;
    (void)step(m, down);
    CHECK(m.optionScroll() == maxScroll);
    MenuInput up = idle({0.2f, 0.0f});
    up.scroll = 1.0f;
    (void)step(m, up);
    CHECK(m.optionScroll() == maxScroll - 2);
    up.scroll = 100.0f;
    (void)step(m, up);
    CHECK(m.optionScroll() == 0);
    // A short tab does not scroll at all.
    m.setTab(Tab::Video);
    down.scroll = -3.0f;
    (void)step(m, down);
    CHECK(m.optionScroll() == std::max(0, static_cast<int>(m.tabRowCount()) - layout::visibleRows()));
}

TEST_CASE("The scrollbar can be clicked and dragged", "[options][menu]") {
    Menu m = openOptions();
    const int maxScroll = static_cast<int>(m.tabRowCount()) - layout::visibleRows();
    const float x = (layout::kScrollX0 + layout::kScrollX1) * 0.5f;
    (void)step(m, clickAt({x, layout::kViewBottom + 0.01f}));          // the bottom of the track
    CHECK(m.optionScroll() == maxScroll);
    MenuInput drag = idle({x, layout::kViewTop - 0.01f});
    drag.held = true;
    (void)step(m, drag);                                               // still dragging, now at the top
    CHECK(m.optionScroll() == 0);
    (void)step(m, idle({x, 0.0f}));                                    // released
    drag.cursor = {x, layout::kViewBottom};
    (void)step(m, drag);
    CHECK(m.optionScroll() == 0);                                      // a plain held button without a press does not grab it
}

TEST_CASE("Left and Right change the focused setting, Enter toggles", "[options][menu]") {
    Menu m = openOptions();
    Settings& s = m.settings();
    REQUIRE(focused(m).label == "MOUSE SENSITIVITY X");
    press(m, &MenuInput::right);
    CHECK(s.sensitivity == Approx(1.05f).margin(1e-4));
    press(m, &MenuInput::right, 3);
    CHECK(s.sensitivity == Approx(1.20f).margin(1e-4));
    press(m, &MenuInput::left, 2);
    CHECK(s.sensitivity == Approx(1.10f).margin(1e-4));
    press(m, &MenuInput::right, 200);
    CHECK(s.sensitivity == Approx(3.0f));                              // clamped
    press(m, &MenuInput::left, 500);
    CHECK(s.sensitivity == Approx(0.2f).margin(1e-4));

    focusOn(m, "INVERT Y AXIS");
    CHECK_FALSE(s.invertY);
    press(m, &MenuInput::confirm);
    CHECK(s.invertY);
    CHECK(m.soundClick());
    press(m, &MenuInput::right);
    CHECK_FALSE(s.invertY);
    press(m, &MenuInput::left);
    CHECK(s.invertY);

    focusOn(m, "SPRINT MODE");
    CHECK(s.sprintMode == ToggleMode::Hold);
    press(m, &MenuInput::right);
    CHECK(s.sprintMode == ToggleMode::Toggle);
    press(m, &MenuInput::right);                                       // clamped at the last choice
    CHECK(s.sprintMode == ToggleMode::Toggle);
    press(m, &MenuInput::left);
    CHECK(s.sprintMode == ToggleMode::Hold);
    press(m, &MenuInput::confirm);                                     // Enter cycles round
    CHECK(s.sprintMode == ToggleMode::Toggle);
    press(m, &MenuInput::confirm);
    CHECK(s.sprintMode == ToggleMode::Hold);
    CHECK(m.dirty());
}

TEST_CASE("Tab and Shift+Tab, or E and Q, switch tabs and wrap round", "[options][menu]") {
    Menu m = openOptions();
    CHECK(m.tab() == Tab::Gameplay);
    press(m, &MenuInput::tabNext);
    CHECK(m.tab() == Tab::Video);
    press(m, &MenuInput::tabNext, 4);
    CHECK(m.tab() == Tab::Accessibility);
    press(m, &MenuInput::tabNext);
    CHECK(m.tab() == Tab::Gameplay);                                   // wraps
    press(m, &MenuInput::tabPrev);
    CHECK(m.tab() == Tab::Accessibility);
    press(m, &MenuInput::tabPrev, 5);
    CHECK(m.tab() == Tab::Gameplay);
    // Switching starts the new tab at the top with its first setting focused.
    press(m, &MenuInput::end);
    REQUIRE(m.optionScroll() > 0);
    press(m, &MenuInput::tabNext);
    CHECK(m.optionScroll() == 0);
    CHECK(focused(m).interactive());
    CHECK(m.optionFocus() == 1);
    // Clicking a tab button works too.
    const float cell = 2.0f * layout::kPanelX / static_cast<float>(kTabCount);
    (void)step(m, clickAt({-layout::kPanelX + cell * 4.5f, layout::kTabY}));
    CHECK(m.tab() == Tab::Controls);
}

TEST_CASE("Mouse clicks change the settings under them", "[options][menu]") {
    Menu m = openOptions();
    Settings& s = m.settings();
    focusOn(m, "INVERT Y AXIS");
    const std::size_t pos = m.optionFocus();
    (void)step(m, clickAt(rowCentre(m, pos, 0.3f)));
    CHECK(s.invertY);
    (void)step(m, idle());
    (void)step(m, clickAt(rowCentre(m, pos, -0.5f)));                  // anywhere on a toggle's row
    CHECK_FALSE(s.invertY);
    (void)step(m, idle());

    // A slider: click on the track sets it in proportion, dragging follows the cursor.
    press(m, &MenuInput::home);
    const std::size_t sens = m.optionFocus();
    const float mid = (layout::kTrackX0 + layout::kTrackX1) * 0.5f;
    (void)step(m, clickAt(rowCentre(m, sens, mid)));
    CHECK(s.sensitivity == Approx(1.6f).margin(0.03));                 // the middle of 0.2 .. 3.0
    MenuInput drag = idle(rowCentre(m, sens, layout::kTrackX1));
    drag.held = true;
    (void)step(m, drag);
    CHECK(s.sensitivity == Approx(3.0f));
    drag.cursor.x = layout::kTrackX0 - 0.5f;                           // dragging past the end clamps
    (void)step(m, drag);
    CHECK(s.sensitivity == Approx(0.2f).margin(1e-4));
    (void)step(m, idle());                                             // let go: the value stays
    (void)step(m, idle(rowCentre(m, sens, layout::kTrackX1)));
    CHECK(s.sensitivity == Approx(0.2f).margin(1e-4));

    // A choice: the right arrow goes forward, the left arrow back, the middle cycles.
    focusOn(m, "CROSSHAIR");
    const std::size_t cross = m.optionFocus();
    (void)step(m, clickAt(rowCentre(m, cross, layout::kCtlX1 - 0.02f)));
    CHECK(s.crosshair == CrosshairStyle::Dot);
    (void)step(m, idle());
    (void)step(m, clickAt(rowCentre(m, cross, layout::kCtlX0 + 0.02f)));
    CHECK(s.crosshair == CrosshairStyle::Cross);
    (void)step(m, idle());
    (void)step(m, clickAt(rowCentre(m, cross, 0.4f)));
    CHECK(s.crosshair == CrosshairStyle::Dot);
}

TEST_CASE("A disabled setting ignores the keyboard and the mouse", "[options][menu]") {
    Menu m = openOptions();
    m.setTab(Tab::Video);
    Settings& s = m.settings();
    REQUIRE(s.video.displayMode == DisplayMode::Borderless);
    const auto idx = tabRows(m);
    std::size_t resPos = 0;
    for (std::size_t i = 0; i < idx.size(); ++i) if (m.optionRows()[idx[i]].label == "RESOLUTION") resPos = i;
    REQUIRE(resPos > 0);
    const int w = s.video.width;
    (void)step(m, clickAt(rowCentre(m, resPos, 0.4f)));
    CHECK(s.video.width == w);
    // Keyboard focus skips it.
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::down);
    CHECK(focused(m).label == "VSYNC");
}

TEST_CASE("Changes are saved when leaving the screen, atomically, and not when nothing changed", "[options][menu][settings]") {
    TempIni ini("save");
    {
        Menu m = openOptions(ini.path);
        press(m, &MenuInput::right, 4);
        CHECK(m.dirty());
        (void)step(m, escKey());
        CHECK(m.screen() == Screen::Main);
        CHECK_FALSE(m.dirty());
    }
    REQUIRE(std::filesystem::exists(ini.path));
    CHECK_FALSE(std::filesystem::exists(ini.path + ".tmp"));
    Settings loaded;
    REQUIRE(loadSettings(loaded, ini.path.c_str()));
    CHECK(loaded.sensitivity == Approx(1.2f).margin(1e-4));

    TempIni untouched("untouched");
    Menu m = openOptions(untouched.path);
    (void)step(m, escKey());
    CHECK_FALSE(std::filesystem::exists(untouched.path));
}

// ---------------------------------------------------------------------------------------------------------------
// Rebinding
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Rebinding with the keyboard", "[options][menu][input]") {
    Menu m = openOptions();
    m.setTab(Tab::Controls);
    Settings& s = m.settings();
    focusOn(m, "MOVE FORWARD");
    press(m, &MenuInput::confirm);
    REQUIRE(m.capturing());
    (void)step(m, codePress('Z'));
    CHECK_FALSE(m.capturing());
    CHECK(s.keys.key(Action::Forward) == 'Z');
    CHECK(m.screen() == Screen::Options);
    CHECK(m.dirty());
    CHECK(m.optionNotice().empty());                                   // nothing swapped, nothing to say

    // A key that another action has: they swap, and the screen says so.
    press(m, &MenuInput::confirm);
    (void)step(m, codePress('S'));
    CHECK(s.keys.key(Action::Forward) == 'S');
    CHECK(s.keys.key(Action::Back) == 'Z');
    CHECK(m.optionNotice().find("MOVE BACK") != std::string::npos);
    CHECK(m.optionNotice().find("SWAPPED") != std::string::npos);
    CHECK(s.keys.valid());
}

TEST_CASE("ESC while capturing cancels the capture and does not leave the screen", "[options][menu][input]") {
    Menu m = openOptions();
    m.setTab(Tab::Controls);
    focusOn(m, "JUMP / VAULT");
    press(m, &MenuInput::confirm);
    REQUIRE(m.capturing());
    (void)step(m, escKey());
    CHECK_FALSE(m.capturing());
    CHECK(m.screen() == Screen::Options);
    CHECK(m.settings().keys == InputMap{});
    (void)step(m, escKey());                                           // now ESC leaves
    CHECK(m.screen() == Screen::Main);
    // While capturing, navigation keys are the answer, not navigation.
    Menu n = openOptions();
    n.setTab(Tab::Controls);
    focusOn(n, "JUMP / VAULT");
    press(n, &MenuInput::confirm);
    const std::size_t focus = n.optionFocus();
    (void)step(n, codePress(key::Down));
    CHECK(n.settings().keys.key(Action::Jump) == key::Down);
    CHECK(n.optionFocus() == focus);
    CHECK(n.tab() == Tab::Controls);
}

TEST_CASE("Mouse buttons and the wheel can be bound, and conflicts are handled the same way", "[options][menu][input]") {
    Menu m = openOptions();
    m.setTab(Tab::Controls);
    Settings& s = m.settings();
    focusOn(m, "JUMP / VAULT");
    press(m, &MenuInput::confirm);
    (void)step(m, codePress(key::MouseBase + 3));                      // a side button
    CHECK(s.keys.key(Action::Jump) == key::MouseBase + 3);

    focusOn(m, "NEXT WEAPON");
    press(m, &MenuInput::confirm);
    (void)step(m, codePress(key::WheelUp));                            // previous weapon's wheel direction: swap
    CHECK(s.keys.key(Action::WeaponNext) == key::WheelUp);
    CHECK(s.keys.key(Action::WeaponPrev) == key::WheelDown);
    CHECK(m.optionNotice().find("PREVIOUS WEAPON") != std::string::npos);

    focusOn(m, "FIRE RIGHT HAND");
    press(m, &MenuInput::confirm);
    (void)step(m, codePress('E'));                                     // a key onto a mouse action: swaps with GRAB
    CHECK(s.keys.key(Action::FireRight) == 'E');
    CHECK(s.keys.key(Action::Grab) == key::MouseLeft);
    CHECK(s.keys.valid());
}

TEST_CASE("Secondary bindings: Right selects the second column, Delete or the X clears it", "[options][menu][input]") {
    Menu m = openOptions();
    m.setTab(Tab::Controls);
    Settings& s = m.settings();
    focusOn(m, "SPRINT");
    press(m, &MenuInput::right);
    press(m, &MenuInput::confirm);
    REQUIRE(m.capturing());
    (void)step(m, codePress('X'));
    CHECK(s.keys.key(Action::Sprint) == key::LeftShift);               // the primary is untouched
    CHECK(s.keys.secondary(Action::Sprint) == 'X');
    press(m, &MenuInput::del);
    CHECK(s.keys.secondary(Action::Sprint) == 0);
    CHECK(m.optionNotice().find("CLEARED") != std::string::npos);

    // Binding a key that is the only binding of another action is refused, with an explanation.
    press(m, &MenuInput::confirm);
    (void)step(m, codePress('W'));
    CHECK(s.keys.secondary(Action::Sprint) == 0);
    CHECK(s.keys.key(Action::Forward) == 'W');
    CHECK(m.optionNotice().find("ONLY BINDING") != std::string::npos);

    // With the mouse: click the second cell, then the X.
    const std::size_t pos = m.optionFocus();
    (void)step(m, clickAt(rowCentre(m, pos, (layout::kBind2X0 + layout::kBind2X1) * 0.5f)));
    REQUIRE(m.capturing());
    (void)step(m, codePress(key::MouseBase + 4));
    CHECK(s.keys.secondary(Action::Sprint) == key::MouseBase + 4);
    (void)step(m, idle());
    (void)step(m, clickAt(rowCentre(m, pos, (layout::kClearX0 + layout::kClearX1) * 0.5f)));
    CHECK(s.keys.secondary(Action::Sprint) == 0);
    // A key taken from another action's secondary just empties that one.
    focusOn(m, "CROUCH / SLIDE");
    press(m, &MenuInput::right);
    press(m, &MenuInput::confirm);
    (void)step(m, codePress('V'));
    focusOn(m, "SPRINT");
    press(m, &MenuInput::right);
    press(m, &MenuInput::confirm);
    (void)step(m, codePress('V'));
    CHECK(s.keys.secondary(Action::Sprint) == 'V');
    CHECK(s.keys.secondary(Action::Crouch) == 0);
    CHECK(m.optionNotice().find("TAKEN FROM") != std::string::npos);
    CHECK(s.keys.valid());
}

TEST_CASE("Clicking a primary binding cell starts a capture", "[options][menu][input]") {
    Menu m = openOptions();
    m.setTab(Tab::Controls);
    focusOn(m, "MOVE LEFT");
    const std::size_t pos = m.optionFocus();
    (void)step(m, clickAt(rowCentre(m, pos, (layout::kBindX0 + layout::kBindX1) * 0.5f)));
    REQUIRE(m.capturing());
    MenuInput click = idle();
    click.clicked = true;
    click.key = key::MouseLeft;                                        // the click is itself a binding while capturing
    click.cursor = rowCentre(m, pos, 0.1f);
    (void)step(m, click);
    CHECK_FALSE(m.capturing());
    CHECK(m.settings().keys.key(Action::Left) == key::MouseLeft);
    CHECK(m.settings().keys.key(Action::FireRight) == 'A');            // swapped
}

// ---------------------------------------------------------------------------------------------------------------
// Dialogs: confirming display changes, resetting
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("A display change must be confirmed or it reverts after ten seconds", "[options][menu][display][revert]") {
    TempIni ini("revert");
    Menu m = openOptions(ini.path);
    m.setTab(Tab::Video);
    Settings& s = m.settings();
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::right);                                       // BORDERLESS -> FULLSCREEN
    REQUIRE(m.modal() == Modal::VideoConfirm);
    CHECK(s.video.displayMode == DisplayMode::Fullscreen);             // applied at once, so the player can see it
    CHECK(m.displayConfirm().pending());
    CHECK(m.displayConfirm().previous().displayMode == DisplayMode::Borderless);

    // Time passes with no input: still waiting, then it puts the old mode back.
    for (int i = 0; i < 598; ++i) (void)step(m, idle());
    CHECK(m.modal() == Modal::VideoConfirm);
    CHECK(s.video.displayMode == DisplayMode::Fullscreen);
    CHECK(m.displayConfirm().wholeSecondsLeft() <= 1);
    for (int i = 0; i < 3; ++i) (void)step(m, idle());
    CHECK(m.modal() == Modal::None);
    CHECK(s.video.displayMode == DisplayMode::Borderless);
    CHECK_FALSE(m.displayConfirm().pending());
    CHECK(m.optionNotice().find("REVERTED") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(ini.path));                    // the reverted mode was never saved
}

TEST_CASE("ESC or REVERT puts the old display settings back at once; KEEP keeps and saves them", "[options][menu][display][revert]") {
    SECTION("ESC") {
        Menu m = openOptions();
        m.setTab(Tab::Video);
        focusOn(m, "DISPLAY MODE");
        press(m, &MenuInput::left);                                    // -> WINDOWED
        REQUIRE(m.modal() == Modal::VideoConfirm);
        (void)step(m, escKey());
        CHECK(m.modal() == Modal::None);
        CHECK(m.settings().video.displayMode == DisplayMode::Borderless);
        CHECK(m.screen() == Screen::Options);                          // ESC answered the dialog, it did not leave the screen
    }
    SECTION("Enter on the default button keeps it") {
        TempIni ini("keep");
        Menu m = openOptions(ini.path);
        m.setTab(Tab::Video);
        focusOn(m, "DISPLAY MODE");
        press(m, &MenuInput::left);
        REQUIRE(m.modal() == Modal::VideoConfirm);
        press(m, &MenuInput::confirm);
        CHECK(m.modal() == Modal::None);
        CHECK(m.settings().video.displayMode == DisplayMode::Windowed);
        Settings loaded;
        REQUIRE(loadSettings(loaded, ini.path.c_str()));               // saved as soon as it is confirmed
        CHECK(loaded.video.displayMode == DisplayMode::Windowed);
    }
    SECTION("the second button reverts") {
        Menu m = openOptions();
        m.setTab(Tab::Video);
        focusOn(m, "DISPLAY MODE");
        press(m, &MenuInput::left);
        press(m, &MenuInput::right);                                   // move to REVERT
        press(m, &MenuInput::confirm);
        CHECK(m.settings().video.displayMode == DisplayMode::Borderless);
    }
    SECTION("clicking the buttons") {
        Menu m = openOptions();
        m.setTab(Tab::Video);
        focusOn(m, "DISPLAY MODE");
        press(m, &MenuInput::left);
        (void)step(m, clickAt({-0.30f, -0.16f}));                      // KEEP
        CHECK(m.settings().video.displayMode == DisplayMode::Windowed);
        press(m, &MenuInput::right);                                   // WINDOWED -> BORDERLESS: another change, another dialog
        REQUIRE(m.modal() == Modal::VideoConfirm);
        (void)step(m, clickAt({0.30f, -0.16f}));                       // REVERT
        CHECK(m.settings().video.displayMode == DisplayMode::Windowed);
    }
}

TEST_CASE("The key press that opens the display dialog does not also answer it", "[options][menu][display][revert]") {
    Menu m = openOptions();
    m.setTab(Tab::Video);
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::confirm);                                     // Enter cycles the mode -> dialog opens on this very tick
    CHECK(m.modal() == Modal::VideoConfirm);
    CHECK(m.settings().video.displayMode != DisplayMode::Borderless);
}

TEST_CASE("While a dialog is open nothing behind it reacts", "[options][menu][display][revert]") {
    Menu m = openOptions();
    m.setTab(Tab::Video);
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::right);
    REQUIRE(m.modal() == Modal::VideoConfirm);
    const Settings before = m.settings();
    const std::size_t focus = m.optionFocus();
    press(m, &MenuInput::down);
    press(m, &MenuInput::tabNext);
    (void)step(m, clickAt(rowCentre(m, 3, 0.3f)));
    CHECK(m.settings().video.displayMode == before.video.displayMode);
    CHECK(m.optionFocus() == focus);
    CHECK(m.tab() == Tab::Video);
    CHECK(m.modal() == Modal::VideoConfirm);
}

TEST_CASE("Only display mode and window size ask for confirmation", "[options][menu][display]") {
    Menu m = openOptions();
    m.setTab(Tab::Video);
    focusOn(m, "VSYNC");
    press(m, &MenuInput::confirm);
    CHECK(m.modal() == Modal::None);
    CHECK(m.settings().video.vsync);
    focusOn(m, "FPS LIMIT");
    press(m, &MenuInput::right);
    CHECK(m.modal() == Modal::None);
    CHECK(m.settings().video.fpsLimit == 0);                           // UNLIMITED is the last choice, and the default
    press(m, &MenuInput::left);
    CHECK(m.settings().video.fpsLimit == 240);
    m.setTab(Tab::Graphics);
    focusOn(m, "GRAPHICS PRESET");
    press(m, &MenuInput::left, 2);
    CHECK(m.modal() == Modal::None);

    // The resolution of a window does, and reverting restores the old size.
    m.setTab(Tab::Video);
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::left);                                        // WINDOWED
    press(m, &MenuInput::confirm);                                     // keep
    REQUIRE(m.modal() == Modal::None);
    focusOn(m, "RESOLUTION");
    const int w = m.settings().video.width, h = m.settings().video.height;
    press(m, &MenuInput::left);
    REQUIRE(m.modal() == Modal::VideoConfirm);
    CHECK((m.settings().video.width != w || m.settings().video.height != h));
    (void)step(m, escKey());
    CHECK(m.settings().video.width == w);
    CHECK(m.settings().video.height == h);
}

TEST_CASE("RESET THIS TAB resets the tab's settings; RESET ALL asks first", "[options][menu][settings]") {
    Menu m = openOptions();
    Settings& s = m.settings();
    s.sensitivity = 2.0f;
    s.volume = 0.2f;
    REQUIRE(s.keys.rebind(Action::Jump, 'K'));

    focusOn(m, "RESET THIS TAB");
    press(m, &MenuInput::confirm);
    CHECK(s.sensitivity == Approx(1.0f));
    CHECK(s.volume == Approx(0.2f));                                   // another tab
    CHECK(s.keys.key(Action::Jump) == 'K');
    CHECK(m.modal() == Modal::None);

    // Global reset: a dialog with NO selected.
    focusOn(m, "RESET ALL SETTINGS");
    press(m, &MenuInput::confirm);
    REQUIRE(m.modal() == Modal::ResetAll);
    press(m, &MenuInput::confirm);                                     // Enter on the default (NO)
    CHECK(m.modal() == Modal::None);
    CHECK(s.volume == Approx(0.2f));
    press(m, &MenuInput::confirm);
    REQUIRE(m.modal() == Modal::ResetAll);
    (void)step(m, escKey());                                           // ESC is NO as well
    CHECK(m.modal() == Modal::None);
    CHECK(s.volume == Approx(0.2f));
    CHECK(m.screen() == Screen::Options);

    press(m, &MenuInput::confirm);
    REQUIRE(m.modal() == Modal::ResetAll);
    press(m, &MenuInput::left);                                        // YES
    press(m, &MenuInput::confirm);
    CHECK(m.modal() == Modal::None);
    CHECK(s == Settings{});
    CHECK(s.keys == InputMap{});
}

TEST_CASE("Resetting everything while in a different display mode asks to confirm the change back", "[options][menu][display][revert]") {
    Menu m = openOptions();
    m.setTab(Tab::Video);
    focusOn(m, "DISPLAY MODE");
    press(m, &MenuInput::left);                                        // WINDOWED
    press(m, &MenuInput::confirm);                                     // keep
    REQUIRE(m.settings().video.displayMode == DisplayMode::Windowed);
    focusOn(m, "RESET ALL SETTINGS");
    press(m, &MenuInput::confirm);
    press(m, &MenuInput::left);
    press(m, &MenuInput::confirm);                                     // YES
    CHECK(m.settings().video.displayMode == DisplayMode::Borderless);
    CHECK(m.modal() == Modal::VideoConfirm);                           // the display changed, so it must be confirmed
    (void)step(m, escKey());
    CHECK(m.settings().video.displayMode == DisplayMode::Windowed);
}

TEST_CASE("The footer buttons work with the mouse", "[options][menu]") {
    Menu m = openOptions();
    m.settings().sensitivity = 2.0f;
    (void)step(m, clickAt({0.0f, layout::kButtonY}));                  // RESET THIS TAB
    CHECK(m.settings().sensitivity == Approx(1.0f));
    (void)step(m, idle());
    (void)step(m, clickAt({0.58f, layout::kButtonY}));                 // RESET ALL
    CHECK(m.modal() == Modal::ResetAll);
    (void)step(m, escKey());
    (void)step(m, clickAt({-0.58f, layout::kButtonY}));                // BACK
    CHECK(m.screen() == Screen::Main);
}

// ---------------------------------------------------------------------------------------------------------------
// Layout at every aspect ratio
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("The layout numbers fit together", "[options][layout]") {
    using namespace layout;
    CHECK(visibleRows() >= 12);
    CHECK(rowCenterY(0) + kRowHalfH <= kViewTop);
    CHECK(rowCenterY(visibleRows() - 1) - kRowHalfH >= kViewBottom - 1e-4f);
    for (int i = 1; i < visibleRows(); ++i) CHECK(rowCenterY(i - 1) - rowCenterY(i) - 2.0f * kRowHalfH > 0.0f);   // rows do not overlap
    CHECK(kViewTop <= kPanelTop);
    CHECK(kViewBottom >= kPanelBottom);
    CHECK(kPanelBottom > kDescY + kDescHalfH);                           // the description box is under the panel
    CHECK(kDescY - kDescHalfH > kButtonY + kButtonHalfY);                // and the buttons under that
    CHECK(kButtonY - kButtonHalfY >= -1.0f);
    CHECK(kTabY - kTabHalfY > kPanelTop);
    CHECK(kTabY + kTabHalfY < kRuleY);
    CHECK(kRowX < kScrollX0);
    CHECK(kScrollX1 < kPanelX);
    CHECK(kLabelMaxX < kCtlX0);
    CHECK(kBindX1 < kBind2X0);
    CHECK(kBind2X1 < kClearX0);
    CHECK(kClearX1 <= kRowX);
    CHECK(kCtlX1 <= kRowX);
    CHECK(kTrackX1 < kValueRight);
    for (int slot = 0; slot < visibleRows(); ++slot) CHECK(slotAt(rowCenterY(slot)) == slot);
    CHECK(slotAt(kViewTop + 0.01f) == -1);
    CHECK(slotAt(kViewTop - kRowStride * static_cast<float>(visibleRows()) - 0.01f) == -1);
}

TEST_CASE("Every piece of text on the options screen stays readable at 4:3, 16:10, 16:9 and 21:9", "[options][layout]") {
    constexpr float kMinReadable = 0.0055f;                            // a font pixel of this height is ~3 screen pixels at 1080p
    using namespace layout;
    OptionsContext ctx;
    ctx.resolutions = buildResolutionList({}, 3840, 2160);
    const auto rows = buildOptionRows(ctx);
    for (const float aspect : kAspects) {
        INFO("aspect " << aspect);
        for (const OptionRow& r : rows) {
            INFO(r.label);
            if (r.kind == RowKind::Header) continue;
            if (r.kind != RowKind::Button) CHECK(fitPx(r.label, kTextPx, kLabelMaxX - kLabelX, aspect) >= kMinReadable);
            // The description in the box under the panel: two lines at most.
            const TextBlock d = layoutDescription(r.desc, aspect);
            CHECK(d.lines.size() <= 2);
            CHECK(d.px >= kMinReadable);
            for (const std::string& line : d.lines) CHECK(textWidth(line, d.px, aspect) <= 2.0f * kRowX - 0.08f + 1e-4f);
            for (const std::string& l : r.labels) {
                if (r.kind == RowKind::Choice) CHECK(fitPx(l, kTextPx, kCtlX1 - kCtlX0 - 2.0f * kArrowW - 0.02f, aspect) >= kMinReadable);
            }
            if (r.kind == RowKind::Slider || r.kind == RowKind::Toggle) {
                Settings s;
                setSlider(r, s, r.hi);
                CHECK(fitPx(valueText(r, s), kTextPx, kValueRight - kTrackX1 - 0.04f, aspect) >= kMinReadable);
            }
        }
        // Every name a binding can show fits its cell; so does the capture prompt.
        std::vector<std::string> names = {"PRESS A KEY", "-", keyName(key::WheelDown), keyName(key::MouseMiddle), keyName(key::MouseBase + 7)};
        for (int k = 1; k <= key::Last; ++k) names.push_back(keyName(k));
        for (const std::string& n : names)
            CHECK(fitPx(n, kSmallPx + 0.0008f, kBindX1 - kBindX0 - 0.03f, aspect) >= kMinReadable);
        // The worst-case notice: the longest key name against the longest action label.
        std::string longest;
        for (const ActionInfo& a : kActionInfo) if (std::string(a.label).size() > longest.size()) longest = a.label;
        for (const char* tmpl : {"{} WAS ON {}: THE TWO WERE SWAPPED", "{} TAKEN FROM {}", "{} IS THE ONLY BINDING OF {}"}) {
            std::string text = tmpl;
            text.replace(text.find("{}"), 2, "MIDDLE CLICK");
            text.replace(text.find("{}"), 2, longest);
            const TextBlock d = layoutDescription(text, aspect);
            INFO(text);
            CHECK(d.lines.size() <= 2);
            CHECK(d.px >= kMinReadable);
        }
        // Tabs and footer buttons.
        const float cell = 2.0f * kPanelX / static_cast<float>(kTabCount);
        float tabPx = 0.0095f;
        for (int t = 0; t < kTabCount; ++t) tabPx = fitPx(tabLabel(static_cast<Tab>(t)), tabPx, cell - 0.04f, aspect);
        CHECK(tabPx >= kMinReadable);
        for (const char* b : {"BACK", "RESET THIS TAB", "RESET ALL"}) CHECK(fitPx(b, 0.0105f, 2.0f * 0.26f - 0.05f, aspect) >= 0.006f);
    }
}

TEST_CASE("Drawing the options screen stays on screen, on every tab, scroll position and aspect ratio", "[options][layout]") {
    using namespace layout;
    for (const float aspect : kAspects) {
        for (int t = 0; t < kTabCount; ++t) {
            Menu m = openOptions();
            m.setTab(static_cast<Tab>(t));
            const int maxScroll = std::max(0, static_cast<int>(m.tabRowCount()) - visibleRows());
            for (int scroll = 0; scroll <= maxScroll; ++scroll) {
                MenuInput in = idle({0.0f, 0.0f});
                in.scroll = scroll == 0 ? 0.0f : -0.5f;                  // one row per update
                (void)m.update(in, aspect);
                std::vector<OverlayRect> out;
                m.draw(out);
                REQUIRE_FALSE(out.empty());
                int bad = 0;
                for (const OverlayRect& r : out) {
                    bool ok = r.min.x <= r.max.x && r.min.y <= r.max.y && r.min.x >= -1.0001f && r.max.x <= 1.0001f &&
                              r.min.y >= -1.0001f && r.max.y <= 1.0001f && r.color.a >= 0.0f && r.color.a <= 1.0f;
                    // Nothing inside the rows' band may spill sideways out of the panel (text that is too wide would).
                    if (r.min.y >= kViewBottom && r.max.y <= kViewTop && r.max.x - r.min.x < 1.9f)
                        ok = ok && r.min.x >= -kPanelX - 1e-4f && r.max.x <= kScrollX1 + 1e-4f;
                    // And no row's content may cross the top or bottom edge of the rows' band.
                    if (r.max.y - r.min.y < 0.2f && r.max.x - r.min.x < 1.9f && r.max.x > -kPanelX && r.min.x < kScrollX1 &&
                        r.max.y > kViewBottom - 0.04f && r.min.y < kViewTop + 0.04f) {
                        const bool inside  = r.min.y >= kViewBottom - 1e-4f && r.max.y <= kViewTop + 1e-4f;
                        const bool outside = r.max.y <= kViewBottom + 1e-4f || r.min.y >= kViewTop - 1e-4f;
                        ok = ok && (inside || outside);
                    }
                    bad += ok ? 0 : 1;
                }
                INFO("aspect " << aspect << " tab " << t << " scroll " << m.optionScroll());
                REQUIRE(bad == 0);
            }
        }
    }
}

TEST_CASE("The main and pause menus still draw at every aspect, and show the player's own bindings", "[menu][layout]") {
    for (const float aspect : kAspects) {
        Menu m;
        m.setSavePath("");
        REQUIRE(m.settings().keys.rebind(Action::Jump, 'J'));
        (void)m.update(idle(), aspect);
        std::vector<OverlayRect> out;
        m.draw(out);
        CHECK(out.size() > 100);
        for (const OverlayRect& r : out) {
            REQUIRE(r.min.x >= -1.0001f);
            REQUIRE(r.max.x <= 1.0001f);
        }
    }
}
