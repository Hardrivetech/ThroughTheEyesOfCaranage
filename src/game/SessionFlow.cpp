#include "game/SessionFlow.hpp"

#include "core/Log.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <utility>

namespace carnage {

namespace {

// A level that opened but has no geometry (an empty or garbage file) would drop the player into the
// void, so it counts as unreadable.
bool usable(const LevelLoad& l, const std::string& path) {
    if (!l.opened) return false;
    if (l.level.world.blocks().empty()) {
        log::error("level '{}' has no geometry; refusing to load it", path);
        return false;
    }
    return true;
}

} // namespace

GameSession::GameSession(SessionConfig cfg)
    : cfg_(std::move(cfg)),
      player(loaded_.level.world),
      combat(loaded_.level.world),
      levelId_(cfg_.firstLevel) {}

bool GameSession::start() {
    const std::string path = levelPath(cfg_.assetDir, cfg_.firstLevel);
    LevelLoad first = loadLevelFile(path);
    for (const LevelIssue& i : first.issues) log::warn("{}", rec::describe(i, path));
    if (!usable(first, path)) return false;
    loaded_  = std::move(first);
    levelId_ = cfg_.firstLevel;
    arrival_ = loaded_.level.spawnPoint();

    progress.set({});
    if (const std::string p = slotPath(cfg_.autosaveSlot, cfg_.saveDir); saveExists(p))
        if (const auto d = readSave(p)) progress.set(d->completedLevels);

    rebuild();
    raise(kWorldReplaced | kRestarted);
    return true;
}

// Everything that belongs to a fresh run of the loaded level. The presentation layer resets its own
// state (camera, effects) when it sees kRestarted.
void GameSession::rebuild() {
    const LevelData& lv = loaded_.level;
    world().resetDoors();
    installTriggers(lv, triggers);   // also re-arms every trigger
    prompts.clear();
    health.reset();
    checkpoint.arrive(arrival_);
    deathHandled = levelComplete = false;
    completeTimer = 0.0f;
    extraction.stop();
    extractionStarted_ = false;
    combat.clear();
    spawnTargets(lv, combat);
    enemies.clear();
    spawnEnemies(lv, enemies, combat);
    interact = Interact{};
    spawnPickups(lv, interact);
    vehicles.reset(lv.vehicles);     // everything parked, the player on foot
    player.respawn(arrival_.pos);
    weapons = {makeFists(), makePistol(), makeSmg(), makeShotgun(), makeRocketLauncher()};
    current = 0;
    weapons[current]->equip();
    offhand.reset();
}

void GameSession::restartLevel() {
    rebuild();
    raise(kRestarted);
}

bool GameSession::switchLevel(const std::string& id, const std::string& spawnName) {
    const std::string path = levelPath(cfg_.assetDir, id);
    LevelLoad next = loadLevelFile(path);
    for (const LevelIssue& i : next.issues) log::warn("{}", rec::describe(i, path));
    if (!usable(next, path)) return false;

    loaded_  = std::move(next);   // assigned in place: the systems' references to the world stay valid
    levelId_ = id;
    if (!spawnName.empty() && !loaded_.level.hasSpawn(spawnName))
        log::warn("level '{}' has no spawn '{}'; using its default spawn", id, spawnName);
    arrival_ = loaded_.level.spawnPoint(spawnName);
    rebuild();
    raise(kWorldReplaced | kRestarted);
    return true;
}

void GameSession::resetToFirstLevel() {
    if (levelId_ != cfg_.firstLevel && switchLevel(cfg_.firstLevel)) return;
    arrival_ = loaded_.level.spawnPoint();
    restartLevel();
}

void GameSession::fallBackToMenu() { resetToFirstLevel(); }

float GameSession::leaveVehicle(bool sendVehicleHome) {
    float yaw = 0.0f;
    if (const Vehicle* v = vehicles.driven()) yaw = v->yaw();
    vehicles.forceExit(sendVehicleHome);
    return yaw;
}

float GameSession::teleport(const glm::vec3& feet, bool sendVehicleHome) {
    const float yaw = leaveVehicle(sendVehicleHome);
    player.respawn(feet);
    return yaw;
}

float GameSession::returnToCheckpoint(bool sendVehicleHome) {
    return teleport(checkpoint.current().pos, sendVehicleHome);
}

void GameSession::reloadCheckpoint() {
    leaveVehicle(false);
    health.reset();
    player.respawn(checkpoint.current().pos);
    raise(kCheckpointReloaded);
}

// ---- saves -----------------------------------------------------------------------------------

bool GameSession::writeSlot(int slot) {
    menuInfoStale_ = true;
    const std::string path = slotPath(slot, cfg_.saveDir);
    if (path.empty()) return false;
    return writeSave(path, captureSave(levelId_, checkpoint.current(), health, weapons, current, offhand.get(), progress));
}

std::string GameSession::loadSlot(int slot) {
    const std::string path = slotPath(slot, cfg_.saveDir);
    if (path.empty()) return std::format("slot must be 1-{}", kSaveSlots);
    if (!saveExists(path)) return std::format("no save in slot {}", slot);
    const auto d = readSave(path);
    if (!d) return std::format("slot {} is damaged (see the log)", slot);
    // Nothing has changed yet. switchLevel is all-or-nothing, so a save naming a level that is gone
    // is refused here with the running game intact.
    if (!switchLevel(d->levelId)) return std::format("cannot load level '{}' from slot {}", d->levelId, slot);

    for (const std::string& id : d->completedLevels) progress.complete(id);
    menuInfoStale_ = true;
    const SpawnPoint sp = saveSpawn(*d);
    checkpoint.reached(sp.pos, sp.yaw);
    player.respawn(sp.pos);
    applyLoadout(*d, health, weapons, current, offhand);
    return {};
}

bool GameSession::reachCheckpoint(const glm::vec3& point, float yaw) {
    checkpoint.reached(point, yaw);
    return writeSlot(cfg_.autosaveSlot);
}

const ui::MenuContext& GameSession::menuContext(bool fresh) {
    if (!fresh && !menuInfoStale_) return menuInfo_;
    menuInfoStale_ = false;
    menuInfo_ = {};
    if (const std::string p = slotPath(cfg_.autosaveSlot, cfg_.saveDir); saveExists(p))
        if (const auto d = readSave(p)) {
            menuInfo_.canContinue = true;
            menuInfo_.continueDetail = describeSave(*d);
        }
    menuInfo_.canSelectLevel = progress.hubUnlocked();
    return menuInfo_;
}

int GameSession::hudSector() const {
    const int first = triggers.activeSector();
    if (first < 0) return -1;                       // nothing unfinished
    int   best = -1;
    float bestDist = kEngageRadius;
    const glm::vec3 at = player.position();
    const auto targets = combat.targets();
    for (const Enemy& e : enemies.enemies()) {
        if (e.sector < 0 || e.target >= targets.size() || !targets[e.target].alive()) continue;
        if (!triggers.sectorPending(e.sector)) continue;
        const float d = glm::length(targets[e.target].center - at);
        if (d < bestDist) { bestDist = d; best = e.sector; }
    }
    return best >= 0 ? best : first;
}

GameSession::ObjectiveTarget GameSession::objective() const {
    ObjectiveTarget t;
    t.sector = triggers.activeSector();
    if (t.sector < 0) return t;
    const auto targets = combat.targets();
    // The centre of the living guards; if every one is down (the trigger has not fired yet) the centre of them all.
    for (const bool aliveOnly : {true, false}) {
        glm::vec3 sum{0.0f};
        int n = 0;
        for (const Enemy& e : enemies.enemies()) {
            if (e.sector != t.sector || e.target >= targets.size()) continue;
            if (aliveOnly && !targets[e.target].alive()) continue;
            sum += targets[e.target].center;
            ++n;
        }
        if (n == 0) continue;
        t.pos = sum / static_cast<float>(n);
        float far = 0.0f;
        for (const Enemy& e : enemies.enemies()) {
            if (e.sector != t.sector || e.target >= targets.size()) continue;
            if (aliveOnly && !targets[e.target].alive()) continue;
            far = std::max(far, glm::length(glm::vec2(targets[e.target].center.x - t.pos.x, targets[e.target].center.z - t.pos.z)));
        }
        t.radius = std::max(kMinObjectiveRadius, far + 8.0f);
        t.valid = true;
        return t;
    }
    t.sector = -1;                                  // a sector with no enemies has nothing to point at
    return t;
}

GameSession::GateView GameSession::gateInView(const glm::vec3& eye, const glm::vec3& forward) const {
    GateView g;
    const float flen = glm::length(forward);
    if (!std::isfinite(flen) || flen < 1e-4f || !std::isfinite(eye.x + eye.y + eye.z)) return g;
    const glm::vec3 dir = forward / flen;
    float best = kGateReach;
    const TriggerVolume* pick = nullptr;
    for (const TriggerVolume& t : triggers.volumes()) {
        if (t.action != TriggerAction::Portal) continue;
        const glm::vec3 to = (t.min + t.max) * 0.5f - eye;
        const float d = glm::length(to);
        if (d > best || d < 1e-3f) continue;
        if (glm::dot(dir, to / d) < kGateCone) continue;
        best = d;
        pick = &t;
    }
    if (!pick) return g;
    g.valid = true;
    g.cleared = isCleared(pick->target);
    const std::size_t n = std::min(pick->target.size(), g.label.size());
    for (std::size_t i = 0; i < n; ++i) g.label[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(pick->target[i])));
    g.length = n;
    return g;
}

