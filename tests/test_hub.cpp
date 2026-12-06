#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "game/Camera.hpp"
#include "game/LevelGraph.hpp"
#include "game/Movement.hpp"
#include "test_helpers.hpp"
#include "game/Vehicle.hpp"
#include "test_mission_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

constexpr const char* kAssets = CARNAGE_ASSET_DIR;

bool mentions(const std::string& s, const std::string& needle) { return s.find(needle) != std::string::npos; }
bool anyMentions(const std::vector<std::string>& v, const std::string& needle) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& s) { return mentions(s, needle); });
}

// A scratch assets directory with levels/ and briefings/, removed on destruction.
struct TempAssets {
    fs::path root;
    explicit TempAssets(const std::string& name) : root("carnage_test_" + name) {
        fs::remove_all(root);
        fs::create_directories(root / "levels");
        fs::create_directories(root / "briefings");
    }
    ~TempAssets() { fs::remove_all(root); }
    std::string dir() const { return root.string(); }

    // A minimal valid level `id`; `header` adds keys to the level record, `extra` adds lines.
    void level(const std::string& id, const std::string& extra = {}, const std::string& header = {},
               const std::string& nameOverride = {}) const {
        std::ofstream(root / "levels" / (id + ".lvl"))
            << "level name=" << (nameOverride.empty() ? id : nameOverride) << (header.empty() ? "" : " " + header) << "\n"
            << "spawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n" << extra << "\n";
    }
    void file(const std::string& relative, const std::string& body) const {
        fs::create_directories((root / relative).parent_path());
        std::ofstream(root / relative) << body;
    }
};

std::string portal(const std::string& to, const std::string& spawn = {}) {
    return "trigger when=enter min=1,-1,1 max=2,3,2 do=portal level=" + to + (spawn.empty() ? "" : " spawn=" + spawn) + "\n";
}

// Walks the player through a real level file with its real triggers and doors.
struct Walker {
    LevelLoad       load;
    TriggerSystem   triggers;
    MovementController player;
    std::optional<TriggerEvent> portal;  // the first portal event seen
    int             doorsOpened = 0;
    float           seconds = 0.0f;

    explicit Walker(const std::string& id, const std::string& spawnName = {})
        : load(loadLevelFile(levelPath(kAssets, id))), player(load.level.world) {
        REQUIRE(load.opened);
        installTriggers(load.level, triggers);
        const SpawnPoint sp = load.level.spawnPoint(spawnName);
        player.respawn(sp.pos);
    }
    Walker(const Walker&) = delete;
    Walker& operator=(const Walker&) = delete;

    void step(float yaw, bool applyTriggers = true) {
        MoveInput in;
        in.move = {0.0f, 1.0f};
        player.tick(kDt, yaw, in);
        seconds += kDt;
        if (!applyTriggers) return;
        for (const TriggerEvent& e : triggers.update(player.position(), [](int) { return 1; })) {
            if (e.action == TriggerAction::OpenDoor) { load.level.world.setDoorOpen(e.param, true); ++doorsOpened; }
            if (e.action == TriggerAction::Portal && !portal) portal = e;
        }
    }
    // Walks until `done` or `maxSeconds`.
    template <class Done>
    void walk(float yaw, float maxSeconds, Done&& done, bool applyTriggers = true) {
        while (seconds < maxSeconds && !done(*this)) step(yaw, applyTriggers);
    }
};

float yawToward(glm::vec2 from, glm::vec2 to) {  // engine yaw that walks from `from` to `to` on the XZ plane
    const glm::vec2 d = to - from;
    return std::atan2(-d.x, -d.y);
}

} // namespace

// ---------------------------------------------------------------------------
// Spawn points
// ---------------------------------------------------------------------------

TEST_CASE("Named spawn points parse, with yaw in degrees", "[hub][spawn][parse]") {
    const LevelLoad r = parseLevel(
        "level name=x\n"
        "spawn pos=1,0,2 yaw=90\n"
        "spawn name=from_a pos=3,0.5,4 yaw=-90\n"
        "spawn name=from_b pos=5,0,6\n"
        "block min=-9,-9 max=9,9 top=0\n");
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    CHECK(near(L.spawn, {1.0f, 0.0f, 2.0f}));
    CHECK(L.spawnYaw == Approx(glm::radians(90.0f)));
    REQUIRE(L.spawns.size() == 2);
    CHECK(L.spawns[0].name == "from_a");
    CHECK(near(L.spawns[0].point.pos, {3.0f, 0.5f, 4.0f}));
    CHECK(L.spawns[0].point.yaw == Approx(glm::radians(-90.0f)));
    CHECK(L.spawns[1].point.yaw == 0.0f);  // default facing
}

TEST_CASE("spawnPoint picks the named spawn, else the default", "[hub][spawn]") {
    const LevelLoad r = parseLevel(
        "level name=x\nspawn pos=1,0,1 yaw=10\nspawn name=door pos=9,0,9 yaw=20\nblock min=-9,-9 max=9,9 top=0\n");
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    CHECK(L.hasSpawn("door"));
    CHECK_FALSE(L.hasSpawn("nope"));
    CHECK_FALSE(L.hasSpawn(""));
    CHECK_FALSE(L.hasSpawn("default"));   // the unnamed spawn is not addressable by name

    const SpawnPoint named = L.spawnPoint("door");
    CHECK(near(named.pos, {9.0f, 0.0f, 9.0f}));
    CHECK(named.yaw == Approx(glm::radians(20.0f)));

    for (const char* fallback : {"", "nope", "default", "DOOR"}) {
        INFO("name: '" << fallback << "'");
        const SpawnPoint p = L.spawnPoint(fallback);
        CHECK(near(p.pos, {1.0f, 0.0f, 1.0f}));
        CHECK(p.yaw == Approx(glm::radians(10.0f)));
    }
    const SpawnPoint dflt = L.spawnPoint();
    CHECK(near(dflt.pos, {1.0f, 0.0f, 1.0f}));
}

TEST_CASE("Bad spawn records are reported and ignored", "[hub][spawn][malformed]") {
    struct Bad { const char* line; const char* expect; };
    const Bad cases[] = {
        {"spawn",                              "missing 'pos'"},
        {"spawn pos=0,0",                      "needs 3 comma-separated"},
        {"spawn pos=0,0,0 yaw=left",           "not a number"},
        {"spawn pos=0,0,0 yaw=nan",            "not a number"},
        {"spawn name=Bad_Name pos=0,0,0",      "'name' must be an id"},
        {"spawn name=a/b pos=0,0,0",           "'name' must be an id"},
        {"spawn name=default pos=0,0,0",       "reserved"},
        {"spawn pos=0,0,0 colour=red",         "unknown key 'colour'"},
        {"spawn name=a pos=1,1,1",             "duplicate spawn name 'a'"},   // `a` is defined on line 4
        {"spawn pos=7,7,7",                    "duplicate default spawn"},
    };
    for (const Bad& c : cases) {
        INFO("line: " << c.line);
        const LevelLoad r = parseLevel(std::string("level name=x\nspawn pos=1,0,1\nblock min=-9,-9 max=9,9 top=0\n"
                                                   "spawn name=a pos=2,0,2\n") + c.line + "\n");
        const auto hit = std::find_if(r.issues.begin(), r.issues.end(), [](const LevelIssue& i) { return i.line == 5; });
        REQUIRE(hit != r.issues.end());
        CHECK(mentions(hit->message, c.expect));
        CHECK(near(r.level.spawn, {1.0f, 0.0f, 1.0f}));  // the good default survived
        CHECK(r.level.spawns.size() == 1);               // and so did the one good named spawn
    }
}

