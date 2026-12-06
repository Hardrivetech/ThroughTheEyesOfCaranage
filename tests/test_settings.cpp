#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/AudioMix.hpp"
#include "core/GameplaySettings.hpp"
#include "core/HudSettings.hpp"
#include "core/InputMap.hpp"
#include "core/Shadow.hpp"
#include "core/VideoSettings.hpp"
#include "game/Prompts.hpp"
#include "ui/Settings.hpp"
#include "ui/Subtitles.hpp"
#include "ui/Text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <string>

using namespace carnage;
using Catch::Approx;

namespace {

struct TempPath {
    std::string path;
    explicit TempPath(const std::string& name) : path("carnage_test_" + name + ".ini") { cleanup(); }
    ~TempPath() { cleanup(); }
    void cleanup() const {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::remove_all(path + ".tmp", ec);
    }
};

std::string readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// What must be true of any Settings that came out of the loader, whatever was in the file.
bool settingsAreSane(const ui::Settings& s) {
    for (const ui::FieldDesc& f : ui::settingFields()) {
        const double v = f.get(s);
        if (!std::isfinite(v) || v < f.lo - 1e-6 || v > f.hi + 1e-6) return false;   // floats cannot hold every decimal limit exactly
        if (f.type != ui::FieldType::Float && v != std::round(v)) return false;
    }
    return s.keys.valid() && clamped(s.video) == s.video;
}

// A Settings with every field moved off its default, so a round trip proves each one is saved.
ui::Settings movedSettings() {
    ui::Settings s;
    const ui::Settings def;
    for (const ui::FieldDesc& f : ui::settingFields()) {
        const double d = f.get(def);
        f.set(s, d == f.lo ? f.hi : f.lo);   // the far end of the range from the default
    }
    s.video.msaa = 2;                       // values the clamp would otherwise snap
    s.video.fpsLimit = 144;
    s.video.anisotropy = 4;
    s.video.width = 1600;
    s.video.height = 900;
    s.keys.rebind(Action::Jump, key::MouseMiddle);
    (void)s.keys.bind(Action::Jump, Slot::Secondary, 'X');
    (void)s.keys.bind(Action::Grab, Slot::Secondary, 'Y');
    ui::clampSettings(s);
    return s;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// The settings file
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Every setting has a unique key, a sane range and a default inside it", "[settings]") {
    std::set<std::string> keys;
    const ui::Settings def;
    for (const ui::FieldDesc& f : ui::settingFields()) {
        INFO(f.key);
        CHECK(keys.insert(f.key).second);
        CHECK(f.lo < f.hi);
        CHECK(f.get(def) >= f.lo);
        CHECK(f.get(def) <= f.hi);
        CHECK(ui::findField(f.key) == &f);
    }
    CHECK(ui::findField("no_such_setting") == nullptr);
    CHECK(settingsAreSane(def));
}

TEST_CASE("Every setting survives a save and load", "[settings]") {
    TempPath tmp("roundtrip");
    const ui::Settings moved = movedSettings();
    REQUIRE(settingsAreSane(moved));
    REQUIRE(ui::saveSettings(moved, tmp.path.c_str()));
    ui::Settings loaded;
    REQUIRE(ui::loadSettings(loaded, tmp.path.c_str()));
    CHECK(loaded == moved);

    // One at a time, so a field that is not written (or not read) names itself.
    for (const ui::FieldDesc& f : ui::settingFields()) {
        INFO(f.key);
        ui::Settings one;
        f.set(one, f.get(moved));
        ui::clampSettings(one);
        ui::Settings back;
        ui::parseSettings(back, ui::serializeSettings(one));
        CHECK(f.get(back) == Approx(f.get(one)).margin(1e-6));
    }
}

TEST_CASE("Bindings, secondary bindings and mouse bindings round-trip", "[settings][input]") {
    ui::Settings a;
    REQUIRE(a.keys.rebind(Action::Sprint, 'F'));
    REQUIRE(a.keys.bind(Action::Sprint, Slot::Secondary, key::MouseBase + 3).applied());
    REQUIRE(a.keys.bind(Action::Jump, Slot::Primary, key::WheelUp).result == BindResult::Swapped);
    ui::Settings b;
    ui::parseSettings(b, ui::serializeSettings(a));
    CHECK(b.keys == a.keys);
    CHECK(b.keys.secondary(Action::Sprint) == key::MouseBase + 3);
    CHECK(b.keys.key(Action::Jump) == key::WheelUp);
    CHECK(b.keys.key(Action::WeaponPrev) == key::Space);   // the swap partner got Jump's old key
}

TEST_CASE("The settings file carries a version and starts with it", "[settings]") {
    const std::string text = ui::serializeSettings(ui::Settings{});
    CHECK(text.starts_with("settings_version " + std::to_string(ui::kSettingsVersion) + "\n"));
}

TEST_CASE("Settings loader clamps every out-of-range value to its own limit", "[settings]") {
    for (const ui::FieldDesc& f : ui::settingFields()) {
        INFO(f.key);
        ui::Settings hi, lo;
        ui::parseSettings(hi, std::string(f.key) + " 1e30\n");
        ui::parseSettings(lo, std::string(f.key) + " -1e30\n");
        if (std::string_view(f.key) == "fps_limit") {
            CHECK(f.get(hi) == 0.0);   // far above the list means unlimited
        } else {
            CHECK(f.get(hi) <= f.hi);
            if (std::string_view(f.key) != "msaa" && std::string_view(f.key) != "anisotropy") CHECK(f.get(hi) == f.hi);
        }
        CHECK(f.get(lo) >= f.lo);
        CHECK(settingsAreSane(hi));
        CHECK(settingsAreSane(lo));
    }
}

TEST_CASE("Garbled values are ignored, not half-read", "[settings]") {
    for (const char* bad : {"abc", "1.5abc", "nan", "inf", "-inf", "", "0x10", "1e999", "--5", "1,5"}) {
        INFO(bad);
        ui::Settings s;
        ui::parseSettings(s, std::string("fov ") + bad + "\nsensitivity 2\n");
        CHECK(s.fov == Approx(90.0f));        // unchanged
        CHECK(s.sensitivity == Approx(2.0f)); // the next line still reads
        CHECK(settingsAreSane(s));
    }
}

TEST_CASE("Settings files from earlier versions, odd formatting and unknown keys all load", "[settings]") {
    ui::Settings s;
    ui::parseSettings(s, "# a comment\r\nfov 100\r\n\tsensitivity\t1.5  \r\nvsync 1\r\nfuture_setting 7\r\nvolume 0.5\r\nfov 101\r\n\r\n");
    CHECK(s.fov == Approx(101.0f));           // the last one wins
    CHECK(s.sensitivity == Approx(1.5f));
    CHECK(s.video.vsync);                     // `vsync` kept its name when it moved into the video block
    CHECK(s.volume == Approx(0.5f));
    CHECK(s.keys == InputMap{});              // no bindings in the file: the defaults

    ui::Settings v1;                           // the five-line file the very first version wrote
    ui::parseSettings(v1, "sensitivity 1.7\ninvert_y 1\nshake 0.5\nflash 0.4\nfov 100\nfov_kick 0.3\nvsync 1\nvolume 0.25\nmusic 0.6\nsfx 0.2\n");
    CHECK(v1.invertY);
    CHECK(v1.sensitivity == Approx(1.7f));
    CHECK(v1.sfx == Approx(0.2f));
    CHECK(v1.sensitivityY == Approx(1.0f));   // new settings keep their defaults
}

TEST_CASE("Hand-edited bindings that cannot work fall back safely", "[settings][input]") {
    ui::Settings dup;
    ui::parseSettings(dup, "bind_jump 69\nbind_grab 69\n");           // two actions on one key
    CHECK(dup.keys == InputMap{});
    ui::Settings cross;
    ui::parseSettings(cross, "bind_jump 90\nbind2_grab 90\n");        // a secondary clashing with a primary
    CHECK(cross.keys == InputMap{});
    ui::Settings esc;
    ui::parseSettings(esc, "bind_jump 256\nbind_grab 0\nbind_sprint 99999\nbind_unknown 5\n");   // none of these is bindable
    CHECK(esc.keys == InputMap{});
    ui::Settings ok;
    ui::parseSettings(ok, "bind_jump 70\nbind2_jump 1003\nbind2_grab 0\nbind2_sprint abc\n");
    CHECK(ok.keys.key(Action::Jump) == 70);
    CHECK(ok.keys.secondary(Action::Jump) == key::MouseBase + 3);
    CHECK(ok.keys.secondary(Action::Grab) == 0);
    CHECK(ok.keys.valid());
}

TEST_CASE("A settings file cut off anywhere, or full of noise, never breaks the loader", "[settings][fuzz]") {
    const std::string full = ui::serializeSettings(movedSettings());
    // Truncated at every byte.
    for (std::size_t n = 0; n <= full.size(); ++n) {
        ui::Settings s;
        ui::parseSettings(s, std::string_view(full).substr(0, n));
        REQUIRE(settingsAreSane(s));
    }
    // Random damage: flipped bytes, deleted and inserted runs, repeated and shuffled lines, binary junk.
    std::mt19937 rng(12345);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(rng() % std::max<std::size_t>(n, 1)); };
    for (int round = 0; round < 1500; ++round) {
        std::string t = full;
        const int edits = 1 + static_cast<int>(rng() % 6);
        for (int e = 0; e < edits; ++e) {
            switch (rng() % 6) {
                case 0: if (!t.empty()) t[pick(t.size())] = static_cast<char>(rng()); break;
                case 1: if (!t.empty()) t.erase(pick(t.size()), pick(40)); break;
                case 2: t.insert(pick(t.size() + 1), std::string(pick(30), static_cast<char>(rng()))); break;
                case 3: t.insert(pick(t.size() + 1), "\n" + std::string(pick(400), 'x') + " 1\n"); break;
                case 4: t.insert(pick(t.size() + 1), " 1e400 -nan 0x1F 99999999999999999999 "); break;
                default: t += t.substr(0, pick(t.size())); break;
            }
        }
        ui::Settings s;
        ui::parseSettings(s, t);
        REQUIRE(settingsAreSane(s));
    }
    // Pure noise.
    for (int round = 0; round < 200; ++round) {
        std::string t(pick(3000), '\0');
        for (char& c : t) c = static_cast<char>(rng());
        ui::Settings s;
        ui::parseSettings(s, t);
        REQUIRE(settingsAreSane(s));
    }
}

