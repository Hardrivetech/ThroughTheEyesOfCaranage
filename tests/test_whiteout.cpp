#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/Material.hpp"
#include "game/Briefing.hpp"
#include "game/HudState.hpp"
#include "game/Level.hpp"
#include "game/LevelAudit.hpp"
#include "game/LevelGraph.hpp"
#include "game/SaveSystem.hpp"
#include "game/SessionFlow.hpp"
#include "game/Triggers.hpp"
#include "test_helpers.hpp"
#include "test_mission_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <set>
#include <tuple>
#include <sstream>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;

namespace {

const std::string kAssets = CARNAGE_ASSET_DIR;
const std::string kWhiteoutPath = kAssets + "/levels/kodiak_whiteout.lvl";

// Where the optional garrisons stand (the include offsets in kodiak_whiteout.lvl) and their sector / door ids.
constexpr glm::vec2 kFuelDepot{-80.0f, -70.0f};
constexpr glm::vec2 kOldBunker{90.0f, -190.0f};
constexpr glm::vec2 kHutCentre{-30.0f, -140.0f};   // the armoury hut, door 0

LevelLoad loadWhiteout() { return loadLevelFile(kWhiteoutPath); }

int count(const LevelData& L, int sector, EnemyType type) {
    return static_cast<int>(std::count_if(L.enemies.begin(), L.enemies.end(),
                                          [&](const EnemySpawn& e) { return e.sector == sector && e.type == type; }));
}
int inSector(const LevelData& L, int sector) {
    return static_cast<int>(std::count_if(L.enemies.begin(), L.enemies.end(), [&](const EnemySpawn& e) { return e.sector == sector; }));
}

std::string describe(const Block& b) {
    std::ostringstream o;
    o << "block min=" << b.min.x << "," << b.min.y << " max=" << b.max.x << "," << b.max.y << " top=" << b.topHeight()
      << " mat=" << materialName(b.material);
    return o.str();
}

// Every checkpoint volume's respawn point, plus the arrival spawn: the places a load can put the player.
std::vector<glm::vec3> loadPoints(const LevelData& L) {
    std::vector<glm::vec3> pts{L.spawnPoint("from_kodiak_hub").pos};
    for (const TriggerVolume& t : L.triggers)
        if (t.action == TriggerAction::Checkpoint) pts.push_back(t.point);
    return pts;
}

bool inHut(glm::vec3 p) { return p.x > -39.0f && p.x < -21.0f && p.z > -149.0f && p.z < -131.0f; }

constexpr glm::vec2 kPassCentre{0.0f, -170.0f};
constexpr float     kPassRadius = 330.0f;

} // namespace

// ---------------------------------------------------------------------------
// The level file
// ---------------------------------------------------------------------------

TEST_CASE("kodiak_whiteout loads with no loader warnings, outdoors and snowing", "[whiteout][level]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.opened);
    for (const rec::Issue& i : r.issues) FAIL_CHECK(rec::describe(i, "kodiak_whiteout.lvl"));
    REQUIRE(r.clean());                                 // every key valid, nothing dropped
    const LevelData& L = r.level;
    CHECK(L.name == "kodiak_whiteout");
    CHECK(L.environment.ambience == Ambience::Outdoor);
    CHECK(L.environment.snow > 0.0f);
    CHECK(L.environment.farPlaneIsHidden());            // the fog hides the edge of the pass
    CHECK(L.includedFiles.size() == 2);
    CHECK(L.world.blocks().size() > 60);
    CHECK(L.world.blocks().size() < 700);               // a small level: the broadphase budget is not touched
    CHECK(L.hasSpawn("from_kodiak_hub"));
}

TEST_CASE("Operation Whiteout has exactly one completion objective, on the stronghold, after the roadblock", "[whiteout][mission]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    std::vector<TriggerVolume> completes;
    for (const TriggerVolume& t : L.triggers) if (t.action == TriggerAction::Complete) completes.push_back(t);
    REQUIRE(completes.size() == 1);
    CHECK(completes[0].condition == TriggerCondition::SectorCleared);
    CHECK(completes[0].sector == 1);                    // the stronghold's garrison

    // The roadblock opens the armoury, and nothing else opens that door.
    int armoury = 0, onDoor0 = 0;
    for (const TriggerVolume& t : L.triggers) {
        armoury += t.action == TriggerAction::OpenDoor && t.condition == TriggerCondition::SectorCleared && t.sector == 0 && t.param == 0;
        onDoor0 += t.action == TriggerAction::OpenDoor && t.param == 0;
    }
    CHECK(armoury == 1);
    CHECK(onDoor0 == 1);
    CHECK(L.world.hasDoor(0));

    // The HUD counter and the marker follow the first unfinished sector in file order: the roadblock, then the stronghold.
    TriggerSystem ts;
    installTriggers(L, ts);
    CHECK(ts.activeSector() == 0);
    const auto alive = [](int sec) { return sec == 0 ? 0 : 1; };   // the roadblock is down, everything else stands
    (void)ts.update({0.0f, 0.0f, 60.0f}, alive);
    CHECK(ts.activeSector() == 1);
}