std::size_t GameSession::gateCount() const {
    std::size_t n = 0;
    for (const TriggerVolume& t : triggers.volumes()) n += t.action == TriggerAction::Portal;
    return n;
}

bool GameSession::gateCleared(std::size_t i) const {
    std::size_t k = 0;
    for (const TriggerVolume& t : triggers.volumes()) {
        if (t.action != TriggerAction::Portal) continue;
        if (k++ == i) return isCleared(t.target);
    }
    return false;
}

ClearedGates GameSession::clearedGates() const {
    ClearedGates g;
    if (progress.ids().empty()) return g;   // the common case: nothing finished, nothing to look at
    const glm::vec3 grow{kGateFrameMargin, 1.0f, kGateFrameMargin};
    for (const TriggerVolume& t : triggers.volumes()) {
        if (t.action != TriggerAction::Portal || !isCleared(t.target)) continue;
        if (g.count >= kMaxClearedGates) break;
        g.min[g.count] = t.min - grow;
        g.max[g.count] = t.max + grow + glm::vec3(0.0f, 2.0f, 0.0f);   // frames stand above the volume
        ++g.count;
    }
    return g;
}

// ---- menu actions ------------------------------------------------------------------------------

MenuOutcome GameSession::handleMenuAction(ui::MenuAction action, bool fromMainMenu) {
    using ui::MenuAction;
    MenuOutcome out;
    switch (action) {
        case MenuAction::None:
            break;

        case MenuAction::Play:
            // From the main menu this is New Game: a fresh first level (progress is kept). From the
            // pause menu it is Resume.
            if (fromMainMenu) resetToFirstLevel();
            out.cursor = CursorAction::Capture;
            break;

        case MenuAction::Pause:
            out.cursor = CursorAction::Release;
            break;

        case MenuAction::Quit:
            out.quit = true;
            break;

        case MenuAction::MainMenu:
            out.cursor = CursorAction::Release;
            resetToFirstLevel();
            break;

        case MenuAction::Continue:
            if (!menuContext(true).canContinue) {   // nothing usable to continue: the row is dimmed, so this is a no-op
                out.showMainMenu = true;
                out.cursor = CursorAction::Release;
                break;
            }
            if (const std::string err = loadSlot(cfg_.autosaveSlot); err.empty()) {
                out.cursor = CursorAction::Capture;
            } else {
                log::warn("Continue failed: {}", err);
                fallBackToMenu();
                out.showMainMenu = true;
                out.cursor = CursorAction::Release;
            }
            break;

        case MenuAction::SelectLevel:
            if (!progress.hubUnlocked()) {          // locked until the first mission is done
                out.showMainMenu = true;
                out.cursor = CursorAction::Release;
                break;
            }
            if (switchLevel(std::string(kHubLevelId))) {
                out.cursor = CursorAction::Capture;
            } else {
                log::warn("Select Level failed: cannot load '{}'", kHubLevelId);
                fallBackToMenu();
                out.showMainMenu = true;
                out.cursor = CursorAction::Release;
            }
            break;

        case MenuAction::LoadCheckpoint: {
            // The saved checkpoint. With no save at all, this run's own checkpoint (the arrival point
            // or the last one reached) is what "last checkpoint" means. A save that exists but cannot
            // be used sends the game back to the main menu.
            if (!saveExists(slotPath(cfg_.autosaveSlot, cfg_.saveDir))) {
                log::info("No save yet; reloading this run's checkpoint");
                reloadCheckpoint();
                out.cursor = CursorAction::Capture;
                break;
            }
            if (const std::string err = loadSlot(cfg_.autosaveSlot); err.empty()) {
                out.cursor = CursorAction::Capture;
            } else {
                log::warn("Load Last Checkpoint failed: {}", err);
                fallBackToMenu();
                out.showMainMenu = true;
                out.cursor = CursorAction::Release;
            }
            break;
        }

        case MenuAction::SaveCheckpoint:
            out.notice = writeSlot(cfg_.autosaveSlot) ? "CHECKPOINT SAVED" : "COULD NOT SAVE (SEE THE LOG)";
            break;

        case MenuAction::RestartLevel:
            restartLevel();
            out.cursor = CursorAction::Capture;
            break;
    }
    return out;
}

