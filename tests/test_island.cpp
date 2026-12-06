#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/Material.hpp"
#include "game/Level.hpp"
#include "game/Briefing.hpp"
#include "game/HudState.hpp"
#include "game/LevelAudit.hpp"
#include "game/LevelGraph.hpp"
#include "game/Movement.hpp"
#include "game/SessionFlow.hpp"
#include "game/Triggers.hpp"
#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_set>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;

namespace {

constexpr float kPi = 3.14159265358979f;
const std::string kAssets = CARNAGE_ASSET_DIR;
const std::string kIslandPath = kAssets + "/levels/kodiak_island.lvl";
constexpr const char* kPois[] = {"docks", "relay_tower", "fuel_depot", "cannery", "radar_station", "old_bunker"};

LevelLoad loadIsland() { return loadLevelFile(kIslandPath); }

std::string describe(const Block& b) {
    std::ostringstream o;
    o << "block min=" << b.min.x << "," << b.min.y << " max=" << b.max.x << "," << b.max.y << " top=" << b.topHeight()
      << " mat=" << materialName(b.material);
    return o.str();
}

// The highest surface at (x, z), or -infinity.
float heightAt(const World& w, float x, float z) {
    const auto g = w.ground({x, z}, 1000.0f);
    return g ? g->height : -std::numeric_limits<float>::infinity();
}

bool inHazard(const LevelData& level, glm::vec3 feet) {
    return std::any_of(level.triggers.begin(), level.triggers.end(), [&](const TriggerVolume& t) {
        return t.action == TriggerAction::Respawn && t.contains(feet);
    });
}

} // namespace

// ---------------------------------------------------------------------------
// The respawn hazard record
// ---------------------------------------------------------------------------

TEST_CASE("do=respawn makes a repeating hazard volume", "[island][trigger]") {
    const LevelLoad r = parseLevel("level name=t\nspawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n"
                                   "trigger when=enter min=-100,-50,-100 max=100,-2,100 do=respawn\n");
    REQUIRE(r.clean());
    REQUIRE(r.level.triggers.size() == 1);
    const TriggerVolume& t = r.level.triggers[0];
    CHECK(t.action == TriggerAction::Respawn);
    CHECK(t.condition == TriggerCondition::PlayerEnters);
    CHECK(t.repeats);
    CHECK(t.contains({0.0f, -10.0f, 0.0f}));
    CHECK_FALSE(t.contains({0.0f, 0.0f, 0.0f}));
}

TEST_CASE("do=respawn needs a volume, and a malformed one is reported", "[island][trigger][malformed]") {
    const std::string base = "level name=t\nspawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n";
    const auto issue = [&](const std::string& line) {
        const LevelLoad r = parseLevel(base + line + "\n");
        const auto it = std::find_if(r.issues.begin(), r.issues.end(), [](const rec::Issue& i) { return i.line == 4; });
        return std::pair{it == r.issues.end() ? std::string{} : it->message, r.level.triggers.size()};
    };
    const auto [a, na] = issue("trigger when=sector_cleared sector=0 do=respawn");
    CHECK(a.find("only works with when=enter") != std::string::npos);
    CHECK(na == 0);
    const auto [b, nb] = issue("trigger when=enter do=respawn");
    CHECK(b.find("missing 'min'") != std::string::npos);
    CHECK(nb == 0);
    const auto [c, nc] = issue("trigger when=enter min=0,0,0 max=1,1,1 do=respawn door=3");
    CHECK(c.find("unknown key 'door'") != std::string::npos);
    CHECK(nc == 0);
    const auto [d, nd] = issue("trigger when=enter min=1,1,1 max=0,0,0 do=respawn");
    CHECK(d.find("must not be below") != std::string::npos);
    CHECK(nd == 0);
}

TEST_CASE("A respawn hazard fires every time it is entered; other triggers fire once", "[island][trigger]") {
    TriggerSystem ts;
    TriggerVolume hazard;
    hazard.min = {-10, -10, -10};
    hazard.max = {10, -1, 10};
    hazard.action = TriggerAction::Respawn;
    hazard.repeats = true;
    TriggerVolume checkpoint = hazard;
    checkpoint.action = TriggerAction::Checkpoint;
    checkpoint.repeats = false;
    ts.add(hazard);
    ts.add(checkpoint);

    const auto none = [](int) { return 1; };
    int respawns = 0, checkpoints = 0;
    for (int i = 0; i < 5; ++i)
        for (const TriggerEvent& e : ts.update({0.0f, -5.0f, 0.0f}, none)) {
            respawns    += e.action == TriggerAction::Respawn;
            checkpoints += e.action == TriggerAction::Checkpoint;
        }
    CHECK(respawns == 5);       // every tick while inside
    CHECK(checkpoints == 1);    // once
    CHECK(ts.update({0.0f, 5.0f, 0.0f}, none).empty());   // back on dry land: nothing
    CHECK(ts.update({0.0f, -5.0f, 0.0f}, none).size() == 1);   // and in again: the hazard fires again
}

TEST_CASE("A respawn volume in an included file is turned and moved with it", "[island][trigger][include]") {
    const IncludeReader reader = [](std::string_view path) -> std::optional<std::string> {
        if (path == "levels/pois/p.lvl") return std::string("trigger when=enter min=0,-9,0 max=10,-2,4 do=respawn\n");
        return std::nullopt;
    };
    const LevelLoad r = parseLevel("level name=t\nspawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n"
                                   "include path=levels/pois/p.lvl offset=100,0,50 yaw=90\n", reader);
    REQUIRE(r.clean());
    REQUIRE(r.level.triggers.size() == 1);
    const TriggerVolume& t = r.level.triggers[0];
    CHECK(t.repeats);
    CHECK(t.action == TriggerAction::Respawn);
    // (x, z) -> (z, -x), then + (100, 50): x 0..10, z 0..4  ->  x 100..104, z 40..50.
    CHECK(t.min.x == Approx(100.0f));
    CHECK(t.max.x == Approx(104.0f));
    CHECK(t.min.z == Approx(40.0f));
    CHECK(t.max.z == Approx(50.0f));
    CHECK(t.min.y == Approx(-9.0f));
    CHECK(t.max.y == Approx(-2.0f));
}

// ---------------------------------------------------------------------------
// The shipped island: it loads, audits clean, and links
// ---------------------------------------------------------------------------

TEST_CASE("kodiak_island and every POI file load cleanly", "[island][level]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.opened);
    for (const rec::Issue& i : r.issues) FAIL_CHECK(rec::describe(i, kIslandPath));
    CHECK(r.clean());
    CHECK(r.level.name == "kodiak_island");
    // Every POI is a separate file under levels/pois, composed with an include.
    for (const char* poi : kPois) {
        INFO(poi);
        const std::string rel = std::string("levels/pois/") + poi + ".lvl";
        CHECK(std::find(r.level.includedFiles.begin(), r.level.includedFiles.end(), rel) != r.level.includedFiles.end());
    }
    CHECK(r.level.includedFiles.size() == std::size(kPois));
}

TEST_CASE("The island has no coplanar top faces, in the main file or any include", "[island][audit][coplanar]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const auto blocks = r.level.world.blocks();
    REQUIRE(blocks.size() > 400);
    for (const CoplanarTops& c : findCoplanarTops(blocks))
        FAIL_CHECK("[" + describe(blocks[c.a]) + "] and [" + describe(blocks[c.b]) + "] share a top at y=" + std::to_string(c.height));
    CHECK(findCoplanarTops(blocks).empty());

    // Each POI on its own, too, so a problem is caught where it is written.
    for (const char* poi : kPois) {
        INFO(poi);
        const LevelLoad p = loadLevelFile(kAssets + "/levels/pois/" + poi + ".lvl");
        REQUIRE(p.opened);
        const auto pb = p.level.world.blocks();
        for (const CoplanarTops& c : findCoplanarTops(pb))
            FAIL_CHECK(std::string(poi) + ": [" + describe(pb[c.a]) + "] and [" + describe(pb[c.b]) + "] share a top");
        CHECK(findCoplanarTops(pb).empty());
    }
}

TEST_CASE("No interior of the island or its POIs can collect snow", "[island][audit][snow]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    REQUIRE(r.level.environment.snow > 0.0f);
    const auto blocks = r.level.world.blocks();
    std::set<std::size_t> reported;
    for (const SnowyInterior& s : findSnowyInteriors(blocks))
        if (reported.insert(s.block).second)
            FAIL_CHECK("[" + describe(blocks[s.block]) + "] is an interior floor (roof at y=" + std::to_string(s.roofBase) + ")");
    CHECK(findSnowyInteriors(blocks).empty());

    // The new rooms really are rooms with a safe floor: a roofed tile floor in each.
    int tileRooms = 0;
    for (const Block& b : blocks)
        if (b.material == Material::Tile && b.visible && b.topHeight() > 0.0f) ++tileRooms;
    CHECK(tileRooms >= 5);   // docks warehouse, fuel office, cannery, radar hut and the bunker
}