TEST_CASE("A level with only named spawns is reported but still loads", "[hub][spawn][malformed]") {
    const LevelLoad r = parseLevel("level name=x\nspawn name=a pos=1,0,1\nblock min=-9,-9 max=9,9 top=0\n");
    REQUIRE(r.issues.size() == 1);
    CHECK(mentions(r.issues[0].message, "no 'spawn'"));
    CHECK(r.level.hasSpawn("a"));
    CHECK(near(r.level.spawnPoint("").pos, {0.0f, 0.0f, 10.0f}));  // the engine default
}

// ---------------------------------------------------------------------------
// Portals and arrival spawns
// ---------------------------------------------------------------------------

TEST_CASE("Portal triggers parse", "[hub][portal][parse]") {
    const LevelLoad r = parseLevel(
        "level name=x\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n"
        "trigger when=enter min=0,0,0 max=1,2,1 do=portal level=kodiak_range\n"
        "trigger when=enter min=2,0,0 max=3,2,1 do=portal level=kodiak_hub spawn=from_x\n");
    REQUIRE(r.clean());
    REQUIRE(r.level.triggers.size() == 2);
    const TriggerVolume& a = r.level.triggers[0];
    CHECK(a.action == TriggerAction::Portal);
    CHECK(a.target == "kodiak_range");
    CHECK(a.targetSpawn.empty());
    CHECK(r.level.triggers[1].targetSpawn == "from_x");
}