// ---- portals, completion, briefings ----------------------------------------------------------------

PortalResult GameSession::travel(const std::string& target, const std::string& spawn) {
    if (switchLevel(target, spawn)) {
        (void)writeSlot(cfg_.autosaveSlot);   // entering a level is a save point
        return PortalResult::Traveled;
    }
    log::error("portal to '{}' failed; the level could not be loaded. Returning to the menu", target);
    fallBackToMenu();
    return PortalResult::MainMenu;
}

void GameSession::markComplete() {
    if (!levelComplete) completeTimer = 0.0f;
    levelComplete = true;
}

CompletionStep GameSession::updateCompletion(float dt, bool skip) {
    if (!levelComplete) return CompletionStep::Waiting;
    completeTimer += dt;

    if (!extractionStarted_) {
        extractionStarted_ = true;
        // Record the mission as finished before anything else can go wrong. Until the next level is
        // entered (below, or after its briefing) the save still points at this level's last checkpoint,
        // so quitting during the cutscene or a briefing loses nothing.
        progress.complete(levelId_);
        (void)writeSlot(cfg_.autosaveSlot);

        (void)leaveVehicle(false);   // the helicopter picks up a player on foot
        ExtractionSetup setup;
        setup.playerFeet = player.position();
        setup.eyeHeight  = player.eyePosition(1.0f).y - player.position().y;
        setup.yaw        = viewYaw;
        // A level can name the spot: `spawn name=pickup pos=... yaw=...` is where the scene plays out (the player
        // stands there, facing the way the spawn faces, and the helicopter lands ahead of them), so the helicopter
        // comes down on open ground whatever the level looks like where the player finished it. The world is
        // frozen while it plays, so nothing is seen to move. Without it the scene plays where the player stands.
        if (level().hasSpawn(kPickupSpawn)) {
            const SpawnPoint sp = level().spawnPoint(kPickupSpawn);
            setup.playerFeet = sp.pos;
            setup.yaw        = sp.yaw;
        }
        // The rescue variant: Vance comes in along the level's route, `rescue_0` first. The stage above (the `pickup`
        // spawn) is then the yard where the helicopter waits, and the room is where the player stands now.
        if (level().hasSpawn(std::string(kRescueSpawnPrefix) + "0") && level().hasSpawn(kPickupSpawn)) {
            setup.rescue   = true;
            setup.roomFeet = player.position();
            setup.roomYaw  = viewYaw;
            for (int i = 0; i < kExtractionPathPoints; ++i) {
                const std::string name = std::string(kRescueSpawnPrefix) + std::to_string(i);
                if (!level().hasSpawn(name)) break;
                setup.path[setup.pathCount++] = level().spawnPoint(name).pos;
            }
        }
        const glm::vec3 landing = setup.playerFeet - glm::vec3(std::sin(setup.yaw), 0.0f, std::cos(setup.yaw)) * kExtractionLandDistance;
        const auto ground = world().ground({landing.x, landing.z}, setup.playerFeet.y + 2.0f);
        setup.landingY = ground ? ground->height : setup.playerFeet.y;
        extraction.start(setup);
    }
    if (extraction.active()) {
        (void)extraction.update(dt, skip);
        if (extraction.active()) return CompletionStep::Waiting;
    }

    const LevelTransition next = completionTransition(level());

    if (!next.briefing.empty()) {
        afterBriefing_ = next;
        briefingResume_ = false;
        if (startBriefing(next.briefing)) return CompletionStep::Briefing;
        log::warn("briefing '{}' could not be played; continuing without it", next.briefing);
    }
    if (next.type == TransitionType::Level) {
        if (switchLevel(next.next, next.spawn)) {
            (void)writeSlot(cfg_.autosaveSlot);
            return CompletionStep::NextLevel;
        }
        log::error("cannot load next level '{}'; returning to the menu", next.next);
    }
    fallBackToMenu();
    return CompletionStep::MainMenu;
}

