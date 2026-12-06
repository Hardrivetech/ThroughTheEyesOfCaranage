#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/Log.hpp"
#include "game/SessionFlow.hpp"
#include "test_helpers.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

// ---- a throwaway game directory -----------------------------------------------------------------

constexpr float kPi = 3.14159265358979f;
constexpr const char* kFirst = "level01_escape";
constexpr const char* kHub   = "kodiak_hub";

// level01_escape: a floor, two snowcats (one parked inside the sea-hazard volume), a checkpoint, and a
// completion that continues into the hub.
constexpr const char* kFirstLevelText =
    "level name=first next_level=kodiak_hub next_spawn=from_first transition_type=level\n"
    "spawn pos=0,0,10 yaw=0\n"
    "block min=-60,-60 max=60,60 top=0\n"
    "vehicle type=snowcat pos=-6,0,0 yaw=0\n"
    "vehicle type=snowcat pos=35,0,0 yaw=0\n"
    "trigger when=enter min=30,-1,-5 max=40,3,5 do=respawn\n"
    "trigger when=enter min=-12,-1,-8 max=-9,4,8 do=checkpoint point=-10,0,0\n";

constexpr const char* kHubText =
    "level name=hub\n"
    "spawn pos=0,0,40 yaw=0\n"
    "spawn name=from_first pos=5,0,40 yaw=90\n"
    "block min=-60,-60 max=60,60 top=0\n";

constexpr const char* kBriefingText = "briefing name=intro title=\"TEST\"\nbeat text=\"HELLO\" hold=1\n";

void writeFile(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

struct Sandbox {
    fs::path root;

    explicit Sandbox(const std::string& name, bool withLevels = true) {
        root = fs::temp_directory_path() / ("carnage_session_test_" + name);
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root / "levels");
        if (withLevels) {
            level(kFirst, kFirstLevelText);
            level(kHub, kHubText);
        }
    }
    ~Sandbox() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void level(const std::string& id, const std::string& text) const { writeFile(root / "levels" / (id + ".lvl"), text); }
    void briefing(const std::string& id, const std::string& text) const { writeFile(root / "briefings" / (id + ".brf"), text); }
    void removeLevel(const std::string& id) const { fs::remove(root / "levels" / (id + ".lvl")); }
    SessionConfig config() const {
        SessionConfig c;
        c.assetDir = root.string();
        c.saveDir  = (root / "saves").string();
        return c;
    }
    fs::path slot(int n = 1) const { return fs::path(slotPath(n, (root / "saves").string())); }
    bool saved(int n = 1) const { return fs::exists(slot(n)); }
    SaveData read(int n = 1) const {
        const auto d = parseSave(readFile(slot(n))).data;
        REQUIRE(d.has_value());
        return *d;
    }
};

// ---- what was logged ------------------------------------------------------------------------------

std::vector<std::pair<log::Level, std::string>>& logged() {
    static std::vector<std::pair<log::Level, std::string>> v;
    return v;
}
void observe(log::Level l, std::string_view m) { logged().emplace_back(l, std::string(m)); }

struct LogCapture {
    LogCapture() { logged().clear(); log::setObserver(&observe); }
    ~LogCapture() { log::setObserver(nullptr); }
    bool has(log::Level l, const std::string& needle = {}) const {
        return std::any_of(logged().begin(), logged().end(), [&](const auto& e) {
            return e.first == l && e.second.find(needle) != std::string::npos;
        });
    }
    bool warned(const std::string& needle = {}) const { return has(log::Level::Warn, needle); }
};

// ---- helpers over a running session -----------------------------------------------------------------

GameSession& started(GameSession& s) {
    REQUIRE(s.start());
    (void)s.takeEvents();
    return s;
}

// The player gets into the first snowcat, drives a little, and the player is carried with it as main.cpp does.
void driveAround(GameSession& s) {
    REQUIRE(s.vehicles.enter(0, s.player.eyePosition(1.0f)));
    VehicleInput in;
    in.throttle = 1.0f;
    for (int i = 0; i < 60; ++i) {
        s.vehicles.tick(kDt, in, s.world());
        s.player.respawn(s.vehicles.driven()->driverFeet());
    }
    REQUIRE(s.vehicles.driving());
    REQUIRE(s.vehicles.driven()->position().z < -3.0f);
}

// The first level, run fresh: what the main menu sits on top of.
void expectFreshFirstLevel(GameSession& s) {
    CHECK(s.levelId() == kFirst);
    CHECK_FALSE(s.vehicles.driving());
    REQUIRE(s.vehicles.size() == s.level().vehicles.size());
    for (std::size_t i = 0; i < s.vehicles.size(); ++i) {
        CHECK(s.vehicles.at(i).position() == s.level().vehicles[i].pos);
        CHECK(s.vehicles.at(i).speed() == 0.0f);
    }
    CHECK(near(s.player.position(), {0.0f, 0.0f, 10.0f}));
    CHECK(near(s.checkpoint.current().pos, {0.0f, 0.0f, 10.0f}));
    CHECK(s.health.health == PlayerHealth::kMaxHealth);
    CHECK_FALSE(s.health.dead);
    CHECK_FALSE(s.levelComplete);
    CHECK(s.current == 0);
}

// Gets the session into a state that is visibly "in the middle of something": the hub, hurt, a
// different checkpoint.
void makeStale(GameSession& s) {
    REQUIRE(s.switchLevel(kHub));
    s.health.health = 30.0f;
    s.checkpoint.reached({7.0f, 0.0f, 7.0f}, 1.0f);
    (void)s.takeEvents();
}

} // namespace

// ---------------------------------------------------------------------------
// Starting, and the all-or-nothing level switch
// ---------------------------------------------------------------------------

TEST_CASE("start loads the first level and reports a world to upload", "[session]") {
    Sandbox sb("start");
    GameSession s{sb.config()};
    REQUIRE(s.start());
    CHECK((s.takeEvents() & (kWorldReplaced | kRestarted)) == (kWorldReplaced | kRestarted));
    CHECK(s.takeEvents() == 0u);                       // taking them clears them
    expectFreshFirstLevel(s);
    CHECK(s.world().blocks().size() == 1);
}

TEST_CASE("start fails cleanly when the first level is missing", "[session]") {
    Sandbox sb("start_missing", false);
    GameSession s{sb.config()};
    LogCapture log;
    CHECK_FALSE(s.start());
}