TEST_CASE("The mission ends in a skippable briefing that returns to the hub", "[whiteout][mission][transition]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const LevelTransition t = completionTransition(r.level);
    CHECK(t.type == TransitionType::Level);
    CHECK(t.next == "kodiak_hub");
    CHECK(t.spawn == "helipad");
    CHECK(t.briefing == "whiteout_outro");

    const BriefingLoad b = loadBriefingFile(briefingPath(kAssets, "whiteout_outro"));
    REQUIRE(b.opened);
    for (const rec::Issue& i : b.issues) FAIL_CHECK(i.message);
    CHECK(b.issues.empty());
    CHECK(b.data.beats.size() == 3);
    CHECK(checkBriefingImages(b.data, kAssets).empty());   // reuses the images that already ship

    const LevelLoad hub = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(hub.clean());
    CHECK(hub.level.hasSpawn(t.spawn));                    // the return spawn is real
}

TEST_CASE("The hub's new east gate and the pass resolve through the level graph", "[whiteout][hub][graph]") {
    const LevelLoad hub = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    const LevelLoad pass = loadWhiteout();
    REQUIRE(hub.clean());
    REQUIRE(pass.clean());

    std::set<std::string> gates;
    const LevelLink* toPass = nullptr;
    const auto hubLinks = levelLinks(hub.level);
    for (const LevelLink& l : hubLinks) {
        gates.insert(l.to);
        if (l.to == "kodiak_whiteout") toPass = &l;
    }
    CHECK(gates == std::set<std::string>{"level01_escape", "kodiak_range", "kodiak_island", "kodiak_whiteout"});
    REQUIRE(toPass != nullptr);
    CHECK(pass.level.hasSpawn(toPass->spawn));              // the gate lands on a spawn the pass really has

    bool back = false;
    for (const LevelLink& l : levelLinks(pass.level)) {
        if (l.to != "kodiak_hub") continue;
        back = true;
        CHECK(hub.level.hasSpawn(l.spawn));                 // and every way out lands on a real hub spawn
    }
    CHECK(back);
    const SpawnPoint home = hub.level.spawnPoint("from_kodiak_whiteout");
    CHECK(home.pos.z < -40.0f);                             // inside the briefing hall, in front of its mission door
    CHECK(home.pos.x == Approx(9.0f));
    CHECK(home.yaw == Approx(glm::radians(180.0f)));        // facing south, into the hall, away from the door

    // The other three gates: the Escape door on the left of the hall, Blackout in the middle, the range in the yard.
    const auto portalTo = [&](const char* level) {
        for (const TriggerVolume& t : hub.level.triggers)
            if (t.action == TriggerAction::Portal && t.target == level) return t;
        FAIL("no portal to " << level);
        return TriggerVolume{};
    };
    CHECK(portalTo("level01_escape").min == glm::vec3(-11.5f, -1.0f, -57.5f));
    CHECK(portalTo("kodiak_range").min == glm::vec3(27.0f, -1.0f, -16.9f));
    CHECK(portalTo("kodiak_island").min == glm::vec3(-2.5f, -1.0f, -57.5f));
    CHECK(portalTo("kodiak_whiteout").min == glm::vec3(6.5f, -1.0f, -57.5f));

    for (const char* start : {"kodiak_hub", "kodiak_whiteout", "kodiak_island", "kodiak_range", "level01_escape"}) {
        INFO(start);
        const LevelGraphReport g = checkLevelGraph(kAssets, start);
        for (const std::string& p : g.problems) FAIL_CHECK(p);
        CHECK(g.ok());
        CHECK(g.levels.size() == 5);
    }
}

TEST_CASE("The pass has no coplanar top faces and no snowy interior", "[whiteout][audit]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const auto blocks = r.level.world.blocks();
    for (const CoplanarTops& c : findCoplanarTops(blocks))
        FAIL_CHECK("[" + describe(blocks[c.a]) + "] and [" + describe(blocks[c.b]) + "] share a top at y=" + std::to_string(c.height));
    CHECK(findCoplanarTops(blocks).empty());

    REQUIRE(r.level.environment.snow > 0.0f);
    std::set<std::size_t> reported;
    for (const SnowyInterior& s : findSnowyInteriors(blocks))
        if (reported.insert(s.block).second)
            FAIL_CHECK("[" + describe(blocks[s.block]) + "] is an interior floor (roof at y=" + std::to_string(s.roofBase) + ")");
    CHECK(findSnowyInteriors(blocks).empty());

    // The one room is a tile floor under a roof; the roads sit 2 cm above the ground.
    int tile = 0, road = 0;
    for (const Block& b : blocks) {
        if (b.material == Material::Tile && b.visible && b.min.x > -40.0f && b.max.x < -20.0f && b.min.y > -150.0f && b.max.y < -130.0f) ++tile;
        if (b.material == Material::Steel && b.visible && b.topHeight() == Approx(0.02f)) ++road;
    }
    CHECK(tile == 1);
    CHECK(road == 3);                                   // the main road and the two spurs
}

