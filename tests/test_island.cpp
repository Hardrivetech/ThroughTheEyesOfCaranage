#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/Material.hpp"
#include "game/Level.hpp"
#include "game/LevelAudit.hpp"
#include "game/LevelGraph.hpp"
#include "game/Movement.hpp"
#include "game/Triggers.hpp"
#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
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
    // Each sector has an opener for its own door.
    for (int sector = 0; sector < 6; ++sector) {
        int openers = 0;
        for (const TriggerVolume& t : L.triggers)
            openers += t.action == TriggerAction::OpenDoor && t.condition == TriggerCondition::SectorCleared && t.sector == sector &&
                       t.param == 10 + 10 * sector;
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
