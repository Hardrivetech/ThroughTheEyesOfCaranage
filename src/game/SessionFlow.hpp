#pragma once
#include "game/Briefing.hpp"
#include "core/DrawTypes.hpp"
#include "game/Combat.hpp"
#include "game/Enemy.hpp"
#include "game/Extraction.hpp"
#include "game/Interact.hpp"
#include "game/Level.hpp"
#include "game/Movement.hpp"
#include "game/PlayerHealth.hpp"
#include "game/Prompts.hpp"
#include "game/SaveSystem.hpp"
#include "game/Triggers.hpp"
#include "game/Vehicle.hpp"
#include "game/Weapons.hpp"
#include "ui/Menu.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace carnage {

// The running game session, with no window, GPU, input or audio in it: which level is loaded, the
// simulation systems that depend on it, the player's checkpoint, loadout and progress, the saves,
// the lore briefing between levels, and every decision about moving between them (menu actions,
// portals, level completion, loading a save). main.cpp drives it and does the presentation
// (uploading the world, camera, effects, sound); everything here can be unit-tested headless.
//
// Rules the flow keeps:
//  - A level switch or a save load is all-or-nothing. If the target cannot be read the game is left
//    exactly as it was; nothing is half loaded.
//  - Whenever the flow cannot continue (a missing level behind a portal or a `next_level`, an unusable
//    save behind Continue) it falls back to the main menu on a freshly reset first level, never to a
//    stale or half-built world.
//  - Anything that puts the player somewhere (a load, death, teleport, the sea hazard) leaves any
//    vehicle first, so the player is always on foot afterwards.
//  - A menu row that is not available (Continue with no usable save, Select Level before the hub is
//    unlocked) does nothing when chosen, whatever asks for it.
//  - Mission progress survives New Game; everything else about the run is reset.

struct SessionConfig {
    std::string assetDir;                         // contains levels/ and briefings/
    std::string saveDir{kSaveDir};                // where slot<N>.sav live
    std::string firstLevel{kFirstMissionId};      // what New Game starts
    int         autosaveSlot = 1;                 // checkpoints, portals and level ends write here; Continue reads it
};

// What changed for the presentation layer. Raised by the flow, collected with takeEvents().
enum SessionEvent : unsigned {
    kWorldReplaced      = 1u << 0,  // a different level's geometry is now loaded: upload it, rebuild props
    kRestarted          = 1u << 1,  // a fresh run of a level began (also after a level switch): reset camera, effects, HUD state
    kCheckpointReloaded = 1u << 2,  // the player went back to the checkpoint, keeping the level state
};

enum class CursorAction { Keep, Capture, Release };

// What the game must do after a menu action.
struct MenuOutcome {
    CursorAction cursor = CursorAction::Keep;
    bool         showMainMenu = false;   // open the main menu (a refusal or a failed load)
    bool         quit = false;
    std::string  notice;                 // a line for the pause menu, may be empty
};

enum class CompletionStep {
    Waiting,    // the level is complete, the pickup cutscene is still playing
    Briefing,   // a briefing started
    NextLevel,  // the next level was loaded
    MainMenu,   // back to the main menu on a fresh first level
};

enum class BriefingEnded {
    Resumed,    // a console preview: carry on playing
    NextLevel,  // the destination level was loaded
    MainMenu,
};

enum class PortalResult { Traveled, MainMenu };

class GameSession {
    // Declared first: the systems below hold references into loaded_.level.world, so it must exist
    // before them and is only ever assigned in place, never replaced.
    SessionConfig cfg_;
    LevelLoad     loaded_;

public:
    explicit GameSession(SessionConfig cfg);
    GameSession(const GameSession&) = delete;
    GameSession& operator=(const GameSession&) = delete;

    // Loads the first level and the saved progress. False (with the reason logged) if the first
    // level cannot be read. Raises kWorldReplaced | kRestarted.
    bool start();

    unsigned takeEvents() { const unsigned e = events_; events_ = 0; return e; }

    // ---- the loaded level and what runs in it ------------------------------------------------
    const LevelData&   level() const { return loaded_.level; }
    World&             world() { return loaded_.level.world; }   // mutable: doors open at runtime
    const std::string& levelId() const { return levelId_; }
    const SessionConfig& config() const { return cfg_; }