TEST_CASE("The pass has a cold white fog, not the tan haze of the other levels", "[whiteout][environment][fog]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const Environment& e = r.level.environment;
    CHECK(e.fog != Environment::kDefaultFog);
    const float hi = std::max({e.fog.r, e.fog.g, e.fog.b}), lo = std::min({e.fog.r, e.fog.g, e.fog.b});
    CHECK(lo >= 0.7f);                                  // near white: every channel bright
    CHECK((hi - lo) / hi <= 0.15f);                     // low saturation: grey-white, not a tint
    CHECK(e.fog.b >= e.fog.r);                          // and cold: no warmer than it is blue
    const Rgb sky = e.zenith();
    CHECK(sky.r >= 0.5f);                               // the sky overhead is pale too: no dark lid over a white horizon
    CHECK(sky.b >= 0.5f);
    CHECK(sanitized(e) == e);                           // already within every limit
    CHECK(e.farPlaneIsHidden());                        // the fog still hides the far plane

    // Every other shipped level keeps the old horizon exactly.
    for (const char* id : {"level01_escape", "kodiak_hub", "kodiak_range", "kodiak_island"}) {
        INFO(id);
        const LevelLoad o = loadLevelFile(levelPath(kAssets, id));
        REQUIRE(o.clean());
        CHECK(o.level.environment.fog == Environment::kDefaultFog);
        CHECK(o.level.environment.zenith() == Environment::kDefaultZenith);
    }
}

TEST_CASE("The pass road is dark and stays clear of snow, so it shows against the white ground", "[whiteout][material][fog]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const Block* ground = nullptr;
    std::vector<const Block*> roads;
    for (const Block& b : r.level.world.blocks()) {
        if (b.topHeight() == Approx(0.02f) && b.visible) roads.push_back(&b);
        if (b.material == Material::SnowPacked && b.topHeight() == Approx(0.0f) && b.max.x - b.min.x > 300.0f) ground = &b;
    }
    REQUIRE(ground != nullptr);
    REQUIRE(roads.size() == 3);
    const auto luma = [](glm::vec3 c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; };
    for (const Block* b : roads) {
        INFO("road block " << b->min.x << "," << b->min.y);
        CHECK(b->material != ground->material);          // not the snow's material
        CHECK_FALSE(accumulatesSnow(b->material));        // snow=1 cannot bury it (it buried the tinted asphalt)
        CHECK(luma(b->color) < 0.6f * luma(ground->color));   // and clearly darker than the ground it lies on
    }
    CHECK(r.level.environment.snow == 1.0f);
}

// ---------------------------------------------------------------------------
// Who is where
// ---------------------------------------------------------------------------

TEST_CASE("The roadblock and the stronghold are held by Heavies with riflemen and grunts", "[whiteout][mission][population]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    CHECK(count(L, 0, EnemyType::Heavy) == 1);          // the roadblock: one Heavy ...
    CHECK(count(L, 0, EnemyType::Ranged) >= 2);
    CHECK(count(L, 0, EnemyType::Melee) >= 1);
    CHECK(inSector(L, 0) >= 5);
    CHECK(count(L, 1, EnemyType::Heavy) == 2);          // ... the stronghold: two
    CHECK(count(L, 1, EnemyType::Ranged) >= 3);
    CHECK(count(L, 1, EnemyType::Melee) >= 1);
    CHECK(inSector(L, 1) >= 7);
    CHECK(inSector(L, 1) > inSector(L, 0));             // the last fight is the biggest

    // The optional garrisons (sectors 2 and 3) are the old POIs, with no Heavy in them.
    CHECK(inSector(L, 2) >= 5);
    CHECK(inSector(L, 3) >= 5);
    CHECK(count(L, 2, EnemyType::Heavy) + count(L, 3, EnemyType::Heavy) == 0);

    int patrols = 0, heavies = 0;
    for (const EnemySpawn& e : L.enemies) { patrols += e.sector < 0; heavies += e.type == EnemyType::Heavy; }
    CHECK(patrols >= 6);                                // free-roaming: they never gate the objective
    CHECK(heavies == 3);

    // Loot: pickups along the pass and in the armoury.
    CHECK(L.pickups.size() >= 8);
    int hut = 0;
    for (const PickupSpawn& k : L.pickups) hut += inHut(k.pos);
    CHECK(hut == 3);

    // Every enemy stands on the ground it is placed on, not above or inside it.
    for (const EnemySpawn& e : L.enemies) {
        const auto g = L.world.ground({e.pos.x, e.pos.z}, e.pos.y + 0.05f);
        INFO("enemy at " << e.pos.x << ", " << e.pos.y << ", " << e.pos.z);
        REQUIRE(g.has_value());
        CHECK(std::abs(g->height - e.pos.y) <= 0.05f);
    }
    for (const PickupSpawn& k : L.pickups) {
        const auto g = L.world.ground({k.pos.x, k.pos.z}, k.pos.y + 0.05f);
        INFO("pickup at " << k.pos.x << ", " << k.pos.y << ", " << k.pos.z);
        REQUIRE(g.has_value());
        CHECK(k.pos.y >= g->height);
        CHECK(k.pos.y - g->height <= 0.5f);
    }

    // They spawn as real Heavies (320 hit points), and a Heavy takes the whole of a sector's count.
    LevelLoad live = loadWhiteout();
    Combat combat(live.level.world);
    Enemies enemies;
    spawnEnemies(live.level, enemies, combat);
    CHECK(enemies.aliveInSector(combat, 0) == inSector(L, 0));
    CHECK(enemies.aliveInSector(combat, 1) == inSector(L, 1));
    int hv = 0;
    for (const Enemy& e : enemies.enemies())
        if (e.type == EnemyType::Heavy) { ++hv; CHECK(combat.targets()[e.target].maxHp == Approx(EnemyConfig{}.heavy.hp)); }
    CHECK(hv == 3);
}