TEST_CASE("start reads the mission progress from the save", "[session][save]") {
    Sandbox sb("start_progress");
    SaveData d;
    d.levelId = kHub;
    d.completedLevels = {kFirst};
    REQUIRE(writeSave(sb.slot().string(), d));
    GameSession s{sb.config()};
    started(s);
    CHECK(s.progress.hubUnlocked());
    CHECK(s.levelId() == kFirst);                      // the save is only used by Continue
}

TEST_CASE("a level switch is all-or-nothing", "[session]") {
    Sandbox sb("switch");
    GameSession s{sb.config()};
    started(s);
    s.health.health = 55.0f;
    s.checkpoint.reached({1.0f, 0.0f, 1.0f}, 0.5f);

    CHECK_FALSE(s.switchLevel("no_such_level"));
    CHECK(s.takeEvents() == 0u);                       // nothing to re-upload or reset
    CHECK(s.levelId() == kFirst);
    CHECK(s.health.health == 55.0f);
    CHECK(near(s.checkpoint.current().pos, {1.0f, 0.0f, 1.0f}));

    REQUIRE(s.switchLevel(kHub, "from_first"));
    CHECK((s.takeEvents() & (kWorldReplaced | kRestarted)) == (kWorldReplaced | kRestarted));
    CHECK(s.levelId() == kHub);
    CHECK(near(s.player.position(), {5.0f, 0.0f, 40.0f}));     // the named spawn
    CHECK(near(s.checkpoint.current().pos, {5.0f, 0.0f, 40.0f}));
    CHECK(s.health.health == PlayerHealth::kMaxHealth);
    CHECK(s.vehicles.size() == 0);                     // the hub has none
}

TEST_CASE("an unknown arrival spawn uses the level's default and says so", "[session]") {
    Sandbox sb("spawn");
    GameSession s{sb.config()};
    started(s);
    LogCapture log;
    REQUIRE(s.switchLevel(kHub, "nowhere"));
    CHECK(near(s.player.position(), {0.0f, 0.0f, 40.0f}));
    CHECK(log.warned("no spawn 'nowhere'"));
}

// ---------------------------------------------------------------------------
// Driving, saving, loading, dying, teleporting, the sea
// ---------------------------------------------------------------------------

TEST_CASE("saving while driving records the player on foot, the same as saving on foot", "[session][vehicle][save]") {
    Sandbox sb("save_driving");
    GameSession s{sb.config()};
    started(s);
    REQUIRE(s.writeSlot(1));
    const std::string onFoot = readFile(sb.slot());

    driveAround(s);
    REQUIRE(s.writeSlot(1));
    CHECK(readFile(sb.slot()) == onFoot);              // no vehicle state, no position mid-drive
    const SaveData d = sb.read();
    CHECK(near(d.spawnPos, {0.0f, 0.0f, 10.0f}));      // the checkpoint, not where the vehicle is
    CHECK(d.levelId == kFirst);

    CHECK(s.vehicles.driving());                       // saving does not get anyone out
}

TEST_CASE("loading a save while driving leaves the vehicle and parks everything", "[session][vehicle][save]") {
    Sandbox sb("load_driving");
    GameSession s{sb.config()};
    started(s);
    REQUIRE(s.checkpoint.current().pos == glm::vec3(0.0f, 0.0f, 10.0f));
    s.reachCheckpoint({-10.0f, 0.0f, 0.0f}, 1.0f);
    driveAround(s);
    (void)s.takeEvents();

    CHECK(s.loadSlot(1).empty());
    CHECK((s.takeEvents() & kRestarted) != 0u);
    CHECK_FALSE(s.vehicles.driving());
    CHECK(s.vehicles.driven() == nullptr);
    CHECK(s.vehicles.at(0).position() == s.level().vehicles[0].pos);   // back where it was parked
    CHECK(s.vehicles.at(0).speed() == 0.0f);
    CHECK(near(s.player.position(), {-10.0f, 0.0f, 0.0f}));            // on foot at the checkpoint
    CHECK(s.player.grounded());
}

TEST_CASE("dying while driving: the checkpoint reload puts the player on foot, the vehicle stays", "[session][vehicle]") {
    Sandbox sb("die_driving");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    const glm::vec3 wreck = s.vehicles.at(0).position();
    s.health.health = 0.0f;
    s.health.dead = true;
    (void)s.takeEvents();

    s.reloadCheckpoint();
    CHECK(s.takeEvents() == kCheckpointReloaded);
    CHECK_FALSE(s.vehicles.driving());
    CHECK(s.vehicles.at(0).position() == wreck);       // not reset: the level state is kept
    CHECK(near(s.player.position(), s.checkpoint.current().pos));
    CHECK_FALSE(s.health.dead);
    CHECK(s.health.health == PlayerHealth::kMaxHealth);
}

TEST_CASE("teleporting while driving gets out first, and says which way the vehicle faced", "[session][vehicle]") {
    Sandbox sb("tp_driving");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    const float heading = s.vehicles.driven()->yaw();
    const glm::vec3 where = s.vehicles.at(0).position();

    const float yaw = s.teleport({20.0f, 0.0f, 20.0f});
    CHECK(yaw == heading);                             // the camera adds this to its vehicle-relative yaw
    CHECK_FALSE(s.vehicles.driving());
    CHECK(near(s.player.position(), {20.0f, 0.0f, 20.0f}));
    CHECK(s.vehicles.at(0).position() == where);       // a teleport leaves the vehicle where it is
    CHECK(s.teleport({1.0f, 0.0f, 1.0f}) == 0.0f);     // on foot: nothing to add
}

TEST_CASE("the sea hazard: do=respawn while driving returns the player to the checkpoint on foot and the vehicle home", "[session][vehicle]") {
    Sandbox sb("sea");
    GameSession s{sb.config()};
    started(s);
    REQUIRE(s.vehicles.size() == 2);
    // The second snowcat is parked inside the hazard volume: get in and the driver is in the water.
    REQUIRE(s.vehicles.enter(1, s.player.eyePosition(1.0f)));
    s.player.respawn(s.vehicles.driven()->driverFeet());
    bool hazard = false;
    for (const TriggerEvent& e : s.triggers.update(s.player.position(), [](int) { return 1; }))
        hazard = hazard || e.action == TriggerAction::Respawn;
    REQUIRE(hazard);

    VehicleInput in;
    in.throttle = 1.0f;
    s.vehicles.tick(kDt, in, s.world());
    s.returnToCheckpoint(true);
    CHECK_FALSE(s.vehicles.driving());
    CHECK(near(s.player.position(), s.checkpoint.current().pos));
    CHECK(s.vehicles.at(1).position() == s.level().vehicles[1].pos);
    CHECK(s.vehicles.at(1).speed() == 0.0f);
}