TEST_CASE("The loader reads a damaged file from disk without crashing", "[settings][fuzz]") {
    TempPath tmp("damaged");
    {
        std::ofstream f(tmp.path, std::ios::binary);
        std::string junk = "fov 9";
        junk.push_back('\0');
        junk += "\xff\xfe bind_jump 5000000000\nvolume \n\n\n   \nres_width 99999999999999\n";
        f << junk;
    }
    ui::Settings s;
    CHECK(ui::loadSettings(s, tmp.path.c_str()));
    CHECK(settingsAreSane(s));
    {   // a file far bigger than the limit is read only up to the limit
        std::ofstream f(tmp.path, std::ios::binary | std::ios::trunc);
        for (int i = 0; i < 200000; ++i) f << "fov 100\n";
    }
    ui::Settings big;
    CHECK(ui::loadSettings(big, tmp.path.c_str()));
    CHECK(settingsAreSane(big));
    CHECK_FALSE(ui::loadSettings(big, "carnage_no_such_dir/none.ini"));
}

TEST_CASE("Settings are written atomically: temp file, then rename", "[settings]") {
    TempPath tmp("atomic");
    ui::Settings a;
    a.fov = 100.0f;
    REQUIRE(ui::saveSettings(a, tmp.path.c_str()));
    CHECK_FALSE(std::filesystem::exists(tmp.path + ".tmp"));   // no leftover
    CHECK(readAll(tmp.path) == ui::serializeSettings(a));

    ui::Settings b;
    b.fov = 80.0f;
    REQUIRE(ui::saveSettings(b, tmp.path.c_str()));            // replaces the existing file
    CHECK(readAll(tmp.path) == ui::serializeSettings(b));

    // If the temp file cannot be created, the old file is left exactly as it was and the call says so.
    std::filesystem::create_directory(tmp.path + ".tmp");
    CHECK_FALSE(ui::saveSettings(a, tmp.path.c_str()));
    CHECK(readAll(tmp.path) == ui::serializeSettings(b));
    std::filesystem::remove(tmp.path + ".tmp");

    CHECK_FALSE(ui::saveSettings(a, "carnage_no_such_dir/none.ini"));
}

// ---------------------------------------------------------------------------------------------------------------
// Key bindings
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Default bindings are valid, unique, and the new actions start on the mouse", "[input]") {
    const InputMap m;
    CHECK(m.valid());
    CHECK(m.key(Action::FireRight) == key::MouseLeft);
    CHECK(m.key(Action::FireLeft) == key::MouseRight);
    CHECK(m.key(Action::WeaponNext) == key::WheelDown);
    CHECK(m.key(Action::WeaponPrev) == key::WheelUp);
    for (std::size_t i = 0; i < kActionCount; ++i) CHECK(m.secondary(i) == 0);
    CHECK(kActionCount == 22);
}

TEST_CASE("Binding a code that another action has swaps the two", "[input]") {
    InputMap m;
    SECTION("primary with primary") {
        const BindOutcome o = m.bind(Action::Jump, Slot::Primary, 'E');
        CHECK(o.result == BindResult::Swapped);
        CHECK(o.other == static_cast<int>(Action::Grab));
        CHECK(m.key(Action::Jump) == 'E');
        CHECK(m.key(Action::Grab) == key::Space);
    }
    SECTION("a key and a mouse button trade places the same way") {
        CHECK(m.bind(Action::Jump, Slot::Primary, key::MouseLeft).result == BindResult::Swapped);
        CHECK(m.key(Action::Jump) == key::MouseLeft);
        CHECK(m.key(Action::FireRight) == key::Space);
        CHECK(m.valid());
        CHECK(m.bind(Action::Grab, Slot::Primary, key::WheelUp).result == BindResult::Swapped);   // wheel too
        CHECK(m.key(Action::WeaponPrev) == 'E');
        CHECK(m.valid());
    }
    SECTION("a secondary that clashes with another action's primary hands over its old secondary") {
        REQUIRE(m.bind(Action::Jump, Slot::Secondary, 'X').applied());
        const BindOutcome o = m.bind(Action::Jump, Slot::Secondary, 'E');
        CHECK(o.result == BindResult::Swapped);
        CHECK(m.key(Action::Grab) == 'X');
        CHECK(m.secondary(Action::Jump) == 'E');
        CHECK(m.valid());
    }
    SECTION("the two slots of one action can trade") {
        REQUIRE(m.bind(Action::Jump, Slot::Secondary, 'X').applied());
        CHECK(m.bind(Action::Jump, Slot::Primary, 'X').result == BindResult::Swapped);
        CHECK(m.key(Action::Jump) == 'X');
        CHECK(m.secondary(Action::Jump) == key::Space);
    }
}