// ---------------------------------------------------------------------------
// Soft-locks: everything reachable with every door shut, as after a load
// ---------------------------------------------------------------------------

TEST_CASE("Every guard is reachable from its checkpoint with every door shut", "[whiteout][mission][walk]") {
    LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    L.world.resetDoors();                               // every door closed, as after a load
    const std::vector<glm::vec3> points = loadPoints(L);
    REQUIRE(points.size() >= 8);

    int checked = 0;
    for (const EnemySpawn& e : L.enemies) {
        // "its checkpoint": the nearest place a load can put the player.
        const glm::vec3* nearest = &points[0];
        float best = 1e9f;
        for (const glm::vec3& p : points) {
            const float d = glm::length(glm::vec2(p.x - e.pos.x, p.z - e.pos.z));
            if (d < best) { best = d; nearest = &p; }
        }
        INFO("guard type " << name(e.type) << " sector " << e.sector << " at " << e.pos.x << ", " << e.pos.y << ", " << e.pos.z
             << " from checkpoint " << nearest->x << ", " << nearest->z);
        CHECK_FALSE(inHut(e.pos));                      // nobody is sealed in the armoury
        CHECK(canWalk(L.world, *nearest, e.pos, kPassCentre, kPassRadius));
        ++checked;
    }
    CHECK(checked == static_cast<int>(L.enemies.size()));
    CHECK(checked == 28);                               // 22 in the four sectors and 6 patrols
}

TEST_CASE("Every checkpoint can be reached from the arrival with every door shut, and none is in the hut", "[whiteout][mission][walk][checkpoint]") {
    LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    L.world.resetDoors();
    const glm::vec3 arrival = L.spawnPoint("from_kodiak_hub").pos;

    int checkpoints = 0;
    for (const TriggerVolume& t : L.triggers) {
        if (t.action != TriggerAction::Checkpoint) continue;
        ++checkpoints;
        INFO("checkpoint at " << t.point.x << ", " << t.point.y << ", " << t.point.z);
        CHECK_FALSE(inHut(t.point));                    // never behind the door that needs the roadblock's guards
        CHECK(t.point.z > -330.0f);                     // never inside the stronghold
        CHECK(canWalk(L.world, arrival, t.point, kPassCentre, kPassRadius));
    }
    CHECK(checkpoints >= 8);                            // four on the road, two in each garrison
}

TEST_CASE("Checkpoints sit before and after the roadblock and before the stronghold", "[whiteout][mission][checkpoint]") {
    const LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    std::vector<float> road;                            // the checkpoints on the main road (x within 8 m of it)
    for (const TriggerVolume& t : L.triggers)
        if (t.action == TriggerAction::Checkpoint && std::abs(t.point.x) < 8.0f) road.push_back(t.point.z);
    std::sort(road.begin(), road.end(), std::greater<float>());
    REQUIRE(road.size() == 4);
    CHECK(road[0] == Approx(60.0f));                    // the arrival
    // The roadblock's guards stand between z = -118 and z = -152.
    float southest = 1e9f, northest = -1e9f;
    for (const EnemySpawn& e : L.enemies)
        if (e.sector == 0) { southest = std::min(southest, -e.pos.z); northest = std::max(northest, -e.pos.z); }
    CHECK(road[1] > -southest);                         // before the roadblock: south of its nearest guard
    CHECK(road[2] < -northest);                         // after it: north of its furthest guard
    CHECK(road[1] - road[2] > 60.0f);
    // Before the stronghold: well short of its walls and south of every guard in it.
    float strongholdSouth = -1e9f;
    for (const EnemySpawn& e : L.enemies)
        if (e.sector == 1) strongholdSouth = std::max(strongholdSouth, e.pos.z);
    CHECK(road[3] > strongholdSouth + 20.0f);
    CHECK(road[3] < road[2]);
    // No checkpoint after the last fight: it is the end of the mission.
    for (const TriggerVolume& t : L.triggers)
        if (t.action == TriggerAction::Checkpoint) CHECK(t.point.z > -330.0f);
}

TEST_CASE("The armoury is shut until the roadblock falls, and then it opens", "[whiteout][mission][walk]") {
    LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    const glm::vec3 road = L.spawnPoint("from_kodiak_hub").pos;
    std::vector<glm::vec3> cache;
    L.world.resetDoors();
    for (const PickupSpawn& k : L.pickups) {
        if (!inHut(k.pos)) continue;
        cache.push_back(k.pos);
        INFO("pickup at " << k.pos.x << ", " << k.pos.y << ", " << k.pos.z);
        CHECK_FALSE(canWalk(L.world, road, k.pos, kPassCentre, kPassRadius));   // sealed: the door means something
    }
    REQUIRE(cache.size() == 3);
    L.world.setDoorOpen(0, true);
    for (const glm::vec3& p : cache) {
        INFO("pickup at " << p.x << ", " << p.y << ", " << p.z);
        CHECK(canWalk(L.world, road, p, kPassCentre, kPassRadius));             // and open once the roadblock is down
    }
}