// ---------------------------------------------------------------------------
// Corrupt, missing and unknown-level saves
// ---------------------------------------------------------------------------

TEST_CASE("Continue with no save does nothing and the menu stays", "[session][menu][save]") {
    Sandbox sb("continue_none");
    GameSession s{sb.config()};
    started(s);
    CHECK_FALSE(s.menuContext(true).canContinue);
    makeStale(s);

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::Continue, true);
    CHECK(o.showMainMenu);
    CHECK(o.cursor == CursorAction::Release);
    CHECK(s.takeEvents() == 0u);                       // untouched: nothing reloaded or reset
    CHECK(s.levelId() == kHub);
    CHECK(s.health.health == 30.0f);
}

TEST_CASE("an unusable save falls back to the main menu with nothing half loaded", "[session][menu][save]") {
    struct Bad { const char* name; std::string body; bool parses; };
    SaveData unknown;
    unknown.levelId = "level_that_is_gone";
    const std::vector<Bad> bad{
        {"empty", "", false},
        {"binary", std::string("\x01\x02\x03\xff\x00\x10garbage", 12), false},
        {"truncated", "save version=1 level_id=kodiak_hub spawn_pos=0,0", false},
        {"newer version", "save version=99 level_id=kodiak_hub spawn_pos=0,0,0 spawn_yaw=0 health=1 armor=1 weapons=fists active_weapon=fists", false},
        {"mangled", "save level_id=== health=abc ;;; spawn_pos=1,2", false},
        {"unknown level", serializeSave(unknown), true},
    };

    int n = 0;
    for (const Bad& b : bad) {
        for (const ui::MenuAction action : {ui::MenuAction::LoadCheckpoint, ui::MenuAction::Continue}) {
            for (const bool inFirstLevelDriving : {true, false}) {
                const bool cont = action == ui::MenuAction::Continue;
                INFO(b.name << (cont ? " / Continue" : " / Load Last Checkpoint")
                            << (inFirstLevelDriving ? " / mid-drive in the first level" : " / in the hub"));
                Sandbox sb("bad_" + std::to_string(n++));
                writeFile(sb.slot(), b.body);
                GameSession s{sb.config()};
                started(s);
                if (inFirstLevelDriving) {
                    driveAround(s);
                    s.health.health = 30.0f;
                    s.checkpoint.reached({-10.0f, 0.0f, 0.0f}, 1.0f);
                } else {
                    makeStale(s);
                }
                (void)s.takeEvents();

                LogCapture log;
                const MenuOutcome o = s.handleMenuAction(action, cont);
                CHECK(log.warned());                           // the problem is reported, not swallowed
                CHECK(o.showMainMenu);                         // and the game goes to the main menu
                CHECK(o.cursor == CursorAction::Release);
                CHECK_FALSE(o.quit);

                if (cont && !b.parses) {
                    // The row is dimmed for a save that cannot be read: choosing it changes nothing at all.
                    CHECK(s.takeEvents() == 0u);
                    CHECK(s.levelId() == (inFirstLevelDriving ? kFirst : kHub));
                    CHECK(s.health.health == 30.0f);
                } else {
                    // Otherwise the running game is replaced by a fresh first level: no leftover vehicle,
                    // health, checkpoint or level from the failed attempt.
                    CHECK(s.takeEvents() != 0u);
                    expectFreshFirstLevel(s);
                }
                if (!(cont && !b.parses)) CHECK_FALSE(s.vehicles.driving());   // never left half in a vehicle
            }
        }
    }
}

TEST_CASE("Load Last Checkpoint with no save at all reloads this run's checkpoint", "[session][menu][save]") {
    Sandbox sb("lastcp_none");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    s.checkpoint.reached({-10.0f, 0.0f, 0.0f}, 1.0f);
    s.health.health = 20.0f;
    (void)s.takeEvents();
    REQUIRE_FALSE(sb.saved());

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::LoadCheckpoint, false);
    CHECK_FALSE(o.showMainMenu);
    CHECK(o.cursor == CursorAction::Capture);
    CHECK(s.takeEvents() == kCheckpointReloaded);
    CHECK(s.levelId() == kFirst);
    CHECK_FALSE(s.vehicles.driving());
    CHECK(near(s.player.position(), {-10.0f, 0.0f, 0.0f}));
    CHECK(s.health.health == PlayerHealth::kMaxHealth);
}

TEST_CASE("Continue loads a good save: level, checkpoint, loadout and progress", "[session][menu][save]") {
    Sandbox sb("continue_ok");
    SaveData d;
    d.levelId = kHub;
    d.spawnPos = {5.0f, 0.0f, 40.0f};
    d.spawnYawDeg = 90.0f;
    d.health = 42.0f;
    d.armor = 7.0f;
    d.activeWeapon = "shotgun";
    d.completedLevels = {kFirst};

    GameSession s{sb.config()};
    started(s);
    REQUIRE_FALSE(s.progress.hubUnlocked());           // no save when the game started
    REQUIRE(writeSave(sb.slot().string(), d));         // (a save from another session, say)
    REQUIRE(s.menuContext(true).canContinue);
    CHECK(s.menuContext().continueDetail == "KODIAK_HUB");

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::Continue, true);
    CHECK_FALSE(o.showMainMenu);
    CHECK(o.cursor == CursorAction::Capture);
    CHECK((s.takeEvents() & (kWorldReplaced | kRestarted)) == (kWorldReplaced | kRestarted));
    CHECK(s.levelId() == kHub);
    CHECK(near(s.player.position(), {5.0f, 0.0f, 40.0f}));
    CHECK(near(s.checkpoint.current().pos, {5.0f, 0.0f, 40.0f}));
    CHECK(s.checkpoint.current().yaw == Approx(kPi / 2.0f).margin(1e-4f));
    CHECK(s.health.health == 42.0f);
    CHECK(s.health.armor == 7.0f);
    CHECK(s.current == 3);
    CHECK(s.progress.hubUnlocked());
}