TEST_CASE("The island's level network passes the link check with no problems", "[island][graph]") {
    const LevelGraphReport r = checkLevelGraph(kAssets, "kodiak_island");
    for (const std::string& p : r.problems) FAIL_CHECK(p);
    CHECK(r.ok());
    CHECK(r.problems.empty());
    CHECK(r.levels.size() == 4);
}

TEST_CASE("The six POIs each bring a door, a guard sector, a spawn and a checkpoint", "[island][include]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    CHECK(L.world.doorIds() == std::vector<int>{10, 20, 30, 40, 50, 60});
    std::set<int> sectors;
    for (const EnemySpawn& e : L.enemies) if (e.sector >= 0) sectors.insert(e.sector);
    CHECK(sectors == std::set<int>{0, 1, 2, 3, 4, 5});
    for (const char* name : {"dock_landing", "relay_gate", "fuel_gate", "cannery_gate", "radar_gate", "bunker_gate"}) {
        INFO(name);
        CHECK(L.hasSpawn(name));
    }
    // Each sector has an opener for its own door. The one exception is the relay compound (sector 1): its
    // guards are all inside the fence, so the radar crew (sector 4) opens its gate; see "Operation Blackout" below.
    for (int sector = 0; sector < 6; ++sector) {
        const int opener = sector == 1 ? 4 : sector;
        int openers = 0;
        for (const TriggerVolume& t : L.triggers)
            openers += t.action == TriggerAction::OpenDoor && t.condition == TriggerCondition::SectorCleared && t.sector == opener &&
                       t.param == 10 + 10 * sector;
        INFO("sector " << sector);
        CHECK(openers == 1);
    }
    // Every door is hazard-striped, and there is a checkpoint near each new POI's entrance.
    for (const Block& b : L.world.blocks()) if (b.door >= 0) CHECK(b.material == Material::HazardTrim);
    for (const char* gate : {"fuel_gate", "cannery_gate", "radar_gate", "bunker_gate"}) {
        INFO(gate);
        const glm::vec3 g = L.spawnPoint(gate).pos;
        bool near = false;
        for (const TriggerVolume& t : L.triggers)
            if (t.action == TriggerAction::Checkpoint && glm::length(glm::vec2(t.point.x - g.x, t.point.z - g.z)) < 45.0f) near = true;
        CHECK(near);
    }
}

// ---------------------------------------------------------------------------
// Coastline: stepped rock, no walls, a freezing sea
// ---------------------------------------------------------------------------

TEST_CASE("The old boxy perimeter walls are gone", "[island][coast]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const auto blocks = r.level.world.blocks();
    for (const Block& b : blocks) {
        // The walls were 20 m thick and 45 m high, and ran the whole length of the basin. Nothing is
        // anywhere near that tall any more, and nothing long and thin stands as a barrier.
        CHECK(b.topHeight() < 40.0f);
        const float len = std::max(b.max.x - b.min.x, b.max.y - b.min.y);
        const float thick = std::min(b.max.x - b.min.x, b.max.y - b.min.y);
        if (b.topHeight() > 4.0f && b.visible) CHECK(len < 400.0f);
        if (b.topHeight() > 4.0f && len > 100.0f && b.visible) CHECK(thick > 5.0f);   // only the retaining wall is long, and it is 100 m
    }
}

TEST_CASE("The coast steps down to the sea on every side", "[island][coast]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;

    // Walk outward from the edge of the basin along several lines and record the surface height every
    // metre. On a stepped coast it never goes back up, it drops in at least three plateaus, and it
    // ends in the sea.
    struct Line { glm::vec2 from, dir; const char* name; };
    const Line lines[] = {
        {{-499.0f, -300.0f}, {-1.0f, 0.0f}, "west"},   {{-499.0f, -800.0f}, {-1.0f, 0.0f}, "west (north)"},
        {{-499.0f, -50.0f}, {-1.0f, 0.0f}, "west (south)"},
        {{499.0f, -700.0f}, {1.0f, 0.0f}, "east"},      {{499.0f, -1000.0f}, {1.0f, 0.0f}, "east (north)"},
        {{499.0f, -100.0f}, {1.0f, 0.0f}, "east (south)"},
        {{0.0f, -1299.0f}, {0.0f, -1.0f}, "north"},     {{-250.0f, -1299.0f}, {0.0f, -1.0f}, "north (west)"},
        {{300.0f, -1299.0f}, {0.0f, -1.0f}, "north (east)"},
    };
    for (const Line& l : lines) {
        INFO(l.name);
        std::vector<float> profile;
        for (float d = 0.0f; d <= 140.0f; d += 1.0f) profile.push_back(heightAt(w, l.from.x + l.dir.x * d, l.from.y + l.dir.y * d));
        REQUIRE(std::isfinite(profile.front()));
        CHECK(profile.front() == Approx(0.0f).margin(0.05));            // it starts on the island
        for (std::size_t i = 1; i < profile.size(); ++i) CHECK(profile[i] <= profile[i - 1] + 1e-4f);   // it never climbs back up
        std::set<float> plateaus;
        for (const float h : profile) plateaus.insert(std::round(h * 100.0f) / 100.0f);
        CHECK(plateaus.size() >= 4);                                     // island, three steps, sea
        CHECK(profile.back() == Approx(-6.0f).margin(0.01));            // and ends in the sea
        // Each drop is a step a player can fall down, not a cliff of more than 2 m (until the sea).
        for (std::size_t i = 1; i < profile.size(); ++i)
            if (profile[i] > -5.9f) CHECK(profile[i - 1] - profile[i] <= 2.0f);
    }
}

TEST_CASE("The coastline is jagged: neighbouring stretches do not line up", "[island][coast]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;
    // How far out the first ledge reaches along the west coast, every 40 m.
    std::set<int> reaches;
    for (float z = -1280.0f; z < 80.0f; z += 40.0f) {
        float out = 0.0f;
        for (float d = 0.0f; d < 80.0f; d += 0.5f)
            if (heightAt(w, -500.0f - d, z) > -1.6f) out = d;
        reaches.insert(static_cast<int>(std::lround(out)));
    }
    CHECK(reaches.size() >= 8);   // a straight cliff would give one value
}

TEST_CASE("The sea is a big slab of water_ice, and the ravine bed is ice too", "[island][coast][material]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;
    const Block* sea = nullptr;
    for (const Block& b : w.blocks())
        if (b.material == Material::WaterIce && b.max.x - b.min.x > 2000.0f) sea = &b;
    REQUIRE(sea != nullptr);
    CHECK(sea->topHeight() == Approx(-6.0f));
    CHECK(sea->min.x < -1000.0f);
    CHECK(sea->max.x > 1000.0f);
    CHECK(sea->min.y < -1800.0f);          // well past the north coast
    CHECK(sea->max.y > 600.0f);            // and the beach
    // The ravine bed.
    const auto bed = w.ground({100.0f, -550.0f}, 10.0f);
    REQUIRE(bed.has_value());
    CHECK(bed->height == Approx(-3.5f));
    CHECK(bed->material == Material::WaterIce);
    // Nothing stands below the sea or floats above it: every block on the coast reaches down to the water.
    for (const Block& b : w.blocks())
        if (b.visible && b.door < 0 && b.min.x < -505.0f && b.max.x < -499.0f && b.material != Material::WaterIce && b.topHeight() <= -1.0f)
            CHECK(b.base <= -6.0f);
}

TEST_CASE("Stepping off the island sends you back to the checkpoint", "[island][coast][hazard]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    SECTION("in the sea, on every side") {
        for (const glm::vec3 p : {glm::vec3(-700, -6, -300), glm::vec3(700, -6, -800), glm::vec3(0, -6, -1500), glm::vec3(0, -6, 400),
                                  glm::vec3(465, -6, -300) /* the harbour */, glm::vec3(-1400, -6, -2000)}) {
            INFO(p.x << " " << p.y << " " << p.z);
            CHECK(inHazard(L, p));
        }
    }
    SECTION("on the coast steps, as soon as you are over the edge") {
        for (const float h : {-1.5f, -3.0f, -4.5f}) {
            CHECK(inHazard(L, {-510.0f, h, -300.0f}));
            CHECK(inHazard(L, {510.0f, h, -700.0f}));
            CHECK(inHazard(L, {0.0f, h, -1310.0f}));
        }
        CHECK(inHazard(L, {0.0f, -1.5f, 130.0f}));   // the beach steps
    }
    SECTION("never on dry land") {
        // Every point on the island, on its bridges, on its ridges and on its docks.
        for (float x = -480.0f; x <= 480.0f; x += 24.0f)
            for (float z = -1280.0f; z <= 80.0f; z += 24.0f) {
                const float h = heightAt(L.world, x, z);
                if (!std::isfinite(h) || h < -5.5f) continue;   // open water (the harbour) is the sea, and is meant to be a hazard
                INFO(x << " " << z << " height " << h);
                CHECK_FALSE(inHazard(L, {x, h, z}));
            }
        for (const glm::vec3 p : {glm::vec3(0, 0.02f, -550), glm::vec3(300, 0.02f, -550), glm::vec3(100, -3.5f, -550),
                                  glm::vec3(440, 0.8f, -300), glm::vec3(465, 0.8f, -300), glm::vec3(0, 0, 60)})
            CHECK_FALSE(inHazard(L, p));
    }
    SECTION("the volumes are big enough that nothing can fall past them") {
        CHECK(inHazard(L, {0.0f, -60.0f, 0.0f}));        // straight down under the island
        CHECK(inHazard(L, {-2900.0f, -50.0f, 2900.0f}));
        CHECK(inHazard(L, {2900.0f, -10.0f, -2900.0f}));
    }
}

