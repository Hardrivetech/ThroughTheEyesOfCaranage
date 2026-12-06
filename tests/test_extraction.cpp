#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "game/Briefing.hpp"
#include "game/Extraction.hpp"
#include "game/Level.hpp"
#include "game/SaveSystem.hpp"
#include "game/SessionFlow.hpp"
#include "test_helpers.hpp"
#include "test_mission_helpers.hpp"
#include "ui/Text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr int   kTicks = static_cast<int>(kExtractionDuration * 60.0f);

ExtractionSetup setupAt(glm::vec3 feet, float yaw, float landingY = 0.0f) {
    ExtractionSetup s;
    s.playerFeet = feet;
    s.yaw        = yaw;
    s.landingY   = landingY;
    return s;
}
glm::vec3 facing(float yaw) { return {-std::sin(yaw), 0.0f, -std::cos(yaw)}; }
bool finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool finite(const glm::mat3& m) { return finite(m[0]) && finite(m[1]) && finite(m[2]); }

const std::string kAssets = CARNAGE_ASSET_DIR;

} // namespace

// ---------------------------------------------------------------------------
// The timeline
// ---------------------------------------------------------------------------

TEST_CASE("The pickup fades in from black and out to black, with cinema bars between", "[extraction]") {
    const ExtractionSetup s = setupAt({10.0f, 2.0f, -30.0f}, 0.7f, 2.0f);
    const ExtractionFrame a = sampleExtraction(s, 0.0f), z = sampleExtraction(s, kExtractionDuration);
    CHECK(a.fade == Approx(1.0f));
    CHECK(z.fade == Approx(1.0f));
    CHECK(a.letterbox == Approx(0.0f));
    CHECK(z.letterbox == Approx(0.0f));
    CHECK(sampleExtraction(s, 5.0f).fade == Approx(0.0f));
    CHECK(sampleExtraction(s, 5.0f).letterbox == Approx(1.0f));
    // The cut at 11 s dips through black but never fully: the world is not hidden for long.
    const ExtractionFrame cut = sampleExtraction(s, kExtractionCutTime);
    CHECK(cut.fade > 0.5f);
    CHECK(cut.fade < 1.0f);
    CHECK(sampleExtraction(s, kExtractionCutTime + 0.5f).fade == Approx(0.0f).margin(0.01f));
    for (float t = 0.0f; t <= kExtractionDuration; t += 1.0f / 60.0f) {
        const float f = sampleExtraction(s, t).fade;
        REQUIRE(f >= 0.0f);
        REQUIRE(f <= 1.0f);
    }
}

TEST_CASE("Every frame of the sequence is finite, for any setup and any time", "[extraction][limits]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<ExtractionSetup> setups;
    for (const float yaw : {0.0f, 1.0f, -2.5f, 3.14159f, 100.0f, -100.0f, nan, inf})
        setups.push_back(setupAt({5.0f, 1.0f, 5.0f}, yaw, 1.0f));
    setups.push_back(setupAt({nan, nan, nan}, nan, nan));
    setups.push_back(setupAt({inf, -inf, 1e30f}, 0.0f, inf));
    ExtractionSetup bad = setupAt({0.0f, 0.0f, 0.0f}, 0.0f);
    bad.eyeHeight = nan;
    setups.push_back(bad);
    bad.eyeHeight = -50.0f;
    setups.push_back(bad);
    bad.eyeHeight = 1e9f;
    setups.push_back(bad);

    std::vector<DrawBox> boxes;
    boxes.reserve(kExtractionMaxBoxes);
    for (const ExtractionSetup& s : setups) {
        for (const float t : {-5.0f, 0.0f, 0.001f, 3.3f, 7.0f, 9.0f, 11.0f, 12.5f, 15.0f, 99.0f, nan, inf, -inf}) {
            const ExtractionFrame f = sampleExtraction(s, t);
            REQUIRE(finite(f.eye));
            REQUIRE(finite(f.target));
            REQUIRE(finite(f.heliPos));
            REQUIRE(finite(f.heliAxes));
            REQUIRE(finite(f.vancePos));
            REQUIRE(std::isfinite(f.rotorAngle));
            REQUIRE(std::isfinite(f.fade));
            REQUIRE(std::isfinite(f.time));
            REQUIRE(f.time >= 0.0f);
            REQUIRE(f.time <= kExtractionDuration);
            boxes.clear();
            appendExtractionBoxes(f, boxes);
            for (const DrawBox& b : boxes) {
                REQUIRE(finite(b.center));
                REQUIRE(finite(b.axes));
            }
        }
    }
    // Out-of-range times clamp to the ends, and NaN is the start.
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(sampleExtraction(s, -3.0f).time == 0.0f);
    CHECK(sampleExtraction(s, 500.0f).time == kExtractionDuration);
    CHECK(sampleExtraction(s, nan).time == 0.0f);
}