TEST_CASE("loadSlot refuses bad slots and leaves the game alone", "[session][save]") {
    Sandbox sb("loadslot");
    GameSession s{sb.config()};
    started(s);
    makeStale(s);
    LogCapture log;
    CHECK_FALSE(s.loadSlot(0).empty());
    CHECK_FALSE(s.loadSlot(kSaveSlots + 1).empty());
    CHECK_FALSE(s.loadSlot(3).empty());                // no file
    writeFile(sb.slot(4), "not a save");
    CHECK_FALSE(s.loadSlot(4).empty());
    CHECK(s.takeEvents() == 0u);
    CHECK(s.levelId() == kHub);
    CHECK(s.health.health == 30.0f);
}

// ---------------------------------------------------------------------------
// Menu actions and gating
// ---------------------------------------------------------------------------

TEST_CASE("Select Level / Hub is a no-op until the first mission is complete", "[session][menu]") {
    Sandbox sb("hub_locked");
    GameSession s{sb.config()};
    started(s);
    s.health.health = 66.0f;
    CHECK_FALSE(s.menuContext(true).canSelectLevel);

    const MenuOutcome locked = s.handleMenuAction(ui::MenuAction::SelectLevel, true);
    CHECK(locked.showMainMenu);
    CHECK(locked.cursor == CursorAction::Release);
    CHECK(s.takeEvents() == 0u);
    CHECK(s.levelId() == kFirst);
    CHECK(s.health.health == 66.0f);

    s.progress.complete(kFirst);
    CHECK(s.menuContext(true).canSelectLevel);
    const MenuOutcome open = s.handleMenuAction(ui::MenuAction::SelectLevel, true);
    CHECK_FALSE(open.showMainMenu);
    CHECK(open.cursor == CursorAction::Capture);
    CHECK(s.levelId() == kHub);
}

TEST_CASE("Select Level with the hub gone falls back to the main menu", "[session][menu]") {
    Sandbox sb("hub_gone");
    GameSession s{sb.config()};
    started(s);
    s.progress.complete(kFirst);
    s.health.health = 66.0f;
    sb.removeLevel(kHub);
    LogCapture log;

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::SelectLevel, true);
    CHECK(o.showMainMenu);
    CHECK(log.warned("kodiak_hub"));
    expectFreshFirstLevel(s);
    CHECK(s.progress.hubUnlocked());                   // progress is not lost by a failed trip
}

TEST_CASE("every disabled main-menu row does nothing when chosen anyway", "[session][menu]") {
    struct Case { bool save; bool unlocked; };
    for (const Case c : {Case{false, false}, Case{true, false}, Case{false, true}}) {
        INFO("save " << c.save << ", hub unlocked " << c.unlocked);
        Sandbox sb(std::string("rows_") + (c.save ? "s" : "n") + (c.unlocked ? "u" : "l"));
        if (c.save) {
            SaveData d;
            d.levelId = kHub;
            REQUIRE(writeSave(sb.slot().string(), d));
        }
        GameSession s{sb.config()};
        started(s);
        if (c.unlocked) s.progress.complete(kFirst);
        s.health.health = 77.0f;

        const std::vector<ui::MenuItem> rows = ui::mainMenuItems(s.menuContext(true));
        int disabled = 0;
        for (const ui::MenuItem& row : rows) {
            if (row.enabled || row.action == ui::MenuAction::None) continue;
            ++disabled;
            INFO(row.label);
            const MenuOutcome o = s.handleMenuAction(row.action, true);
            CHECK(o.showMainMenu);
            CHECK_FALSE(o.quit);
            CHECK(s.takeEvents() == 0u);
            CHECK(s.levelId() == kFirst);
            CHECK(s.health.health == 77.0f);
        }
        CHECK(disabled >= 1);                          // the scenario really has a dimmed row
        // And every row the menu offers as enabled is one the session will carry out.
        for (const ui::MenuItem& row : rows) {
            if (!row.enabled) continue;
            CHECK((row.action != ui::MenuAction::Continue || s.menuContext(true).canContinue));
            CHECK((row.action != ui::MenuAction::SelectLevel || s.progress.hubUnlocked()));
        }
    }
}

TEST_CASE("quit, pause and nothing", "[session][menu]") {
    Sandbox sb("misc_actions");
    GameSession s{sb.config()};
    started(s);
    CHECK(s.handleMenuAction(ui::MenuAction::Quit, true).quit);
    const MenuOutcome pause = s.handleMenuAction(ui::MenuAction::Pause, false);
    CHECK(pause.cursor == CursorAction::Release);
    CHECK_FALSE(pause.quit);
    const MenuOutcome none = s.handleMenuAction(ui::MenuAction::None, false);
    CHECK(none.cursor == CursorAction::Keep);
    CHECK_FALSE(none.showMainMenu);
    CHECK(none.notice.empty());
    CHECK(s.takeEvents() == 0u);
}

TEST_CASE("New Game resets the run but keeps mission progress", "[session][menu]") {
    Sandbox sb("newgame");
    GameSession s{sb.config()};
    started(s);
    s.progress.complete(kFirst);
    REQUIRE(s.switchLevel(kHub));
    s.health.health = 12.0f;
    s.checkpoint.reached({9.0f, 0.0f, 9.0f}, 2.0f);
    s.current = 3;
    (void)s.takeEvents();

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::Play, true);   // from the main menu: New Game
    CHECK(o.cursor == CursorAction::Capture);
    CHECK((s.takeEvents() & kRestarted) != 0u);
    expectFreshFirstLevel(s);
    CHECK(s.progress.isComplete(kFirst));              // the hub stays unlocked
    CHECK(s.progress.hubUnlocked());
    CHECK(s.menuContext(true).canSelectLevel);
}

TEST_CASE("Resume does not reset anything; Quit to Main Menu does, and keeps progress", "[session][menu]") {
    Sandbox sb("resume_quit");
    GameSession s{sb.config()};
    started(s);
    s.progress.complete(kFirst);
    REQUIRE(s.switchLevel(kHub));
    s.health.health = 12.0f;
    (void)s.takeEvents();

    const MenuOutcome resume = s.handleMenuAction(ui::MenuAction::Play, false);   // from the pause menu
    CHECK(resume.cursor == CursorAction::Capture);
    CHECK(s.takeEvents() == 0u);
    CHECK(s.levelId() == kHub);
    CHECK(s.health.health == 12.0f);

    const MenuOutcome quit = s.handleMenuAction(ui::MenuAction::MainMenu, false);
    CHECK(quit.cursor == CursorAction::Release);
    expectFreshFirstLevel(s);
    CHECK(s.progress.hubUnlocked());
}