TEST_CASE("Binding into an empty secondary slot never leaves an action unbound", "[input]") {
    InputMap m;
    SECTION("taking another action's secondary just empties it") {
        REQUIRE(m.bind(Action::Grab, Slot::Secondary, 'X').applied());
        const BindOutcome o = m.bind(Action::Jump, Slot::Secondary, 'X');
        CHECK(o.result == BindResult::Moved);
        CHECK(o.other == static_cast<int>(Action::Grab));
        CHECK(m.secondary(Action::Grab) == 0);
        CHECK(m.secondary(Action::Jump) == 'X');
        CHECK(m.key(Action::Grab) == 'E');
    }
    SECTION("taking another action's only primary is refused") {
        const BindOutcome o = m.bind(Action::Jump, Slot::Secondary, 'E');
        CHECK(o.result == BindResult::Refused);
        CHECK(o.other == static_cast<int>(Action::Grab));
        CHECK(m == InputMap{});
    }
    SECTION("taking a primary whose action has a secondary promotes that secondary") {
        REQUIRE(m.bind(Action::Grab, Slot::Secondary, 'X').applied());
        const BindOutcome o = m.bind(Action::Jump, Slot::Secondary, 'E');
        CHECK(o.result == BindResult::Moved);
        CHECK(m.key(Action::Grab) == 'X');
        CHECK(m.secondary(Action::Grab) == 0);
        CHECK(m.secondary(Action::Jump) == 'E');
        CHECK(m.valid());
    }
    SECTION("an action's own key in its empty secondary is refused") {
        CHECK(m.bind(Action::Jump, Slot::Secondary, key::Space).result == BindResult::Refused);
        CHECK(m == InputMap{});
    }
}

TEST_CASE("Codes that cannot be bound are rejected, rebinding the same code changes nothing", "[input]") {
    InputMap m;
    for (const int bad : {0, -1, key::Escape, key::Last + 1, 999, key::MouseBase + 8, 1099, 1102, 100000, 96, key::F1 + 2, key::F1 + 3, key::F1 + 4})   // the last four: the dev console and tools
        CHECK(m.bind(Action::Jump, Slot::Primary, bad).result == BindResult::Invalid);
    CHECK_FALSE(m.rebind(Action::Jump, key::Escape));
    CHECK(m.bind(Action::Jump, Slot::Primary, key::Space).result == BindResult::Unchanged);
    CHECK(m.rebind(Action::Jump, key::Space));
    CHECK(m == InputMap{});
    for (const int good : {1, int{'A'}, key::Last, key::MouseBase, key::MouseLast, key::WheelUp, key::WheelDown})
        CHECK(isBindableCode(good));
}

TEST_CASE("clearSecondary and resetAction", "[input]") {
    InputMap m;
    REQUIRE(m.bind(Action::Jump, Slot::Secondary, 'X').applied());
    m.clearSecondary(Action::Jump);
    CHECK(m.secondary(Action::Jump) == 0);
    REQUIRE(m.rebind(Action::Jump, 'Z'));
    m.resetAction(static_cast<std::size_t>(Action::Jump));
    CHECK(m.key(Action::Jump) == key::Space);
    CHECK(m.actionUsing('W') == static_cast<int>(Action::Forward));
    CHECK(m.actionUsing(key::MouseRight) == static_cast<int>(Action::FireLeft));
    CHECK(m.actionUsing(0) == -1);
    CHECK(m.actionUsing('Z') == -1);
}

TEST_CASE("No sequence of rebinds can break the binding invariants", "[input][fuzz]") {
    std::mt19937 rng(777);
    const int codes[] = {'W', 'S', 'E', 'Q', 'R', key::Space, key::LeftShift, key::MouseLeft, key::MouseRight, key::MouseMiddle,
                         key::MouseBase + 3, key::WheelUp, key::WheelDown, 'X', 'Y', 0, key::Escape, 5000};
    InputMap m;
    for (int i = 0; i < 20000; ++i) {
        const Action a = static_cast<Action>(rng() % kActionCount);
        const Slot s = (rng() & 1) ? Slot::Primary : Slot::Secondary;
        if (rng() % 9 == 0) m.clearSecondary(a);
        else (void)m.bind(a, s, codes[rng() % std::size(codes)]);
        REQUIRE(m.valid());
    }
}

TEST_CASE("Binding names for the UI", "[input]") {
    CHECK(keyName(key::MouseLeft) == "LEFT CLICK");
    CHECK(keyName(key::MouseRight) == "RIGHT CLICK");
    CHECK(keyName(key::MouseMiddle) == "MIDDLE CLICK");
    CHECK(keyName(key::MouseBase + 3) == "MOUSE 4");
    CHECK(keyName(key::WheelUp) == "WHEEL UP");
    CHECK(keyName(key::WheelDown) == "WHEEL DOWN");
    CHECK(keyName(0).empty());
    CHECK(keyName('W') == "W");
    for (const int c : {key::MouseLeft, key::MouseBase + 7, key::WheelUp, key::PageUp, key::Delete, key::Home}) {
        for (const char ch : keyName(c)) CHECK(ui::hasGlyph(ch));
    }
}

TEST_CASE("Prompt placeholders show the player's real binding", "[prompts][input]") {
    InputMap keys;
    CHECK(expandPromptText("{lmb} / {rmb} / {fire_right}", keys) == "LEFT CLICK / RIGHT CLICK / LEFT CLICK");
    REQUIRE(keys.rebind(Action::FireRight, key::MouseBase + 3));
    REQUIRE(keys.rebind(Action::FireLeft, 'F'));
    CHECK(expandPromptText("{lmb} FIRES, {rmb} FIRES LEFT", keys) == "MOUSE 4 FIRES, F FIRES LEFT");
    REQUIRE(keys.rebind(Action::WeaponNext, key::MouseMiddle));
    CHECK(expandPromptText("{weapon_next}", keys) == "MIDDLE CLICK");
    for (std::size_t i = 0; i < kActionCount; ++i)
        CHECK(checkPromptText(std::string("{") + kActionInfo[i].ini + "} DOES IT").empty());
}

// ---------------------------------------------------------------------------------------------------------------
// Video: the pure rules
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Anti-aliasing is clamped to what the GPU reports", "[video]") {
    CHECK(clampMsaa(8, 16) == 8);
    CHECK(clampMsaa(8, 4) == 4);
    CHECK(clampMsaa(4, 8) == 4);
    CHECK(clampMsaa(2, 8) == 2);
    CHECK(clampMsaa(0, 8) == 0);
    CHECK(clampMsaa(8, 3) == 2);     // a GPU that stops at 3 gets the largest offered level below it
    CHECK(clampMsaa(8, 1) == 0);
    CHECK(clampMsaa(8, 0) == 0);
    CHECK(clampMsaa(8, -5) == 0);
    CHECK(clampMsaa(5, 16) == 4);    // a level that is not offered rounds down
    CHECK(clampMsaa(-1, 16) == 0);
}