TEST_CASE("The helicopter lands 14 m ahead of the player, door side towards them, then lifts off", "[extraction][helicopter]") {
    for (const float yaw : {0.0f, 1.0f, -2.0f, kPi / 2.0f}) {
        INFO("yaw " << yaw);
        const glm::vec3 feet{4.0f, 1.0f, -9.0f};
        const ExtractionSetup s = setupAt(feet, yaw, 0.5f);
        const glm::vec3 f = facing(yaw);
        int grounded = 0;
        float lastY = 1e9f;
        for (float t = 0.0f; t <= kExtractionDuration; t += 1.0f / 60.0f) {
            const ExtractionFrame fr = sampleExtraction(s, t);
            if (!fr.grounded) continue;
            ++grounded;
            CHECK(fr.heliPos.x == Approx(feet.x + f.x * 14.0f).margin(1e-3f));   // 14 m: written out, not read from the constant
            CHECK(fr.heliPos.z == Approx(feet.z + f.z * 14.0f).margin(1e-3f));
            CHECK(fr.heliPos.y == Approx(0.5f).margin(1e-4f));           // the skids rest on the ground
            // The cabin door is on the helicopter's left (local -X): it faces back toward the player.
            const glm::vec3 doorSide = fr.heliAxes * glm::vec3(-1.0f, 0.0f, 0.0f);
            CHECK(glm::dot(doorSide, -f) > 0.99f);
            CHECK(glm::dot(fr.heliAxes * glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)) > 0.999f);   // level on the ground
        }
        CHECK(grounded >= 150);                          // down for about three seconds
        CHECK(grounded <= 220);

        const ExtractionFrame begin = sampleExtraction(s, 0.0f), end = sampleExtraction(s, kExtractionDuration);
        CHECK(glm::length(begin.heliPos - feet) > 90.0f);     // it starts far off and high
        CHECK(begin.heliPos.y > 30.0f);
        CHECK(end.heliPos.y > 50.0f);                          // and ends high above
        // It comes down monotonically onto the pad.
        for (float t = 6.0f; t < 8.0f; t += 1.0f / 60.0f) {
            const float y = sampleExtraction(s, t).heliPos.y;
            REQUIRE(y <= lastY + 1e-4f);
            lastY = y;
        }
    }
}

TEST_CASE("The helicopter never jumps: it moves a bounded distance every tick", "[extraction][helicopter]") {
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.3f);
    ExtractionFrame prev = sampleExtraction(s, 0.0f);
    float most = 0.0f, mostTurn = 0.0f;
    for (int i = 1; i <= kTicks; ++i) {
        const ExtractionFrame f = sampleExtraction(s, static_cast<float>(i) / 60.0f);
        most = std::max(most, glm::length(f.heliPos - prev.heliPos));
        // its nose swings no faster than a quarter turn a second
        const glm::vec3 a = prev.heliAxes * glm::vec3(0, 0, 1), b = f.heliAxes * glm::vec3(0, 0, 1);
        mostTurn = std::max(mostTurn, std::acos(std::clamp(glm::dot(a, b), -1.0f, 1.0f)));
        CHECK(f.rotorAngle > prev.rotorAngle);            // the rotor never stops or runs backwards
        prev = f;
    }
    CHECK(most < 1.5f);                                    // under 90 m/s
    CHECK(mostTurn < (kPi / 2.0f) / 60.0f * 2.0f);
}