TEST_CASE("Restart Level resets the run in place", "[session][menu]") {
    Sandbox sb("restart");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    s.health.health = 5.0f;
    s.checkpoint.reached({-10.0f, 0.0f, 0.0f}, 1.0f);
    (void)s.takeEvents();

    const MenuOutcome o = s.handleMenuAction(ui::MenuAction::RestartLevel, false);
    CHECK(o.cursor == CursorAction::Capture);
    CHECK(s.takeEvents() == kRestarted);               // same geometry: nothing to re-upload
    expectFreshFirstLevel(s);
}

// ---------------------------------------------------------------------------
// Autosave triggers and manual saves
// ---------------------------------------------------------------------------

TEST_CASE("a checkpoint autosaves", "[session][save]") {
    Sandbox sb("auto_checkpoint");
    GameSession s{sb.config()};
    started(s);
    REQUIRE_FALSE(sb.saved());
    CHECK(s.reachCheckpoint({-10.0f, 0.0f, 0.0f}, kPi / 2.0f));
    const SaveData d = sb.read();
    CHECK(d.levelId == kFirst);
    CHECK(near(d.spawnPos, {-10.0f, 0.0f, 0.0f}));
    CHECK(d.spawnYawDeg == Approx(90.0f).margin(1e-3f));
    CHECK(near(s.checkpoint.current().pos, {-10.0f, 0.0f, 0.0f}));
    CHECK(s.menuContext().canContinue);                // the menu learns about it
}

TEST_CASE("a portal autosaves on arrival, and an unknown spawn is not fatal", "[session][save]") {
    Sandbox sb("auto_portal");
    GameSession s{sb.config()};
    started(s);
    CHECK(s.travel(kHub, "from_first") == PortalResult::Traveled);
    CHECK(s.levelId() == kHub);
    const SaveData d = sb.read();
    CHECK(d.levelId == kHub);
    CHECK(near(d.spawnPos, {5.0f, 0.0f, 40.0f}));

    CHECK(s.travel(kFirst, "no_such_spawn") == PortalResult::Traveled);
    CHECK(s.levelId() == kFirst);
    CHECK(near(s.player.position(), {0.0f, 0.0f, 10.0f}));   // the default spawn
}

TEST_CASE("completing a level records the mission, autosaves, plays the pickup cutscene and moves on", "[session][save]") {
    Sandbox sb("auto_complete");
    GameSession s{sb.config()};
    started(s);
    CHECK(s.updateCompletion(kDt) == CompletionStep::Waiting);   // not complete yet: nothing happens
    CHECK(s.completeTimer == 0.0f);

    s.markComplete();
    s.markComplete();                                  // asking twice does not restart it
    int waiting = 0;
    CompletionStep step = CompletionStep::Waiting;
    while (step == CompletionStep::Waiting && waiting < 2000) {
        step = s.updateCompletion(kDt);
        if (step == CompletionStep::Waiting) ++waiting;
    }
    CHECK(waiting >= 895);                             // the helicopter pickup runs its full 15 s (900 ticks)
    CHECK(waiting <= 902);
    REQUIRE(step == CompletionStep::NextLevel);
    CHECK(s.levelId() == kHub);
    CHECK(near(s.player.position(), {5.0f, 0.0f, 40.0f}));     // next_spawn
    CHECK_FALSE(s.levelComplete);
    CHECK(s.progress.isComplete(kFirst));
    const SaveData d = sb.read();
    CHECK(d.levelId == kHub);
    CHECK(d.completedLevels == std::vector<std::string>{kFirst});
}

TEST_CASE("the cleared-gate boxes are a fixed buffer: at most eight, the rest left out, nothing for a level with no gates", "[session][gate][cleared]") {
    Sandbox sb("gate_cap");
    std::string many = "level name=many\nspawn pos=0,0,0\nblock min=-100,-100 max=100,100 top=0\n";
    for (int i = 0; i < 10; ++i)
        many += "trigger when=enter min=" + std::to_string(i * 4) + ",-1,0 max=" + std::to_string(i * 4 + 2) + ",3,2 do=portal level=g" + std::to_string(i) + "\n";
    sb.level("many", many);
    sb.level("none", "level name=none\nspawn pos=0,0,0\nblock min=-10,-10 max=10,10 top=0\n");
    SessionConfig cfg = sb.config();
    cfg.firstLevel = "many";
    GameSession s{cfg};
    started(s);
    REQUIRE(s.gateCount() == 10);
    CHECK(s.clearedGates().count == 0);
    for (int i = 0; i < 10; ++i) s.progress.complete("g" + std::to_string(i));
    const ClearedGates g = s.clearedGates();
    CHECK(g.count == kMaxClearedGates);                // eight boxes, the first eight gates in file order
    CHECK(kMaxClearedGates == 8);
    for (int i = 0; i < g.count; ++i) {
        CHECK(g.min[i].x == Approx(static_cast<float>(i * 4) - GameSession::kGateFrameMargin));
        CHECK(g.max[i].x == Approx(static_cast<float>(i * 4 + 2) + GameSession::kGateFrameMargin));
        CHECK(g.min[i].y < g.max[i].y);
    }
    CHECK(s.gateCleared(9));                            // the query itself is not capped
    // A level with no gates has none, whatever the progress says.
    REQUIRE(s.switchLevel("none"));
    CHECK(s.gateCount() == 0);
    CHECK(s.clearedGates().count == 0);
    CHECK_FALSE(s.gateCleared(0));
}

TEST_CASE("completing a level while driving puts the player on foot for the helicopter pickup", "[session][extraction]") {
    Sandbox sb("complete_driving");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    REQUIRE(s.vehicles.driving());
    s.markComplete();
    CHECK(s.updateCompletion(kDt) == CompletionStep::Waiting);
    CHECK_FALSE(s.vehicles.driving());                 // the helicopter picks up a player on foot
    CHECK(s.extraction.active());
    CHECK(s.extraction.setup().playerFeet.y == Approx(s.player.position().y).margin(0.01f));
    CHECK(s.progress.isComplete(kFirst));
    const SaveData d = sb.read();
    CHECK(d.completedLevels == std::vector<std::string>{kFirst});   // a save taken now is the same as on foot
}