    Vehicles           vehicles;
    MovementController player;
    Combat             combat;
    Enemies            enemies;
    Interact           interact;
    TriggerSystem      triggers;
    PromptSystem       prompts;
    PlayerHealth       health;
    WeaponSet          weapons;
    std::size_t        current = 0;                 // the active weapon
    std::unique_ptr<Weapon> offhand;
    Progress           progress;                    // finished missions; survives New Game
    CheckpointTracker  checkpoint;
    BriefingPlayer     briefing;                    // the lore screen between levels; the simulation is frozen while it plays
    bool               deathHandled = false;
    bool               levelComplete = false;
    float              completeTimer = 0.0f;        // seconds since the level was completed
    ExtractionPlayer   extraction;                  // the helicopter pickup that plays between completing a level and the briefing
    float              viewYaw = 0.0f;              // which way the player faces (the camera yaw), set by the loop; the helicopter lands ahead of it

    // ---- going places ---------------------------------------------------------------------------
    // Loads level `id` fresh at its named spawn (its default if empty or unknown). False, with
    // everything left untouched, if it cannot be read.
    bool switchLevel(const std::string& id, const std::string& spawnName = {});
    // Restarts the running level: doors, enemies, pickups, vehicles, loadout and checkpoint reset.
    void restartLevel();
    // The first level fresh: the state under the main menu, and what New Game starts. Progress is kept.
    void resetToFirstLevel();
    // Back to the last checkpoint, keeping the level as it is (doors open, sectors cleared). Full health, on foot.
    void reloadCheckpoint();
    // Leaves any vehicle at once and puts the player on foot at `feet`. `sendVehicleHome` also parks the
    // vehicle back at its spawn (the sea). Returns the heading of the vehicle that was left (0 if on
    // foot): the camera's yaw is relative to the vehicle while driving, so it adds this.
    float teleport(const glm::vec3& feet, bool sendVehicleHome = false);
    // Puts the player on foot at the last checkpoint (the Respawn key, the `respawn` command, the sea
    // hazard). `sendVehicleHome` also parks a vehicle that was being driven back at its spawn.
    // Returns the heading of the vehicle that was left, as teleport() does.
    float returnToCheckpoint(bool sendVehicleHome = false);
    // Leaves any vehicle where it is, with no other change. Same return value as teleport().
    float leaveVehicle(bool sendVehicleHome = false);

    // ---- saves ----------------------------------------------------------------------------------
    // Writes slot `slot` from the live game. The player is saved as the checkpoint, on foot, whatever
    // they are doing (vehicle state is never saved).
    bool writeSlot(int slot);
    // Loads slot `slot` over the running game. "" on success, otherwise why not. On failure the game
    // is untouched.
    std::string loadSlot(int slot);
    // A checkpoint was reached: remember it and autosave. Returns whether the save was written.
    bool reachCheckpoint(const glm::vec3& point, float yaw);
    // What the menus show: whether Continue works, what it would load, whether the hub is unlocked.
    // Read from disk only when something may have changed (or `fresh`).
    const ui::MenuContext& menuContext(bool fresh = false);

    // Which sector the HUD's "CLEAR THE SECTOR n/total" should count: the unfinished sector the player is fighting
    // in (its nearest living guard is within kEngageRadius), otherwise the first unfinished one in file order (the
    // level's objective). -1 when every sector is cleared. Clearing a sector the player is fighting in moves the
    // count; the objective is shown when the player is not near any guard.
    static constexpr float kMinObjectiveRadius = 20.0f;  // the smallest area that counts as "inside" an objective sector
    static constexpr float kEngageRadius = 70.0f;   // just past the 65 m a guard sleeps at
    int hudSector() const;

    // ---- the objective marker and the hub gates (read-only views of the state; nothing here changes it) ---

    // Where the level's current objective is: the first unfinished sector, which is the same one the sector
    // counter falls back to (and, on the island, the radar crew first, then the relay compound once the radar
    // crew is down). `pos` is the centre of that sector's living guards (all of them if none are left alive), and
    // `radius` is how far from it a player counts as being inside the sector. Not valid when no sector is unfinished.
    // Rebuilt from the live state each call, so a load or a restart resets it with the level. No allocation.
    struct ObjectiveTarget {
        bool      valid = false;
        int       sector = -1;
        glm::vec3 pos{0.0f};
        float     radius = 0.0f;
    };
    ObjectiveTarget objective() const;