TEST_CASE("Walking off the edge of the island ends at the checkpoint, not in a void", "[island][coast][hazard][walk]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    TriggerSystem ts;
    installTriggers(L, ts);

    struct Run { glm::vec3 start; float yaw; const char* name; };
    const Run runs[] = {
        {{-480.0f, 0.0f, -300.0f}, kPi * 0.5f, "west"},   {{480.0f, 0.0f, -700.0f}, -kPi * 0.5f, "east"},
        {{0.0f, 0.0f, -1280.0f}, 0.0f, "north"},          {{0.0f, 0.0f, 80.0f}, kPi, "south"},
    };
    for (const Run& run : runs) {
        INFO(run.name);
        MovementController mc(L.world);
        mc.respawn(run.start);
        MoveInput in;
        in.move   = {0.0f, 1.0f};
        in.sprint = true;
        bool respawned = false;
        float lowest = 0.0f;
        for (int i = 0; i < 60 * 30 && !respawned; ++i) {
            mc.tick(kDt, run.yaw, in);
            lowest = std::min(lowest, mc.position().y);
            for (const TriggerEvent& e : ts.update(mc.position(), [](int) { return 1; }))
                respawned = respawned || e.action == TriggerAction::Respawn;
        }
        CHECK(respawned);
        CHECK(lowest > -7.0f);          // it never fell through the sea slab into a void
        CHECK(lowest <= -1.0f);         // and it really did go down the steps first
    }
}

// ---------------------------------------------------------------------------
// The ravine and its bridges
// ---------------------------------------------------------------------------

TEST_CASE("A frozen ravine cuts the island, and exactly two bridges cross it", "[island][ravine]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;

    // Along the ravine (z = -550) from coast to coast: ice bed 3.5 m down, except on the bridges.
    std::vector<float> bridges;
    bool inBridge = false;
    for (float x = -495.0f; x <= 495.0f; x += 1.0f) {
        const auto g = w.ground({x, -550.0f}, 10.0f);
        REQUIRE(g.has_value());
        const bool onDeck = g->height > -1.0f;
        if (onDeck && !inBridge) bridges.push_back(x);
        inBridge = onDeck;
        if (!onDeck) CHECK((g->material == Material::WaterIce || g->material == Material::SnowPacked));   // the ice bed, or an ice ramp
    }
    REQUIRE(bridges.size() == 2);
    CHECK(bridges[0] == Approx(-6.0f).margin(1.5));     // the main road
    CHECK(bridges[1] == Approx(294.0f).margin(1.5));    // the east service road

    // The banks are vertical walls: the ground on either side is level with the island.
    CHECK(heightAt(w, 100.0f, -530.0f) == Approx(0.0f).margin(0.01));
    CHECK(heightAt(w, 100.0f, -570.0f) == Approx(0.0f).margin(0.01));
    CHECK(heightAt(w, 100.0f, -550.0f) == Approx(-3.5f));
}

TEST_CASE("The bridges are made of rusted metal with hazard guardrails, wide enough for a vehicle", "[island][ravine][material]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    for (const float cx : {0.0f, 300.0f}) {
        INFO("bridge at x=" << cx);
        const Block* deck = nullptr;
        std::vector<const Block*> rails;
        for (const Block& b : r.level.world.blocks()) {
            if (b.min.y != -565.0f || b.max.y != -535.0f || b.max.x <= cx - 20.0f || b.min.x >= cx + 20.0f) continue;
            if (b.material == Material::MetalRusted && b.topHeight() < 0.1f && b.base < -0.5f && b.max.x - b.min.x > 8.0f) deck = &b;
            if (b.material == Material::HazardTrim && b.topHeight() > 1.0f) rails.push_back(&b);
        }
        REQUIRE(deck != nullptr);
        CHECK(deck->max.x - deck->min.x >= 10.0f);                     // a vehicle (about 3 m) fits with room to spare
        CHECK(deck->topHeight() == Approx(0.02f).margin(1e-4));        // flush with the road at each end
        REQUIRE(rails.size() == 2);                                    // one on each side
        CHECK(rails[0]->topHeight() > 1.0f);
        CHECK((rails[0]->min.x < cx) != (rails[1]->min.x < cx));
        // Clear width between the rails.
        const float inner0 = std::min(rails[0]->max.x, rails[1]->max.x), inner1 = std::max(rails[0]->min.x, rails[1]->min.x);
        CHECK(inner1 - inner0 >= 8.0f);
    }
}

TEST_CASE("A player can sprint across both bridges without falling", "[island][ravine][walk]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    for (const float x : {0.0f, 300.0f}) {
        INFO("bridge at x=" << x);
        MovementController mc(r.level.world);
        mc.respawn({x, 0.02f, -500.0f});
        MoveInput in;
        in.move   = {0.0f, 1.0f};
        in.sprint = true;
        float lowest = 10.0f;
        for (int i = 0; i < 60 * 14; ++i) {
            mc.tick(kDt, 0.0f, in);
            lowest = std::min(lowest, mc.position().y);
            if (mc.position().z < -600.0f) break;
        }
        CHECK(mc.position().z < -600.0f);
        CHECK(lowest > -0.2f);           // never dropped into the ravine
        CHECK(std::abs(mc.position().x - x) < 5.5f);
    }
}

TEST_CASE("Away from the bridges the ravine is a drop into the ice bed", "[island][ravine][walk]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    MovementController mc(r.level.world);
    mc.respawn({200.0f, 0.0f, -500.0f});
    MoveInput in;
    in.move   = {0.0f, 1.0f};
    in.sprint = true;
    for (int i = 0; i < 60 * 6; ++i) mc.tick(kDt, 0.0f, in);
    CHECK(mc.position().y == Approx(-3.5f).margin(0.2));   // fell in; the bed is not a hazard
    CHECK_FALSE(inHazard(r.level, mc.position()));
}

TEST_CASE("The ravine has ice ramps out of it on both banks", "[island][ravine]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;
    // A player at the bottom beside the south-bank ramp at x=150 walks up it and out.
    MovementController mc(w);
    mc.respawn({157.0f, -3.5f, -556.0f});
    MoveInput in;
    in.move = {0.0f, -1.0f};   // yaw 0 faces -Z, so back is +Z (south)
    for (int i = 0; i < 60 * 6; ++i) mc.tick(kDt, 0.0f, in);
    CHECK(mc.position().z > -535.0f);
    CHECK(mc.position().y == Approx(0.0f).margin(0.1));
}

// ---------------------------------------------------------------------------
// Landmarks, cover, and the road network
// ---------------------------------------------------------------------------

TEST_CASE("There are glacial ridges with snow caps and a way up each", "[island][terrain]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    int snowCaps = 0;
    for (const Block& b : r.level.world.blocks())
        if (b.material == Material::SnowPacked && b.topHeight() >= 8.0f && b.visible) ++snowCaps;
    CHECK(snowCaps >= 5);    // ridges, stacks, headlands and the bunker's hill

    // The big west ridge: three tiers up to 14 m, and a ramp so you can climb it.
    CHECK(heightAt(r.level.world, -200.0f, -400.0f) == Approx(14.0f));
    CHECK(heightAt(r.level.world, -250.0f, -450.0f) == Approx(5.0f));
    MovementController mc(r.level.world);
    mc.respawn({-60.0f, 0.0f, -400.0f});
    MoveInput in;
    in.move   = {0.0f, 1.0f};
    in.sprint = true;
    for (int i = 0; i < 60 * 8; ++i) mc.tick(kDt, kPi * 0.5f, in);   // facing -X, up the ramp onto the ridge
    CHECK(mc.position().y >= 4.9f);
}