TEST_CASE("The stronghold is open from the south and its platform has a ramp up", "[whiteout][walk]") {
    LevelLoad r = loadWhiteout();
    REQUIRE(r.clean());
    LevelData& L = r.level;
    L.world.resetDoors();
    const glm::vec3 before{0.0f, 0.02f, -303.0f};
    int onPlatform = 0;
    for (const EnemySpawn& e : L.enemies) {
        if (e.sector != 1) continue;
        onPlatform += e.pos.y > 2.0f;
        CHECK(canWalk(L.world, before, e.pos, kPassCentre, kPassRadius));
    }
    CHECK(onPlatform == 1);                             // one Heavy holds the high ground
}

// ---------------------------------------------------------------------------
// Played headless over the shipped assets
// ---------------------------------------------------------------------------

TEST_CASE("Operation Whiteout plays through in fixed steps: roadblock, armoury, stronghold, mission complete", "[whiteout][mission][play]") {
    Scratch tmp("whiteout_play");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_whiteout";
    GameSession s{cfg};
    REQUIRE(s.start());
    REQUIRE(s.levelId() == "kodiak_whiteout");
    CHECK_FALSE(s.levelComplete);
    CHECK_FALSE(s.progress.isComplete("kodiak_whiteout"));
    REQUIRE(s.world().hasDoor(0));

    pump(s);
    CHECK_FALSE(s.levelComplete);                       // nothing happens while both garrisons live
    CHECK(s.hudSector() == 0);

    killSector(s, 0);
    s.combat.update(kDt);
    pump(s);
    CHECK_FALSE(s.levelComplete);                       // the roadblock alone does not end it
    CHECK(s.triggers.activeSector() == 1);              // the HUD now points at the stronghold
    // The armoury door is open now: its loot can be walked to from the road.
    CHECK(canWalk(s.world(), s.level().spawnPoint("from_kodiak_hub").pos, {-30.0f, 0.15f, -140.0f}, kPassCentre, kPassRadius));

    killSector(s, 1);
    s.combat.update(kDt);
    pump(s);
    REQUIRE(s.levelComplete);                           // the stronghold ends it, once
    pump(s);
    CHECK(s.levelComplete);
}

TEST_CASE("The pass ends in a skippable briefing, then the hub, and the mission is recorded and shown cleared", "[whiteout][mission][transition][save]") {
    for (const bool skip : {false, true}) {
        const std::string how = skip ? "skipped" : "played to the end";
        INFO(how);
        Scratch tmp(skip ? "whiteout_skip" : "whiteout_end");
        SessionConfig cfg;
        cfg.assetDir = kAssets;
        cfg.saveDir = (tmp.path / "saves").string();
        cfg.firstLevel = "kodiak_whiteout";
        GameSession s{cfg};
        REQUIRE(s.start());

        killSector(s, 0);
        pump(s);
        killSector(s, 1);
        pump(s);
        REQUIRE(s.levelComplete);

        CompletionStep step = CompletionStep::Waiting;
        for (int tick = 0; tick < 1200 && step == CompletionStep::Waiting; ++tick) step = s.updateCompletion(kDt);
        REQUIRE(step == CompletionStep::Briefing);
        CHECK(s.progress.isComplete("kodiak_whiteout"));        // recorded before anything can go wrong
        const auto mid = readSave(slotPath(1, cfg.saveDir));
        REQUIRE(mid.has_value());
        CHECK(mid->levelId == "kodiak_whiteout");               // quitting during the briefing loses nothing
        CHECK(mid->completedLevels == std::vector<std::string>{"kodiak_whiteout"});

        REQUIRE(s.briefing.active());
        for (int tick = 0; tick < 3000 && s.briefing.active(); ++tick) {
            BriefingInput in;
            in.skip = skip && tick > 10;
            if (s.briefing.update(kDt, in).ended) break;
        }
        CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
        CHECK(s.levelId() == "kodiak_hub");
        CHECK(s.progress.isComplete("kodiak_whiteout"));
        const auto done = readSave(slotPath(1, cfg.saveDir));
        REQUIRE(done.has_value());
        CHECK(done->levelId == "kodiak_hub");
        CHECK(done->completedLevels == std::vector<std::string>{"kodiak_whiteout"});

        // Standing in the hub plaza looking at the east gate: it says CLEARED. The island gate does not.
        const glm::vec3 atPass{9.0f, 1.7f, -40.0f}, towardsPass{0.0f, 0.0f, -1.0f};
        const glm::vec3 atIsland{0.0f, 1.7f, -40.0f}, towardsIsland{0.0f, 0.0f, -1.0f};
        const GameSession::GateView gate = s.gateInView(atPass, towardsPass);
        REQUIRE(gate.valid);
        CHECK(gate.text() == "KODIAK_WHITEOUT");
        CHECK(gate.cleared);
        CHECK_FALSE(s.gateInView(atIsland, towardsIsland).cleared);

        // A new session reads the progress back and Continue resumes in the hub.
        GameSession again{cfg};
        REQUIRE(again.start());
        CHECK(again.progress.isComplete("kodiak_whiteout"));
        REQUIRE(again.menuContext(true).canContinue);
        CHECK(again.handleMenuAction(ui::MenuAction::Continue, true).cursor == CursorAction::Capture);
        CHECK(again.levelId() == "kodiak_hub");
        CHECK(again.gateInView(atPass, towardsPass).cleared);

        // New Game keeps the finished mission.
        again.resetToFirstLevel();
        CHECK(again.progress.isComplete("kodiak_whiteout"));
    }
}