TEST_CASE("Shadow map size follows the quality and never exceeds the GPU", "[video][shadow]") {
    CHECK(shadowMapSize(ShadowQuality::Off, 16384) == 0);
    CHECK(shadowMapSize(ShadowQuality::Low, 16384) == 1024);
    CHECK(shadowMapSize(ShadowQuality::Medium, 16384) == 2048);
    CHECK(shadowMapSize(ShadowQuality::High, 16384) == 4096);
    CHECK(shadowMapSize(ShadowQuality::Ultra, 16384) == 8192);
    CHECK(shadowMapSize(ShadowQuality::Ultra, 4096) == 4096);
    CHECK(shadowMapSize(ShadowQuality::Ultra, 8191) == 4096);   // rounded down to a power of two
    CHECK(shadowMapSize(ShadowQuality::High, 1000) == 512);
    CHECK(shadowMapSize(ShadowQuality::Low, 0) == 256);         // a nonsense driver value still gives a usable map
    CHECK(shadowMapSize(ShadowQuality::Low, -1) == 256);
    CHECK(shadowMapSize(ShadowQuality::Ultra, 1 << 30) == 8192);
    CHECK(shadowMapSize(ShadowQuality::High, 16384) == kShadowMapSize);   // High is the size the game always used
}

TEST_CASE("The shadow bias stays a fixed number of texels whatever the map size", "[video][shadow]") {
    for (const float radius : {10.0f, 50.0f, 120.0f, 200.0f}) {
        for (const int size : {1024, 2048, 4096, 8192}) {
            INFO("radius " << radius << " size " << size);
            const float worldBias = shadowBiasNdc(radius, size) * 2.0f * shadowDepthHalf(radius);   // metres of depth
            CHECK(worldBias == Approx(kShadowBiasTexels * shadowTexel(radius, size)).epsilon(1e-4));
        }
        // Doubling the map halves the bias in depth units, which is what keeps it the same number of texels.
        CHECK(shadowBiasNdc(radius, 8192) == Approx(0.5f * shadowBiasNdc(radius, 4096)).epsilon(1e-5));
        CHECK(shadowBiasNdc(radius, 1024) == Approx(4.0f * shadowBiasNdc(radius, 4096)).epsilon(1e-5));
    }
    CHECK(shadowBiasNdc(50.0f, 4096) == Approx(0.0006f).epsilon(1e-4));   // unchanged at the default
    // The box is snapped to whole texels at every quality: when the camera moves a little, a point on the ground moves
    // in the shadow map by a whole number of texels (or not at all), never a fraction, so edges do not shimmer.
    const glm::vec3 sun = glm::normalize(glm::vec3(0.5f, 0.55f, 0.4f));
    std::mt19937 rng(99);
    const auto rnd = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(rng() % 100000) / 100000.0f; };
    for (const int size : {1024, 2048, 4096, 8192}) {
        for (int i = 0; i < 60; ++i) {
            const glm::vec3 eye{rnd(-150, 150), rnd(1, 20), rnd(-150, 150)};
            const glm::vec3 fwd = glm::normalize(glm::vec3(rnd(-1, 1), 0.0f, rnd(-1, 1)) + glm::vec3(0.01f, 0, 0));
            const float texel = shadowTexel(50.0f, size);
            const glm::vec3 moved = eye + glm::vec3(rnd(-0.4f, 0.4f), 0.0f, rnd(-0.4f, 0.4f)) * texel;
            const SunShadow a = computeSunShadow(eye, fwd, sun, 50.0f, size);
            const SunShadow b = computeSunShadow(moved, fwd, sun, 50.0f, size);
            const glm::vec3 point{3.0f, 0.0f, -7.0f};
            const glm::vec4 pa = a.viewProj * glm::vec4(point, 1.0f), pb = b.viewProj * glm::vec4(point, 1.0f);
            for (int axis = 0; axis < 2; ++axis) {
                const float texels = (pb[axis] - pa[axis]) * static_cast<float>(size) * 0.5f;   // NDC spans 2 = `size` texels
                INFO("size " << size << " axis " << axis << " shift " << texels);
                CHECK(std::abs(texels - std::round(texels)) < 0.03f);
            }
        }
    }
}

TEST_CASE("Anisotropy is clamped to what the GPU reports", "[video]") {
    CHECK(clampAnisotropy(16, 16.0f) == 16);
    CHECK(clampAnisotropy(16, 8.0f) == 8);
    CHECK(clampAnisotropy(16, 4.0f) == 4);
    CHECK(clampAnisotropy(16, 2.0f) == 0);     // no offered level fits under 2x
    CHECK(clampAnisotropy(16, 1.0f) == 0);     // unsupported
    CHECK(clampAnisotropy(16, 0.0f) == 0);
    CHECK(clampAnisotropy(0, 16.0f) == 0);
    CHECK(clampAnisotropy(8, 16.0f) == 8);
    CHECK(clampAnisotropy(7, 16.0f) == 4);
}

TEST_CASE("Video settings are clamped and snapped", "[video]") {
    VideoSettings v;
    v.displayMode = static_cast<DisplayMode>(9);
    v.width = 5; v.height = 10;
    v.fpsLimit = 100; v.brightness = 9.0f; v.renderScale = 0.1f; v.msaa = 3; v.shadows = static_cast<ShadowQuality>(-4);
    v.viewDistance = 0.0f; v.anisotropy = 10; v.grain = -1.0f; v.aberration = 99.0f; v.vignette = std::nanf("");
    const VideoSettings c = clamped(v);
    CHECK(c.displayMode == DisplayMode::Fullscreen);
    CHECK(c.width == kMinResolutionW);
    CHECK(c.height == kMinResolutionH);
    CHECK(c.fpsLimit == 90);              // 100 is closer to 90 than to 120
    CHECK(c.brightness == kMaxBrightness);
    CHECK(c.renderScale == kMinRenderScale);
    CHECK(c.msaa == 4);                   // ties between offered levels go up
    CHECK(c.shadows == ShadowQuality::Off);
    CHECK(c.viewDistance == kMinViewDistance);
    CHECK(c.anisotropy == 8);
    CHECK(c.grain == 0.0f);
    CHECK(c.aberration == 2.0f);
    CHECK(c.vignette == 1.0f);            // NaN falls back to the default
    CHECK(clamped(c) == c);               // idempotent
    CHECK(snapFpsLimit(0) == 0);
    CHECK(snapFpsLimit(-5) == 0);
    CHECK(snapFpsLimit(30) == 30);
    CHECK(snapFpsLimit(1000) == 0);
    CHECK(snapFpsLimit(500) == 0);
    CHECK(snapFpsLimit(241) == 240);
    CHECK(snapFpsLimit(1) == 30);
}