TEST_CASE("The door slides open once it has landed, with Vance in it, and shuts before take-off", "[extraction][door]") {
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.0f);
    for (const float t : {0.0f, 3.0f, 6.0f, 6.5f}) CHECK(sampleExtraction(s, t).doorOpen == 0.0f);
    CHECK(sampleExtraction(s, 9.0f).doorOpen == Approx(1.0f));
    for (const float t : {12.0f, 14.0f, kExtractionDuration}) CHECK(sampleExtraction(s, t).doorOpen == 0.0f);

    int visible = 0;
    for (float t = 0.0f; t <= kExtractionDuration; t += 1.0f / 60.0f) {
        const ExtractionFrame f = sampleExtraction(s, t);
        if (f.vanceVisible) {
            ++visible;
            CHECK(f.doorOpen > 0.5f);                       // she only appears in an open door
            CHECK(f.grounded);                              // and only on the ground
            CHECK(t >= 8.4f);
            CHECK(t < 11.2f);
            // She faces the player: her forward is the direction back along the player's heading.
            const glm::vec3 her{-std::sin(f.vanceYaw), 0.0f, -std::cos(f.vanceYaw)};
            CHECK(glm::dot(her, -facing(0.0f)) > 0.99f);
            // And she stands in the cabin, not on the ground beside it.
            CHECK(f.vancePos.y > f.heliPos.y + 0.5f);
        }
    }
    CHECK(visible > 150);
    CHECK(visible < 240);
    CHECK_FALSE(sampleExtraction(s, 0.0f).vanceVisible);
    CHECK_FALSE(sampleExtraction(s, kExtractionDuration).vanceVisible);
}

TEST_CASE("Turning the player turns the whole scene with them", "[extraction]") {
    // Rotating the setup's yaw about the player rotates everything else the same way: distances are unchanged.
    const glm::vec3 feet{20.0f, 0.0f, 20.0f};
    const ExtractionSetup a = setupAt(feet, 0.0f), b = setupAt(feet, 2.1f);
    for (const float t : {0.0f, 4.0f, 7.0f, 9.5f, 12.0f, 14.0f}) {
        const ExtractionFrame fa = sampleExtraction(a, t), fb = sampleExtraction(b, t);
        INFO("t " << t);
        CHECK(glm::length(fa.heliPos - feet) == Approx(glm::length(fb.heliPos - feet)).margin(1e-2f));
        CHECK(glm::length(fa.eye - feet) == Approx(glm::length(fb.eye - feet)).margin(0.05f));   // (the downwash shake is in world axes)
        CHECK(fa.fade == Approx(fb.fade));
        CHECK(fa.subtitle == fb.subtitle);
    }
}

TEST_CASE("The camera starts at the player's eyes, walks up to the door, then cuts to a wide shot outside", "[extraction][camera]") {
    const glm::vec3 feet{3.0f, 0.0f, 3.0f};
    const ExtractionSetup s = setupAt(feet, 0.4f);
    const ExtractionFrame a = sampleExtraction(s, 0.0f);
    CHECK(a.eye.x == Approx(feet.x).margin(0.05f));
    CHECK(a.eye.y == Approx(feet.y + 1.7f).margin(0.05f));
    CHECK(a.eye.z == Approx(feet.z).margin(0.05f));
    CHECK(a.fovDegrees == Approx(70.0f));

    const ExtractionFrame walk = sampleExtraction(s, 10.5f);
    const ExtractionFrame door = sampleExtraction(s, 9.0f);
    CHECK(glm::length(walk.eye - walk.heliPos) < glm::length(a.eye - sampleExtraction(s, 0.0f).heliPos));   // closer than at the start
    CHECK(glm::length(sampleExtraction(s, 10.9f).eye - sampleExtraction(s, 10.9f).heliPos) < 6.0f);        // right at the door
    CHECK(door.eye.y == Approx(feet.y + 1.7f).margin(0.1f));                                                  // at eye height all the way

    const ExtractionFrame before = sampleExtraction(s, kExtractionCutTime - 0.01f), after = sampleExtraction(s, kExtractionCutTime + 0.01f);
    CHECK(glm::length(before.eye - after.eye) > 3.0f);     // the cut is a different position
    CHECK(after.fovDegrees < before.fovDegrees);           // and a longer lens
    CHECK(glm::length(after.eye - after.heliPos) > 8.0f);  // outside, looking at the helicopter

    for (float t = 0.0f; t <= kExtractionDuration; t += 1.0f / 60.0f) {
        const ExtractionFrame f = sampleExtraction(s, t);
        REQUIRE(glm::length(f.target - f.eye) > 0.5f);      // always looking at something
        // the player's view is never straight up or down (a roll-free look-at stays defined)
        REQUIRE(std::abs(glm::normalize(f.target - f.eye).y) < 0.999f);
    }
}