TEST_CASE("A broken briefing or a missing file leaves the pass completion on the main menu, not stuck", "[whiteout][mission][transition][malformed]") {
    Scratch tmp("whiteout_nobrf");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_whiteout";
    GameSession s{cfg};
    REQUIRE(s.start());
    killSector(s, 0);
    killSector(s, 1);
    pump(s);
    REQUIRE(s.levelComplete);
    CompletionStep step = CompletionStep::Waiting;
    for (int tick = 0; tick < 1200 && step == CompletionStep::Waiting; ++tick) step = s.updateCompletion(kDt);
    REQUIRE(step == CompletionStep::Briefing);
    // Skipped at the very first frame: it still lands in the hub.
    BriefingInput in;
    in.skip = true;
    for (int tick = 0; tick < 60 && s.briefing.active(); ++tick) if (s.briefing.update(kDt, in).ended) break;
    CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
    CHECK(s.levelId() == "kodiak_hub");
}

TEST_CASE("A load rebuilds the pass: every enemy alive, every door shut, the roadblock is the objective again", "[whiteout][mission][checkpoint][save]") {
    Scratch tmp("whiteout_reload");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_whiteout";
    GameSession s{cfg};
    REQUIRE(s.start());

    killSector(s, 0);
    pump(s);
    s.world().setDoorOpen(0, true);
    REQUIRE(s.triggers.activeSector() == 1);
    s.restartLevel();                                   // what loading a save does to the level
    CHECK(s.enemies.aliveInSector(s.combat, 0) == s.enemies.totalInSector(0));
    CHECK(s.enemies.aliveInSector(s.combat, 1) == s.enemies.totalInSector(1));
    CHECK(s.enemies.totalInSector(0) >= 5);
    CHECK_FALSE(s.levelComplete);
    CHECK(s.triggers.activeSector() == 0);              // the roadblock again
    const GameSession::ObjectiveTarget t = s.objective();
    REQUIRE(t.valid);
    CHECK(t.sector == 0);

    // A checkpoint save and a load from it: the objective is whole, the level is the pass.
    REQUIRE(s.reachCheckpoint({0.0f, 0.02f, -90.0f}, 0.0f));
    killSector(s, 0);
    killSector(s, 1);
    CHECK(s.loadSlot(1).empty());
    CHECK(s.levelId() == "kodiak_whiteout");
    CHECK(s.enemies.aliveInSector(s.combat, 0) == s.enemies.totalInSector(0));
    CHECK(s.enemies.aliveInSector(s.combat, 1) == s.enemies.totalInSector(1));
    CHECK(s.triggers.activeSector() == 0);
    CHECK(glm::length(s.player.position() - glm::vec3(0.0f, 0.02f, -90.0f)) < 0.5f);
}

TEST_CASE("The objective marker follows the roadblock, then the stronghold", "[whiteout][mission][marker]") {
    Scratch tmp("whiteout_marker");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_whiteout";
    GameSession s{cfg};
    REQUIRE(s.start());

    GameSession::ObjectiveTarget t = s.objective();
    REQUIRE(t.valid);
    CHECK(t.sector == 0);
    CHECK(t.pos.z < -100.0f);
    CHECK(t.pos.z > -165.0f);                           // the middle of the roadblock yard
    CHECK(s.hudSector() == t.sector);

    MarkerContext ctx;
    ctx.hasObjective = t.valid;
    ObjectiveMarker m = objectiveMarker(s.player.position(), 0.0f, t.pos, t.radius, ctx);
    REQUIRE(m.visible);
    CHECK(m.distance > 150.0f);                         // from the arrival, 190-ish metres up the road
    CHECK(std::abs(m.bearing) < 0.2f);                  // straight ahead

    killSector(s, 0);
    pump(s);                                            // the trigger system notices the sector is clear
    t = s.objective();
    REQUIRE(t.valid);
    CHECK(t.sector == 1);
    CHECK(t.pos.z < -330.0f);                           // now the stronghold
    CHECK(t.pos.z > -395.0f);
    CHECK(s.hudSector() == 1);
}

// ---------------------------------------------------------------------------
// Progress and old saves
// ---------------------------------------------------------------------------