TEST_CASE("Graphics presets set the quality fields, and Custom shows when any one is changed", "[video][preset]") {
    const VideoSettings base;
    for (const GraphicsPreset p : {GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra}) {
        const VideoSettings v = withPreset(base, p);
        INFO(static_cast<int>(p));
        CHECK(detectPreset(v) == p);
        CHECK(clamped(v) == v);                 // presets only use values the pickers offer
        // The presets do not touch display or taste settings.
        VideoSettings d = base;
        d.displayMode = DisplayMode::Fullscreen; d.width = 2560; d.height = 1440; d.vsync = true; d.fpsLimit = 144;
        d.brightness = 1.2f; d.grain = 0.3f; d.aberration = 0.5f; d.vignette = 0.2f; d.speedLines = false;
        const VideoSettings w = withPreset(d, p);
        CHECK(w.displayMode == d.displayMode);
        CHECK(w.width == 2560);
        CHECK(w.vsync);
        CHECK(w.fpsLimit == 144);
        CHECK(w.brightness == 1.2f);
        CHECK(w.grain == 0.3f);
        CHECK_FALSE(w.speedLines);
        CHECK(detectPreset(w) == p);            // detection looks only at the quality fields
        // Change each quality field by one notch: always Custom.
        VideoSettings m = v; m.renderScale += 0.05f;                      CHECK(detectPreset(m) == GraphicsPreset::Custom);
        m = v; m.msaa = v.msaa == 8 ? 4 : 8;                              CHECK(detectPreset(m) == GraphicsPreset::Custom);
        m = v; m.shadows = v.shadows == ShadowQuality::Off ? ShadowQuality::Low : ShadowQuality::Off; CHECK(detectPreset(m) == GraphicsPreset::Custom);
        m = v; m.viewDistance = v.viewDistance > 0.9f ? 0.95f : v.viewDistance + 0.05f; CHECK(detectPreset(m) == GraphicsPreset::Custom);
        m = v; m.anisotropy = v.anisotropy == 16 ? 8 : 16;                CHECK(detectPreset(m) == GraphicsPreset::Custom);
    }
    CHECK(withPreset(base, GraphicsPreset::Custom) == base);
    CHECK(detectPreset(VideoSettings{}) == GraphicsPreset::High);   // the default look is "High"
    // All four presets are different from each other.
    std::set<std::string> seen;
    for (const GraphicsPreset p : {GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra}) {
        const VideoSettings v = withPreset(base, p);
        seen.insert(std::to_string(v.renderScale) + std::to_string(v.msaa) + std::to_string(static_cast<int>(v.shadows)) +
                    std::to_string(v.viewDistance) + std::to_string(v.anisotropy));
    }
    CHECK(seen.size() == 4);
}

TEST_CASE("The scene's render size follows the scale and is always valid", "[video]") {
    CHECK(renderSize(1920, 1080, 1.0f) == Size{1920, 1080});
    CHECK(renderSize(1920, 1080, 0.5f) == Size{960, 540});
    CHECK(renderSize(1920, 1080, 1.5f) == Size{2880, 1620});
    CHECK(renderSize(1921, 1081, 0.75f) == Size{1441, 811});
    CHECK(renderSize(1920, 1080, 0.0f) == Size{960, 540});        // clamped to the 50% minimum
    CHECK(renderSize(1920, 1080, 99.0f) == Size{2880, 1620});
    CHECK(renderSize(1920, 1080, std::nanf("")) == Size{1920, 1080});
    CHECK(renderSize(0, 0, 1.0f).w >= 64);
    CHECK(renderSize(100000, 100000, 1.5f).w <= kMaxResolution);
}

TEST_CASE("View distance shortens the far plane and thickens the fog together", "[video]") {
    const Environment level;   // far 300, haze 0.0045: fog at the far plane = 1 - e^-1.35
    const Environment half = applyViewDistance(level, 0.5f);
    CHECK(half.farPlane == Approx(150.0f));
    CHECK(half.haze == Approx(level.haze * 2.0f));
    CHECK(half.haze * half.farPlane == Approx(level.haze * level.farPlane));   // the far plane is exactly as foggy as before
    CHECK(half.fogAtFarPlane() == Approx(level.fogAtFarPlane()));
    CHECK(half.shadowRadius == level.shadowRadius);                              // only distance changes
    CHECK(half.fog == level.fog);
    CHECK(applyViewDistance(level, 1.0f) == sanitized(level));                   // 100% changes nothing
    CHECK(applyViewDistance(level, 7.0f) == sanitized(level));                   // above 100% is clamped
    CHECK(applyViewDistance(level, 0.0f).farPlane == Approx(150.0f));            // below 50% is clamped
    CHECK(applyViewDistance(level, std::nanf("")) == sanitized(level));

    Environment island;                                                           // a big open level
    island.farPlane = 1200.0f;
    island.haze = Environment::hazeForVisibility(900.0f);
    CHECK(island.farPlaneIsHidden());
    for (const float s : {0.5f, 0.6f, 0.75f, 0.9f}) {
        const Environment e = applyViewDistance(island, s);
        INFO(s);
        CHECK(e.farPlane == Approx(1200.0f * s));
        CHECK(e.farPlaneIsHidden());                                              // the edge of the world still fades out
        CHECK(sanitized(e) == e);                                                 // stays inside the allowed ranges
    }
    Environment tiny;                                                             // an indoor level near the minimum
    tiny.farPlane = 60.0f;
    const Environment t = applyViewDistance(tiny, 0.5f);
    CHECK(t.farPlane >= Environment::kMinFar);
    CHECK(sanitized(t) == t);
}

// ---------------------------------------------------------------------------------------------------------------
// FPS limit
// ---------------------------------------------------------------------------------------------------------------

namespace {
// Runs `frames` frames of a game that takes `work` seconds per frame; returns how long it took in all.
double simulate(FramePacer& pacer, int limit, double work, int frames, double start = 1000.0) {
    double now = start;
    for (int i = 0; i < frames; ++i) {
        now += work;                               // the frame's own work
        now += pacer.wait(now, limit);             // what the limiter makes it wait
    }
    return now - start;
}
} // namespace

TEST_CASE("The frame limiter holds the frame rate to the limit", "[video][fps]") {
    for (const int limit : {30, 60, 90, 120, 144, 165, 240}) {
        FramePacer p;
        const double total = simulate(p, limit, 0.0005, 600);
        INFO("limit " << limit);
        CHECK(total / 600.0 == Approx(1.0 / limit).epsilon(0.004));
    }
}

TEST_CASE("The frame limiter does nothing when unlimited or when the game is already slower", "[video][fps]") {
    FramePacer p;
    CHECK(p.wait(100.0, 0) == 0.0);
    CHECK(p.wait(100.5, -3) == 0.0);
    CHECK(p.wait(std::nan(""), 60) == 0.0);
    FramePacer slow;
    CHECK(simulate(slow, 144, 0.020, 100) == Approx(100 * 0.020).epsilon(1e-9));   // 50 fps of work: no waiting added
}

TEST_CASE("After a stall the limiter starts over instead of racing to catch up", "[video][fps]") {
    FramePacer p;
    (void)simulate(p, 60, 0.001, 30);
    double now = 5000.0;                                            // a long hitch: the frame ended very late
    CHECK(p.wait(now, 60) == 0.0);                                  // no sleeping to "make up" for it
    now += 0.001;
    CHECK(p.wait(now, 60) == Approx(1.0 / 60.0 - 0.001).margin(1e-9));   // the next frame is paced normally
    now += 1.0 / 60.0 - 0.001;
    now += 0.001;
    CHECK(p.wait(now, 60) == Approx(1.0 / 60.0 - 0.001).margin(1e-9));   // and so on: no burst of short frames
    // Changing the limit takes effect at once.
    FramePacer q;
    CHECK(simulate(q, 30, 0.0, 60) == Approx(2.0).epsilon(0.02));
    CHECK(simulate(q, 120, 0.0, 120, 2000.0) == Approx(1.0).epsilon(0.02));
    // Switching to unlimited and back resets cleanly.
    CHECK(q.wait(3000.0, 0) == 0.0);
    CHECK(q.wait(3000.0, 60) == 0.0);
    CHECK(q.wait(3000.002, 60) == Approx(1.0 / 60.0 - 0.002).margin(1e-9));
}