TEST_CASE("Bad portals are reported and dropped", "[hub][portal][malformed]") {
    struct Bad { const char* line; const char* expect; };
    const Bad cases[] = {
        {"trigger when=enter min=0,0,0 max=1,1,1 do=portal",                              "missing 'level'"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=portal level=Hub",                   "'level' must be a level id"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=portal level=../hub",                "'level' must be a level id"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=portal level=hub spawn=A",           "'spawn' must be a spawn name"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=portal level=hub text=HI",           "unknown key 'text'"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=complete level=hub",                 "unknown key 'level'"},
        {"trigger when=enter min=0,0,0 max=1,1,1 do=checkpoint point=0,0,0 spawn=a",     "unknown key 'spawn'"},
    };
    for (const Bad& c : cases) {
        INFO("line: " << c.line);
        const LevelLoad r = parseLevel(std::string("level name=x\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n") + c.line + "\n");
        const auto hit = std::find_if(r.issues.begin(), r.issues.end(), [](const LevelIssue& i) { return i.line == 4; });
        REQUIRE(hit != r.issues.end());
        CHECK(mentions(hit->message, c.expect));
        CHECK(r.level.triggers.empty());
    }
}

TEST_CASE("next_spawn names the arrival point after a level ends", "[hub][transition][parse]") {
    const LevelLoad r = parseLevel(
        "level name=x next_level=hub next_spawn=from_x\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n");
    REQUIRE(r.clean());
    CHECK(r.level.nextSpawn == "from_x");
    const LevelTransition t = completionTransition(r.level);
    CHECK(t.type == TransitionType::Level);
    CHECK(t.next == "hub");
    CHECK(t.spawn == "from_x");

    SECTION("it is optional") {
        const LevelLoad r2 = parseLevel("level name=x next_level=hub\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n");
        REQUIRE(r2.clean());
        CHECK(completionTransition(r2.level).spawn.empty());
    }
    SECTION("it does not outlive a transition that goes to the menu") {
        LevelData d;
        d.nextSpawn = "x";
        CHECK(completionTransition(d).spawn.empty());
    }
}

TEST_CASE("Bad next_spawn values are rejected", "[hub][transition][malformed]") {
    for (const char* bad : {"level name=x next_spawn=a", "level name=x next_level=hub next_spawn=A",
                            "level name=x next_level=hub next_spawn=a/b"}) {
        INFO(bad);
        const LevelLoad r = parseLevel(std::string(bad) + "\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n");
        REQUIRE_FALSE(r.issues.empty());
        CHECK(r.issues[0].line == 1);
        CHECK(r.level.nextSpawn.empty());
        CHECK(r.level.name == "unnamed");  // the whole record was rejected
    }
}

TEST_CASE("levelLinks lists next_level then portals in file order", "[hub][portal]") {
    const LevelLoad r = parseLevel(
        "level name=x next_level=c next_spawn=s\nspawn pos=0,0,0\nblock min=-9,-9 max=9,9 top=0\n"
        "trigger when=enter min=0,0,0 max=1,1,1 do=complete\n"
        "trigger when=enter min=0,0,0 max=1,1,1 do=portal level=a\n"
        "trigger when=enter min=0,0,0 max=1,1,1 do=portal level=b spawn=t\n");
    REQUIRE(r.clean());
    const auto links = levelLinks(r.level);
    REQUIRE(links.size() == 3);
    CHECK(links[0].kind == LevelLink::Kind::Next);
    CHECK(links[0].to == "c");
    CHECK(links[0].spawn == "s");
    CHECK(links[1].kind == LevelLink::Kind::Portal);
    CHECK(links[1].to == "a");
    CHECK(links[2].to == "b");
    CHECK(links[2].spawn == "t");

    CHECK(levelLinks(parseLevel("level name=x\nspawn pos=0,0,0\nblock min=-1,-1 max=1,1 top=0\n").level).empty());
}

// ---------------------------------------------------------------------------
// The link checker
// ---------------------------------------------------------------------------

TEST_CASE("A consistent level network has no problems", "[hub][graph]") {
    TempAssets t("graph_ok");
    t.level("alpha", portal("beta", "from_alpha"), "next_level=beta");
    t.level("beta", portal("alpha") + "spawn name=from_alpha pos=3,0,3\n");

    const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
    for (const std::string& p : r.problems) FAIL(p);
    CHECK(r.ok());
    CHECK(r.levels == std::vector<std::string>{"alpha", "beta"});
}

TEST_CASE("The link checker reports every kind of broken link", "[hub][graph][malformed]") {
    TempAssets t("graph_bad");

    SECTION("a portal to a level that does not exist") {
        t.level("alpha", portal("ghost") + portal("alpha"));
        const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
        CHECK_FALSE(r.ok());
        CHECK(anyMentions(r.problems, "level 'ghost' cannot be opened"));
        CHECK(anyMentions(r.problems, "linked from 'alpha'"));
    }
    SECTION("an arrival spawn that the target does not have") {
        t.level("alpha", portal("beta", "no_such_spawn") + portal("alpha"));
        t.level("beta", portal("alpha"));
        const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
        REQUIRE(r.problems.size() == 1);
        CHECK(mentions(r.problems[0], "no_such_spawn"));
        CHECK(mentions(r.problems[0], "'alpha'"));
        CHECK(mentions(r.problems[0], "'beta'"));
    }
    SECTION("next_spawn is checked too") {
        t.level("alpha", "", "next_level=beta next_spawn=lost");
        t.level("beta", portal("alpha"));
        const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
        CHECK(anyMentions(r.problems, "spawn 'lost' in 'beta'"));
    }
    SECTION("a level that is a dead end (no way back to the start)") {
        t.level("alpha", portal("stranded"));
        t.level("stranded");
        const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
        CHECK(anyMentions(r.problems, "level 'stranded' has no way back to 'alpha'"));
        CHECK(checkLevelGraph(t.dir(), "alpha", /*requireReturn=*/false).ok());
    }
    SECTION("the level file declares a different name than its id") {
        t.level("alpha", "", "", "something_else");
        CHECK(anyMentions(checkLevelGraph(t.dir(), "alpha").problems, "declares name 'something_else'"));
    }
    SECTION("a malformed line in any reachable level surfaces with its line number") {
        t.level("alpha", portal("beta") + portal("alpha"));
        t.level("beta", portal("alpha") + "block min=0,0 max=0,0 top=1\n");  // line 5: max not greater than min
        const LevelGraphReport r = checkLevelGraph(t.dir(), "alpha");
        CHECK(anyMentions(r.problems, "level 'beta', line 5"));
    }
    SECTION("an invalid start id") {
        const LevelGraphReport r = checkLevelGraph(t.dir(), "../etc");
        REQUIRE(r.problems.size() == 1);
        CHECK(r.levels.empty());
    }
    SECTION("a missing start level") {
        CHECK(anyMentions(checkLevelGraph(t.dir(), "nowhere").problems, "cannot be opened"));
    }
}

TEST_CASE("The link checker checks briefings", "[hub][graph][briefing]") {
    TempAssets t("graph_brief");
    t.level("alpha", portal("alpha"), "briefing=intro");

    SECTION("missing briefing file") {
        CHECK(anyMentions(checkLevelGraph(t.dir(), "alpha").problems, "briefing 'intro' cannot be opened"));
    }
    SECTION("a briefing with no beats") {
        t.file("briefings/intro.brf", "briefing name=intro\n");
        CHECK(anyMentions(checkLevelGraph(t.dir(), "alpha").problems, "has no beats"));
    }
    SECTION("a briefing with a missing image") {
        t.file("briefings/intro.brf", "beat text=HI image=briefings/gone.png\n");
        CHECK(anyMentions(checkLevelGraph(t.dir(), "alpha").problems, "gone.png"));
    }
    SECTION("a good briefing") {
        t.file("briefings/intro.brf", "beat text=HI\n");
        CHECK(checkLevelGraph(t.dir(), "alpha").ok());
    }
}

TEST_CASE("The link checker handles cycles and runaway networks", "[hub][graph]") {
    TempAssets t("graph_cycle");

    SECTION("a level that links to itself and to a neighbour that links back") {
        t.level("a", portal("a") + portal("b"));
        t.level("b", portal("a") + portal("b"));
        const LevelGraphReport r = checkLevelGraph(t.dir(), "a");
        CHECK(r.ok());
        CHECK(r.levels.size() == 2);
    }
    SECTION("a very long chain stops instead of looping forever") {
        for (int i = 0; i < 300; ++i)
            t.level("l" + std::to_string(i), portal("l" + std::to_string(i + 1)));
        const LevelGraphReport r = checkLevelGraph(t.dir(), "l0", /*requireReturn=*/false);
        CHECK(r.levels.size() <= 256);
        CHECK(anyMentions(r.problems, "more than 256 levels"));
    }
}

// ---------------------------------------------------------------------------
// The shipped Kodiak network
// ---------------------------------------------------------------------------

TEST_CASE("The shipped levels form one consistent, fully connected network", "[hub][graph]") {
    const LevelGraphReport r = checkLevelGraph(kAssets, "level01_escape");
    for (const std::string& p : r.problems) FAIL(p);
    CHECK(r.ok());
    CHECK(std::set<std::string>(r.levels.begin(), r.levels.end()) ==
          std::set<std::string>{"level01_escape", "kodiak_island", "kodiak_hub", "kodiak_range", "kodiak_whiteout"});

    // The same network seen from the hub (every level can reach every other one).
    const LevelGraphReport fromHub = checkLevelGraph(kAssets, "kodiak_hub");
    CHECK(fromHub.ok());
    CHECK(fromHub.levels.size() == 5);
}

TEST_CASE("The routes between the shipped levels land on real spawn points", "[hub][graph][routing]") {
    const LevelLoad l01   = loadLevelFile(levelPath(kAssets, "level01_escape"));
    const LevelLoad hub   = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    const LevelLoad range = loadLevelFile(levelPath(kAssets, "kodiak_range"));
    REQUIRE(l01.clean());
    REQUIRE(hub.clean());
    REQUIRE(range.clean());

    // Level 01 -> (briefing) -> the open island's beach.
    const LevelLoad island = loadLevelFile(levelPath(kAssets, "kodiak_island"));
    REQUIRE(island.clean());
    const LevelTransition done = completionTransition(l01.level);
    CHECK(done.briefing == "level01_outro");
    CHECK(done.type == TransitionType::Level);
    CHECK(done.next == "kodiak_hub");                // every mission ends at the HQ helipad
    REQUIRE(hub.level.hasSpawn(done.spawn));
    CHECK(done.spawn == "helipad");
    CHECK(near(hub.level.spawnPoint(done.spawn).pos, {0.0f, 0.2f, 40.0f}));
    for (const char* mission : {"kodiak_island", "kodiak_whiteout"}) {
        const LevelLoad m = loadLevelFile(levelPath(kAssets, mission));
        REQUIRE(m.clean());
        CHECK(completionTransition(m.level).next == "kodiak_hub");
        CHECK(completionTransition(m.level).spawn == "helipad");
    }

    // The HQ helipad (the default spawn, `level kodiak_hub`, and where the pickup helicopter sets you down).
    const SpawnPoint landing = hub.level.spawnPoint("from_level01_escape");
    CHECK(near(landing.pos, {0.0f, 0.2f, 40.0f}));
    CHECK(landing.yaw == Approx(0.0f));

    // Hub portals: four selectable destinations.
    std::set<std::string> missions;
    for (const LevelLink& l : levelLinks(hub.level)) {
        CHECK(l.kind == LevelLink::Kind::Portal);
        missions.insert(l.to);
    }
    CHECK(missions == std::set<std::string>{"level01_escape", "kodiak_range", "kodiak_island", "kodiak_whiteout"});

    // Island <-> hub: each lands on a spawn the other really has.
    bool islandToHub = false;
    for (const LevelLink& l : levelLinks(island.level))
        if (l.to == "kodiak_hub") { islandToHub = true; CHECK(hub.level.hasSpawn(l.spawn)); }
    CHECK(islandToHub);
    for (const LevelLink& l : levelLinks(hub.level))
        if (l.to == "kodiak_island") CHECK(island.level.hasSpawn(l.spawn));

    // Range -> hub: arrives in the east yard, not on the landing pad.
    const auto back = levelLinks(range.level);
    REQUIRE(back.size() == 1);
    CHECK(back[0].to == "kodiak_hub");
    REQUIRE(hub.level.hasSpawn(back[0].spawn));
    const SpawnPoint yard = hub.level.spawnPoint(back[0].spawn);
    CHECK(yard.pos.x > 16.0f);                       // east of the yard wall
    CHECK(yard.yaw == Approx(glm::radians(90.0f)));  // facing west, away from the gate
    CHECK(glm::distance(yard.pos, landing.pos) > 40.0f);
}

TEST_CASE("The hub has the zones, doors, gates and checkpoints it promises", "[hub][shipped]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const LevelData& L = r.level;

    CHECK(L.name == "kodiak_hub");
    CHECK(L.world.doorIds() == std::vector<int>{0, 1});
    CHECK(L.enemies.empty());     // a safe staging area
    CHECK(L.spawns.size() == 5);

    int portals = 0, checkpoints = 0, prompts = 0, opens = 0;
    for (const TriggerVolume& t : L.triggers) {
        portals     += t.action == TriggerAction::Portal;
        checkpoints += t.action == TriggerAction::Checkpoint;
        prompts     += t.action == TriggerAction::Prompt;
        opens       += t.action == TriggerAction::OpenDoor;
    }
    CHECK(portals == 4);       // Level 01, the practice range, the open island, Operation Whiteout
    CHECK(checkpoints == 6);   // helipad, courtyard, briefing hall, training yard, motor pool, test track
    CHECK(prompts == 15);      // the helipad, courtyard, hall (4), the yard gate, the motor pool and the track (7)
    CHECK(opens == 4);         // each door opens from both sides

    // Every door has an `enter` trigger that opens it.
    for (const int door : L.world.doorIds()) {
        INFO("door " << door);
        const bool opener = std::any_of(L.triggers.begin(), L.triggers.end(), [&](const TriggerVolume& t) {
            return t.action == TriggerAction::OpenDoor && t.param == door && t.condition == TriggerCondition::PlayerEnters;
        });
        CHECK(opener);
    }
}

TEST_CASE("Spawn points, gates and checkpoints in the shipped levels are on solid ground", "[hub][shipped]") {
    for (const char* id : {"level01_escape", "kodiak_hub", "kodiak_range", "kodiak_island"}) {
        INFO("level " << id);
        const LevelLoad r = loadLevelFile(levelPath(kAssets, id));
        REQUIRE(r.clean());
        const LevelData& L = r.level;
        const auto standable = [&](glm::vec3 p) {
            const auto g = L.world.ground({p.x, p.z}, p.y + 0.1f);
            return g && std::abs(g->height - p.y) < 0.05f;
        };

        std::vector<SpawnPoint> spawns{L.spawnPoint()};
        for (const NamedSpawn& s : L.spawns) spawns.push_back(s.point);
        for (const SpawnPoint& sp : spawns) {
            CHECK(standable(sp.pos));
            // Arriving must not drop the player straight into a portal (or they would bounce back).
            for (const TriggerVolume& t : L.triggers)
                if (t.action == TriggerAction::Portal) CHECK_FALSE(t.contains(sp.pos));
        }
        for (const TriggerVolume& t : L.triggers) {
            if (t.action == TriggerAction::Checkpoint) CHECK(standable(t.point));
            if (t.action == TriggerAction::Portal) {
                const glm::vec3 mid = (t.min + t.max) * 0.5f;
                const auto g = L.world.ground({mid.x, mid.z}, t.max.y);
                REQUIRE(g.has_value());
                CHECK(g->height >= t.min.y);
                CHECK(g->height <= t.max.y);
            }
        }
    }
}

TEST_CASE("Prompts in the hub and range don't overlap", "[hub][shipped][prompts]") {
    for (const char* id : {"kodiak_hub", "kodiak_range"}) {
        INFO("level " << id);
        const LevelLoad r = loadLevelFile(levelPath(kAssets, id));
        REQUIRE(r.clean());
        std::vector<const TriggerVolume*> prompts;
        for (const TriggerVolume& t : r.level.triggers)
            if (t.action == TriggerAction::Prompt) prompts.push_back(&t);
        REQUIRE_FALSE(prompts.empty());
        for (std::size_t i = 0; i < prompts.size(); ++i)
            for (std::size_t j = i + 1; j < prompts.size(); ++j) {
                const TriggerVolume &a = *prompts[i], &b = *prompts[j];
                const bool overlap = a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y &&
                                     b.min.y <= a.max.y && a.min.z <= b.max.z && b.min.z <= a.max.z;
                CHECK_FALSE(overlap);
            }
    }
}

// ---------------------------------------------------------------------------
// Walking through the real hub: doors, zones and gates
// ---------------------------------------------------------------------------

TEST_CASE("From the helipad, walking north opens the briefing hall door and reaches the Blackout mission door", "[hub][walk]") {
    Walker w("kodiak_hub");
    // Straight north to the door and into the hall, then round the west end of the mission table (it stands in the
    // middle of the room, between the door and the Blackout frame), then to the frame.
    w.walk(0.0f, 40.0f, [](Walker& s) { return s.player.position().z < -36.0f; });
    const auto here = [](Walker& s) { return glm::vec2(s.player.position().x, s.player.position().z); };
    for (const glm::vec2 via : {glm::vec2(-6.5f, -40.0f), glm::vec2(-6.5f, -49.0f)})
        w.walk(yawToward(here(w), via), w.seconds + 15.0f, [&](Walker& s) { return glm::length(here(s) - via) < 0.8f; });
    w.walk(yawToward(here(w), {0.0f, -57.0f}), w.seconds + 15.0f, [](Walker& s) { return s.portal.has_value(); });

    REQUIRE(w.portal.has_value());
    CHECK(w.portal->target == "kodiak_island");
    CHECK(w.portal->targetSpawn == "from_kodiak_hub");
    CHECK(w.doorsOpened >= 1);                 // the door opened by itself as we approached
    CHECK(w.player.position().z < -55.0f);     // all the way inside the briefing hall
    CHECK(w.seconds < 45.0f);
}

TEST_CASE("Without the trigger, the command post door really is solid", "[hub][walk][doors]") {
    Walker w("kodiak_hub");
    w.walk(0.0f, 30.0f, [](Walker&) { return false; }, /*applyTriggers=*/false);
    CHECK(w.player.position().z >= -30.0f + 0.4f - 1e-3f);   // stopped at the door (z -31..-30)
    CHECK(w.player.position().x == Approx(0.0f).margin(0.5f));

    // Opening it by hand (what the `open_door 0` console command does) lets the player through.
    w.load.level.world.setDoorOpen(0, true);
    w.walk(0.0f, 40.0f, [](Walker& s) { return s.player.position().z < -35.0f; }, false);
    CHECK(w.player.position().z < -35.0f);
}

TEST_CASE("The east yard door opens as you approach, and from the yard you reach the range gate", "[hub][walk][doors]") {
    SECTION("through door 1 from the plaza") {
        Walker w("kodiak_hub");
        w.player.respawn({10.0f, 0.0f, -8.0f});
        w.walk(-glm::half_pi<float>(), 20.0f, [](Walker& s) { return s.player.position().x > 21.0f; });  // face +X
        CHECK(w.player.position().x > 21.0f);
        CHECK(w.doorsOpened >= 1);
    }
    SECTION("the same walk is blocked while the door is closed") {
        Walker w("kodiak_hub");
        w.player.respawn({10.0f, 0.0f, -8.0f});
        w.walk(-glm::half_pi<float>(), 8.0f, [](Walker&) { return false; }, false);
        CHECK(w.player.position().x <= 16.0f - 0.4f + 1e-3f);
    }
    SECTION("arriving from the range, the gate is a short walk away") {
        Walker w("kodiak_hub", "from_kodiak_range");
        REQUIRE_FALSE(w.portal.has_value());
        const glm::vec3 p = w.player.position();
        const float yaw = yawToward({p.x, p.z}, {28.5f, -15.0f});
        w.walk(yaw, 10.0f, [](Walker& s) { return s.portal.has_value(); });
        REQUIRE(w.portal.has_value());
        CHECK(w.portal->target == "kodiak_range");
    }
}

TEST_CASE("The range's return gate leads back to the hub's east yard", "[hub][walk]") {
    Walker w("kodiak_range");
    w.walk(glm::pi<float>(), 10.0f, [](Walker& s) { return s.portal.has_value(); });  // face +Z, toward the gate
    REQUIRE(w.portal.has_value());
    CHECK(w.portal->target == "kodiak_hub");
    CHECK(w.portal->targetSpawn == "from_kodiak_range");
}

TEST_CASE("A fresh arrival never triggers a portal by itself", "[hub][walk][portal]") {
    for (const char* spawn : {"", "from_level01_escape", "from_kodiak_range"}) {
        INFO("hub spawn '" << spawn << "'");
        Walker w("kodiak_hub", spawn);
        for (int i = 0; i < 120; ++i) w.step(0.0f);          // stand around (walking into a wall / open ground)
        // (walking north from the east yard just hits a wall; from the pad it is far from the gate)
        CHECK_FALSE(w.portal.has_value());
    }
    Walker r("kodiak_range");
    for (int i = 0; i < 30; ++i) r.step(0.0f);  // walk north, away from the gate
    CHECK_FALSE(r.portal.has_value());
}

// ---------------------------------------------------------------------------
// Checkpoints and spawn selection across levels
// ---------------------------------------------------------------------------

TEST_CASE("CheckpointTracker: arrival sets it, checkpoints replace it, a new level resets it", "[hub][checkpoint]") {
    CheckpointTracker cp;
    CHECK(near(cp.current().pos, {0.0f, 0.0f, 0.0f}));  // nothing set yet

    cp.arrive({{1.0f, 0.0f, 2.0f}, 0.5f});
    CHECK(near(cp.current().pos, {1.0f, 0.0f, 2.0f}));
    CHECK(cp.current().yaw == Approx(0.5f));

    cp.reached({10.0f, 1.0f, -20.0f}, 1.5f);
    CHECK(near(cp.current().pos, {10.0f, 1.0f, -20.0f}));
    CHECK(cp.current().yaw == Approx(1.5f));

    cp.reached({11.0f, 1.0f, -30.0f}, -1.0f);  // the latest one wins
    CHECK(near(cp.current().pos, {11.0f, 1.0f, -30.0f}));

    cp.arrive({{-5.0f, 0.0f, 5.0f}, 0.0f});    // entering another level forgets the old checkpoints
    CHECK(near(cp.current().pos, {-5.0f, 0.0f, 5.0f}));
    CHECK(cp.current().yaw == 0.0f);
}

TEST_CASE("Respawning after a death in the hub uses the hub's checkpoints, not another level's", "[hub][checkpoint]") {
    const LevelLoad l01 = loadLevelFile(levelPath(kAssets, "level01_escape"));
    const LevelLoad hub = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    const LevelLoad range = loadLevelFile(levelPath(kAssets, "kodiak_range"));
    REQUIRE(l01.clean());
    REQUIRE(hub.clean());
    REQUIRE(range.clean());

    CheckpointTracker cp;

    // Play level 01 and reach its arena checkpoint at z = -80.
    cp.arrive(l01.level.spawnPoint());
    CHECK(near(cp.current().pos, l01.level.spawn));
    for (const TriggerVolume& t : l01.level.triggers)
        if (t.action == TriggerAction::Checkpoint && t.point.z == -80.0f) cp.reached(t.point, 0.0f);
    CHECK(near(cp.current().pos, {0.0f, 0.0f, -80.0f}));

    // Finish it: the transition arrives at the hub's landing pad. The old checkpoint is gone.
    const LevelTransition done = completionTransition(l01.level);
    cp.arrive(hub.level.spawnPoint(done.spawn));
    CHECK(near(cp.current().pos, {0.0f, 0.2f, 40.0f}));

    // Walk to the plaza checkpoint in the hub; dying now returns there.
    TriggerSystem ts;
    installTriggers(hub.level, ts);
    for (const TriggerEvent& e : ts.update({0.0f, 0.0f, 0.0f}, [](int) { return 1; }))
        if (e.action == TriggerAction::Checkpoint) cp.reached(e.point, 0.0f);
    CHECK(near(cp.current().pos, {0.0f, 0.0f, 0.0f}));

    // Through the range gate and back out: arriving in the range resets, and so does coming home.
    cp.arrive(range.level.spawnPoint());
    CHECK(near(cp.current().pos, {0.0f, 0.0f, 4.0f}));
    cp.arrive(hub.level.spawnPoint(levelLinks(range.level)[0].spawn));
    CHECK(near(cp.current().pos, {24.0f, 0.0f, -8.5f}));
    CHECK(cp.current().yaw == Approx(glm::radians(90.0f)));
}

TEST_CASE("An unknown arrival spawn falls back to the level's default", "[hub][checkpoint]") {
    const LevelLoad hub = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(hub.clean());
    CheckpointTracker cp;
    cp.arrive(hub.level.spawnPoint("a_spawn_that_does_not_exist"));
    CHECK(near(cp.current().pos, hub.level.spawn));
}

TEST_CASE("Checkpoint volumes in the hub are one per zone and fire once", "[hub][checkpoint]") {
    const LevelLoad hub = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(hub.clean());
    TriggerSystem ts;
    installTriggers(hub.level, ts);
    const auto alive = [](int) { return 1; };

    const auto checkpointAt = [&](glm::vec3 where) -> std::optional<glm::vec3> {
        for (const TriggerEvent& e : ts.update(where, alive))
            if (e.action == TriggerAction::Checkpoint) return e.point;
        return std::nullopt;
    };

    const auto pad = checkpointAt({0.0f, 0.2f, 40.0f});
    REQUIRE(pad.has_value());
    CHECK(near(*pad, {0.0f, 0.2f, 40.0f}));
    CHECK_FALSE(checkpointAt({0.0f, 0.2f, 40.0f}).has_value());  // only once

    CHECK(checkpointAt({0.0f, 0.0f, 0.0f}).has_value());          // plaza
    CHECK(checkpointAt({0.0f, 0.0f, -45.0f}).has_value());        // command post
    CHECK(checkpointAt({24.0f, 0.0f, -8.5f}).has_value());        // east yard
    ts.reset();
    CHECK(checkpointAt({0.0f, 0.2f, 40.0f}).has_value());         // a fresh load re-arms them
}

// ---------------------------------------------------------------------------
// Pieces the console commands rely on
// ---------------------------------------------------------------------------

TEST_CASE("World knows its doors", "[hub][doors]") {
    World w = floorWorld();
    CHECK(w.doorIds().empty());
    CHECK_FALSE(w.hasDoor(0));

    for (const int id : {5, 2, 5, 9}) {
        Block b = solid(0.0f, static_cast<float>(id), 1.0f, static_cast<float>(id) + 0.5f, 3.0f);
        b.door = id;
        w.add(b);
    }
    CHECK(w.doorIds() == std::vector<int>{2, 5, 9});   // sorted, without duplicates
    CHECK(w.hasDoor(5));
    CHECK_FALSE(w.hasDoor(3));
    CHECK_FALSE(w.hasDoor(-1));
    w.setDoorOpen(5, true);
    CHECK(w.hasDoor(5));                                // opening a door does not remove it
}

TEST_CASE("setDoorOpen with a non-door id leaves the level alone", "[hub][doors]") {
    // Ordinary blocks carry door == -1. Matching that id used to switch off every
    // one of them (e.g. `open_door -1` from the console deleted the whole level).
    World w = floorWorld();
    w.add(solid(5.0f, -5.0f, 6.0f, 5.0f, 3.0f));
    Block door = solid(10.0f, -5.0f, 11.0f, 5.0f, 3.0f);
    door.door  = 0;
    w.add(door);

    for (const int bad : {-1, -2, 7}) {
        INFO("id " << bad);
        w.setDoorOpen(bad, true);
        for (const Block& b : w.blocks()) CHECK(b.enabled);
        w.setDoorOpen(bad, false);
        for (const Block& b : w.blocks()) CHECK(b.enabled);
    }
    CHECK(w.raycast({0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 50.0f)->t == Approx(5.0f));  // the wall is still there
    w.setDoorOpen(0, true);
    CHECK(w.blocks()[2].enabled == false);   // a real door still opens
    CHECK(w.blocks()[1].enabled);
}

TEST_CASE("Camera::face points the view and agrees with how the player walks", "[hub][camera]") {
    Camera cam;
    CHECK(near(cam.forward(), {0.0f, 0.0f, -1.0f}));

    cam.face(glm::half_pi<float>());
    CHECK(near(cam.forward(), {-1.0f, 0.0f, 0.0f}, 1e-5f));    // 90 degrees faces -X
    cam.face(-glm::half_pi<float>());
    CHECK(near(cam.forward(), {1.0f, 0.0f, 0.0f}, 1e-5f));     // -90 faces +X
    cam.face(glm::pi<float>());
    CHECK(near(cam.forward(), {0.0f, 0.0f, 1.0f}, 1e-5f));     // 180 faces +Z

    cam.face(3.0f * glm::pi<float>());                          // wraps
    CHECK(near(cam.forward(), {0.0f, 0.0f, 1.0f}, 1e-4f));
    CHECK(std::abs(cam.yaw()) <= glm::pi<float>() + 1e-4f);

    // Looking up and then spawning levels the camera.
    cam.look({0.0f, -300.0f});
    REQUIRE(std::abs(cam.forward().y) > 0.1f);
    cam.face(0.0f);
    CHECK(cam.forward().y == Approx(0.0f).margin(1e-5f));

    // The movement controller, fed the camera's yaw, walks the way the camera faces.
    World w = floorWorld();
    for (const float yaw : {0.0f, 0.7f, glm::half_pi<float>(), -2.0f, glm::pi<float>()}) {
        INFO("yaw " << yaw);
        cam.face(yaw);
        MovementController mc(w);
        mc.respawn({0.0f, 0.0f, 0.0f});
        MoveInput in;
        in.move = {0.0f, 1.0f};
        for (int i = 0; i < 30; ++i) mc.tick(kDt, cam.yaw(), in);
        const glm::vec2 walked = glm::normalize(glm::vec2(mc.position().x, mc.position().z));
        const glm::vec2 facing = glm::normalize(glm::vec2(cam.forward().x, cam.forward().z));
        CHECK(glm::dot(walked, facing) == Approx(1.0f).margin(1e-3f));
    }
}

// ---------------------------------------------------------------------------
// The mission briefing HQ: an outdoor half and an indoor half
// ---------------------------------------------------------------------------

namespace {
// The material of the highest block whose top face covers (x, z) at about height `y`, or nullopt.
std::optional<Material> surfaceAt(const World& w, float x, float z, float y) {
    for (const Block& b : w.blocks())
        if (b.visible && b.door < 0 && x >= b.min.x && x <= b.max.x && z >= b.min.y && z <= b.max.y && std::abs(b.topHeight() - y) < 0.01f)
            return b.material;
    return std::nullopt;
}
// Whether a block's underside is over (x, z) between 2 m and 8 m above `y`: a roof.
bool roofed(const World& w, float x, float z, float y) {
    for (const Block& b : w.blocks())
        if (b.visible && x >= b.min.x && x <= b.max.x && z >= b.min.y && z <= b.max.y && b.base >= y + 2.0f && b.base <= y + 8.0f && b.topHeight() > b.base + 0.1f)
            return true;
    return false;
}
} // namespace

TEST_CASE("The HQ has an outdoor helipad and an indoor briefing hall", "[hub][hq]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const World& w = r.level.world;
    CHECK(r.level.environment.snow > 0.0f);

    // Outdoors: the helipad is open to the sky, on grating; the courtyard and the training yard have no roof either.
    const SpawnPoint pad = r.level.spawnPoint("helipad");
    CHECK(near(pad.pos, {0.0f, 0.2f, 40.0f}));
    CHECK(pad.yaw == Approx(0.0f));
    CHECK(surfaceAt(w, pad.pos.x, pad.pos.z, 0.2f) == Material::GrateIndustrial);
    for (const glm::vec2 p : {glm::vec2(0.0f, 40.0f), glm::vec2(0.0f, 5.0f), glm::vec2(23.0f, -12.0f)})
        CHECK_FALSE(roofed(w, p.x, p.y, 0.0f));

    // Indoors: the hall has a tile floor under a roof, so snow cannot settle in it.
    for (const glm::vec2 p : {glm::vec2(0.0f, -50.0f), glm::vec2(-9.0f, -40.0f), glm::vec2(9.0f, -36.0f)}) {
        INFO("hall point " << p.x << ", " << p.y);
        CHECK(surfaceAt(w, p.x, p.y, 0.0f) == Material::Tile);
        CHECK(roofed(w, p.x, p.y, 0.0f));
    }
    // The mission table stands in the hall.
    CHECK(surfaceAt(w, 0.0f, -44.0f, 0.9f) == Material::Steel);
}

TEST_CASE("The three mission doors are inside the briefing hall and the range gate is outdoors", "[hub][hq][gate]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    std::map<std::string, TriggerVolume> gate;
    for (const TriggerVolume& t : r.level.triggers)
        if (t.action == TriggerAction::Portal) gate[t.target] = t;
    REQUIRE(gate.size() == 4);
    float lastX = -1e9f;
    for (const char* mission : {"level01_escape", "kodiak_island", "kodiak_whiteout"}) {
        INFO(mission);
        const TriggerVolume& t = gate.at(mission);
        const glm::vec3 mid = (t.min + t.max) * 0.5f;
        CHECK(mid.z < -50.0f);                      // on the back wall of the hall (x -14..14, z -59..-30)
        CHECK(std::abs(mid.x) < 13.0f);
        CHECK(mid.x > lastX + 5.0f);                // Escape, Blackout, Whiteout from left to right, clear of each other
        lastX = mid.x;
    }
    const glm::vec3 range = (gate.at("kodiak_range").min + gate.at("kodiak_range").max) * 0.5f;
    CHECK(range.x > 20.0f);                         // east, in the training yard, not in the hall
    CHECK(range.z > -30.0f);

    // Each mission door has its own frame: three glowing lintels on the back wall.
    int lintels = 0;
    for (const Block& b : r.level.world.blocks())
        lintels += b.material == Material::Portal && b.min.y < -56.0f && b.max.y > -57.6f && b.max.x - b.min.x > 6.0f && b.topHeight() > 4.7f;
    CHECK(lintels == 3);
}

TEST_CASE("From the helipad every mission door can be reached once the hall door is open", "[hub][hq][walk]") {
    LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    LevelData& L = r.level;
    const glm::vec3 pad = L.spawnPoint("helipad").pos;
    L.world.resetDoors();
    for (const float x : {-9.0f, 0.0f, 9.0f})
        CHECK_FALSE(canWalk(L.world, pad, {x, 0.0f, -54.0f}, {0.0f, -5.0f}, 80.0f));   // the hall door is shut: the doors are sealed away
    L.world.setDoorOpen(0, true);
    for (const float x : {-9.0f, 0.0f, 9.0f}) {
        INFO("door at x " << x);
        CHECK(canWalk(L.world, pad, {x, 0.0f, -54.0f}, {0.0f, -5.0f}, 80.0f));
    }
    // The training yard is reachable too, through its own door.
    L.world.setDoorOpen(1, true);
    CHECK(canWalk(L.world, pad, {24.0f, 0.0f, -8.5f}, {0.0f, -5.0f}, 80.0f));
    // And every named arrival is on its own side of the line: the arrivals from a mission door are in the hall.
    for (const char* name : {"from_kodiak_island", "from_kodiak_whiteout"}) {
        INFO(name);
        const SpawnPoint s = L.spawnPoint(name);
        CHECK(s.pos.z < -40.0f);
        CHECK(s.yaw == Approx(glm::radians(180.0f)));   // facing into the hall
    }
}

TEST_CASE("Vance briefs you: her prompts greet you at the helipad and in the hall", "[hub][hq][prompts]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    int vance = 0, atPad = 0, inHall = 0;
    std::set<std::string> missions;
    for (const TriggerVolume& t : r.level.triggers) {
        if (t.action != TriggerAction::Prompt) continue;
        CHECK(t.text.size() <= 90);
        if (t.text.rfind("VANCE:", 0) == 0) {
            ++vance;
            atPad  += t.min.z > 30.0f;
            inHall += t.max.z > -30.0f && t.min.z < -20.0f;   // at the hall door, before you go in
        }
        for (const char* m : {"ESCAPE", "BLACKOUT", "WHITEOUT"})
            if (t.text.find(m) != std::string::npos) missions.insert(m);
    }
    CHECK(vance >= 2);
    CHECK(atPad == 1);
    CHECK(inHall == 1);
    CHECK(missions == std::set<std::string>{"ESCAPE", "BLACKOUT", "WHITEOUT"});   // each door says which mission it is
}

// ---------------------------------------------------------------------------
// The outpost and the vehicle test track
// ---------------------------------------------------------------------------

namespace {

// Drives a vehicle through waypoints on the XZ plane with the throttle held (like a player steering with W and A / D).
// Returns how many waypoints it reached within `reach` metres in `maxTicks` fixed steps.
struct DriveResult { int reached = 0; int ticks = 0; bool airborne = false; float topSpeed = 0.0f; float worstCrash = 0.0f; float highest = 0.0f; };
DriveResult driveRoute(const World& w, Vehicle& v, const std::vector<glm::vec2>& route, float reach, int maxTicks, float throttle = 1.0f) {
    constexpr float kPi = 3.14159265358979f;
    DriveResult r;
    for (int t = 0; t < maxTicks && r.reached < static_cast<int>(route.size()); ++t) {
        const glm::vec2 target = route[static_cast<std::size_t>(r.reached)];
        const glm::vec2 d = target - glm::vec2(v.position().x, v.position().z);
        const float want = std::atan2(-d.x, -d.y);
        const float err = std::remainder(want - v.yaw(), 2.0f * kPi);
        VehicleInput in;
        in.throttle = throttle;
        in.steer = std::clamp(-err * 2.5f, -1.0f, 1.0f);
        in.handbrake = false;
        // Ease off for a sharp turn so the heavy jeep can make it.
        if (std::abs(err) > 0.9f) in.throttle = 0.3f;
        v.update(kDt, in, w);
        ++r.ticks;
        r.airborne = r.airborne || !v.grounded();
        r.topSpeed = std::max(r.topSpeed, v.speed());
        r.worstCrash = std::max(r.worstCrash, v.events().crashImpact);
        r.highest = std::max(r.highest, v.position().y);
        if (glm::length(d) < reach) ++r.reached;
    }
    return r;
}

// The centre line of the loop, counter-clockwise from the start line, with the corners cut a little so a heavy truck makes them.
const std::vector<glm::vec2>& trackRoute() {
    static const std::vector<glm::vec2> r{
        {130, 40}, {200, 40}, {222, 36}, {230, 20}, {230, -20}, {230, -60}, {230, -100}, {226, -122}, {205, -127},
        {150, -127}, {100, -127}, {82, -122}, {80, -100}, {80, -80}, {80, -50}, {80, -10}, {80, 20}, {86, 38}, {120, 40}};
    return r;
}

} // namespace

TEST_CASE("The HQ is an open outpost: a wide snowfield ringed by rock, with fog hiding the far edge", "[hub][hq][outpost]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    CHECK(L.environment.farPlaneIsHidden());                   // the edge of the world fades out, it does not pop
    CHECK(L.environment.visibility() >= 300.0f);                // an open view, not a corridor
    CHECK(L.environment.ambience == Ambience::Outdoor);

    // The old walled compound is open now: there is ground well beyond where its walls stood (x +-31, z -61..51).
    for (const glm::vec2 p : {glm::vec2(-120.0f, 0.0f), glm::vec2(120.0f, 100.0f), glm::vec2(0.0f, -150.0f), glm::vec2(0.0f, 120.0f), glm::vec2(260.0f, 0.0f)}) {
        INFO("point " << p.x << ", " << p.y);
        const auto g = L.world.ground(p, 50.0f);
        REQUIRE(g.has_value());
    }
    // ...ringed by rock far taller than anything walkable, so nothing can leave.
    int cliffs = 0;
    for (const Block& b : L.world.blocks())
        if (b.topHeight() >= 35.0f && b.material == Material::ConcreteWorn && (b.max.x - b.min.x > 25.0f || b.max.y - b.min.y > 25.0f)) ++cliffs;
    CHECK(cliffs == 4);
    // Only the yard keeps a wall on the old east side; the rest of the old border is gone.
    for (const Block& b : L.world.blocks())
        if (std::abs(b.min.x - 30.0f) < 0.01f && std::abs(b.max.x - 31.0f) < 0.01f) {
            CHECK(b.min.y == Approx(-31.0f));
            CHECK(b.max.y == Approx(1.0f));
        }
    // The outpost: tanks, barracks, a tower, a mast, containers and a dish are all there to see.
    int tanks = 0, tall = 0, containers = 0;
    for (const Block& b : L.world.blocks()) {
        tanks += b.material == Material::MetalRusted && b.min.x < -60.0f && b.min.y > 20.0f && b.min.y < 30.0f && b.topHeight() > 6.0f;
        tall += std::abs(b.topHeight() - 38.0f) < 0.01f && std::abs(b.max.x - b.min.x) < 3.0f;
        containers += b.material == Material::MetalRusted && b.min.x < -100.0f && b.min.y > -100.0f && b.min.y < -60.0f;
    }
    CHECK(tanks == 3);
    CHECK(tall == 1);                                          // the radio mast
    CHECK(containers >= 10);
}

TEST_CASE("The motor pool has vehicles under a canopy on a tile floor, and an exit to the track", "[hub][hq][vehicles]") {
    LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    LevelData& L = r.level;
    REQUIRE(L.vehicles.size() >= 2);
    int snowcats = 0, jeeps = 0;
    for (const VehicleSpawn& v : L.vehicles) {
        snowcats += v.type == VehicleType::Snowcat;
        jeeps += v.type == VehicleType::SyndicateJeep;
        INFO("vehicle at " << v.pos.x << ", " << v.pos.y << ", " << v.pos.z);
        const auto g = L.world.ground({v.pos.x, v.pos.z}, v.pos.y + 0.5f);
        REQUIRE(g.has_value());
        CHECK(std::abs(g->height - v.pos.y) < 0.05f);            // parked on the floor
        CHECK(v.pos.x > 40.0f);                                  // in the motor pool, east of the courtyard
        CHECK(v.pos.x < 70.0f);
        CHECK(surfaceAt(L.world, v.pos.x, v.pos.z, 0.0f) == Material::Tile);
        CHECK(roofed(L.world, v.pos.x, v.pos.z, 0.0f));          // under the canopy: the floor must not collect snow
    }
    CHECK(snowcats >= 1);
    CHECK(jeeps >= 1);
    // The player can walk from the helipad to every vehicle (the hall door stays shut: the pool is outdoors)...
    L.world.resetDoors();
    const glm::vec3 pad = L.spawnPoint("helipad").pos;
    for (const VehicleSpawn& v : L.vehicles) {
        INFO("vehicle at " << v.pos.x << ", " << v.pos.z);
        CHECK(canWalk(L.world, pad, v.pos + glm::vec3(0.0f, 0.0f, 3.5f), {40.0f, 20.0f}, 130.0f));
    }
    // ...and a driven vehicle comes out of its bay onto the apron and the connector road with room to turn.
    for (const VehicleSpawn& v : L.vehicles) {
        Vehicle car{v.type, v.pos, v.yaw};
        for (int i = 0; i < 30; ++i) car.update(kDt, VehicleInput{}, L.world);
        VehicleInput gas;
        gas.throttle = 1.0f;
        for (int i = 0; i < 240; ++i) car.update(kDt, gas, L.world);
        INFO(vehicleTypeName(v.type) << " ended at " << car.position().x << ", " << car.position().z);
        CHECK(car.position().z > 32.0f);                          // out of the bay (it faces south)
        CHECK(car.speed() > 2.0f);                                // still moving, not stuck on the canopy posts
    }
}

TEST_CASE("The test track is a closed loop of roads 14 m wide, 2 cm above the ground, with no flush surfaces", "[hub][hq][track]") {
    const LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const LevelData& L = r.level;
    int roads = 0, ice = 0, bumps = 0, bank = 0, barriers = 0, kicker = 0;
    float widest = 0.0f;
    for (const Block& b : L.world.blocks()) {
        if (b.min.x < 70.0f || !b.visible) continue;                // only the track, east of the base
        if (b.material == Material::AsphaltWet && std::abs(b.h0 - 0.02f) < 1e-4f && std::abs(b.h1 - 0.02f) < 1e-4f) ++roads;
        ice += b.material == Material::WaterIce;
        bumps += b.material == Material::ConcreteWorn && std::abs(b.topHeight() - 0.14f) < 1e-3f;
        barriers += b.material == Material::HazardTrim && std::abs(b.topHeight() - 1.0f) < 1e-3f;
        if (b.material == Material::AsphaltWet && std::abs(b.h0 - b.h1) > 0.2f) {
            if (b.axis == 0) ++bank;                      // slopes across the road: a banked turn
            else if (std::abs(b.h0 - b.h1) > 1.0f) ++kicker;   // slopes along the road: the jump
        }
        if (b.material == Material::AsphaltWet) widest = std::max(widest, std::min(b.max.x - b.min.x, b.max.y - b.min.y));
    }
    CHECK(roads == 8);                                          // start straight, the far side in four pieces, the top, the near side in two
    CHECK(ice == 1);
    CHECK(bumps >= 8);                                          // a washboard
    CHECK(bank == 8);                                           // the bank grows and shrinks in steps a vehicle can take
    CHECK(kicker == 1);
    CHECK(barriers >= 6);                                       // a slalom
    CHECK(widest == Approx(14.0f));

    // Every road piece touches the next: the loop has no gap a vehicle could not cross (checked by the tests that drive it).
    // The ice is as slippery as the island's: the surface a vehicle sees is water_ice.
    for (const Block& b : L.world.blocks())
        if (b.material == Material::WaterIce && b.min.x > 70.0f) {
            const auto g = L.world.ground({(b.min.x + b.max.x) * 0.5f, (b.min.y + b.max.y) * 0.5f}, 5.0f);
            REQUIRE(g.has_value());
            CHECK(g->material == Material::WaterIce);
        }
    // Each feature has a prompt on the way to it.
    std::string all;
    for (const TriggerVolume& t : L.triggers) if (t.action == TriggerAction::Prompt) all += t.text + "|";
    for (const char* word : {"MOTOR POOL", "TEST TRACK", "ICE PATCH", "WASHBOARD", "BANKED", "SLALOM", "KICKER", "SUMMIT"}) {
        INFO(word);
        CHECK(all.find(word) != std::string::npos);
    }
}

TEST_CASE("Both vehicles can drive the whole loop without getting stuck, and the kicker gets them airborne", "[hub][hq][track][drive]") {
    LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const World& w = r.level.world;
    for (const VehicleType type : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(type));
        Vehicle car{type, {95.0f, 0.02f, 40.0f}, glm::radians(270.0f)};   // on the start straight, facing east
        for (int i = 0; i < 30; ++i) car.update(kDt, VehicleInput{}, w);
        const DriveResult res = driveRoute(w, car, trackRoute(), 9.0f, 60 * 240);
        INFO("reached " << res.reached << " of " << trackRoute().size() << " in " << res.ticks << " ticks; ended at " << car.position().x << ", " << car.position().z);
        CHECK(res.reached == static_cast<int>(trackRoute().size()));         // all the way round, back to the start
        CHECK(res.ticks < 60 * 200);                                         // and in a sensible time
        CHECK(res.airborne);                                                 // the kicker (and the bank's edge) throw it into the air
        CHECK(res.topSpeed > 12.0f);                                         // the straight lets it open up
        CHECK(res.worstCrash < 14.0f);                                       // no hard wall hits on the way
    }
}

TEST_CASE("The summit can be climbed and driven down, and the ice is slipperier than the road", "[hub][hq][track][drive]") {
    LevelLoad r = loadLevelFile(levelPath(kAssets, "kodiak_hub"));
    REQUIRE(r.clean());
    const World& w = r.level.world;
    {   // The hill: from the south foot, up the ramp, across the plateau and down the north side.
        Vehicle car{VehicleType::Snowcat, {135.0f, 0.0f, -20.0f}, 0.0f};
        for (int i = 0; i < 30; ++i) car.update(kDt, VehicleInput{}, w);
        const std::vector<glm::vec2> up{{135, -40}, {135, -75}, {135, -105}, {135, -125}};
        const DriveResult res = driveRoute(w, car, up, 6.0f, 60 * 90);
        const int reached = res.reached;
        const float highest = res.highest;
        CHECK(reached == 4);
        CHECK(highest > 6.5f);                                            // it stood on the plateau
    }
    {   // The ice: the same vehicle, the same throttle, covers less ground in the same time on ice than on the road.
        const auto distance = [&](float x, float z0) {
            Vehicle car{VehicleType::SyndicateJeep, {x, 0.02f, z0}, 0.0f};   // heading north along the far side
            for (int i = 0; i < 20; ++i) car.update(kDt, VehicleInput{}, w);
            const float z1 = car.position().z;
            for (int i = 0; i < 90; ++i) {
                VehicleInput in; in.throttle = 1.0f;
                car.update(kDt, in, w);
            }
            return std::pair{z1 - car.position().z, car.surfaceMaterial()};
        };
        const auto [onIce, iceSurface] = distance(230.0f, 11.0f);       // starts at the south end of the patch
        const auto [onRoad, roadSurface] = distance(230.0f, 30.0f);
        (void)roadSurface;
        CHECK(iceSurface == Material::WaterIce);
        CHECK(onIce > 0.0f);
        CHECK(onRoad > onIce);
    }
}