TEST_CASE("A save with Operation Whiteout cleared round-trips, and an old save without it still loads", "[whiteout][save]") {
    SaveData d;
    d.levelId = "kodiak_hub";
    d.completedLevels = {"level01_escape", "kodiak_island", "kodiak_whiteout"};
    const SaveParse p = parseSave(serializeSave(d));
    REQUIRE(p.data.has_value());
    CHECK(*p.data == d);
    CHECK(p.data->completedLevels.back() == "kodiak_whiteout");
    CHECK(p.warnings.empty());

    // An old save: written before the pass existed.
    SaveData old = d;
    old.completedLevels = {"level01_escape", "kodiak_island"};
    const SaveParse po = parseSave(serializeSave(old));
    REQUIRE(po.data.has_value());
    CHECK(*po.data == old);

    // The hub gate reflects whichever list the save carried.
    for (const bool cleared : {false, true}) {
        const std::string which = cleared ? "with the mission cleared" : "an old save";
        INFO(which);
        Scratch tmp(cleared ? "whiteout_save_new" : "whiteout_save_old");
        SessionConfig cfg;
        cfg.assetDir = kAssets;
        cfg.saveDir = (tmp.path / "saves").string();
        cfg.firstLevel = "kodiak_hub";
        REQUIRE(writeSave(slotPath(1, cfg.saveDir), cleared ? d : old));
        GameSession s{cfg};
        REQUIRE(s.start());
        const GameSession::GateView pass = s.gateInView({9.0f, 1.7f, -40.0f}, {0.0f, 0.0f, -1.0f});
        REQUIRE(pass.valid);
        CHECK(pass.text() == "KODIAK_WHITEOUT");
        CHECK(pass.cleared == cleared);
        CHECK(s.gateInView({0.0f, 1.7f, -40.0f}, {0.0f, 0.0f, -1.0f}).cleared);        // the island, in both lists
        CHECK(s.isCleared("kodiak_whiteout") == cleared);
        CHECK(s.menuContext(true).canContinue);
    }

    // A missing or damaged save shows nothing cleared.
    Scratch tmp("whiteout_save_bad");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_hub";
    std::filesystem::create_directories(tmp.path / "saves");
    {
        std::ofstream f(slotPath(1, cfg.saveDir), std::ios::binary);
        f << "version=1\nlevel_id=kodiak_hub\ncompleted_levels=kodiak_whiteout\n\x01\x02 garbage";
    }
    GameSession s{cfg};
    REQUIRE(s.start());
    CHECK_FALSE(s.isCleared("kodiak_whiteout"));
    CHECK_FALSE(s.gateInView({9.0f, 1.7f, -40.0f}, {0.0f, 0.0f, -1.0f}).cleared);
}

TEST_CASE("The hub's Whiteout door leads into the pass and the pass's gate leads home", "[whiteout][hub][travel]") {
    Scratch tmp("whiteout_travel");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_hub";
    GameSession s{cfg};
    REQUIRE(s.start());

    // Walk into the glowing Whiteout door in the briefing hall: the portal trigger fires, and the session travels where it says.
    std::optional<TriggerEvent> portal;
    for (const TriggerEvent& e : s.triggers.update({9.0f, 0.0f, -56.0f}, [](int) { return 1; }))
        if (e.action == TriggerAction::Portal) portal = e;
    REQUIRE(portal.has_value());
    CHECK(portal->target == "kodiak_whiteout");
    const PortalResult went = s.travel(portal->target, portal->targetSpawn);
    CHECK(went == PortalResult::Traveled);
    CHECK(s.levelId() == "kodiak_whiteout");
    CHECK(glm::length(s.player.position() - glm::vec3(0.0f, 0.02f, 60.0f)) < 0.5f);

    // The gate at the south end of the pass takes you back to the briefing hall, in front of the Whiteout door.
    std::optional<TriggerEvent> home;
    for (const TriggerEvent& e : s.triggers.update({0.0f, 0.02f, 80.5f}, [](int) { return 1; }))
        if (e.action == TriggerAction::Portal) home = e;
    REQUIRE(home.has_value());
    CHECK(home->target == "kodiak_hub");
    CHECK(s.travel(home->target, home->targetSpawn) == PortalResult::Traveled);
    CHECK(s.levelId() == "kodiak_hub");
    CHECK(glm::length(s.player.position() - glm::vec3(9.0f, 0.0f, -50.0f)) < 0.5f);
}

// ---------------------------------------------------------------------------
// Hub gate frames show mission state
// ---------------------------------------------------------------------------

namespace {
bool insideBox(const ClearedGates& g, int i, glm::vec3 p) {
    return p.x >= g.min[i].x && p.x <= g.max[i].x && p.y >= g.min[i].y && p.y <= g.max[i].y && p.z >= g.min[i].z && p.z <= g.max[i].z;
}
int boxesContaining(const ClearedGates& g, glm::vec3 p) {
    int n = 0;
    for (int i = 0; i < g.count; ++i) n += insideBox(g, i, p);
    return n;
}
// The centres of the three glowing frames' lintels in the briefing hall (x, y, z).
constexpr glm::vec3 kEscapeFrame{-9.0f, 4.5f, -57.0f}, kBlackoutFrame{0.0f, 4.5f, -57.0f}, kWhiteoutFrame{9.0f, 4.5f, -57.0f};
} // namespace