// ---------------------------------------------------------------------------------------------------------------
// Resolutions and the display-confirmation countdown
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("The resolution list is deduplicated, sorted and always usable", "[video][display]") {
    const VideoMode modes[] = {{1920, 1080, 60}, {1920, 1080, 144}, {1280, 720, 60}, {800, 600, 60}, {640, 480, 60},
                               {320, 200, 60}, {1920, 1080, 120}, {2560, 1440, 144}, {1280, 1024, 75}, {0, 0, 0}, {-5, 100, 60}};
    const std::vector<Resolution> list = buildResolutionList(modes, 2560, 1440);
    REQUIRE_FALSE(list.empty());
    for (std::size_t i = 0; i < list.size(); ++i) {
        CHECK(list[i].w >= kMinResolutionW);
        CHECK(list[i].h >= kMinResolutionH);
        for (std::size_t j = i + 1; j < list.size(); ++j) CHECK_FALSE(list[i] == list[j]);          // no duplicates
        if (i > 0) CHECK(static_cast<long long>(list[i - 1].w) * list[i - 1].h <= static_cast<long long>(list[i].w) * list[i].h);   // ascending
    }
    CHECK(std::count(list.begin(), list.end(), Resolution{1920, 1080}) == 1);
    CHECK(std::count(list.begin(), list.end(), Resolution{320, 200}) == 0);            // too small to be useful
    CHECK(std::count(list.begin(), list.end(), Resolution{1366, 768}) == 1);           // the usual windowed sizes are added
    CHECK(std::count(list.begin(), list.end(), Resolution{3840, 2160}) == 0);          // but not ones the monitor cannot show
    CHECK(std::count(list.begin(), list.end(), Resolution{1280, 1024}) == 1);          // other aspect ratios stay

    CHECK_FALSE(buildResolutionList({}, 0, 0).empty());                                // nothing known: a sane default list
    CHECK_FALSE(buildResolutionList({}, 640, 360).empty());
    for (const Resolution& r : buildResolutionList({}, 0, 0)) CHECK(r.w <= 1920);
}

TEST_CASE("The nearest listed resolution is found, and refresh rates are looked up", "[video][display]") {
    const std::vector<Resolution> list = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}};
    CHECK(nearestResolution(list, 1920, 1080) == 2);
    CHECK(nearestResolution(list, 1280, 720) == 0);
    CHECK(nearestResolution(list, 1700, 950) == 1);
    CHECK(nearestResolution(list, 99999, 99999) == 3);
    CHECK(nearestResolution(list, 100, 100) == 0);
    CHECK(nearestResolution({}, 1, 1) == 0);

    const VideoMode modes[] = {{1920, 1080, 60}, {1920, 1080, 144}, {1920, 1080, 120}, {1280, 720, 75}};
    CHECK(bestRefreshRate(modes, 1920, 1080) == 144);
    CHECK(bestRefreshRate(modes, 1280, 720) == 75);
    CHECK(bestRefreshRate(modes, 800, 600) == 0);
}

TEST_CASE("Only a change of mode or window size needs the keep-these-settings check", "[video][display]") {
    VideoSettings a, b;
    CHECK_FALSE(displayChanged(a, b));
    b.vsync = true; b.msaa = 8; b.renderScale = 0.7f;
    CHECK_FALSE(displayChanged(a, b));
    b = a; b.displayMode = DisplayMode::Fullscreen;
    CHECK(displayChanged(a, b));
    b = a; b.displayMode = DisplayMode::Windowed;
    CHECK(displayChanged(a, b));
    a.displayMode = b.displayMode = DisplayMode::Windowed;
    b.width = 1280; b.height = 720;
    CHECK(displayChanged(a, b));
    a.displayMode = b.displayMode = DisplayMode::Borderless;   // the size is ignored when borderless
    CHECK_FALSE(displayChanged(a, b));
}