TEST_CASE("A level on higher ground gets a helicopter on that ground", "[extraction][helicopter]") {
    const ExtractionSetup s = setupAt({0.0f, 10.0f, 0.0f}, 0.0f, 13.0f);
    for (float t = kExtractionDuration * 0.6f; t < kExtractionDuration * 0.7f; t += 1.0f / 60.0f) {
        const ExtractionFrame f = sampleExtraction(s, t);
        if (f.grounded) CHECK(f.heliPos.y == Approx(13.0f));
    }
}

// ---------------------------------------------------------------------------
// Subtitles
// ---------------------------------------------------------------------------

TEST_CASE("The subtitles are Vance's, in order, readable and drawable", "[extraction][subtitles]") {
    const auto lines = extractionLines();
    REQUIRE(lines.size() >= 3);
    float lastEnd = -1.0f;
    for (const ExtractionLine& l : lines) {
        const std::string text = l.text;
        INFO(text);
        CHECK(text.rfind("VANCE:", 0) == 0);
        CHECK(text.size() <= 90);
        CHECK(l.start >= lastEnd);                          // no two lines at once
        CHECK(l.end - l.start >= 2.0f);                     // long enough to read
        CHECK(l.end <= kExtractionDuration);
        lastEnd = l.end;
        for (const char c : text) CHECK(ui::hasGlyph(c));   // the HUD font has every character
    }
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.0f);
    CHECK(sampleExtraction(s, 0.5f).subtitle == -1);
    CHECK(sampleExtraction(s, 3.0f).subtitle == 0);
    CHECK(sampleExtraction(s, 9.0f).subtitle == 1);
    CHECK(sampleExtraction(s, 12.0f).subtitle == 2);
    CHECK(sampleExtraction(s, 14.8f).subtitle == -1);
    for (float t = 0.0f; t <= kExtractionDuration; t += 1.0f / 60.0f) {
        const ExtractionFrame f = sampleExtraction(s, t);
        REQUIRE(f.subtitleAlpha >= 0.0f);
        REQUIRE(f.subtitleAlpha <= 1.0f);
        if (f.subtitle < 0) REQUIRE(f.subtitleAlpha == 0.0f);
    }
    // A line fades in and out rather than popping.
    CHECK(sampleExtraction(s, lines[1].start + 0.01f).subtitleAlpha < 0.1f);
    CHECK(sampleExtraction(s, (lines[1].start + lines[1].end) * 0.5f).subtitleAlpha == Approx(1.0f));
    CHECK(sampleExtraction(s, lines[1].end - 0.01f).subtitleAlpha < 0.1f);
}

// ---------------------------------------------------------------------------
// The boxes
// ---------------------------------------------------------------------------

TEST_CASE("The helicopter is built from a bounded number of sound boxes, with no allocation once reserved", "[extraction][boxes]") {
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.2f);
    std::vector<DrawBox> boxes;
    boxes.reserve(kExtractionMaxBoxes);
    const DrawBox* data = boxes.data();
    std::size_t with = 0, without = 0;
    for (float t = 0.0f; t <= kExtractionDuration; t += 0.1f) {
        const ExtractionFrame f = sampleExtraction(s, t);
        boxes.clear();
        appendExtractionBoxes(f, boxes);
        REQUIRE(boxes.size() <= kExtractionMaxBoxes);
        REQUIRE(boxes.data() == data);                      // never grew: nothing was allocated
        (f.vanceVisible ? with : without) = boxes.size();
        for (const DrawBox& b : boxes) {
            REQUIRE(b.half.x > 0.0f);
            REQUIRE(b.half.y > 0.0f);
            REQUIRE(b.half.z > 0.0f);
            // axes are a rotation: orthonormal columns
            REQUIRE(glm::length(b.axes[0]) == Approx(1.0f).margin(1e-4f));
            REQUIRE(glm::length(b.axes[1]) == Approx(1.0f).margin(1e-4f));
            REQUIRE(glm::length(b.axes[2]) == Approx(1.0f).margin(1e-4f));
            REQUIRE(glm::dot(b.axes[0], b.axes[1]) == Approx(0.0f).margin(1e-4f));
            REQUIRE(glm::dot(b.axes[1], b.axes[2]) == Approx(0.0f).margin(1e-4f));
        }
    }
    CHECK(without >= 30);                                   // a real helicopter: cabin, tail, rotors, skids
    CHECK(with > without);                                  // and Vance adds her boxes
}