TEST_CASE("a briefing plays first; quitting during it loses nothing; it ends in the next level", "[session][briefing]") {
    Sandbox sb("brief");
    sb.level(kFirst, "level name=first next_level=kodiak_hub transition_type=level briefing=intro\n"
                     "spawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\n");
    sb.briefing("intro", kBriefingText);
    GameSession s{sb.config()};
    started(s);
    s.markComplete();
        REQUIRE(s.updateCompletion(kDt, true) == CompletionStep::Briefing);
    CHECK(s.briefing.active());
    CHECK(s.levelId() == kFirst);                      // still here while it plays
    // The save already says this mission is done, and still points at this level's checkpoint.
    CHECK(sb.read().completedLevels == std::vector<std::string>{kFirst});
    CHECK(sb.read().levelId == kFirst);

    CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
    CHECK_FALSE(s.briefing.active());
    CHECK(s.levelId() == kHub);
    CHECK(sb.read().levelId == kHub);
}

TEST_CASE("a briefing that cannot be played is skipped", "[session][briefing]") {
    Sandbox sb("brief_missing");
    sb.level(kFirst, "level name=first next_level=kodiak_hub transition_type=level briefing=missing\n"
                     "spawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\n");
    GameSession s{sb.config()};
    started(s);
    LogCapture log;
    s.markComplete();
        CHECK(s.updateCompletion(kDt, true) == CompletionStep::NextLevel);
    CHECK(s.levelId() == kHub);
    CHECK_FALSE(s.briefing.active());
    CHECK(log.warned("briefing 'missing'"));

    CHECK_FALSE(s.startBriefing("missing"));
    sb.briefing("empty", "briefing name=e\n");         // a briefing with no beats
    CHECK_FALSE(s.startBriefing("empty"));
    CHECK_FALSE(s.briefing.active());
}

TEST_CASE("a briefing preview resumes play and changes nothing else", "[session][briefing]") {
    Sandbox sb("brief_preview");
    sb.briefing("intro", kBriefingText);
    GameSession s{sb.config()};
    started(s);
    s.health.health = 33.0f;
    REQUIRE(s.previewBriefing("intro"));
    CHECK(s.briefing.active());
    CHECK(s.finishBriefing() == BriefingEnded::Resumed);
    CHECK(s.levelId() == kFirst);
    CHECK(s.health.health == 33.0f);
    CHECK(s.takeEvents() == 0u);

    CHECK_FALSE(s.previewBriefing("nope"));
    CHECK_FALSE(s.briefing.active());
    // A failed preview must not leave a flag behind that would swallow the next real briefing's ending.
    sb.level(kFirst, "level name=first next_level=kodiak_hub transition_type=level briefing=intro\n"
                     "spawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\n");
    REQUIRE(s.switchLevel(kFirst));
    s.markComplete();
        REQUIRE(s.updateCompletion(kDt, true) == CompletionStep::Briefing);
    CHECK(s.finishBriefing() == BriefingEnded::NextLevel);
}

// ---------------------------------------------------------------------------
// Failed transitions
// ---------------------------------------------------------------------------

TEST_CASE("a portal to a missing level falls back to the main menu on a fresh first level", "[session][transition]") {
    Sandbox sb("portal_missing");
    GameSession s{sb.config()};
    started(s);
    makeStale(s);
    LogCapture log;

    CHECK(s.travel("level_that_is_gone", "") == PortalResult::MainMenu);
    CHECK(log.has(log::Level::Error, "level_that_is_gone"));
    CHECK(s.takeEvents() != 0u);
    expectFreshFirstLevel(s);
    CHECK_FALSE(sb.saved());                           // a failed trip is not a save point
}

TEST_CASE("a portal from the first level to a missing level also leaves a fresh, consistent level", "[session][transition]") {
    Sandbox sb("portal_missing_first");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    s.health.health = 10.0f;

    CHECK(s.travel("level_that_is_gone", "x") == PortalResult::MainMenu);
    expectFreshFirstLevel(s);
}

TEST_CASE("a missing next_level falls back to the main menu, after recording the mission", "[session][transition]") {
    Sandbox sb("next_missing");
    sb.level(kFirst, "level name=first next_level=level_that_is_gone transition_type=level\n"
                     "spawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\nvehicle type=snowcat pos=-6,0,0\n");
    GameSession s{sb.config()};
    started(s);
    driveAround(s);
    LogCapture log;
    s.markComplete();
        CHECK(s.updateCompletion(kDt, true) == CompletionStep::MainMenu);
    CHECK(log.has(log::Level::Error, "level_that_is_gone"));
    CHECK(s.progress.isComplete(kFirst));              // finishing the mission still counts
    CHECK(sb.read().completedLevels == std::vector<std::string>{kFirst});
    CHECK(s.levelId() == kFirst);
    CHECK_FALSE(s.levelComplete);
    CHECK_FALSE(s.vehicles.driving());
    CHECK(near(s.player.position(), {0.0f, 0.0f, 10.0f}));
}

TEST_CASE("a level with no next_level returns to the main menu when completed", "[session][transition]") {
    Sandbox sb("next_none");
    sb.level(kFirst, "level name=first\nspawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\n");
    GameSession s{sb.config()};
    started(s);
    s.markComplete();
        CHECK(s.updateCompletion(kDt, true) == CompletionStep::MainMenu);
    expectFreshFirstLevel(s);
}

TEST_CASE("a briefing whose destination is gone ends in the main menu", "[session][briefing][transition]") {
    Sandbox sb("brief_dest_gone");
    sb.level(kFirst, "level name=first next_level=level_that_is_gone transition_type=level briefing=intro\n"
                     "spawn pos=0,0,10\nblock min=-60,-60 max=60,60 top=0\n");
    sb.briefing("intro", kBriefingText);
    GameSession s{sb.config()};
    started(s);
    s.markComplete();
        REQUIRE(s.updateCompletion(kDt, true) == CompletionStep::Briefing);
    CHECK(s.finishBriefing() == BriefingEnded::MainMenu);
    CHECK_FALSE(s.briefing.active());
    expectFreshFirstLevel(s);
}

TEST_CASE("a level that opens but is empty or garbage is refused, never half loaded", "[session][transition]") {
    Sandbox sb("unreadable");
    GameSession s{sb.config()};
    started(s);
    fs::create_directories(sb.root / "levels" / "a_directory.lvl");   // exists, but is not a readable level
    sb.level("empty", "");
    sb.level("garbage", "\x01\x02 not a level at all\nblock min=oops\nspawn\n");
    sb.level("no_geometry", "level name=x\nspawn pos=0,0,0\n");
    s.health.health = 44.0f;
    LogCapture log;
    for (const char* id : {"a_directory", "empty", "garbage", "no_geometry"}) {
        INFO(id);
        CHECK_FALSE(s.switchLevel(id));
        CHECK(s.levelId() == kFirst);
        CHECK(s.health.health == 44.0f);
        CHECK(s.takeEvents() == 0u);
        CHECK(s.world().blocks().size() == 1);         // still the first level's world
    }
    CHECK(log.has(log::Level::Error, "no geometry"));
    // The same goes for a portal into one of them.
    CHECK(s.travel("garbage", "") == PortalResult::MainMenu);
    expectFreshFirstLevel(s);
}