TEST_CASE("The basin is dressed with boulders, barricades and containers", "[island][terrain]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    int boulders = 0, barricades = 0, containers = 0;
    for (const Block& b : r.level.world.blocks()) {
        const float w = b.max.x - b.min.x, d = b.max.y - b.min.y;
        const float hi = std::max(w, d), lo = std::min(w, d);
        if (b.material == Material::ConcreteWorn && hi <= 6.0f && lo >= 2.0f && b.topHeight() >= 1.2f && b.topHeight() <= 3.3f && b.base == Approx(-0.3f)) ++boulders;
        if (b.material == Material::MetalRusted && lo < 1.0f && hi >= 7.0f && b.topHeight() == Approx(1.4f)) ++barricades;
        if (b.material == Material::MetalRusted && lo > 2.5f && lo < 2.7f && hi > 11.9f && hi < 12.1f && b.topHeight() == Approx(2.6f)) ++containers;
    }
    CHECK(boulders >= 60);
    CHECK(barricades >= 8);
    CHECK(containers >= 10);
}

TEST_CASE("Each new POI has its landmark", "[island][terrain][include]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    const auto within = [&](const char* gate, float radius, auto&& pred) {
        const glm::vec3 g = L.spawnPoint(gate).pos;
        int n = 0;
        for (const Block& b : L.world.blocks()) {
            const glm::vec2 c = (b.min + b.max) * 0.5f;
            if (glm::length(c - glm::vec2(g.x, g.z)) < radius && pred(b)) ++n;
        }
        return n;
    };
    // Fuel depot: four storage tanks, 8 m or more tall.
    CHECK(within("fuel_gate", 100.0f, [](const Block& b) { return b.material == Material::MetalRusted && b.topHeight() >= 8.0f; }) >= 4);
    // Cannery: a chimney at least 20 m tall with a beacon, and a silo.
    CHECK(within("cannery_gate", 90.0f, [](const Block& b) { return b.topHeight() >= 20.0f; }) >= 2);
    CHECK(within("cannery_gate", 90.0f, [](const Block& b) { return b.material == Material::ConcreteWorn && b.topHeight() >= 13.0f && b.topHeight() < 16.0f; }) >= 1);
    // Radar station: a dish plate on a pad, with a beacon above it.
    CHECK(within("radar_gate", 80.0f, [](const Block& b) { return b.material == Material::Steel && b.topHeight() >= 14.0f; }) >= 1);
    CHECK(within("radar_gate", 80.0f, [](const Block& b) { return b.material == Material::Emissive && b.topHeight() >= 19.0f; }) >= 1);
    // Old bunker: terraces up to the vantage, a snow cap, and the blast door.
    CHECK(within("bunker_gate", 80.0f, [](const Block& b) { return b.material == Material::SnowPacked && b.topHeight() >= 11.0f; }) >= 2);
    CHECK(within("bunker_gate", 80.0f, [](const Block& b) { return b.door >= 0; }) == 1);
}

TEST_CASE("One road network links the arrival beach, every POI and both sides of the ravine", "[island][roads]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    // Road surfaces: the 2 cm tarmac, and the bridge decks that carry it.
    std::vector<const Block*> roads;
    for (const Block& b : L.world.blocks())
        if (b.visible && std::abs(b.topHeight() - 0.02f) < 1e-4f && (b.material == Material::AsphaltWet || b.material == Material::MetalRusted)) roads.push_back(&b);
    REQUIRE(roads.size() >= 12);
    const auto touch = [](const Block& a, const Block& b) {
        return a.min.x <= b.max.x + 0.01f && b.min.x <= a.max.x + 0.01f && a.min.y <= b.max.y + 0.01f && b.min.y <= a.max.y + 0.01f;
    };
    std::vector<int> component(roads.size(), -1);
    int components = 0;
    for (std::size_t i = 0; i < roads.size(); ++i) {
        if (component[i] >= 0) continue;
        std::vector<std::size_t> stack{i};
        component[i] = components;
        while (!stack.empty()) {
            const std::size_t a = stack.back();
            stack.pop_back();
            for (std::size_t b = 0; b < roads.size(); ++b)
                if (component[b] < 0 && touch(*roads[a], *roads[b])) { component[b] = components; stack.push_back(b); }
        }
        ++components;
    }
    CHECK(components == 1);

    // Every gate (and the arrival) stands on that network.
    const auto onRoad = [&](glm::vec3 p) {
        const auto g = L.world.ground({p.x, p.z}, p.y + 0.1f);
        return g && std::abs(g->height - 0.02f) < 0.01f && g->material == Material::AsphaltWet;
    };
    CHECK(onRoad(L.spawn + glm::vec3(0.0f, 0.02f, 0.0f)));
    for (const char* gate : {"dock_landing", "relay_gate", "fuel_gate", "cannery_gate", "radar_gate", "bunker_gate"}) {
        INFO(gate);
        const glm::vec3 g = L.spawnPoint(gate).pos;
        if (std::string(gate) == "dock_landing") continue;     // the pier end is a quay, not a road
        CHECK(onRoad(g));
        std::size_t hit = roads.size();
        for (std::size_t i = 0; i < roads.size(); ++i)
            if (g.x >= roads[i]->min.x && g.x <= roads[i]->max.x && g.z >= roads[i]->min.y && g.z <= roads[i]->max.y) hit = i;
        REQUIRE(hit < roads.size());
        CHECK(component[hit] == component[0]);
    }
}

TEST_CASE("A player can sprint from the beach to the fuel depot, the radar station and across to the cannery", "[island][roads][walk]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    struct Leg { glm::vec3 from; float yaw; glm::vec2 target; const char* name; float within; };
    const Leg legs[] = {
        {{0.0f, 0.02f, -650.0f}, kPi * 0.5f, {-250.0f, -650.0f}, "main road to the fuel depot", 8.0f},
        {{0.0f, 0.02f, -1150.0f}, kPi * 0.5f, {-200.0f, -1150.0f}, "main road to the radar station", 8.0f},
        {{0.0f, 0.02f, -300.0f}, -kPi * 0.5f, {300.0f, -300.0f}, "the docks spur to the junction", 8.0f},
        {{300.0f, 0.02f, -300.0f}, 0.0f, {300.0f, -890.0f}, "the east service road over its bridge", 8.0f},
    };
    for (const Leg& leg : legs) {
        INFO(leg.name);
        MovementController mc(L.world);
        mc.respawn(leg.from);
        MoveInput in;
        in.move   = {0.0f, 1.0f};
        in.sprint = true;
        float lowest = 10.0f;
        for (int i = 0; i < 60 * 60; ++i) {
            mc.tick(kDt, leg.yaw, in);
            lowest = std::min(lowest, mc.position().y);
            if (glm::length(glm::vec2(mc.position().x, mc.position().z) - leg.target) < leg.within) break;
        }
        CHECK(glm::length(glm::vec2(mc.position().x, mc.position().z) - leg.target) < leg.within);
        CHECK(lowest > -0.3f);
    }
}

// ---------------------------------------------------------------------------
// Everything stands on solid ground, and the broadphase stays fast
// ---------------------------------------------------------------------------

TEST_CASE("Everything in the island and its POIs stands on solid ground", "[island][level]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    int bad = 0;
    const auto standable = [&](glm::vec3 p, float slack) {
        const auto g = L.world.ground({p.x, p.z}, p.y + slack);
        return g && std::abs(g->height - p.y) <= slack;
    };
    for (const NamedSpawn& s : L.spawns)
        if (!standable(s.point.pos, 0.05f)) { ++bad; FAIL_CHECK("spawn " << s.name << " has no ground"); }
    for (const EnemySpawn& e : L.enemies)
        if (!standable(e.pos, 0.3f)) { ++bad; FAIL_CHECK("enemy at (" << e.pos.x << ", " << e.pos.y << ", " << e.pos.z << ") has no ground"); }
    for (const TargetSpawn& t : L.targets)
        if (!standable(t.pos, 0.3f)) { ++bad; FAIL_CHECK("target at (" << t.pos.x << ", " << t.pos.y << ", " << t.pos.z << ") has no ground"); }
    for (const TriggerVolume& t : L.triggers)
        if (t.action == TriggerAction::Checkpoint && !standable(t.point, 0.05f)) { ++bad; FAIL_CHECK("checkpoint at (" << t.point.x << ", " << t.point.y << ", " << t.point.z << ")"); }
    for (const PickupSpawn& k : L.pickups) {
        const auto g = L.world.ground({k.pos.x, k.pos.z}, k.pos.y + 0.05f);
        if (!g || k.pos.y - g->height > 0.8f) { ++bad; FAIL_CHECK("pickup floating or buried at (" << k.pos.x << ", " << k.pos.y << ", " << k.pos.z << ")"); }
    }
    CHECK(bad == 0);
    // Nothing starts in the sea, or inside a wall.
    for (const EnemySpawn& e : L.enemies) CHECK_FALSE(inHazard(L, e.pos));
    for (const NamedSpawn& s : L.spawns) CHECK_FALSE(inHazard(L, s.point.pos));
}