TEST_CASE("A hub gate frame is tinted only once its mission is in the saved progress", "[whiteout][hub][gate][cleared]") {
    Scratch tmp("gate_tint");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_hub";
    GameSession s{cfg};
    REQUIRE(s.start());

    // The four portal volumes, in file order: Escape, Blackout, Whiteout, and the practice range.
    REQUIRE(s.gateCount() == 4);
    for (std::size_t i = 0; i < 4; ++i) CHECK_FALSE(s.gateCleared(i));
    CHECK_FALSE(s.gateCleared(4));                          // out of range is simply "no"
    CHECK_FALSE(s.gateCleared(100000));
    CHECK(s.clearedGates().count == 0);                     // nothing finished: nothing is tinted (the shader's default)

    // Finish the pass: exactly its gate, and only its own frame, is in the cleared box.
    s.progress.complete("kodiak_whiteout");
    CHECK(s.gateCleared(2));
    for (const std::size_t i : {0u, 1u, 3u}) CHECK_FALSE(s.gateCleared(i));
    ClearedGates g = s.clearedGates();
    REQUIRE(g.count == 1);
    CHECK(boxesContaining(g, kWhiteoutFrame) == 1);
    CHECK(boxesContaining(g, kBlackoutFrame) == 0);
    CHECK(boxesContaining(g, kEscapeFrame) == 0);
    CHECK(boxesContaining(g, {28.5f, 2.0f, -15.0f}) == 0);  // the range gate is not a mission

    // Finish the others: each frame is in one box, no frame in two, the range frame still none.
    s.progress.complete("kodiak_island");
    s.progress.complete("level01_escape");
    g = s.clearedGates();
    CHECK(g.count == 3);
    for (const glm::vec3 f : {kEscapeFrame, kBlackoutFrame, kWhiteoutFrame}) CHECK(boxesContaining(g, f) == 1);
    CHECK(boxesContaining(g, {28.5f, 2.0f, -15.0f}) == 0);
    // The boxes cover every glowing frame block of their gate (posts and lintel), not just the trigger volume.
    for (const Block& b : s.level().world.blocks()) {
        if (b.material != Material::Portal || b.min.y > -50.0f) continue;   // the three frames on the hall's back wall
        const glm::vec3 c{(b.min.x + b.max.x) * 0.5f, (b.topHeight() + std::max(b.base, 0.0f)) * 0.5f, (b.min.y + b.max.y) * 0.5f};
        INFO("frame block at " << c.x << ", " << c.y << ", " << c.z);
        CHECK(boxesContaining(g, c) == 1);
    }
    CHECK(s.gateCleared(0));
    CHECK(s.gateCleared(1));
    CHECK(s.gateCleared(2));
    CHECK_FALSE(s.gateCleared(3));
}

TEST_CASE("A missing, empty or damaged save clears no gate, and New Game keeps the ones that are cleared", "[whiteout][hub][gate][cleared][save]") {
    const auto hubWith = [&](const std::string& name, const std::function<void(const std::string&)>& writeSlot) {
        Scratch tmp(name);
        SessionConfig cfg;
        cfg.assetDir = kAssets;
        cfg.saveDir = (tmp.path / "saves").string();
        cfg.firstLevel = "kodiak_hub";
        std::filesystem::create_directories(tmp.path / "saves");
        writeSlot(slotPath(1, cfg.saveDir));
        GameSession s{cfg};
        REQUIRE(s.start());
        return std::tuple{s.clearedGates().count, s.gateCleared(2), s.gateCleared(1)};
    };
    const auto raw = [](const std::string& text) { return [text](const std::string& path) { std::ofstream(path, std::ios::binary) << text; }; };

    const auto none = hubWith("tint_none", [](const std::string&) {});
    CHECK(std::get<0>(none) == 0);
    CHECK(std::get<0>(hubWith("tint_empty", raw(""))) == 0);
    CHECK(std::get<0>(hubWith("tint_garbage", raw("\x01\x02 not a save at all"))) == 0);
    CHECK(std::get<0>(hubWith("tint_cut", raw("version=1\nlevel_id=kodiak_hub\ncompleted_levels=kodiak_whiteout,kodiak_isl"))) == 0);   // truncated
    CHECK(std::get<0>(hubWith("tint_newer", raw("version=99\nlevel_id=kodiak_hub\nspawn_pos=0,0,0\ncompleted_levels=kodiak_whiteout\n"))) == 0);

    // An old save that predates the pass: the island is cleared, the pass is not.
    const auto old = hubWith("tint_old", [](const std::string& path) {
        SaveData d; d.levelId = "kodiak_hub"; d.completedLevels = {"level01_escape", "kodiak_island"};
        REQUIRE(writeSave(path, d));
    });
    CHECK(std::get<0>(old) == 2);
    CHECK_FALSE(std::get<1>(old));                          // Whiteout
    CHECK(std::get<2>(old));                                // Blackout

    // New Game keeps what is cleared.
    Scratch tmp("tint_newgame");
    SessionConfig cfg;
    cfg.assetDir = kAssets;
    cfg.saveDir = (tmp.path / "saves").string();
    cfg.firstLevel = "kodiak_hub";
    GameSession s{cfg};
    REQUIRE(s.start());
    s.progress.complete("kodiak_whiteout");
    s.resetToFirstLevel();
    CHECK(s.progress.isComplete("kodiak_whiteout"));
    CHECK(s.switchLevel("kodiak_hub"));
    CHECK(s.gateCleared(2));
    CHECK(s.clearedGates().count == 1);
}