bool GameSession::startBriefing(const std::string& id) {
    const std::string path = briefingPath(cfg_.assetDir, id);
    BriefingLoad b = loadBriefingFile(path);
    for (const rec::Issue& i : b.issues) log::warn("{}:{}: {}", path, i.line, i.message);
    if (!b.opened || b.data.beats.empty()) return false;
    for (const rec::Issue& i : checkBriefingImages(b.data, cfg_.assetDir))
        log::warn("{}:{}: {}", path, i.line, i.message);
    briefing.start(std::move(b.data));
    return true;
}

bool GameSession::previewBriefing(const std::string& id) {
    afterBriefing_ = {};
    briefingResume_ = true;
    if (startBriefing(id)) return true;
    briefingResume_ = false;
    return false;
}

BriefingEnded GameSession::finishBriefing() {
    briefing.reset();
    if (briefingResume_) {
        briefingResume_ = false;
        return BriefingEnded::Resumed;
    }
    if (afterBriefing_.type == TransitionType::Level) {
        if (switchLevel(afterBriefing_.next, afterBriefing_.spawn)) {
            (void)writeSlot(cfg_.autosaveSlot);
            return BriefingEnded::NextLevel;
        }
        log::error("cannot load next level '{}'; returning to the menu", afterBriefing_.next);
    }
    fallBackToMenu();
    return BriefingEnded::MainMenu;
}

} // namespace carnage