// ---------------------------------------------------------------------------
// Manual saves
// ---------------------------------------------------------------------------

TEST_CASE("Save Checkpoint writes the slot and says so, or says it could not", "[session][menu][save]") {
    {
        Sandbox sb("manual_ok");
        GameSession s{sb.config()};
        started(s);
        const MenuOutcome o = s.handleMenuAction(ui::MenuAction::SaveCheckpoint, false);
        CHECK(o.notice == "CHECKPOINT SAVED");
        CHECK(o.cursor == CursorAction::Keep);         // the pause menu stays open
        CHECK(sb.saved());
        CHECK(s.menuContext().canContinue);
    }
    {
        Sandbox sb("manual_fail");
        writeFile(sb.root / "blocker", "a file where the saves folder should be");
        SessionConfig cfg = sb.config();
        cfg.saveDir = (sb.root / "blocker" / "saves").string();
        GameSession s{cfg};
        started(s);
        LogCapture log;
        CHECK(s.handleMenuAction(ui::MenuAction::SaveCheckpoint, false).notice == "COULD NOT SAVE (SEE THE LOG)");
        CHECK_FALSE(s.reachCheckpoint({-10.0f, 0.0f, 0.0f}, 0.0f));          // a checkpoint still counts in the run
        CHECK(near(s.checkpoint.current().pos, {-10.0f, 0.0f, 0.0f}));
        CHECK(s.travel(kHub, "from_first") == PortalResult::Traveled);       // and a failed autosave never blocks play
        CHECK(log.warned());
    }
}

TEST_CASE("the menu context reflects saves and progress as they change", "[session][menu][save]") {
    Sandbox sb("context");
    GameSession s{sb.config()};
    started(s);
    CHECK_FALSE(s.menuContext().canContinue);
    CHECK_FALSE(s.menuContext().canSelectLevel);
    REQUIRE(s.writeSlot(1));
    CHECK(s.menuContext().canContinue);
    CHECK(s.menuContext().continueDetail == "LEVEL01_ESCAPE");
    s.progress.complete(kFirst);
    CHECK(s.menuContext(true).canSelectLevel);
    fs::remove(sb.slot());
    CHECK_FALSE(s.menuContext(true).canContinue);      // `fresh` looks at the disk again
}

// ---------------------------------------------------------------------------
// The module has no window, GPU, input or audio in it
// ---------------------------------------------------------------------------

TEST_CASE("SessionFlow stays headless", "[session][headless]") {
    // The test binary links no GLFW, GLAD or renderer (see CMakeLists.txt), so this module building and
    // running here proves its dependencies. This also guards the sources against someone adding one.
    const fs::path src = fs::path(CARNAGE_ASSET_DIR).parent_path() / "src" / "game";
    for (const char* file : {"SessionFlow.hpp", "SessionFlow.cpp"}) {
        INFO(file);
        const std::string text = readFile(src / file);
        REQUIRE_FALSE(text.empty());
        for (const char* banned : {"GLFW", "glfw", "glad", "<GL/", "renderer::", "audio::", "input::", "core/Renderer",
                                   "core/Audio", "core/Input.hpp"})
            CHECK(text.find(banned) == std::string::npos);
    }
}


// ---------------------------------------------------------------------------
// Hub gates: what a mission gate says when looked at
// ---------------------------------------------------------------------------

namespace {

// A hub with two mission gates, 17.5 m ahead of (0, 1.7, -10) when facing -Z: "level01_escape" and "other_mission".
constexpr const char* kGateHub =
    "level name=hub\n"
    "spawn pos=0,0,40 yaw=0\n"
    "block min=-60,-60 max=60,60 top=0\n"
    "trigger when=enter min=-3,-1,-30 max=3,4,-25 do=portal level=level01_escape\n"
    "trigger when=enter min=20,-1,-30 max=26,4,-25 do=portal level=other_mission spawn=gate\n"
    "trigger when=enter min=-3,-1,-1 max=3,4,1 do=checkpoint point=0,0,0\n";

SessionConfig gateConfig(const Sandbox& sb) {
    sb.level(kHub, kGateHub);
    SessionConfig c = sb.config();
    c.firstLevel = kHub;
    return c;
}

const glm::vec3 kEye{0.0f, 1.7f, -10.0f}, kEyeOther{23.0f, 1.7f, -10.0f}, kFacing{0.0f, 0.0f, -1.0f};

} // namespace

TEST_CASE("a mission gate in view is named in capitals, and cleared only when its level is in the progress list", "[session][gate]") {
    Sandbox sb("gate_view", false);
    GameSession s{gateConfig(sb)};
    started(s);

    const GameSession::GateView g = s.gateInView(kEye, kFacing);
    REQUIRE(g.valid);
    CHECK(g.text() == "LEVEL01_ESCAPE");
    CHECK_FALSE(g.cleared);
    const GameSession::GateView other = s.gateInView(kEyeOther, kFacing);
    REQUIRE(other.valid);
    CHECK(other.text() == "OTHER_MISSION");
    CHECK_FALSE(other.cleared);

    s.progress.complete(kFirst);                       // finishing a mission marks exactly its own gate
    CHECK(s.isCleared(kFirst));
    CHECK_FALSE(s.isCleared("other_mission"));
    CHECK(s.gateInView(kEye, kFacing).cleared);
    CHECK_FALSE(s.gateInView(kEyeOther, kFacing).cleared);
    s.progress.complete("other_mission");
    CHECK(s.gateInView(kEyeOther, kFacing).cleared);
}