TEST_CASE("The display countdown reverts on timeout, on request, and keeps on confirm", "[video][display][revert]") {
    VideoSettings before;
    before.displayMode = DisplayMode::Windowed;
    before.width = 1280; before.height = 720;

    SECTION("timeout") {
        RevertCountdown c;
        CHECK_FALSE(c.pending());
        c.begin(before);
        REQUIRE(c.pending());
        CHECK(c.secondsLeft() == Approx(10.0f));
        CHECK(c.wholeSecondsLeft() == 10);
        for (int i = 0; i < 599; ++i) CHECK(c.tick(1.0f / 60.0f) == RevertCountdown::Outcome::None);   // 9.98 s
        CHECK(c.pending());
        CHECK(c.wholeSecondsLeft() == 1);
        CHECK(c.tick(1.0f / 60.0f) == RevertCountdown::Outcome::Reverted);                              // 10 s
        CHECK_FALSE(c.pending());
        CHECK(c.previous() == before);
        CHECK(c.tick(5.0f) == RevertCountdown::Outcome::None);                                          // nothing after it has ended
    }
    SECTION("one big step past the end") {
        RevertCountdown c;
        c.begin(before);
        CHECK(c.tick(0.5f) == RevertCountdown::Outcome::None);
        CHECK(c.tick(60.0f) == RevertCountdown::Outcome::Reverted);
    }
    SECTION("confirming keeps and stops the clock") {
        RevertCountdown c;
        c.begin(before);
        (void)c.tick(4.0f);
        CHECK(c.keep() == RevertCountdown::Outcome::Kept);
        CHECK_FALSE(c.pending());
        CHECK(c.tick(100.0f) == RevertCountdown::Outcome::None);
        CHECK(c.keep() == RevertCountdown::Outcome::None);
        CHECK(c.revert() == RevertCountdown::Outcome::None);
    }
    SECTION("reverting on request (ESC)") {
        RevertCountdown c;
        c.begin(before);
        CHECK(c.revert() == RevertCountdown::Outcome::Reverted);
        CHECK_FALSE(c.pending());
    }
    SECTION("a second change before confirming keeps the first, known-good, snapshot and restarts the clock") {
        RevertCountdown c;
        c.begin(before);
        (void)c.tick(8.0f);
        VideoSettings second = before;
        second.width = 1600; second.height = 900;
        c.begin(second);
        CHECK(c.previous() == before);
        CHECK(c.secondsLeft() == Approx(10.0f));
    }
    SECTION("bad time steps are ignored") {
        RevertCountdown c;
        c.begin(before);
        CHECK(c.tick(-5.0f) == RevertCountdown::Outcome::None);
        CHECK(c.tick(std::nanf("")) == RevertCountdown::Outcome::None);
        CHECK(c.tick(0.0f) == RevertCountdown::Outcome::None);
        CHECK(c.secondsLeft() == Approx(10.0f));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// HUD options and accessibility
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("The colour-blind palettes keep the two accents apart", "[hud][access]") {
    const HudPalette off = paletteFor(ColorBlindMode::Off);
    CHECK(off == HudPalette{});
    CHECK(off.crimson == glm::vec4(0.902f, 0.224f, 0.275f, 1.0f));      // exactly the HUD's original colours
    CHECK(off.amber == glm::vec4(0.957f, 0.635f, 0.380f, 1.0f));
    CHECK(off.alert == glm::vec4(1.0f, 0.15f, 0.1f, 1.0f));
    CHECK(off.damage == glm::vec4(0.8f, 0.02f, 0.02f, 1.0f));

    const auto luma = [](glm::vec4 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; };
    for (const ColorBlindMode m : {ColorBlindMode::Deuteranopia, ColorBlindMode::Tritanopia}) {
        const HudPalette p = paletteFor(m);
        INFO(static_cast<int>(m));
        CHECK_FALSE(p == off);
        CHECK(glm::distance(glm::vec3(p.crimson), glm::vec3(p.amber)) > 0.5f);            // the two accents stay far apart
        for (const glm::vec4& c : {p.crimson, p.amber, p.alert, p.damage, p.armor, p.empty}) {
            CHECK(c.a == 1.0f);
            for (int i = 0; i < 3; ++i) { CHECK(c[i] >= 0.0f); CHECK(c[i] <= 1.0f); }
        }
    }
    const HudPalette d = paletteFor(ColorBlindMode::Deuteranopia);
    CHECK(d.crimson != off.crimson);                   // deuteranopia moves the red too (tritanopia keeps it: red is safe there)
    CHECK(d.amber.b > d.amber.r);                      // blue instead of amber: a hue a red-green deficiency still sees
    CHECK(std::abs(luma(d.crimson) - luma(d.amber)) > 0.1f);   // and a different brightness too
    const HudPalette t = paletteFor(ColorBlindMode::Tritanopia);
    CHECK(t.amber.g > t.amber.r);                      // green-teal against the red
}

TEST_CASE("Scaling part of the HUD keeps it attached to its anchor", "[hud]") {
    std::vector<OverlayRect> rects = {{{-0.1f, -0.1f}, {0.1f, 0.1f}, {1, 1, 1, 1}},
                                      {{-0.2f, 0.8f}, {0.2f, 0.9f}, {1, 0, 0, 1}},
                                      {{-0.2f, -0.96f}, {0.2f, -0.9f}, {0, 1, 0, 1}}};
    const auto copy = rects;
    scaleRects(rects, 1, {0.0f, 1.0f}, 1.5f);                      // the second one about the top edge
    CHECK(rects[0].min == copy[0].min);                             // rects before `from` are untouched
    CHECK(rects[0].max == copy[0].max);
    CHECK(rects[1].max.y == Approx(1.0f - 0.1f * 1.5f));
    CHECK(rects[1].min.y == Approx(1.0f - 0.2f * 1.5f));
    CHECK(rects[1].min.x == Approx(-0.3f));

    auto bottom = copy;
    scaleRects(bottom, 2, {0.0f, -1.0f}, 1.5f);
    CHECK(bottom[2].min.y == Approx(-1.0f + 0.04f * 1.5f));
    CHECK(bottom[2].max.y == Approx(-1.0f + 0.10f * 1.5f));

    auto none = copy;
    for (const float bad : {1.0f, 0.0f, -2.0f, std::nanf(""), INFINITY}) {
        scaleRects(none, 0, {0, 0}, bad);
        for (std::size_t i = 0; i < none.size(); ++i) { CHECK(none[i].min == copy[i].min); CHECK(none[i].max == copy[i].max); }
    }
    scaleRects(none, 99, {0, 0}, 2.0f);                              // `from` past the end is harmless
    scaleRects(none, 0, {0, 0}, 0.5f);
    CHECK(none[0].max.x == Approx(0.05f));
}

TEST_CASE("Crosshair colours and subtitle sizes", "[hud][access]") {
    CHECK(crosshairRgb(0) == glm::vec3(1.0f));
    CHECK(crosshairRgb(-3) == crosshairRgb(0));
    CHECK(crosshairRgb(99) == crosshairRgb(kCrosshairColorCount - 1));
    std::set<std::string> names;
    for (const CrosshairColor& c : crosshairColors()) {
        CHECK(names.insert(c.name).second);
        for (const char ch : std::string(c.name)) CHECK(ui::hasGlyph(ch));
    }
    CHECK(subtitlePixel(SubtitleSize::Small) < subtitlePixel(SubtitleSize::Medium));
    CHECK(subtitlePixel(SubtitleSize::Medium) < subtitlePixel(SubtitleSize::Large));
    CHECK(subtitlePixel(SubtitleSize::Medium) == 0.0075f);            // the size subtitles always had
}

TEST_CASE("Subtitles stay on screen at every size and aspect ratio", "[hud][access]") {
    const std::string lines[] = {"HELLO", "VANCE HERE. THE HELICOPTER IS TWO MINUTES OUT, KEEP MOVING TO THE ROOF",
                                 std::string(200, 'W')};
    for (const float aspect : {4.0f / 3.0f, 16.0f / 10.0f, 16.0f / 9.0f, 21.0f / 9.0f}) {
        for (const SubtitleSize size : {SubtitleSize::Small, SubtitleSize::Medium, SubtitleSize::Large}) {
            for (const std::string& line : lines) {
                std::vector<OverlayRect> out;
                const ui::SubtitleBox box = ui::drawSubtitle(out, line, aspect, 0.16f, 1.0f, size, 0.55f);
                INFO("aspect " << aspect << " size " << static_cast<int>(size) << " len " << line.size());
                REQUIRE_FALSE(out.empty());
                CHECK(box.min.x >= -1.0f);
                CHECK(box.max.x <= 1.0f);
                CHECK(box.min.y >= -1.0f + 0.16f - 1e-4f);                 // above the cinema bar
                CHECK(box.max.y <= 1.0f);
                CHECK(box.px <= subtitlePixel(size) + 1e-6f);
                for (const OverlayRect& r : out) { CHECK(r.min.x >= -1.0f); CHECK(r.max.x <= 1.0f); CHECK(r.min.y >= -1.0f); CHECK(r.max.y <= 1.0f); }
            }
        }
    }
    // Background opacity 0 draws no box; alpha 0 draws nothing; opacity scales the box.
    std::vector<OverlayRect> a, b, c, d;
    (void)ui::drawSubtitle(a, "HI", 1.78f, 0.0f, 1.0f, SubtitleSize::Medium, 0.0f);
    (void)ui::drawSubtitle(b, "HI", 1.78f, 0.0f, 1.0f, SubtitleSize::Medium, 0.55f);
    (void)ui::drawSubtitle(c, "HI", 1.78f, 0.0f, 0.0f, SubtitleSize::Medium, 0.55f);
    (void)ui::drawSubtitle(d, "HI", 1.78f, 0.0f, 1.0f, SubtitleSize::Medium, 1.0f);
    CHECK(b.size() == a.size() + 1);
    CHECK(c.empty());
    CHECK(b[0].color.a == Approx(0.55f));                              // the default is the old 0.55
    CHECK(d[0].color.a == Approx(1.0f));
}

// ---------------------------------------------------------------------------------------------------------------
// Gameplay and audio rules
// ---------------------------------------------------------------------------------------------------------------

TEST_CASE("Hold mode follows the key, toggle mode flips on each press", "[gameplay]") {
    HoldToggle h;
    CHECK(h.update(true, true, ToggleMode::Hold));
    CHECK(h.update(true, false, ToggleMode::Hold));
    CHECK_FALSE(h.update(false, false, ToggleMode::Hold));
    CHECK_FALSE(h.on());

    HoldToggle t;
    CHECK_FALSE(t.update(false, false, ToggleMode::Toggle));
    CHECK(t.update(true, true, ToggleMode::Toggle));        // press: on
    CHECK(t.update(true, false, ToggleMode::Toggle));       // held: still on
    CHECK(t.update(false, false, ToggleMode::Toggle));      // released: stays on
    CHECK_FALSE(t.update(true, true, ToggleMode::Toggle));  // press again: off
    CHECK_FALSE(t.update(false, false, ToggleMode::Toggle));
    t.update(true, true, ToggleMode::Toggle);
    t.reset();
    CHECK_FALSE(t.on());
    t.update(true, true, ToggleMode::Toggle);
    CHECK_FALSE(t.update(false, false, ToggleMode::Hold));  // switching to hold clears the toggle
    CHECK_FALSE(t.on());
}

TEST_CASE("A toggled sprint ends when you stop moving, but can be armed while standing still", "[gameplay]") {
    HoldToggle s;
    CHECK(s.update(true, true, ToggleMode::Toggle, /*active=*/false));    // armed while standing
    CHECK(s.update(false, false, ToggleMode::Toggle, false));             // still armed: you have not moved yet
    CHECK(s.update(false, false, ToggleMode::Toggle, true));              // moving
    CHECK(s.update(false, false, ToggleMode::Toggle, true));
    CHECK_FALSE(s.update(false, false, ToggleMode::Toggle, false));       // stopped: sprint ends
    CHECK_FALSE(s.update(false, false, ToggleMode::Toggle, true));        // and does not come back by itself
    // A press on the same tick that movement stops turns it off, not on-then-off.
    HoldToggle u;
    u.update(true, true, ToggleMode::Toggle, true);
    u.update(false, false, ToggleMode::Toggle, true);
    CHECK(u.update(true, true, ToggleMode::Toggle, false) == false);
}

TEST_CASE("Mouse smoothing spreads movement without losing any of it", "[gameplay][mouse]") {
    constexpr float dt = 1.0f / 144.0f;
    SECTION("off passes movement straight through") {
        MouseSmoother m;
        const glm::vec2 out = m.filter({5.0f, -3.0f}, dt, 0.0f);
        CHECK(out == glm::vec2(5.0f, -3.0f));
        CHECK(m.pending() == glm::vec2(0.0f));
    }
    SECTION("on: a single flick is delivered over several frames and all of it arrives") {
        MouseSmoother m;
        glm::vec2 total = m.filter({100.0f, 40.0f}, dt, 0.5f);
        CHECK(total.x < 100.0f);                                    // not all at once
        CHECK(total.x > 0.0f);
        for (int i = 0; i < 400; ++i) total += m.filter({0.0f, 0.0f}, dt, 0.5f);
        CHECK(total.x == Approx(100.0f).epsilon(1e-3));
        CHECK(total.y == Approx(40.0f).epsilon(1e-3));
    }
    SECTION("turning it off releases whatever is still pending") {
        MouseSmoother m;
        (void)m.filter({100.0f, 0.0f}, dt, 1.0f);
        const glm::vec2 rest = m.pending();
        const glm::vec2 out = m.filter({0.0f, 0.0f}, dt, 0.0f);
        CHECK(out.x == Approx(rest.x));
        CHECK(m.pending() == glm::vec2(0.0f));
    }
    SECTION("the delay does not depend on the frame rate") {
        const auto remaining = [](float frameDt) {
            MouseSmoother m;
            (void)m.filter({100.0f, 0.0f}, frameDt, 0.5f);
            for (float t = frameDt; t < 0.030f - 1e-6f; t += frameDt) (void)m.filter({0.0f, 0.0f}, frameDt, 0.5f);
            return m.pending().x;
        };
        CHECK(remaining(1.0f / 60.0f) == Approx(remaining(1.0f / 240.0f)).margin(8.0f));
        CHECK(remaining(1.0f / 60.0f) < 100.0f);
    }
    SECTION("bad input is harmless") {
        MouseSmoother m;
        CHECK(m.filter({std::nanf(""), 1.0f}, dt, 0.5f) == glm::vec2(0.0f));
        CHECK(m.filter({1.0f, 1.0f}, std::nanf(""), 0.5f) == glm::vec2(0.0f));
        CHECK(m.filter({1.0f, 1.0f}, -1.0f, 0.5f) == glm::vec2(0.0f));
        const glm::vec2 out = m.filter({1.0f, 1.0f}, dt, std::nanf(""));       // NaN amount means off
        CHECK(std::isfinite(out.x));
        CHECK(std::isfinite(m.pending().x));
        m.reset();
        CHECK(m.pending() == glm::vec2(0.0f));
    }
}

TEST_CASE("Weapon cycling wraps both ways", "[gameplay]") {
    CHECK(cycleWeapon(0, +1, 5) == 1);
    CHECK(cycleWeapon(4, +1, 5) == 0);
    CHECK(cycleWeapon(0, -1, 5) == 4);
    CHECK(cycleWeapon(3, -1, 5) == 2);
    CHECK(cycleWeapon(9, +1, 5) == 0);      // an out-of-range current is wrapped, not trusted
    CHECK(cycleWeapon(2, +1, 0) == 0);
    CHECK(cycleWeapon(0, +1, 1) == 0);
}

TEST_CASE("Reduce flashing limits every strobing effect and changes nothing when off", "[access]") {
    const FlashLimits off = flashLimits(false);
    CHECK(off.blindScale == 1.0f);
    CHECK(off.lightScale == 1.0f);
    CHECK(off.damageFlash == 1.0f);
    CHECK(off.heartbeat);
    CHECK(off.speedLinesRoll);
    CHECK(off.postFlashCap > 100.0f);
    const FlashLimits on = flashLimits(true);
    CHECK(on.blindScale < 0.5f);
    CHECK(on.lightScale < 0.5f);
    CHECK(on.damageFlash < 1.0f);
    CHECK_FALSE(on.heartbeat);
    CHECK_FALSE(on.speedLinesRoll);
    CHECK(on.postFlashCap < 0.5f);
    CHECK(on.postFlashCap > 0.0f);
}

TEST_CASE("Dialogue ducking strength maps to the level the mix ducks to", "[audio]") {
    CHECK(duckLevel(kDefaultDuckStrength) == Approx(0.35f));        // the level the game always used
    CHECK(duckLevel(0.0f) == 1.0f);                                  // 0 = not at all
    CHECK(duckLevel(1.0f) == 0.0f);                                  // 1 = silent
    CHECK(duckLevel(-5.0f) == 1.0f);
    CHECK(duckLevel(5.0f) == 0.0f);
    CHECK(duckLevel(std::nanf("")) == Approx(0.35f));
    CHECK(ui::Settings{}.duck == kDefaultDuckStrength);
    for (float s = 0.0f; s < 0.99f; s += 0.05f) CHECK(duckLevel(s) > duckLevel(s + 0.05f));   // stronger = quieter
}

TEST_CASE("The mix is muted only when the player asked for it and the window is in the background", "[audio]") {
    CHECK(focusGainTarget(true, false) == 0.0f);
    CHECK(focusGainTarget(true, true) == 1.0f);
    CHECK(focusGainTarget(false, false) == 1.0f);
    CHECK(focusGainTarget(false, true) == 1.0f);
}