TEST_CASE("The rotor spins, the door panel slides and the whole helicopter moves with the frame", "[extraction][boxes]") {
    const ExtractionSetup s = setupAt({0.0f, 0.0f, 0.0f}, 0.0f);
    const auto build = [&](float t) {
        std::vector<DrawBox> b;
        appendExtractionBoxes(sampleExtraction(s, t), b);
        return b;
    };
    const auto blade = [](const std::vector<DrawBox>& b) {
        for (const DrawBox& x : b) if (x.half.x > 5.0f) return x;
        FAIL("no rotor blade");
        return DrawBox{};
    };
    const DrawBox b1 = blade(build(2.0f)), b2 = blade(build(2.0f + 1.0f / 60.0f));
    CHECK(glm::length(b1.axes[0] - b2.axes[0]) > 0.05f);    // it turned between two ticks
    CHECK(glm::length(b1.center - b2.center) < 2.0f);       // while the helicopter flew a little

    // The door panel (red, long, thin) is further forward open than shut.
    const auto door = [](const std::vector<DrawBox>& b) {
        for (const DrawBox& x : b) if (x.color.r > 0.5f && x.half.x < 0.06f && x.half.y > 1.0f) return x;
        FAIL("no door");
        return DrawBox{};
    };
    const glm::vec3 shut = door(build(5.0f)).center - sampleExtraction(s, 5.0f).heliPos;
    const glm::vec3 open = door(build(9.0f)).center - sampleExtraction(s, 9.0f).heliPos;
    CHECK(glm::length(shut - open) > 1.0f);
}

// ---------------------------------------------------------------------------
// The player and the session
// ---------------------------------------------------------------------------

TEST_CASE("The player runs the sequence on the tick, ends it exactly once, and skips at once", "[extraction][player]") {
    ExtractionPlayer p;
    CHECK_FALSE(p.active());
    CHECK_FALSE(p.update(kDt, false));                      // not started: nothing happens
    p.start(setupAt({0.0f, 0.0f, 0.0f}, 0.0f));
    REQUIRE(p.active());
    int ends = 0, ticks = 0;
    while (p.active() && ticks < 5000) {
        ++ticks;
        if (p.update(kDt, false)) ++ends;
    }
    CHECK(ends == 1);
    CHECK(ticks >= kTicks - 1);
    CHECK(ticks <= kTicks + 1);
    CHECK_FALSE(p.active());
    CHECK(p.time() == kExtractionDuration);
    CHECK_FALSE(p.update(kDt, false));                      // over: no second "ended"
    CHECK_FALSE(p.update(kDt, true));

    // Skipping at any moment ends it on that tick.
    for (const int at : {0, 1, 60, 450, 899}) {
        ExtractionPlayer q;
        q.start(setupAt({0.0f, 0.0f, 0.0f}, 0.0f));
        for (int i = 0; i < at; ++i) REQUIRE_FALSE(q.update(kDt, false));
        CHECK(q.update(kDt, true));
        CHECK_FALSE(q.active());
    }

    // It can be started again from the top, and a NaN or negative step does not move time.
    p.start(setupAt({1.0f, 0.0f, 1.0f}, 1.0f));
    CHECK(p.active());
    CHECK(p.time() == 0.0f);
    CHECK_FALSE(p.update(std::numeric_limits<float>::quiet_NaN(), false));
    CHECK_FALSE(p.update(-1.0f, false));
    CHECK(p.time() == 0.0f);
    p.stop();
    CHECK_FALSE(p.active());
}

TEST_CASE("The render frame interpolates between ticks", "[extraction][player]") {
    ExtractionPlayer p;
    p.start(setupAt({0.0f, 0.0f, 0.0f}, 0.0f));
    for (int i = 0; i < 300; ++i) (void)p.update(kDt, false);       // 5 s in
    const ExtractionFrame a = p.frame(0.0f), m = p.frame(0.5f), b = p.frame(1.0f);
    CHECK(a.time == Approx(5.0f - kDt).margin(1e-4f));
    CHECK(b.time == Approx(5.0f).margin(1e-4f));
    CHECK(m.time == Approx(5.0f - kDt * 0.5f).margin(1e-4f));
    CHECK(p.frame(std::numeric_limits<float>::quiet_NaN()).time == Approx(b.time));   // a bad alpha is the latest tick
    CHECK(p.frame(-3.0f).time == Approx(a.time));
    CHECK(p.frame(9.0f).time == Approx(b.time));
}