TEST_CASE("a gate is only offered when it is close and in front of the player", "[session][gate]") {
    Sandbox sb("gate_geometry", false);
    GameSession s{gateConfig(sb)};
    started(s);
    CHECK(s.gateInView(kEye, kFacing).valid);
    CHECK_FALSE(s.gateInView(kEye, {0.0f, 0.0f, 1.0f}).valid);                     // looking away
    CHECK_FALSE(s.gateInView(kEye, {1.0f, 0.0f, 0.0f}).valid);                     // looking sideways
    CHECK_FALSE(s.gateInView({0.0f, 1.7f, 20.0f}, kFacing).valid);                 // 45 m off: too far
    CHECK(s.gateInView({0.0f, 1.7f, -8.0f}, kFacing).valid);                       // nearer is fine
    CHECK(s.gateInView(kEye, glm::normalize(glm::vec3(0.2f, 0.0f, -1.0f))).valid); // a little off to the side still counts
    CHECK_FALSE(s.gateInView(kEye, glm::normalize(glm::vec3(1.0f, 0.0f, -1.0f))).valid);   // 45 degrees off does not
    // Only mission gates (do=portal) are gates: the checkpoint volume at the origin is not.
    CHECK_FALSE(s.gateInView({0.0f, 1.7f, 10.0f}, {0.0f, 0.0f, -1.0f}).valid);
    // Bad input is "no gate", never a crash.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(s.gateInView({nan, 0.0f, 0.0f}, kFacing).valid);
    CHECK_FALSE(s.gateInView(kEye, {0.0f, 0.0f, 0.0f}).valid);
    CHECK_FALSE(s.gateInView(kEye, {nan, 0.0f, 0.0f}).valid);
}

TEST_CASE("with two gates in view the nearer one is named", "[session][gate]") {
    Sandbox sb("gate_nearest", false);
    sb.level(kHub, "level name=hub\nspawn pos=0,0,40\nblock min=-60,-60 max=60,60 top=0\n"
                   "trigger when=enter min=-3,-1,-30 max=3,4,-25 do=portal level=near_mission\n"
                   "trigger when=enter min=-3,-1,-40 max=3,4,-35 do=portal level=far_mission\n");   // the far one is listed last
    SessionConfig c = sb.config();
    c.firstLevel = kHub;
    GameSession s{c};
    started(s);
    const GameSession::GateView g = s.gateInView({0.0f, 1.7f, -20.0f}, kFacing);   // 7.5 m and 17.5 m ahead, both in the cone
    REQUIRE(g.valid);
    CHECK(g.text() == "NEAR_MISSION");
    CHECK(s.gateInView({0.0f, 1.7f, -34.0f}, {0.0f, 0.0f, 1.0f}).text() == "NEAR_MISSION");   // from beyond, looking back
}

TEST_CASE("a long level id fits the gate label without overflowing it", "[session][gate]") {
    Sandbox sb("gate_long", false);
    const std::string id(60, 'a');
    sb.level(kHub, std::string("level name=hub\nspawn pos=0,0,40\nblock min=-60,-60 max=60,60 top=0\n"
                               "trigger when=enter min=-3,-1,-30 max=3,4,-25 do=portal level=") + id + "\n");
    SessionConfig c = sb.config();
    c.firstLevel = kHub;
    GameSession s{c};
    started(s);
    const GameSession::GateView g = s.gateInView(kEye, kFacing);
    REQUIRE(g.valid);
    CHECK(g.length == g.label.size());                 // cut to the buffer
    CHECK(g.text() == std::string(g.label.size(), 'A'));
}

TEST_CASE("cleared gates come from the saved progress: nothing from a missing or damaged save, and New Game keeps them", "[session][gate][save]") {
    {   // a save that lists the mission
        Sandbox sb("gate_save_ok", false);
        sb.level(kHub, kGateHub);
        SaveData d;
        d.levelId = kHub;
        d.completedLevels = {kFirst};
        REQUIRE(writeSave(sb.slot().string(), d));
        SessionConfig c = sb.config();
        c.firstLevel = kHub;
        GameSession s{c};
        started(s);
        CHECK(s.gateInView(kEye, kFacing).cleared);
        CHECK_FALSE(s.gateInView(kEyeOther, kFacing).cleared);
    }
    {   // no save at all
        Sandbox sb("gate_save_none", false);
        GameSession s{gateConfig(sb)};
        started(s);
        CHECK_FALSE(s.gateInView(kEye, kFacing).cleared);
    }
    for (const std::string& body : {std::string{}, std::string("\x01\x02garbage\xff", 10), std::string("save version=1 level_id=kodiak_hub completed_levels="),
                                    std::string("save level_id=== completed_levels=level01_escape ;;;"),
                                    std::string("save version=99 level_id=kodiak_hub spawn_pos=0,0,0 spawn_yaw=0 health=1 armor=1 weapons=fists active_weapon=fists completed_levels=level01_escape")}) {
        Sandbox sb("gate_save_bad", false);
        sb.level(kHub, kGateHub);
        writeFile(sb.slot(), body);
        SessionConfig c = sb.config();
        c.firstLevel = kHub;
        GameSession s{c};
        started(s);
        LogCapture log;
        CHECK_FALSE(s.gateInView(kEye, kFacing).cleared);      // a damaged save shows nothing cleared
        CHECK_FALSE(s.isCleared(kFirst));
    }
    {   // New Game and Quit to Main Menu keep what was cleared
        Sandbox sb("gate_newgame", false);
        GameSession s{gateConfig(sb)};
        started(s);
        s.progress.complete(kFirst);
        (void)s.handleMenuAction(ui::MenuAction::Play, true);
        CHECK(s.gateInView(kEye, kFacing).cleared);
        (void)s.handleMenuAction(ui::MenuAction::MainMenu, false);
        CHECK(s.gateInView(kEye, kFacing).cleared);
        (void)s.handleMenuAction(ui::MenuAction::RestartLevel, false);
        CHECK(s.gateInView(kEye, kFacing).cleared);
    }
}

TEST_CASE("a mission finished in a session shows as cleared at once and after Continue", "[session][gate][save]") {
    Sandbox sb("gate_complete");
    sb.level(kHub, kGateHub);
    GameSession s{sb.config()};                        // the first level completes into the hub
    started(s);
    s.markComplete();
        REQUIRE(s.updateCompletion(kDt, true) == CompletionStep::NextLevel);
    REQUIRE(s.levelId() == kHub);
    CHECK(s.gateInView(kEye, kFacing).cleared);        // level01_escape was just finished

    GameSession again{sb.config()};
    started(again);
    REQUIRE(again.menuContext(true).canContinue);
    REQUIRE(again.handleMenuAction(ui::MenuAction::Continue, true).cursor == CursorAction::Capture);
    CHECK(again.levelId() == kHub);
    CHECK(again.gateInView(kEye, kFacing).cleared);
}