TEST_CASE("The broadphase grid stays fast on the bigger island", "[island][broadphase]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;
    REQUIRE(w.blocks().size() > 400);

    // Ground, wall and ray queries all over the island, deterministically.
    std::uint32_t s = 12345u;
    const auto rnd = [&] { s = s * 1664525u + 1013904223u; return static_cast<float>(s >> 8) / 16777216.0f; };
    w.resetQueryStats();
    glm::vec2 vel{1.0f, 0.0f};
    const int n = 3000;
    for (int i = 0; i < n; ++i) {
        const glm::vec2 p{-480.0f + 960.0f * rnd(), -1280.0f + 1360.0f * rnd()};
        (void)w.ground(p, 20.0f);
        glm::vec2 q = p;
        (void)w.resolveWalls(q, 0.0f, 0.5f, 0.4f, vel);
        const float a = 6.2831853f * rnd();
        (void)w.raycast({p.x, 1.7f, p.y}, {std::cos(a), 0.0f, std::sin(a)}, 60.0f);
    }
    const World::QueryStats q = w.queryStats();
    const double perQuery = static_cast<double>(q.blocksTested) / static_cast<double>(q.queries);
    INFO("blocks tested per query: " << perQuery << " of " << w.blocks().size());
    CHECK(q.queries >= static_cast<std::uint64_t>(n) * 3);
    CHECK(perQuery < 40.0);                                       // a full scan would test every block
    CHECK(perQuery < static_cast<double>(w.blocks().size()) / 10.0);
}

TEST_CASE("The broadphase gives the same answers as a full scan on the new terrain", "[island][broadphase]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const World& w = r.level.world;
    std::uint32_t s = 777u;
    const auto rnd = [&] { s = s * 1664525u + 1013904223u; return static_cast<float>(s >> 8) / 16777216.0f; };
    for (int i = 0; i < 400; ++i) {
        const glm::vec2 p{-700.0f + 1400.0f * rnd(), -1500.0f + 1700.0f * rnd()};
        float best = -std::numeric_limits<float>::infinity();
        for (const Block& b : w.blocks())
            if (b.enabled && b.contains(p) && b.surface(p) <= 1000.0f) best = std::max(best, b.surface(p));
        const auto g = w.ground(p, 1000.0f);
        if (std::isfinite(best)) {
            REQUIRE(g.has_value());
            CHECK(g->height == best);
        } else {
            CHECK_FALSE(g.has_value());
        }
    }
}

TEST_CASE("The reserved POI sites in the island header are filled", "[island][include]") {
    std::ifstream f(kIslandPath);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    CHECK(text.find("Reserved sites") == std::string::npos);
    for (const char* poi : kPois) CHECK(text.find(std::string("pois/") + poi + ".lvl") != std::string::npos);
}


// ---------------------------------------------------------------------------
// Operation Blackout: the island's mission
//
// Silence the radar station (sector 4): its crew drops the lockdown on the relay compound gate (door 20). Then clear
// the compound (sector 1): that fires the island's one `do=complete`, which plays island_outro and returns to the hub.
// The other four sites are optional, each a yard of guards with a loot cache behind a door.
// ---------------------------------------------------------------------------

namespace {

namespace fs = std::filesystem;

struct Poi {
    const char* name;
    const char* gate;       // the named spawn on the road outside
    glm::vec2   centre;     // the include's offset
    int         sector;
    int         door;
    int         cacheSize;    // pickups in the room behind the door; 0 = none (the cannery's warehouse is open to a loading bay)
};
const Poi kPoiTable[] = {
    {"docks",         "dock_landing", {380.0f, -300.0f},  0, 10, 2},
    {"relay tower",   "relay_gate",   {-120.0f, -1050.0f}, 1, 20, 0},
    {"fuel depot",    "fuel_gate",    {-300.0f, -650.0f}, 2, 30, 2},
    {"cannery",       "cannery_gate", {200.0f, -900.0f},  3, 40, 0},
    {"radar station", "radar_gate",   {-250.0f, -1150.0f}, 4, 50, 2},
    {"old bunker",    "bunker_gate",  {60.0f, -460.0f},   5, 60, 3},
};
constexpr float kPoiRadius = 60.0f;   // everything within this of a POI's offset belongs to it

// Whether a player on foot can walk from `from` to `to`. A greedy grid search over the real World queries: 1 m
// cells, steps up to a vault, a wall in the way of a move counts (the midpoint is tested too). The search stays
// inside the disc (`centre`, `radius`), so an unreachable target gives up in a bounded number of cells.
bool canWalk(const World& w, glm::vec3 from, glm::vec3 to, glm::vec2 centre, float radius) {
    constexpr float kClimb = 1.2f, kDrop = 3.0f;
    struct Cell { int x, z; float y; };
    const auto key = [](int x, int z) { return (static_cast<std::int64_t>(x) << 32) ^ static_cast<std::uint32_t>(z); };
    const auto cellOf = [](float v) { return static_cast<int>(std::lround(v)); };
    const auto g0 = w.ground({from.x, from.z}, from.y + 0.5f);
    if (!g0) return false;
    const int tx = cellOf(to.x), tz = cellOf(to.z);
    using Item = std::pair<float, Cell>;
    const auto worse = [](const Item& a, const Item& b) { return a.first > b.first; };
    std::priority_queue<Item, std::vector<Item>, decltype(worse)> open(worse);
    std::unordered_set<std::int64_t> seen;
    const Cell start{cellOf(from.x), cellOf(from.z), g0->height};
    seen.insert(key(start.x, start.z));
    open.push({0.0f, start});
    while (!open.empty()) {
        const Cell c = open.top().second;
        open.pop();
        if (std::abs(c.x - tx) <= 1 && std::abs(c.z - tz) <= 1) return true;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dz) continue;
                const int nx = c.x + dx, nz = c.z + dz;
                const glm::vec2 p{static_cast<float>(nx), static_cast<float>(nz)};
                if (glm::length(p - centre) > radius || !seen.insert(key(nx, nz)).second) continue;
                const auto g = w.ground(p, c.y + kClimb);
                if (!g || g->height < c.y - kDrop || g->height < -1.0f) continue;
                glm::vec2 q = p, vel{0.0f};
                if (w.resolveWalls(q, g->height, 0.4f, kClimb, vel) && glm::length(q - p) > 0.05f) continue;
                const glm::vec2 mid = (glm::vec2(static_cast<float>(c.x), static_cast<float>(c.z)) + p) * 0.5f;
                glm::vec2 m = mid, v2{0.0f};
                if (w.resolveWalls(m, std::max(g->height, c.y), 0.4f, kClimb, v2) && glm::length(m - mid) > 0.05f) continue;
                open.push({std::hypot(static_cast<float>(nx - tx), static_cast<float>(nz - tz)), Cell{nx, nz, g->height}});
            }
    }
    return false;
}

bool walksWithin(const World& w, glm::vec3 from, glm::vec3 to, const Poi& poi) {
    return canWalk(w, from, to, poi.centre, 110.0f);
}

int sectorEnemies(const LevelData& L, int sector, EnemyType type) {
    return static_cast<int>(std::count_if(L.enemies.begin(), L.enemies.end(),
                                          [&](const EnemySpawn& e) { return e.sector == sector && e.type == type; }));
}
int pickupsNear(const LevelData& L, const Poi& poi) {
    return static_cast<int>(std::count_if(L.pickups.begin(), L.pickups.end(), [&](const PickupSpawn& k) {
        return glm::length(glm::vec2(k.pos.x, k.pos.z) - poi.centre) < kPoiRadius;
    }));
}