TEST_CASE("Completing a level plays the pickup, recording the mission first, then the briefing", "[extraction][session]") {
    for (const bool skip : {false, true}) {
        const std::string how = skip ? "skipped" : "played";
        INFO(how);
        Scratch tmp(skip ? "extract_skip" : "extract_play");
        SessionConfig cfg;
        cfg.assetDir = kAssets;
        cfg.saveDir = (tmp.path / "saves").string();
        cfg.firstLevel = "kodiak_whiteout";
        GameSession s{cfg};
        REQUIRE(s.start());
        s.viewYaw = 0.5f;
        const glm::vec3 where = s.player.position();

        killSector(s, 0);
        killSector(s, 1);
        pump(s);
        REQUIRE(s.levelComplete);
        CHECK_FALSE(s.extraction.active());                 // nothing starts until the completion is stepped
        CHECK_FALSE(s.progress.isComplete("kodiak_whiteout"));

        CompletionStep step = s.updateCompletion(kDt);
        CHECK(s.progress.isComplete("kodiak_whiteout"));    // recorded on the very first step, before the cutscene
        const auto save = readSave(slotPath(1, cfg.saveDir));
        REQUIRE(save.has_value());
        CHECK(save->completedLevels == std::vector<std::string>{"kodiak_whiteout"});
        CHECK(save->levelId == "kodiak_whiteout");          // quitting now loses nothing

        // The pickup was set up from where the player stood and which way they faced.
        CHECK(s.extraction.setup().playerFeet == where);
        CHECK(s.extraction.setup().yaw == 0.5f);
        CHECK(s.extraction.setup().eyeHeight > 1.0f);
        CHECK(s.extraction.setup().landingY == Approx(0.02f).margin(0.05f));   // the road at the arrival

        if (skip) {
            step = s.updateCompletion(kDt, true);           // ESC, Space or Enter
            CHECK(step == CompletionStep::Briefing);
            CHECK_FALSE(s.extraction.active());
        } else {
            int waiting = 0;
            while (step == CompletionStep::Waiting && waiting < 2000) {
                CHECK(s.extraction.active());
                step = s.updateCompletion(kDt);
                ++waiting;
            }
            CHECK(waiting >= kTicks - 3);
            CHECK(step == CompletionStep::Briefing);
        }
        CHECK(s.briefing.active());
        CHECK(s.briefing.data().beats.size() == 3);
        BriefingInput in;
        in.skip = true;
        for (int i = 0; i < 100 && s.briefing.active(); ++i) if (s.briefing.update(kDt, in).ended) break;
        CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
        CHECK(s.levelId() == "kodiak_hub");
        CHECK(glm::length(s.player.position() - glm::vec3(0.0f, 0.2f, 40.0f)) < 0.5f);   // on the HQ helipad
    }
}

TEST_CASE("Level 01 now ends with the pickup and lands you at the HQ helipad", "[extraction][session]") {
    Scratch tmp("extract_l01");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "level01_escape";
    GameSession s{cfg};
    REQUIRE(s.start());
    s.markComplete();
    CHECK(s.updateCompletion(kDt) == CompletionStep::Waiting);
    CHECK(s.extraction.active());
    CHECK(s.updateCompletion(kDt, true) == CompletionStep::Briefing);
    CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
    CHECK(s.levelId() == "kodiak_hub");
    CHECK(glm::length(s.player.position() - glm::vec3(0.0f, 0.2f, 40.0f)) < 0.5f);
    CHECK(s.progress.isComplete("level01_escape"));
}

TEST_CASE("Restarting or loading while the helicopter is in the air cancels it cleanly", "[extraction][session]") {
    Scratch tmp("extract_restart");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_whiteout";
    GameSession s{cfg};
    REQUIRE(s.start());
    s.markComplete();
    for (int i = 0; i < 120; ++i) CHECK(s.updateCompletion(kDt) == CompletionStep::Waiting);
    CHECK(s.extraction.active());
    s.markComplete();                                       // asking again does not restart the cutscene
    CHECK(s.extraction.time() == Approx(2.0f).margin(0.05f));

    s.restartLevel();
    CHECK_FALSE(s.extraction.active());
    CHECK_FALSE(s.levelComplete);
    // A second completion plays a fresh cutscene from the top.
    s.markComplete();
    CHECK(s.updateCompletion(kDt) == CompletionStep::Waiting);
    CHECK(s.extraction.active());
    CHECK(s.extraction.time() < 0.05f);
}