    // Whether the mission with this level id is in the progress list (so a hub gate can say CLEARED). It comes
    // from the saved progress: a missing or damaged save means nothing is cleared, and New Game keeps it.
    bool isCleared(std::string_view levelId) const { return progress.isComplete(levelId); }

    // The mission gate (a `do=portal` volume) the player is looking at, if any: within kGateReach of the eye and
    // inside a cone of kGateCone around `forward`. The nearest wins. `label` is the target level id in upper
    // case, in a fixed buffer so a HUD can show it every frame without allocating.
    static constexpr float kGateReach = 20.0f;
    static constexpr float kGateCone  = 0.9272952f;   // cos(22 degrees)
    struct GateView {
        bool                  valid = false;
        bool                  cleared = false;
        std::array<char, 40>  label{};
        std::size_t           length = 0;
        std::string_view text() const { return {label.data(), length}; }
    };
    GateView gateInView(const glm::vec3& eye, const glm::vec3& forward) const;

    // The mission gates of the loaded level (its `do=portal` volumes, in file order) and which of them are
    // finished: gate `i` is cleared when the level it leads to is in the progress list (a missing or damaged
    // save means none are; New Game keeps it). Out of range is false. Read-only views, no allocation.
    std::size_t gateCount() const;
    bool        gateCleared(std::size_t i) const;
    // The finished gates as boxes (each portal volume grown by kGateFrameMargin so it covers the glowing frame
    // around it), for the renderer to tint. At most kMaxClearedGates; the rest are left out.
    static constexpr float kGateFrameMargin = 1.5f;
    ClearedGates clearedGates() const;

    // ---- menu actions ---------------------------------------------------------------------------
    // Carries out what the menu asked for. `fromMainMenu`: the action came from the main menu (so
    // Play means New Game, not Resume). Rows that are not available do nothing.
    MenuOutcome handleMenuAction(ui::MenuAction action, bool fromMainMenu);

    // ---- portals, level completion and briefings ---------------------------------------------
    // A mission gate: leave for level `target` at `spawn`. Autosaves on arrival. If the level cannot be
    // loaded, falls back to the main menu.
    PortalResult travel(const std::string& target, const std::string& spawn);
    // The name of the spawn that marks a level's helicopter pickup point (see updateCompletion).
    static constexpr const char* kPickupSpawn = "pickup";
    // A level whose helicopter cannot come to the player (an indoor level) names a route out instead: spawns
    // `rescue_0`, `rescue_1`, ... (up to kExtractionPathPoints) run from the way in to the room where the mission ends.
    // Then Vance walks in along it, grabs the player and pulls them out, and the helicopter waits at the `pickup` spawn.
    static constexpr const char* kRescueSpawnPrefix = "rescue_";

    // The level was completed (the trigger, or the `win` command). The pickup cutscene starts on the next
    // updateCompletion().
    void markComplete();
    // Advance the completion by `dt` while levelComplete. The first call records the mission as finished,
    // autosaves (so quitting during the cutscene or the briefing loses nothing), leaves any vehicle and starts the
    // helicopter pickup (see Extraction.hpp); it returns Waiting while that plays. `skip` ends it at once. When it is
    // over: plays the briefing, loads `next_level`, or returns to the main menu.
    CompletionStep updateCompletion(float dt, bool skip = false);
    // Starts briefing `id`. False, changing nothing, if it cannot be read or has no beats.
    bool startBriefing(const std::string& id);
    // A console preview: the same, and carry on playing afterwards.
    bool previewBriefing(const std::string& id);
    // The briefing ended (finished or skipped): moves on to the destination.
    BriefingEnded finishBriefing();

private:
    void rebuild();
    void raise(unsigned e) { events_ |= e; }
    void fallBackToMenu();

    std::string     levelId_;
    SpawnPoint      arrival_;           // where the running level was entered
    LevelTransition afterBriefing_;     // where to go once the briefing ends
    bool            briefingResume_ = false;
    bool            extractionStarted_ = false;
    ui::MenuContext menuInfo_;
    bool            menuInfoStale_ = true;
    unsigned        events_ = 0;
};

} // namespace carnage