struct Scratch {
    fs::path path;
    explicit Scratch(const std::string& name) {
        path = fs::temp_directory_path() / ("carnage_island_test_" + name);
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// What main.cpp does with trigger events that matter to the mission, so a session can be played headless.
void pump(GameSession& s) {
    for (const TriggerEvent& e : s.triggers.update(s.player.position(), [&](int sec) { return s.enemies.aliveInSector(s.combat, sec); })) {
        if (e.action == TriggerAction::OpenDoor) s.world().setDoorOpen(e.param, true);
        if (e.action == TriggerAction::Complete) s.markComplete();
    }
}
void killSector(GameSession& s, int sector) {
    for (const Enemy& e : s.enemies.enemies())
        if (e.sector == sector) s.combat.targetAt(e.target)->hp = 0.0f;
}

} // namespace

TEST_CASE("Operation Blackout: one completion objective, on the relay compound, behind the radar crew", "[island][mission]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());                                // no loader warnings: every key valid, no trigger dropped
    const LevelData& L = r.level;

    std::vector<TriggerVolume> completes;
    for (const TriggerVolume& t : L.triggers) if (t.action == TriggerAction::Complete) completes.push_back(t);
    REQUIRE(completes.size() == 1);
    CHECK(completes[0].condition == TriggerCondition::SectorCleared);
    CHECK(completes[0].sector == 1);                   // the relay compound's guards

    int lockdown = 0;
    for (const TriggerVolume& t : L.triggers)
        lockdown += t.action == TriggerAction::OpenDoor && t.condition == TriggerCondition::SectorCleared && t.sector == 4 && t.param == 20;
    CHECK(lockdown == 1);                              // the radar crew drops the relay gate
    int onDoor20 = 0;
    for (const TriggerVolume& t : L.triggers) onDoor20 += t.action == TriggerAction::OpenDoor && t.param == 20;
    CHECK(onDoor20 == 1);                              // and nothing else: the compound's own guards are inside, they cannot open it

    // The HUD shows the first unfinished sector in file order, so the mission's own steps come first.
    TriggerSystem ts;
    installTriggers(L, ts);
    CHECK(ts.activeSector() == 4);
    CHECK(L.world.hasDoor(20));
}

TEST_CASE("Operation Blackout plays through in fixed steps: radar crew, then the gate, then the compound", "[island][mission]") {
    LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    World& w = r.level.world;
    Combat combat(w);
    Enemies enemies;
    TriggerSystem ts;
    spawnEnemies(r.level, enemies, combat);
    installTriggers(r.level, ts);
    const auto alive = [&](int sec) { return enemies.aliveInSector(combat, sec); };
    const auto kill = [&](int sector) {
        for (const Enemy& e : enemies.enemies())
            if (e.sector == sector) combat.targetAt(e.target)->hp = 0.0f;
    };
    const glm::vec3 arrival = r.level.spawnPoint("from_level01_escape").pos;

    std::set<int> opened;
    int completeAt = -1;
    for (int tick = 0; tick < 12; ++tick) {            // one trigger update per 1/60 s tick
        combat.update(kDt);
        if (tick == 3) kill(4);                        // the radar crew falls
        if (tick == 8) kill(1);                        // the compound falls
        for (const TriggerEvent& e : ts.update(arrival, alive)) {
            if (e.action == TriggerAction::OpenDoor) { opened.insert(e.param); w.setDoorOpen(e.param, true); }
            if (e.action == TriggerAction::Complete) { CHECK(completeAt < 0); completeAt = tick; }
        }
        if (tick < 3) CHECK(opened.empty());           // nothing happens while the radar crew lives
        if (tick == 3) {
            CHECK(opened == std::set<int>{20, 50});    // the lockdown gate and the radar hut
            CHECK(ts.activeSector() == 1);             // the HUD now points at the compound
        }
        if (tick < 8) CHECK(completeAt < 0);           // not complete until the compound is clear
    }
    CHECK(completeAt == 8);                            // the tick its last guard died, exactly once
    CHECK(enemies.aliveInSector(combat, 1) == 0);

    // With the gate open the compound is really enterable.
    const glm::vec3 gate = r.level.spawnPoint("relay_gate").pos;
    for (const Enemy& e : enemies.enemies())
        if (e.sector == 1) {
            INFO("guard at " << combat.targets()[e.target].center.x << ", " << combat.targets()[e.target].center.z);
            CHECK(walksWithin(w, gate, combat.targets()[e.target].center, kPoiTable[1]));
        }
}

TEST_CASE("The mission ends in a skippable briefing, then the hub, and the mission is recorded", "[island][mission][transition]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelTransition t = completionTransition(r.level);
    CHECK(t.type == TransitionType::Level);
    CHECK(t.next == "kodiak_hub");
    CHECK(t.spawn == "from_kodiak_island");
    CHECK(t.briefing == "island_outro");

    // The briefing loads without a complaint, has a few beats, and every image it names exists.
    const BriefingLoad b = loadBriefingFile(briefingPath(kAssets, "island_outro"));
    REQUIRE(b.opened);
    for (const rec::Issue& i : b.issues) FAIL_CHECK(i.message);
    CHECK(b.issues.empty());
    CHECK(b.data.beats.size() >= 3);
    CHECK(checkBriefingImages(b.data, kAssets).empty());

    // Played for real, headless, over the shipped assets and a scratch save folder.
    for (const bool skip : {false, true}) {
        const std::string label = skip ? "skipped" : "played to the end";
        INFO(label);
        Scratch tmp(skip ? "e2e_skip" : "e2e_play");
        SessionConfig cfg;
        cfg.assetDir = kAssets;
        cfg.saveDir = (tmp.path / "saves").string();
        cfg.firstLevel = "kodiak_island";
        GameSession s{cfg};
        REQUIRE(s.start());
        REQUIRE(s.levelId() == "kodiak_island");
        REQUIRE_FALSE(s.progress.isComplete("kodiak_island"));

        killSector(s, 4);
        pump(s);
        CHECK(s.world().hasDoor(20));
        CHECK_FALSE(s.levelComplete);
        killSector(s, 1);
        pump(s);
        REQUIRE(s.levelComplete);

        CompletionStep step = CompletionStep::Waiting;
        for (int tick = 0; tick < 400 && step == CompletionStep::Waiting; ++tick) step = s.updateCompletion(kDt);
        REQUIRE(step == CompletionStep::Briefing);
        CHECK(s.progress.isComplete("kodiak_island"));          // recorded before anything can go wrong
        const auto midSave = readSave(slotPath(1, cfg.saveDir));
        REQUIRE(midSave.has_value());
        CHECK(midSave->levelId == "kodiak_island");             // quitting during the briefing loses nothing
        CHECK(midSave->completedLevels == std::vector<std::string>{"kodiak_island"});

        REQUIRE(s.briefing.active());
        for (int tick = 0; tick < 3000 && s.briefing.active(); ++tick) {
            BriefingInput in;
            in.skip = skip && tick > 10;                          // ESC works at any time
            if (!s.briefing.update(kDt, in).ended) continue;
            break;
        }
        CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
        CHECK(s.levelId() == "kodiak_hub");
        CHECK(s.progress.isComplete("kodiak_island"));
        const auto d = readSave(slotPath(1, cfg.saveDir));
        REQUIRE(d.has_value());
        CHECK(d->levelId == "kodiak_hub");
        CHECK(d->completedLevels == std::vector<std::string>{"kodiak_island"});

        // A new session reads the progress back and Continue resumes in the hub.
        GameSession again{cfg};
        REQUIRE(again.start());
        CHECK(again.progress.isComplete("kodiak_island"));
        REQUIRE(again.menuContext(true).canContinue);
        CHECK(again.handleMenuAction(ui::MenuAction::Continue, true).cursor == CursorAction::Capture);
        CHECK(again.levelId() == "kodiak_hub");
    }
}

TEST_CASE("Every POI has a real garrison and loot, and the island gained no geometry", "[island][mission][population]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    CHECK(L.world.blocks().size() == 592);             // enemies and loot only: the broadphase cost is unchanged

    int garrison = 0;
    for (const Poi& poi : kPoiTable) {
        INFO(poi.name);
        const int melee = sectorEnemies(L, poi.sector, EnemyType::Melee), ranged = sectorEnemies(L, poi.sector, EnemyType::Ranged);
        CHECK(melee >= 1);                             // a mix, so no site is solved one way
        CHECK(ranged >= 2);
        CHECK(melee + ranged >= 5);
        CHECK(melee + ranged <= 8);
        garrison += melee + ranged;
        CHECK(pickupsNear(L, poi) >= 3);               // loot: a barrel or two, a pipe, a bat
    }
    CHECK(garrison >= 34);
    // The objective sites are the biggest fights.
    CHECK(sectorEnemies(L, 4, EnemyType::Melee) + sectorEnemies(L, 4, EnemyType::Ranged) >= 6);
    CHECK(sectorEnemies(L, 1, EnemyType::Melee) + sectorEnemies(L, 1, EnemyType::Ranged) >= 7);
    // The free-roaming patrols between sites are still there (they never gate anything).
    int patrols = 0;
    for (const EnemySpawn& e : L.enemies) patrols += e.sector < 0;
    CHECK(patrols >= 14);
    // Every enemy stands on the ground it is placed on, not above it.
    for (const EnemySpawn& e : L.enemies) {
        const auto g = L.world.ground({e.pos.x, e.pos.z}, e.pos.y + 0.05f);
        INFO("enemy at " << e.pos.x << ", " << e.pos.y << ", " << e.pos.z);
        REQUIRE(g.has_value());
        CHECK(std::abs(g->height - e.pos.y) <= 0.05f);
    }
}

TEST_CASE("No guard is sealed away and no checkpoint is behind a door", "[island][mission][walk]") {
    LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    L.world.resetDoors();                              // every door closed, as after a load

    // Every sector's guards can be reached from its own gate with every door shut. The relay compound is the
    // one place whose door the radar crew must open first, so it is checked with that gate open.
    for (const Poi& poi : kPoiTable) {
        INFO(poi.name);
        L.world.setDoorOpen(20, poi.sector == 1);
        const glm::vec3 gate = L.spawnPoint(poi.gate).pos;
        for (const EnemySpawn& e : L.enemies) {
            if (e.sector != poi.sector) continue;
            INFO("guard at " << e.pos.x << ", " << e.pos.y << ", " << e.pos.z);
            CHECK(walksWithin(L.world, gate, e.pos, poi));
        }
    }
    L.world.setDoorOpen(20, false);

    // And with the relay gate shut, the compound really is sealed: the lockdown means something.
    const glm::vec3 relayGate = L.spawnPoint("relay_gate").pos;
    for (const EnemySpawn& e : L.enemies)
        if (e.sector == 1) CHECK_FALSE(walksWithin(L.world, relayGate, e.pos, kPoiTable[1]));

    // Every checkpoint can be reached from the arrival beach with every door shut: loading it never strands the player.
    const glm::vec3 arrival = L.spawnPoint("from_level01_escape").pos;
    int checkpoints = 0;
    for (const TriggerVolume& t : L.triggers) {
        if (t.action != TriggerAction::Checkpoint) continue;
        ++checkpoints;
        INFO("checkpoint at " << t.point.x << ", " << t.point.y << ", " << t.point.z);
        CHECK(canWalk(L.world, arrival, t.point, {0.0f, -550.0f}, 800.0f));
    }
    CHECK(checkpoints >= 16);
}

TEST_CASE("Each loot cache is behind its door and opens with it", "[island][mission][walk]") {
    LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    for (const Poi& poi : kPoiTable) {
        if (poi.cacheSize == 0) continue;
        INFO(poi.name);
        const glm::vec3 gate = L.spawnPoint(poi.gate).pos;
        std::vector<glm::vec3> cache;
        L.world.resetDoors();
        for (const PickupSpawn& k : L.pickups)
            if (glm::length(glm::vec2(k.pos.x, k.pos.z) - poi.centre) < kPoiRadius && !walksWithin(L.world, gate, k.pos, poi)) cache.push_back(k.pos);
        CHECK(cache.size() == static_cast<std::size_t>(poi.cacheSize));   // exactly the loot the room was built to hold
        L.world.setDoorOpen(poi.door, true);
        for (const glm::vec3& p : cache) {
            INFO("pickup at " << p.x << ", " << p.y << ", " << p.z);
            CHECK(walksWithin(L.world, gate, p, poi)); // the door really does open it up
        }
        L.world.setDoorOpen(poi.door, false);
    }
}

TEST_CASE("Checkpoints sit before and after each fight, and the objective can be redone after a load", "[island][mission][checkpoint]") {
    const LevelLoad r = loadIsland();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    for (const Poi& poi : kPoiTable) {
        INFO(poi.name);
        std::vector<glm::vec3> points;
        for (const TriggerVolume& t : L.triggers)
            if (t.action == TriggerAction::Checkpoint && glm::length(glm::vec2(t.point.x, t.point.z) - poi.centre) < kPoiRadius) points.push_back(t.point);
        // The relay compound is the last fight: one checkpoint before it (outside the lockdown gate), none after.
        CHECK(points.size() >= (poi.sector == 1 ? 1u : 2u));
        const glm::vec3 gate = L.spawnPoint(poi.gate).pos;
        float nearest = 1e9f, farthest = 0.0f;
        for (const glm::vec3& p : points) {
            const float d = glm::length(glm::vec2(p.x - gate.x, p.z - gate.z));
            nearest = std::min(nearest, d);
            farthest = std::max(farthest, d);
        }
        if (poi.sector != 1) CHECK(farthest > nearest + 10.0f);   // a second one well past the first, beyond the guards
    }
    // The relay checkpoint is outside its fence (the compound's own 40 m footprint).
    for (const TriggerVolume& t : L.triggers)
        if (t.action == TriggerAction::Checkpoint && glm::length(glm::vec2(t.point.x, t.point.z) - kPoiTable[1].centre) < kPoiRadius)
            CHECK(std::abs(t.point.z - kPoiTable[1].centre.y) > 21.0f);

    // A load rebuilds the level at the checkpoint with every enemy alive, doors shut and the mission unfinished, and
    // the objective is whole again: same triggers, same sectors, same gate.
    GameSession s{[] { SessionConfig c; c.assetDir = kAssets; c.saveDir = (fs::temp_directory_path() / "carnage_island_test_reload").string(); c.firstLevel = "kodiak_island"; return c; }()};
    REQUIRE(s.start());
    killSector(s, 4);
    pump(s);
    REQUIRE(s.world().hasDoor(20));
    s.world().setDoorOpen(20, true);
    s.restartLevel();                                  // what loading a save does to the level
    CHECK(s.enemies.aliveInSector(s.combat, 4) == s.enemies.totalInSector(4));
    CHECK(s.enemies.aliveInSector(s.combat, 1) == s.enemies.totalInSector(1));
    CHECK_FALSE(s.levelComplete);
    CHECK(s.triggers.activeSector() == 4);             // the radar crew is the objective again
    std::error_code ec;
    fs::remove_all(fs::temp_directory_path() / "carnage_island_test_reload", ec);
}


TEST_CASE("The HUD counts the sector you are fighting in, and falls back to the objective", "[island][mission][hud]") {
    Scratch tmp("hud_sector");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_island";
    GameSession s{cfg};
    REQUIRE(s.start());

    // The HUD's "CLEAR THE SECTOR n/total" for the sector the session picked.
    const auto count = [&](int sector) {
        const int total = s.enemies.totalInSector(sector), left = s.enemies.aliveInSector(s.combat, sector);
        return std::pair{total - left, total};
    };
    const auto goTo = [&](const char* spawn) { s.teleport(s.level().spawnPoint(spawn).pos); };

    // On the beach, far from every guard: the mission's first step, the radar crew (the "0/6" the player saw).
    CHECK(s.hudSector() == 4);
    CHECK(count(4) == std::pair{0, 6});

    // At the docks the docks' guards are what is being counted, and killing them moves the number.
    goTo("dock_landing");
    REQUIRE(s.hudSector() == 0);
    CHECK(count(0) == std::pair{0, 5});
    int killed = 0;
    for (const Enemy& e : s.enemies.enemies()) {
        if (e.sector != 0) continue;
        s.combat.targetAt(e.target)->hp = 0.0f;
        ++killed;
        CHECK(s.hudSector() == (killed < 5 ? 0 : 4));    // the count follows the fight, then the objective takes over
        if (killed < 5) CHECK(count(0) == std::pair{killed, 5});
    }
    pump(s);                                              // the docks' door opens, its sector is finished
    CHECK(s.hudSector() == 4);
    CHECK_FALSE(s.triggers.pendingSectors().empty());

    // Elsewhere: the fuel depot, the cannery, the bunker each count their own guards.
    goTo("fuel_gate");
    CHECK(s.hudSector() == 2);
    goTo("cannery_gate");
    CHECK(s.hudSector() == 3);
    goTo("bunker_gate");
    CHECK(s.hudSector() == 5);

    // At the radar station it is the objective itself, and clearing it hands over to the relay compound.
    goTo("radar_gate");
    CHECK(s.hudSector() == 4);
    killSector(s, 4);
    pump(s);
    CHECK(count(4) == std::pair{6, 6});
    CHECK(s.hudSector() != 4);
    goTo("relay_gate");
    CHECK(s.hudSector() == 1);
    killSector(s, 1);
    pump(s);
    killSector(s, 2);
    killSector(s, 3);
    killSector(s, 5);
    pump(s);
    CHECK(s.hudSector() == -1);                           // everything cleared: nothing left to count
}


TEST_CASE("The objective marker follows radar, then relay, over a headless play of the shipped island", "[island][mission][marker]") {
    Scratch tmp("marker_play");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_island";
    GameSession s{cfg};
    REQUIRE(s.start());

    const glm::vec2 radar = kPoiTable[4].centre, relay = kPoiTable[1].centre;
    const auto marker = [&](float yaw = 0.0f, MarkerContext ctx = {}) {
        const GameSession::ObjectiveTarget t = s.objective();
        ctx.hasObjective = t.valid;
        return objectiveMarker(s.player.position(), yaw, t.pos, t.radius, ctx);
    };
    const auto near2 = [](glm::vec3 p, glm::vec2 c) { return glm::length(glm::vec2(p.x, p.z) - c); };

    // 1. On the beach: the radar crew, to the north-west. The marker agrees with the sector counter.
    GameSession::ObjectiveTarget t = s.objective();
    REQUIRE(t.valid);
    CHECK(t.sector == 4);
    CHECK(near2(t.pos, radar) < 60.0f);                // the centre of its living guards, in the radar yard
    CHECK(t.radius >= GameSession::kMinObjectiveRadius);
    CHECK(s.hudSector() == t.sector);                  // far from every guard: the counter falls back to the objective too
    ObjectiveMarker m = marker();
    REQUIRE(m.visible);
    CHECK(m.distance == Approx(near2(s.player.position(), {t.pos.x, t.pos.z})).margin(0.01f));
    CHECK(m.distance > 1100.0f);
    CHECK(m.bearing < 0.0f);                           // facing north, the radar is to the left
    CHECK(m.bearing > -0.5f);
    CHECK(marker(3.14159f).bearing > 2.5f);            // turn round and it is behind (near +pi)

    // Kill most of the crew: the marker follows the survivors, not the ones that are dead.
    int killed = 0;
    for (const Enemy& e : s.enemies.enemies())
        if (e.sector == 4 && killed < 5) { s.combat.targetAt(e.target)->hp = 0.0f; ++killed; }
    const GameSession::ObjectiveTarget last = s.objective();
    REQUIRE(last.valid);
    CHECK(last.sector == 4);
    const Enemy* survivor = nullptr;
    for (const Enemy& e : s.enemies.enemies()) if (e.sector == 4 && s.combat.targets()[e.target].alive()) survivor = &e;
    REQUIRE(survivor != nullptr);
    CHECK(near2(last.pos, {s.combat.targets()[survivor->target].center.x, s.combat.targets()[survivor->target].center.z}) < 0.01f);
    CHECK(last.radius == GameSession::kMinObjectiveRadius);   // one guard left: the area is the minimum, not a point

    // 2. Standing in the old centre of the yard, 30 m or more from the last guard, the marker still points him out; right
    // beside him it steps aside for the sector counter; on the road outside it is back.
    s.teleport(t.pos);
    REQUIRE(glm::length(glm::vec2(t.pos.x - last.pos.x, t.pos.z - last.pos.z)) > last.radius);   // the scenario really is "far from the last guard"
    CHECK(marker().visible);
    s.teleport(last.pos);
    CHECK_FALSE(marker().visible);
    s.teleport(s.level().spawnPoint("relay_gate").pos);
    CHECK(marker().visible);

    // 3. The radar crew falls: the objective is now the relay compound, whose gate has just opened.
    killSector(s, 4);
    pump(s);
    t = s.objective();
    REQUIRE(t.valid);
    CHECK(t.sector == 1);
    CHECK(near2(t.pos, relay) < 30.0f);
    s.teleport(s.level().spawnPoint("radar_gate").pos);
    CHECK(s.hudSector() == 1);                         // the counter falls back to the same sector
    m = marker();
    REQUIRE(m.visible);
    CHECK(m.distance == Approx(near2(s.player.position(), {t.pos.x, t.pos.z})).margin(0.01f));
    CHECK(m.distance > 80.0f);
    CHECK(m.distance < 250.0f);
    s.teleport({t.pos.x, 0.3f, t.pos.z});
    CHECK_FALSE(marker().visible);                     // inside the compound

    // 4. The compound falls: nothing left to point at.
    killSector(s, 1);
    pump(s);
    CHECK(s.levelComplete);
    CHECK_FALSE(s.objective().sector == 1);
    s.teleport(s.level().spawnPoint("from_level01_escape").pos);
    killSector(s, 0);
    killSector(s, 2);
    killSector(s, 3);
    killSector(s, 5);
    pump(s);
    CHECK_FALSE(s.objective().valid);
    CHECK_FALSE(marker().visible);
}

TEST_CASE("The marker is hidden in a vehicle, when dead, in a menu or briefing, and once the level is complete", "[island][mission][marker]") {
    Scratch tmp("marker_ctx");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_island";
    GameSession s{cfg};
    REQUIRE(s.start());
    const GameSession::ObjectiveTarget t = s.objective();
    REQUIRE(t.valid);
    const auto show = [&](MarkerContext c) { c.hasObjective = t.valid; return objectiveMarker(s.player.position(), 0.0f, t.pos, t.radius, c).visible; };
    CHECK(show({}));

    // Get into the arrival snowcat for real: the session's own state drives the flag main.cpp passes.
    REQUIRE(s.vehicles.enter(0, s.player.eyePosition(1.0f)));
    MarkerContext ctx;
    ctx.driving = s.vehicles.driving();
    CHECK(ctx.driving);
    CHECK_FALSE(show(ctx));
    s.vehicles.forceExit();
    ctx.driving = s.vehicles.driving();
    CHECK(show(ctx));

    ctx = {};
    s.health.health = 0.0f;
    s.health.dead = true;
    ctx.dead = s.health.dead;
    CHECK_FALSE(show(ctx));
    s.reloadCheckpoint();
    ctx.dead = s.health.dead;
    CHECK(show(ctx));

    ctx = {};
    ctx.menuOpen = true;
    CHECK_FALSE(show(ctx));
    ctx = {};
    REQUIRE(s.startBriefing("island_outro"));
    ctx.briefing = s.briefing.active();
    CHECK(ctx.briefing);
    CHECK_FALSE(show(ctx));
    s.briefing.reset();

    ctx = {};
    s.markComplete();
    ctx.levelComplete = s.levelComplete;
    CHECK_FALSE(show(ctx));
}

TEST_CASE("The marker resets with a load: it points at the radar crew again, from the checkpoint", "[island][mission][marker][save]") {
    Scratch tmp("marker_load");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_island";
    GameSession s{cfg};
    REQUIRE(s.start());
    const auto here = [&] {
        const GameSession::ObjectiveTarget t = s.objective();
        return std::pair{t, objectiveMarker(s.player.position(), 0.0f, t.pos, t.radius, MarkerContext{t.valid})};
    };

    // Reach a checkpoint on the road, then clear the radar crew: the objective moves on to the relay compound.
    REQUIRE(s.reachCheckpoint({0.0f, 0.0f, -720.0f}, 0.0f));
    s.teleport({0.0f, 0.0f, -720.0f});
    killSector(s, 4);
    pump(s);
    REQUIRE(here().first.sector == 1);
    const float toRelay = here().second.distance;

    // A load rebuilds the level at the checkpoint: every guard is alive again, so the objective is the radar again,
    // and the marker is worked out from the checkpoint, not from the state before the load.
    REQUIRE(s.loadSlot(1).empty());
    const auto [t, m] = here();
    REQUIRE(t.valid);
    CHECK(t.sector == 4);
    CHECK(s.enemies.aliveInSector(s.combat, 4) == s.enemies.totalInSector(4));
    REQUIRE(m.visible);
    CHECK(m.distance == Approx(glm::length(glm::vec2(t.pos.x, t.pos.z) - glm::vec2(0.0f, -720.0f))).margin(0.01f));
    CHECK(m.distance != Approx(toRelay).margin(1.0f));
    CHECK(near(s.player.position(), {0.0f, 0.0f, -720.0f}));

    // The same after a restart and after dying (a checkpoint reload keeps the level, so a cleared sector stays cleared).
    killSector(s, 4);
    pump(s);
    s.reloadCheckpoint();
    CHECK(here().first.sector == 1);
    s.restartLevel();
    CHECK(here().first.sector == 4);
}

TEST_CASE("The hub shows the island as cleared after the mission, and not before", "[island][mission][gate]") {
    Scratch tmp("gate_hub");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_hub";
    GameSession s{cfg};
    REQUIRE(s.start());
    // In the hub's plaza, 18 m from each gate and facing it: the escape gate to the north, the island gate to the west.
    const glm::vec3 atEscape{0.0f, 1.7f, -38.0f}, towardsEscape{0.0f, 0.0f, -1.0f};
    const glm::vec3 atIsland{-10.0f, 1.7f, 25.0f}, towardsIsland{-1.0f, 0.0f, 0.0f};

    GameSession::GateView escape = s.gateInView(atEscape, towardsEscape), island = s.gateInView(atIsland, towardsIsland);
    REQUIRE(escape.valid);
    REQUIRE(island.valid);
    CHECK(escape.text() == "LEVEL01_ESCAPE");
    CHECK(island.text() == "KODIAK_ISLAND");
    CHECK_FALSE(escape.cleared);
    CHECK_FALSE(island.cleared);

    s.progress.complete("kodiak_island");              // the island mission finished (see the end-to-end test above)
    CHECK(s.gateInView(atIsland, towardsIsland).cleared);
    CHECK_FALSE(s.gateInView(atEscape, towardsEscape).cleared);      // only its own gate
    s.progress.complete("level01_escape");
    CHECK(s.gateInView(atEscape, towardsEscape).cleared);
    CHECK(s.gateInView(atIsland, towardsIsland).cleared);

    // The kodiak_range gate stays unmarked: it has no mission to clear.
    const glm::vec3 atRange{10.0f, 1.7f, -15.0f}, towardsRange{1.0f, 0.0f, 0.0f};
    const GameSession::GateView range = s.gateInView(atRange, towardsRange);
    REQUIRE(range.valid);
    CHECK(range.text() == "KODIAK_RANGE");
    CHECK_FALSE(range.cleared);
}
