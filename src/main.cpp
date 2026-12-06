#include "core/GameLoop.hpp"
#include "core/Audio.hpp"
#include "core/AudioMix.hpp"
#include "core/GameplaySettings.hpp"
#include "core/HudSettings.hpp"
#include "core/VideoSettings.hpp"
#include "core/Voice.hpp"
#include "core/Spatial.hpp"
#include "core/Input.hpp"
#include "core/InputMap.hpp"
#include "core/Log.hpp"
#include "core/Memory.hpp"
#include "core/Random.hpp"
#include "core/Renderer.hpp"
#include "core/Subsystems.hpp"
#include "game/Briefing.hpp"
#include "game/Camera.hpp"
#include "game/CameraFeel.hpp"
#include "game/Combat.hpp"
#include "game/Blind.hpp"
#include "game/Effects.hpp"
#include "game/Extraction.hpp"
#include "game/Enemy.hpp"
#include "game/Footsteps.hpp"
#include "game/Hud.hpp"
#include "game/HudState.hpp"
#include "game/Interact.hpp"
#include "game/Level.hpp"
#include "game/LevelGraph.hpp"
#include "game/Lights.hpp"
#include "game/Movement.hpp"
#include "game/PlayerHealth.hpp"
#include "game/SaveSystem.hpp"
#include "game/SessionFlow.hpp"
#include "game/Triggers.hpp"
#include "game/Vehicle.hpp"
#include "game/Trauma.hpp"
#include "game/Viewmodel.hpp"
#include "game/Weapons.hpp"
#include "ui/Menu.hpp"
#include "ui/Subtitles.hpp"
#include "ui/Text.hpp"
#include "game/World.hpp"
#include "gfx/Humanoid.hpp"
#include "dev/Console.hpp"
#include "dev/DevState.hpp"
#include "dev/DevUi.hpp"

#include <GLFW/glfw3.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

static_assert(carnage::key::Space == GLFW_KEY_SPACE && carnage::key::Escape == GLFW_KEY_ESCAPE &&
              carnage::key::LeftShift == GLFW_KEY_LEFT_SHIFT &&
              carnage::key::LeftControl == GLFW_KEY_LEFT_CONTROL &&
              carnage::key::LeftAlt == GLFW_KEY_LEFT_ALT && carnage::key::F1 == GLFW_KEY_F1 &&
              carnage::key::F12 == GLFW_KEY_F12 && carnage::key::Last == GLFW_KEY_MENU &&
              carnage::key::Delete == GLFW_KEY_DELETE && carnage::key::PageUp == GLFW_KEY_PAGE_UP &&
              carnage::key::PageDown == GLFW_KEY_PAGE_DOWN && carnage::key::Home == GLFW_KEY_HOME &&
              carnage::key::End == GLFW_KEY_END && carnage::key::Tab == GLFW_KEY_TAB &&
              carnage::key::MouseLeft == carnage::key::MouseBase + GLFW_MOUSE_BUTTON_LEFT &&
              carnage::key::MouseRight == carnage::key::MouseBase + GLFW_MOUSE_BUTTON_RIGHT &&
              carnage::key::MouseMiddle == carnage::key::MouseBase + GLFW_MOUSE_BUTTON_MIDDLE &&
              carnage::key::MouseLast == carnage::key::MouseBase + GLFW_MOUSE_BUTTON_LAST,
              "InputMap key constants must match GLFW");

using namespace carnage;

// Init order top -> bottom, shutdown bottom -> top.
// Memory first (everything allocates), log second (everything reports),
// renderer before input because input hooks the renderer's window.
constexpr std::array<Subsystem, 5> kSubsystems{{
    {"memory",   mem::init,      mem::shutdown},
    {"log",      log::init,      log::shutdown},
    {"renderer", renderer::init, renderer::shutdown},
    {"input",    input::init,    input::shutdown},
    {"audio",    audio::init,    audio::shutdown},
}};

namespace {

constexpr const char* kFirstLevel = "level01_escape";

// Runs a function when the scope ends (every return path of the render callback paces the frame).
template <class F> struct OnExit {
    F f;
    ~OnExit() { f(); }
};
template <class F> OnExit(F) -> OnExit<F>;

audio::Sfx fireSound(const char* name) {
    const std::string_view n{name};
    if (n == "Fists")   return audio::Sfx::Punch;
    if (n == "SMG")     return audio::Sfx::Smg;
    if (n == "Shotgun") return audio::Sfx::Shotgun;
    if (n == "Rocket Launcher") return audio::Sfx::Rocket;
    return audio::Sfx::Pistol;
}

} // namespace

int main() {
    // The settings are read first so the window is created the way the player left it (display mode, resolution,
    // V-Sync, quality), not created one way and switched. A missing or damaged file just gives the defaults.
    ui::Settings startupSettings;
    ui::loadSettings(startupSettings, "carnage_settings.ini");
    renderer::setInitialVideo(startupSettings.video);

    SubsystemManager subsystems{kSubsystems};
    if (!subsystems.initAll()) return EXIT_FAILURE;

    // The session: which level is loaded, the systems that run in it, saves, progress, briefings and
    // every decision about moving between levels (src/game/SessionFlow). main.cpp keeps the window,
    // input, rendering and audio, and reacts to what the session reports (applySession below).
    GameSession session{SessionConfig{CARNAGE_ASSET_DIR}};
    if (!session.start()) return EXIT_FAILURE;
    // Check the whole level network once (portals, next_level, briefings, spawn names) so a
    // broken link is reported at startup rather than when a player walks into a gate.
    for (const std::string& p : checkLevelGraph(CARNAGE_ASSET_DIR, kFirstLevel).problems)
        log::warn("level network: {}", p);

    // The session's parts under their short names. The world is assigned in place on a level switch, so
    // these references stay valid for the whole run.
    const LevelData&          level = session.level();
    World&                    world = session.world();
    Vehicles&                 vehicles = session.vehicles;   // drivable vehicles of the level, and who is in one
    MovementController&       player = session.player;
    Combat&                   combat = session.combat;
    Enemies&                  enemies = session.enemies;
    Interact&                 interact = session.interact;
    TriggerSystem&            triggers = session.triggers;
    PromptSystem&             prompts = session.prompts;     // tutorial hints shown by `prompt` triggers
    PlayerHealth&             health = session.health;
    WeaponSet&                weapons = session.weapons;
    std::size_t&              current = session.current;
    std::unique_ptr<Weapon>&  offhand = session.offhand;     // optional left-hand weapon (dual wield)
    Progress&                 progress = session.progress;
    CheckpointTracker&        checkpoint = session.checkpoint;
    BriefingPlayer&           briefing = session.briefing;   // lore screen between levels; the sim is frozen while active
    bool&                     deathHandled = session.deathHandled;
    bool&                     levelComplete = session.levelComplete;
    const std::string&        currentLevelId = session.levelId();

    // Props: render-only meshes sitting on the collision-only pillar blocks.
    const auto buildProps = [&] {
        renderer::clearProps();
        renderer::clearModels();
        // Realistic models placed by the level's `prop` records. A model's front is +Z; yaw turns it the way a
        // spawn's yaw turns the player, so yaw 0 faces -Z.
        for (const PropSpawn& p : level.props) {
            const int id = renderer::loadModel(p.model.c_str());
            if (id < 0) continue;
            glm::mat4 xf = glm::translate(glm::mat4(1.0f), p.pos);
            xf = glm::rotate(xf, p.yaw + glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
            xf = glm::scale(xf, glm::vec3(p.scale));
            renderer::addModel(id, xf, p.snow);
        }
        const int pillar = renderer::loadMesh("meshes/pillar.obj");
        if (pillar < 0) return;
        for (const Block& b : world.blocks()) {
            if (b.visible || b.door >= 0 || b.decor) continue;
            const glm::vec3 c{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.y + b.max.y) * 0.5f};
            renderer::addProp(pillar, glm::translate(glm::mat4(1.0f), c),
                              glm::vec3(0.5f), Material::Concrete);
        }
    };

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastReport = Clock::now();
    std::uint64_t     lastTicks = 0, lastFrames = 0, ticks = 0, frames = 0;

    ui::Menu menu;
    menu.settings() = startupSettings;
    {   // What this machine can do decides which choices the settings screen offers.
        const renderer::Capabilities& caps = renderer::capabilities();
        ui::OptionsContext oc;
        oc.maxSamples     = caps.maxSamples;
        oc.maxTextureSize = caps.maxTextureSize;
        oc.maxAnisotropy  = caps.maxAnisotropy;
        oc.resolutions    = buildResolutionList(caps.modes, caps.monitorW, caps.monitorH);
        menu.setOptionsContext(std::move(oc));
    }
    input::setCursorCaptured(false);  // start on the main menu

    // Pushes the settings to the parts of the game that act on them. Called every frame; each call only does
    // work when its setting changed (the renderer compares the whole video struct, the rest are cheap stores).
    VideoSettings appliedVideo = menu.settings().video;
    bool          appliedRaw   = !menu.settings().rawMouse;   // force the first call
    const auto applySettings = [&] {
        const ui::Settings& st = menu.settings();
        if (st.video != appliedVideo) {
            appliedVideo = st.video;
            renderer::applyVideo(appliedVideo);
        }
        if (st.rawMouse != appliedRaw) {
            appliedRaw = st.rawMouse;
            input::setRawMouse(appliedRaw);
        }
        audio::setMasterVolume(st.volume);
        audio::setMusicVolume(st.music);
        audio::setSfxVolume(st.sfx);
        audio::setVoiceVolume(st.voice);
        audio::setAmbienceVolume(st.ambience);
        audio::setDuckStrength(st.duck);
        audio::setSuspended(focusGainTarget(st.muteUnfocused, renderer::focused()) == 0.0f);
        Hud::setPalette(paletteFor(st.colorBlind));
    };
    renderer::applyVideo(appliedVideo);   // nothing to redo if the window was created to match
    input::setRawMouse(menu.settings().rawMouse);
    appliedRaw = menu.settings().rawMouse;
    applySettings();
    constexpr float kFovKick = 18.0f;
    float fovPrev = menu.settings().fov, fovCur = menu.settings().fov;

    // Spoken dialogue: a subtitle or prompt that has a recorded clip (assets/voice/lines.txt) is read aloud.
    const auto speak = [](std::string_view subtitle) {
        if (const voice::Line* l = voice::shipped().find(subtitle)) audio::playVoice(l->clip);
    };
    const char* voicedCutsceneLine = nullptr;   // the cutscene subtitle whose clip was last started

    HoldToggle         sprintLatch, crouchLatch;   // sprint / crouch in toggle mode
    MouseSmoother      mouseSmoother;
    Clock::time_point  lastLook = Clock::now();
    FramePacer         pacer;
    Camera             camera;
    TraumaManager      trauma;
    CameraFeel         feel;
    MoveState          lastState = player.state();
    float    hitStop = 0.0f;        // seconds left of the freeze after a roadkill
    Effects effects;
    Hud     hud;
    Rng     gameplayRng;
    Blind blind;
    DamageIndicators damageArcs;   // where recent hits came from (drawn around the crosshair)
    float         heldSeconds = 0.0f;  // how long the current human shield has been held
    float       dmgFlash = 0.0f;
    std::string objectiveMsg;
    float       objectiveMsgTime = 0.0f;
    const auto  say = [&](const char* m) { objectiveMsg = m; objectiveMsgTime = 3.5f; };
    // While driving, the camera's yaw is relative to the vehicle. These give the world heading and the
    // full view rotation either way.
    const auto  worldYaw = [&] { const Vehicle* v = vehicles.driven(); return camera.yaw() + (v ? v->yaw() : 0.0f); };
    const auto  viewRot = [&](float alpha) {
        const Vehicle* v = vehicles.driven();
        return (v ? v->orientation(alpha) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) * camera.orientation({0.0f, 0.0f});
    };
    // Leaves any vehicle with no clearance check (death, a hazard, a level load) and puts the player on foot
    // at `feet`, facing `yaw`. `sendVehicleHome` also returns the vehicle to where it was parked. The camera
    // yaw is relative to the vehicle while driving; face() makes it absolute again.
    const auto  placePlayer = [&](const glm::vec3& feet, float yaw) {
        session.teleport(feet);
        camera.face(yaw);
    };
    const auto  backToCheckpoint = [&](bool sendVehicleHome) {
        session.returnToCheckpoint(sendVehicleHome);
        camera.face(checkpoint.current().yaw);
    };

    // What the ground at `p` is made of (a step in snow sounds different from one on concrete).
    const auto groundUnder = [&](const glm::vec3& p) {
        const auto g = world.ground({p.x, p.z}, p.y + 0.6f);
        return g ? g->material : Material::Concrete;
    };

    // Reacts to what the session did: new geometry to upload, a fresh run to reset the camera and
    // effects for, a checkpoint reload. Call after every session operation that can change the level or
    // the player's place. False if the world could not be uploaded (the game is closing).
    const auto applySession = [&]() -> bool {
        const unsigned e = session.takeEvents();
        if (e & (kWorldReplaced | kRestarted | kCheckpointReloaded)) {
            audio::stopVoice();   // a line from the level just left must not talk over the new one
            voicedCutsceneLine = nullptr;
        }
        if (e & kWorldReplaced) {
            audio::setAmbience(level.environment.ambience);   // wind and surf outdoors, the dripping building indoors
            if (!renderer::uploadWorld(world)) {
                log::error("could not upload level '{}'", currentLevelId);
                renderer::requestClose();
                return false;
            }
            buildProps();
        }
        if (e & kRestarted) {
            damageArcs.clear();
            heldSeconds = 0.0f;
            dmgFlash = 0.0f;
            objectiveMsg.clear();
            objectiveMsgTime = 0.0f;
            hitStop = 0.0f;
            effects = Effects{};
            trauma  = TraumaManager{};
            feel    = CameraFeel{};
            blind   = Blind{};
            camera  = Camera{};
            camera.face(checkpoint.current().yaw);   // the arrival point, or the loaded checkpoint
            lastState = player.state();
            fovPrev = fovCur = menu.settings().fov;
        }
        if (e & kCheckpointReloaded) {
            damageArcs.clear();
            heldSeconds = 0.0f;
            camera = Camera{};
            camera.face(checkpoint.current().yaw);
            trauma = TraumaManager{};
            feel   = CameraFeel{};
            blind  = Blind{};
            dmgFlash = 0.0f;
        }
        return true;
    };
    if (!applySession()) return EXIT_FAILURE;   // uploads the first level and sets up the camera

    // Dev tooling (console, dev menu, perf stats). Not part of gameplay state.
    dev::DevState     dev;
    dev::Console      console;
    dev::FrameProfile prof;
    dev::StatsInfo    statsInfo;
    Clock::time_point lastFrameStart = Clock::now();

    // The frame-rate readout in the top right corner (the FPS counter setting): the rate over the last second.
    const auto drawFps = [&](std::vector<OverlayRect>& out, float asp) {
        if (!menu.settings().showFps) return;
        const std::string text = "FPS " + std::to_string(statsInfo.fps);
        constexpr float px = 0.0060f;
        const float w = ui::textWidth(text, px, asp);
        const glm::vec2 at{0.985f - w, 0.975f};
        ui::drawText(out, text, {at.x + 0.0015f / asp, at.y - 0.0015f}, px, asp, {0.0f, 0.0f, 0.0f, 0.7f});
        ui::drawText(out, text, at, px, asp, {0.75f, 1.0f, 0.75f, 0.95f});
    };

    // World sound with occlusion: geometry between the ear and the source
    // (a closed door, a wall) muffles it. One raycast per sound, game thread.
    glm::vec3 listenerPos{0.0f};
    const auto playAt3 = [&](audio::Sfx sfx, const glm::vec3& pos, float gain = 1.0f,
                             float pitch = 1.0f) {
        const glm::vec3 d = pos - listenerPos;
        const float     len = glm::length(d);
        if (!audio::inAudibleRange(len)) return;  // silent anyway: skip the 5 occlusion raycasts
        float occ = 0.0f;
        if (len > 1.0f) {
            // 5 probe rays (centre + 4 offsets around the source) give a soft,
            // partial occlusion at doorways and corners instead of a hard on/off.
            const glm::vec3 dir = d / len;
            const glm::vec3 side = glm::normalize(glm::cross(dir, glm::vec3(0, 1, 0)) + glm::vec3(1e-4f, 0, 0));
            const glm::vec3 up = glm::cross(side, dir);
            const glm::vec3 offs[5] = {{0, 0, 0}, side * 0.6f, -side * 0.6f, up * 0.6f, -up * 0.6f};
            int blocked = 0;
            for (const glm::vec3& o : offs) {
                const glm::vec3 t = pos + o - listenerPos;
                const float tl = glm::length(t);
                if (tl > 0.4f && world.raycast(listenerPos, t / tl, tl - 0.3f)) ++blocked;
            }
            occ = audio::occlusionFraction(blocked, 5);
        }
        audio::playAt(sfx, pos, gain, pitch, occ);
    };

    // ---- dev console commands ------------------------------------------
    {
        using dev::CmdResult;
        using Args = std::span<const std::string>;
        const auto flag = [](bool& b, Args a) {
            if (!a.empty()) { if (const auto v = dev::parseInt(a[0])) b = *v != 0; else b = !b; }
            else b = !b;
            return std::string(b ? "on" : "off");
        };
        // A weapon from a console argument: a slot number 1-5, or the start of a weapon id.
        const auto weaponArg = [](std::string_view n) -> int {
            if (const auto v = dev::parseInt(n)) return (*v >= 1 && *v <= 5) ? *v - 1 : -1;
            const std::string l = dev::toLower(n);
            for (std::size_t i = 0; i < kWeaponIds.size(); ++i)
                if (kWeaponIds[i].rfind(l, 0) == 0) return static_cast<int>(i);
            return -1;
        };

        console.add("help", "list commands", [&](Args) -> CmdResult { return console.helpText(); });
        console.add("clear", "clear the console", [&](Args) -> CmdResult { console.clearLog(); return std::string{}; });
        console.add("god", "toggle invulnerability [0|1]", [&](Args a) -> CmdResult { return "god " + flag(dev.god, a); });
        console.add("infammo", "toggle infinite ammo [0|1]", [&](Args a) -> CmdResult { return "infammo " + flag(dev.infAmmo, a); });
        console.add("noclip", "toggle free-fly [0|1]", [&](Args a) -> CmdResult { return "noclip " + flag(dev.noclip, a); });
        console.add("freeze", "toggle enemy AI freeze [0|1]", [&](Args a) -> CmdResult { return "freeze " + flag(dev.freezeAI, a); });
        console.add("stats", "toggle perf overlay [0|1]; prints the AI / light / world-query summary", [&](Args a) -> CmdResult {
            const std::string state = "stats " + flag(dev.showStats, a);
            const EnemyActivity act = enemies.activity();
            const ActivationConfig& ac = enemies.activation();
            return std::format("{} | enemies: {} awake, {} asleep, {} dead (wake {:.0f} m, sleep {:.0f} m) | lights {}/{} | world {:.1f} blocks/query",
                               state, act.awake, act.asleep, act.dead, ac.wakeRadius, ac.sleepRadius,
                               statsInfo.lightsSubmitted, statsInfo.lightsTotal, statsInfo.worldBlocksPerQuery);
        });
        console.add("heal", "restore health and armor", [&](Args) -> CmdResult {
            health.heal(PlayerHealth::kMaxHealth);
            health.addArmor(PlayerHealth::kMaxArmor);
            return std::string("healed");
        });
        console.add("ammo", "refill all magazines", [&](Args) -> CmdResult {
            for (auto& w : weapons) w->refill();
            if (offhand) offhand->refill();
            return std::string("ammo refilled");
        });
        console.add("give", "give <fists|pistol|smg|shotgun|rocket|1-5> [left]", [&](Args a) -> CmdResult {
            if (a.empty()) return std::unexpected("usage: give <weapon> [left]");
            const int i = weaponArg(a[0]);
            if (i < 0) return std::unexpected("unknown weapon: " + a[0]);
            const auto idx = static_cast<std::size_t>(i);
            if (a.size() > 1 && dev::toLower(a[1]) == "left") {
                if (i == 0) offhand.reset();
                else { offhand = makeWeapon(idx); offhand->equip(); }
                return std::string("left hand: ") + std::string(kWeaponIds[idx]);
            }
            current = idx;
            weapons[current]->equip();
            return std::string("equipped ") + std::string(kWeaponIds[idx]);
        });
        console.add("stagger_all", "stagger every live enemy (seizable)", [&](Args) -> CmdResult {
            int n = 0;
            for (std::size_t i = 0; i < combat.targets().size(); ++i)
                if (const Target* t = combat.targetAt(i); t && t->alive() && enemies.stagger(i)) ++n;
            return std::format("staggered {}", n);
        });
        console.add("kill_all", "kill every live enemy", [&](Args) -> CmdResult {
            int n = 0;
            for (std::size_t i = 0; i < combat.targets().size(); ++i) {
                Target* t = combat.targetAt(i);
                if (t && t->alive()) { t->hp = 0.0f; t->respawnTimer = 3.0f; ++n; }
            }
            return std::format("killed {}", n);
        });
        console.add("spawn", "spawn <melee|ranged|heavy> [count] in front of you", [&](Args a) -> CmdResult {
            if (a.empty()) return std::unexpected("usage: spawn <melee|ranged|heavy> [count]");
            const std::string k = dev::toLower(a[0]);
            EnemyType type;
            if (k == "melee")       type = EnemyType::Melee;
            else if (k == "ranged") type = EnemyType::Ranged;
            else if (k == "heavy")  type = EnemyType::Heavy;
            else return std::unexpected("type must be melee, ranged or heavy");
            const int n = a.size() > 1 ? std::clamp(dev::parseInt(a[1]).value_or(1), 1, 16) : 1;
            const float yaw = worldYaw();
            const glm::vec3 fwd{-std::sin(yaw), 0.0f, -std::cos(yaw)};
            const glm::vec3 right{std::cos(yaw), 0.0f, -std::sin(yaw)};
            for (int i = 0; i < n; ++i) {
                const float off = (static_cast<float>(i) - 0.5f * static_cast<float>(n - 1)) * 1.4f;
                enemies.add(combat, player.position() + fwd * 7.0f + right * off, type, -1);
            }
            return std::format("spawned {} {}", n, k);
        });
        console.add("tp", "tp <x> <y> <z> | tp <spawn name>", [&](Args a) -> CmdResult {
            const auto spawnList = [&] {
                std::string names = "default";
                for (const NamedSpawn& sp : level.spawns) names += ", " + sp.name;
                return names;
            };
            if (a.size() == 1 && !dev::parseFloat(a[0])) {  // a spawn name
                if (a[0] != "default" && !level.hasSpawn(a[0]))
                    return std::unexpected("no spawn '" + a[0] + "' in this level (spawns: " + spawnList() + ")");
                const SpawnPoint sp = level.spawnPoint(a[0] == "default" ? std::string_view{} : std::string_view(a[0]));
                placePlayer(sp.pos, sp.yaw);
                return std::format("teleported to spawn {} ({:.1f} {:.1f} {:.1f})", a[0], sp.pos.x, sp.pos.y, sp.pos.z);
            }
            if (a.size() < 3) return std::unexpected("usage: tp <x> <y> <z> | tp <spawn name> (spawns: " + spawnList() + ")");
            const auto x = dev::parseFloat(a[0]), y = dev::parseFloat(a[1]), z = dev::parseFloat(a[2]);
            if (!x || !y || !z) return std::unexpected("tp: coordinates must be numbers");
            camera.setYaw(camera.yaw() + session.teleport({*x, *y, *z}));
            return std::format("teleported to {:.1f} {:.1f} {:.1f}", *x, *y, *z);
        });
        console.add("pos", "print player position and state", [&](Args) -> CmdResult {
            const glm::vec3 p = player.position();
            return std::format("{:.2f} {:.2f} {:.2f} | {} | {:.1f} m/s", p.x, p.y, p.z,
                               name(player.state()), player.horizontalSpeed());
        });
        console.add("respawn", "return to the last checkpoint", [&](Args) -> CmdResult {
            backToCheckpoint(false);
            return std::string("respawned");
        });
        console.add("vehicle", "vehicle - list this level's vehicles | vehicle <n> - teleport beside one", [&](Args a) -> CmdResult {
            if (vehicles.size() == 0) return std::unexpected("no vehicles in this level");
            if (a.empty()) {
                std::string out;
                for (std::size_t i = 0; i < vehicles.size(); ++i) {
                    const glm::vec3 p = vehicles.at(i).position();
                    out += std::format("{}{}: {} at {:.0f} {:.0f} {:.0f}", i ? " | " : "", i + 1,
                                       vehicleTypeName(vehicles.at(i).type()), p.x, p.y, p.z);
                }
                return out;
            }
            const auto n = dev::parseInt(a[0]);
            if (!n || *n < 1 || static_cast<std::size_t>(*n) > vehicles.size())
                return std::unexpected(std::format("usage: vehicle <1-{}>", vehicles.size()));
            const Vehicle& v = vehicles.at(static_cast<std::size_t>(*n - 1));
            const glm::vec2 side = -v.right() * (v.spec().halfWidth + 1.6f);
            placePlayer(v.position() + glm::vec3(side.x, 0.0f, side.y), v.yaw());
            return std::format("beside the {}: press {} to get in", vehicleTypeName(v.type()),
                               keyName(menu.settings().keys.key(Action::Grab)));
        });
        const auto doorError = [&](int id) {
            std::string ids;
            for (const int d : world.doorIds()) ids += (ids.empty() ? "" : ", ") + std::to_string(d);
            return std::format("no door {} in '{}' (doors: {})", id, currentLevelId, ids.empty() ? "none" : ids);
        };
        console.add("open_door", "open_door <id>", [&](Args a) -> CmdResult {
            const auto id = a.empty() ? std::nullopt : dev::parseInt(a[0]);
            if (!id) return std::unexpected("usage: open_door <id>");
            if (!world.hasDoor(*id)) return std::unexpected(doorError(*id));
            world.setDoorOpen(*id, true);
            return std::format("door {} opened", *id);
        });
        console.add("close_door", "close_door <id>", [&](Args a) -> CmdResult {
            const auto id = a.empty() ? std::nullopt : dev::parseInt(a[0]);
            if (!id) return std::unexpected("usage: close_door <id>");
            if (!world.hasDoor(*id)) return std::unexpected(doorError(*id));
            world.setDoorOpen(*id, false);
            return std::format("door {} closed", *id);
        });
        console.add("level", "level <id> [spawn] - load a level (assets/levels/<id>.lvl)", [&](Args a) -> CmdResult {
            if (a.empty() || !validLevelId(a[0])) return std::unexpected("usage: level <id> [spawn name]");
            const std::string spawnName = a.size() > 1 ? a[1] : std::string{};
            if (!session.switchLevel(a[0], spawnName)) return std::unexpected("cannot load level '" + a[0] + "' (see the log)");
            applySession();
            return std::format("loaded {} at spawn {}", a[0], spawnName.empty() ? "default" : spawnName);
        });
        console.add("win", "trigger the level-complete transition", [&](Args) -> CmdResult {
            session.markComplete();
            return std::string("level complete");
        });
        console.add("save", "save [slot 1-9] - save the checkpoint, loadout and progress", [&](Args a) -> CmdResult {
            const int slot = a.empty() ? 1 : dev::parseInt(a[0]).value_or(0);
            if (!validSlot(slot)) return std::unexpected(std::format("usage: save [slot 1-{}]", kSaveSlots));
            if (!session.writeSlot(slot)) return std::unexpected("could not write " + slotPath(slot, session.config().saveDir) + " (see the log)");
            const glm::vec3 c = checkpoint.current().pos;
            return std::format("saved {} ({} at {:.1f} {:.1f} {:.1f})", slotPath(slot), currentLevelId, c.x, c.y, c.z);
        });
        console.add("load", "load [slot 1-9] - load a save (rebuilds the level at its checkpoint)", [&](Args a) -> CmdResult {
            const int slot = a.empty() ? 1 : dev::parseInt(a[0]).value_or(0);
            if (!validSlot(slot)) return std::unexpected(std::format("usage: load [slot 1-{}]", kSaveSlots));
            const std::string err = session.loadSlot(slot);
            applySession();
            if (!err.empty()) return std::unexpected(err);
            return std::format("loaded slot {} ({})", slot, currentLevelId);
        });
        console.add("progress", "list the missions completed so far", [&](Args) -> CmdResult {
            std::string out = progress.ids().empty() ? "no missions completed" : "completed:";
            for (const std::string& id : progress.ids()) out += " " + id;
            return out + (progress.hubUnlocked() ? " | hub unlocked" : " | hub locked");
        });
        console.add("set_fov", "set_fov <50-130>", [&](Args a) -> CmdResult {
            const auto v = a.empty() ? std::nullopt : dev::parseFloat(a[0]);
            if (!v) return std::unexpected("usage: set_fov <degrees>");
            menu.settings().fov = std::clamp(*v, 50.0f, 130.0f);
            fovPrev = fovCur = menu.settings().fov;
            return std::format("fov {:.0f}", menu.settings().fov);
        });
        console.add("timescale", "timescale <0.05-2>", [&](Args a) -> CmdResult {
            const auto v = a.empty() ? std::nullopt : dev::parseFloat(a[0]);
            if (!v) return std::unexpected("usage: timescale <0.05-2>");
            dev.setTimeScale(*v);
            return std::format("timescale {:.2f}", dev.timeScale);
        });
        console.add("clear_decals", "remove all decals", [&](Args) -> CmdResult {
            effects.clearDecals();
            return std::string("decals cleared");
        });
        console.add("briefing", "briefing <id> - preview a briefing (close the console to watch)", [&](Args a) -> CmdResult {
            if (a.empty() || !validLevelId(a[0])) return std::unexpected("usage: briefing <id>");
            renderer::clearBriefingImage();
            if (!session.previewBriefing(a[0])) {
                return std::unexpected("cannot load briefing '" + a[0] + "' (see the log)");
            }
            return std::format("playing briefing {}", a[0]);
        });
        console.add("quit", "exit the game", [&](Args) -> CmdResult {
            renderer::requestClose();
            return std::string("bye");
        });
        console.print("DEV CONSOLE - TYPE HELP");
    }

    // Reused every frame so rendering doesn't allocate in steady state.
    std::vector<DrawBox>     boxes, viewBoxes;
    std::vector<OverlayRect> overlay;
    std::vector<PointLight>  lights;
    std::vector<std::size_t> lightPick;
    const auto               startTime = Clock::now();

    const LoopConfig cfg;
    const LoopStats  stats = runLoop(
        cfg,
        // Once per frame: events, then mouse look at render rate.
        [&] {
            renderer::pollEvents();
            applySettings();
            const auto nowLook = Clock::now();
            const float lookDt = std::chrono::duration<float>(nowLook - lastLook).count();
            lastLook = nowLook;
            if (!menu.active() && !briefing.active() && !session.extraction.active() && !health.dead && !dev.consoleOpen && !dev.menuOpen) {
                const ui::Settings& st = menu.settings();
                glm::vec2 d = mouseSmoother.filter(input::consumeMouseDelta(), lookDt, st.mouseSmoothing);
                d.x *= st.sensitivity;
                d.y *= st.sensitivityY;
                if (st.invertY) d.y = -d.y;
                camera.look(d);
                if (vehicles.driving()) camera.setYaw(clampLookYaw(camera.yaw()));  // the head turns only so far
            }
            else {
                (void)input::consumeMouseDelta();
                mouseSmoother.reset();
            }
        },
        // Fixed 60 Hz tick.
        [&](double dt) {
            // A roadkill freezes the game for a moment: the tick runs at a fraction of its speed.
            const float fdt = static_cast<float>(dt) * dev.timeScale * (hitStop > 0.0f ? 0.12f : 1.0f);
            hitStop = std::max(0.0f, hitStop - static_cast<float>(dt));

            // Dev console / dev menu own the tick while open (sim frozen).
            if (!menu.active() || dev.consoleOpen || dev.menuOpen) {
                const auto setDev = [&](bool con, bool men) {
                    dev.consoleOpen = con;
                    dev.menuOpen    = men;
                    input::setTextMode(con);
                    input::setCursorCaptured(!(con || men));
                };
                bool consumed = false;
                if (input::pressed(GLFW_KEY_GRAVE_ACCENT)) { setDev(!dev.consoleOpen, false); consumed = true; }
                else if (input::pressed(GLFW_KEY_F3))      { setDev(false, !dev.menuOpen);    consumed = true; }
                else if (input::pressed(GLFW_KEY_F4))      { dev.showStats = !dev.showStats; }
                else if (dev.consoleOpen) {
                    consumed = true;
                    for (const char c : input::drainTyped())
                        if (c != '`' && c != '~') console.type(c);
                    if (input::pressedRepeat(GLFW_KEY_BACKSPACE)) console.backspace();
                    if (input::pressedRepeat(GLFW_KEY_UP))        console.historyUp();
                    if (input::pressedRepeat(GLFW_KEY_DOWN))      console.historyDown();
                    if (input::pressed(GLFW_KEY_TAB))             console.tabComplete();
                    if (input::pressed(GLFW_KEY_ENTER))           (void)console.submit();
                    if (input::pressed(GLFW_KEY_ESCAPE))          setDev(false, false);
                } else if (dev.menuOpen) {
                    consumed = true;
                    if (input::pressed(GLFW_KEY_ESCAPE)) setDev(false, false);
                    else if (input::mousePressed(GLFW_MOUSE_BUTTON_LEFT))
                        if (const char* cmd = dev::menuHit(dev, input::cursorNdc()))
                            (void)console.execute(cmd);
                }
                if (consumed || dev.consoleOpen || dev.menuOpen) {
                    input::endTick();
                    ++ticks;
                    return;
                }
            }

            // A briefing owns the tick while it plays (ahead of the menu, so ESC skips it
            // instead of opening the pause menu). SPACE / ENTER advance, ESC skips.
            if (briefing.active()) {
                BriefingInput bi;
                bi.skip    = input::pressed(GLFW_KEY_ESCAPE);
                bi.advance = input::pressed(GLFW_KEY_SPACE) || input::pressed(GLFW_KEY_ENTER) ||
                             input::pressed(GLFW_KEY_KP_ENTER);
                const BriefingEvents be = briefing.update(static_cast<float>(dt), bi);
                if (be.beatStarted) {
                    if (const BriefingBeat* b = briefing.beat()) renderer::setBriefingImage(b->image.c_str());
                    switch (be.sfx) {
                        case BriefingSfx::Click:     audio::play(audio::Sfx::UiClick, 0.7f); break;
                        case BriefingSfx::Impact:    audio::play(audio::Sfx::Impact, 0.8f); break;
                        case BriefingSfx::Explosion: audio::play(audio::Sfx::Explosion, 0.8f, 0.0f, 0.8f); break;
                        case BriefingSfx::None:      break;
                    }
                }
                audio::setMenuMusic(briefing.active() && briefing.data().music);
                if (be.ended) {
                    renderer::clearBriefingImage();
                    if (session.finishBriefing() == BriefingEnded::MainMenu) {
                        menu.showMain();
                        input::setCursorCaptured(false);
                    }
                    applySession();
                }
                input::endTick();
                ++ticks;
                return;
            }

            // Once the level is complete the helicopter pickup owns the tick (ahead of the menu, so ESC skips it
            // instead of opening the pause menu). The simulation is frozen; real time, not the dev time scale. The
            // session then goes where the level says: a briefing, straight into the next level, or (the default,
            // or if that fails) back to the main menu.
            if (levelComplete) {
                session.viewYaw = worldYaw();
                const bool skip = input::pressed(GLFW_KEY_ESCAPE) || input::pressed(GLFW_KEY_SPACE) ||
                                  input::pressed(GLFW_KEY_ENTER) || input::pressed(GLFW_KEY_KP_ENTER);
                const CompletionStep step = session.updateCompletion(static_cast<float>(dt), skip);
                if (step == CompletionStep::Waiting) {
                    const ExtractionFrame voiceFrame = session.extraction.frame(1.0f);
                    audio::setRotorLevel(voiceFrame.rotorLoudness);
                    if (voiceFrame.subtitleText != voicedCutsceneLine) {   // a new line has started (or the last one ended)
                        voicedCutsceneLine = voiceFrame.subtitleText;
                        if (voicedCutsceneLine) speak(voicedCutsceneLine);
                    }
                } else {
                    audio::setRotorLevel(0.0f);
                    audio::stopVoice();   // skipped or finished: the line must not carry on into the briefing
                    voicedCutsceneLine = nullptr;
                    if (step == CompletionStep::Briefing) renderer::clearBriefingImage();
                    if (step == CompletionStep::MainMenu) {
                        menu.showMain();
                        input::setCursorCaptured(false);
                    }
                    applySession();
                }
                input::endTick();
                ++ticks;
                return;
            }

            // Menus own the tick while active: the simulation is frozen.
            {
                ui::MenuInput mi2;
                mi2.cursor  = input::cursorNdc();
                mi2.clicked = input::mousePressed(GLFW_MOUSE_BUTTON_LEFT);
                mi2.held    = input::mouseDown(GLFW_MOUSE_BUTTON_LEFT);
                mi2.esc     = input::pressed(GLFW_KEY_ESCAPE) && !dev.consoleOpen && !dev.menuOpen;
                mi2.key     = input::lastBindPressed();   // a key, a mouse button or a wheel notch: what a rebind captures
                mi2.up      = input::pressedRepeat(GLFW_KEY_UP) || input::pressedRepeat(GLFW_KEY_W);
                mi2.down    = input::pressedRepeat(GLFW_KEY_DOWN) || input::pressedRepeat(GLFW_KEY_S);
                mi2.confirm = input::pressed(GLFW_KEY_ENTER) || input::pressed(GLFW_KEY_KP_ENTER) || input::pressed(GLFW_KEY_SPACE);
                mi2.left    = input::pressedRepeat(GLFW_KEY_LEFT);
                mi2.right   = input::pressedRepeat(GLFW_KEY_RIGHT);
                mi2.pageUp  = input::pressedRepeat(GLFW_KEY_PAGE_UP);
                mi2.pageDown = input::pressedRepeat(GLFW_KEY_PAGE_DOWN);
                mi2.home    = input::pressed(GLFW_KEY_HOME);
                mi2.end     = input::pressed(GLFW_KEY_END);
                {
                    const bool shift = input::down(GLFW_KEY_LEFT_SHIFT) || input::down(GLFW_KEY_RIGHT_SHIFT);
                    mi2.tabNext = (input::pressed(GLFW_KEY_TAB) && !shift) || input::pressed(GLFW_KEY_E);
                    mi2.tabPrev = (input::pressed(GLFW_KEY_TAB) && shift) || input::pressed(GLFW_KEY_Q);
                }
                mi2.del     = input::pressed(GLFW_KEY_DELETE);
                mi2.scroll  = input::scrollThisTick();
                mi2.dt      = static_cast<float>(dt);
                menu.setContext(session.menuContext());
                const bool wasActive = menu.active();
                const bool fromMainMenu = menu.atMainMenu();   // before update(): Play from the main menu is New Game
                // The session decides what each action does (and refuses rows that are not available);
                // main.cpp applies the outcome to the window.
                const MenuOutcome mo = session.handleMenuAction(menu.update(mi2, renderer::aspect()), fromMainMenu);
                applySession();
                if (mo.quit) renderer::requestClose();
                if (mo.cursor == CursorAction::Capture) input::setCursorCaptured(true);
                if (mo.cursor == CursorAction::Release) input::setCursorCaptured(false);
                if (mo.showMainMenu) menu.showMain();
                if (!mo.notice.empty()) menu.notify(mo.notice);
                applySettings();
                audio::setMenuMusic(menu.atMainMenu());
                if (menu.active()) { sprintLatch.reset(); crouchLatch.reset(); }
                if (menu.soundClick()) audio::play(audio::Sfx::UiClick, 0.6f);
                else if (menu.soundHover()) audio::play(audio::Sfx::UiHover, 0.4f);
                if (wasActive || menu.active()) {
                    input::endTick();
                    ++ticks;
                    return;
                }
            }
            const InputMap& km = menu.settings().keys;
            // Every action has two bindings; either one counts. A binding can be a key, a mouse button or the wheel.
            const auto kDown    = [&](Action a) { return input::codeDown(km.key(a)) || input::codeDown(km.secondary(a)); };
            const auto kPressed = [&](Action a) { return input::codePressed(km.key(a)) || input::codePressed(km.secondary(a)); };
            if (input::pressed(GLFW_KEY_F5))     renderer::reloadShaders();

            health.update(fdt);
            damageArcs.update(fdt);
            heldSeconds = enemies.heldIndex() >= 0 ? heldSeconds + fdt : 0.0f;
            dmgFlash = std::max(0.0f, dmgFlash - fdt * 1.6f);
            objectiveMsgTime = std::max(0.0f, objectiveMsgTime - fdt);
            const bool alive = !health.dead;
            PromptEvents promptEvents;  // what the player did this tick, for prompts waiting on it

            if (health.dead && !deathHandled && health.readyToRespawn()) {
                session.reloadCheckpoint();
                applySession();
                say("CHECKPOINT RELOADED");
            }
            if (alive && kPressed(Action::Respawn)) {
                backToCheckpoint(false);
            }

            // 1-5 equips the right hand; Alt+2..5 equips the left hand; Alt+1
            // empties it.
            const bool alt = kDown(Action::LeftHandMod);
            // The wheel (or whatever is bound to next / previous) cycles the right-hand weapon.
            const int cycle = (kPressed(Action::WeaponNext) ? 1 : 0) - (kPressed(Action::WeaponPrev) ? 1 : 0);
            const std::size_t cycled = cycle != 0 ? cycleWeapon(current, cycle, weapons.size()) : current;
            for (std::size_t i = 0; i < weapons.size(); ++i) {
                const bool slotKey = input::codePressed(km.weaponKey(i)) || input::codePressed(km.weaponSecondary(i));
                if (!slotKey && !(cycle != 0 && !alt && i == cycled)) continue;
                if (alt) {
                    if (i == 0) offhand.reset();
                    else { offhand = makeWeapon(i); offhand->equip(); }
                } else if (i != current) {
                    current = i;
                    weapons[current]->equip();
                }
            }
            Weapon& weapon = *weapons[current];
            Weapon* left   = (offhand && !interact.holding()) ? offhand.get() : nullptr;
            if (dev.infAmmo) { weapon.refill(); if (offhand) offhand->refill(); }

            // E boards the vehicle in reach, or leaves the one being driven; the press is consumed so it
            // is not also a grab. A staggered enemy in reach or a held item takes the press first.
            bool grabPressed = alive && kPressed(Action::Grab);
            if (grabPressed && vehicles.driving()) {
                grabPressed = false;
                const float vehicleYaw = vehicles.driven()->yaw();
                const ExitOutcome out = vehicles.exit(world);
                switch (out.result) {
                    case ExitResult::Ok:
                        camera.setYaw(camera.yaw() + vehicleYaw);
                        player.respawn(out.feet);
                        feel = CameraFeel{};
                        audio::play(audio::Sfx::Slide, 0.6f, 0.0f, 0.8f);
                        break;
                    case ExitResult::TooFast:  say("SLOW DOWN TO GET OUT"); break;
                    case ExitResult::Airborne: say("CANNOT GET OUT IN THE AIR"); break;
                    case ExitResult::Blocked:  say("NO ROOM TO GET OUT HERE"); break;
                }
            } else if (grabPressed && enemies.heldIndex() < 0 && !interact.holding()) {
                const glm::vec3 eyeNow = player.eyePosition(1.0f);
                const glm::vec3 lookNow = camera.orientation({0.0f, 0.0f}) * glm::vec3(0.0f, 0.0f, -1.0f);
                const int idx = enemies.findStaggered(eyeNow, lookNow) >= 0 ? -1 : vehicles.enterable(eyeNow, lookNow);
                if (idx >= 0 && vehicles.enter(idx, eyeNow)) {
                    grabPressed = false;
                    camera.setYaw(camera.yaw() - vehicles.driven()->yaw());
                    feel = CameraFeel{};
                    audio::play(audio::Sfx::Pickup, 0.7f, 0.0f, 0.6f);
                    trauma.add(0.1f);
                }
            }
            const bool driving = vehicles.driving();

            // Listener follows the camera; world sounds are spatialised from it.
            {
                const glm::quat lq = viewRot(1.0f);
                listenerPos = driving ? vehicles.eye(1.0f) : player.eyePosition(1.0f);
                audio::setListener(listenerPos, lq * glm::vec3(0.0f, 0.0f, -1.0f),
                                   lq * glm::vec3(1.0f, 0.0f, 0.0f));
            }

            MoveInput mi;
            mi.move = {
                static_cast<float>(kDown(Action::Right)) - static_cast<float>(kDown(Action::Left)),
                static_cast<float>(kDown(Action::Forward)) - static_cast<float>(kDown(Action::Back))};
            mi.jumpPressed   = kPressed(Action::Jump);
            mi.jumpHeld      = kDown(Action::Jump);
            {
                // Sprint and crouch are hold or toggle, as chosen. A toggled sprint ends when you stop moving
                // forward; a toggled crouch ends with a jump.
                const ui::Settings& st = menu.settings();
                const bool crouchDown    = kDown(Action::Crouch) || kDown(Action::CrouchAlt);
                const bool crouchPressed = kPressed(Action::Crouch) || kPressed(Action::CrouchAlt);
                if (mi.jumpPressed) crouchLatch.reset();
                mi.sprint        = sprintLatch.update(kDown(Action::Sprint), kPressed(Action::Sprint), st.sprintMode, mi.move.y > 0.1f);
                mi.crouchHeld    = crouchLatch.update(crouchDown, crouchPressed, st.crouchMode);
                mi.crouchPressed = crouchPressed;
            }
            if (!alive) { mi = MoveInput{}; sprintLatch.reset(); crouchLatch.reset(); }  // death locks movement input
            // Vehicles always move (a parked one brakes to a halt); the driver rides along, so the
            // player is put on the seat each tick and enemies and trigger volumes see the driver.
            {
                VehicleInput vin;
                vin.throttle  = mi.move.y;
                vin.steer     = mi.move.x;
                vin.handbrake = mi.jumpHeld;
                vin.boost     = mi.sprint;
                vehicles.tick(fdt, vin, world);
            }
            if (driving) {
                player.setNoclip(false);
                player.respawn(vehicles.driven()->driverFeet());
            } else {
                player.setNoclip(dev.noclip && alive);
                player.tick(fdt, camera.yaw(), mi);
            }

            // Aim includes the current recoil offset, so the crosshair and
            // bullets agree with what the camera shows.
            const glm::quat q = camera.orientation(
                weapon.recoil().current() + (left ? left->recoil().current() : glm::vec2(0.0f)));
            Aim aim;
            aim.origin  = player.eyePosition(1.0f);
            aim.forward = q * glm::vec3(0.0f, 0.0f, -1.0f);
            aim.right   = q * glm::vec3(1.0f, 0.0f, 0.0f);
            aim.up      = q * glm::vec3(0.0f, 1.0f, 0.0f);
            aim.muzzle  = aim.origin + q * muzzleLocal(weapon.stats());

            TriggerInput trig;
            trig.held    = kDown(Action::FireRight);
            trig.pressed = kPressed(Action::FireRight);
            // R reloads the right hand, or the left one when a left weapon is
            // equipped and Q is used; with only one weapon R is enough.
            trig.reload  = kPressed(Action::ReloadRight);
            if (!alive || driving) trig = TriggerInput{};

            // While an object is held, left click swings it (like punching with
            // fists), so the right-hand weapon must not fire at the same time.
            const bool holdingItem = interact.holding();
            if (holdingItem) { trig.held = false; trig.pressed = false; }

            auto fireHand = [&](Weapon& w, const TriggerInput& t, Hand hand) {
                const float side = hand == Hand::Left ? -1.0f : 1.0f;
                Aim a = aim;
                a.muzzle = aim.origin + q * muzzleLocal(w.stats(), hand);
                const WeaponEvents e = w.tick(fdt, t, a, combat, gameplayRng);
                const float pitchJitter = 0.94f + 0.12f * gameplayRng.uniform();
                if (e.fired)  {
                    audio::play(fireSound(w.stats().name), 1.0f, side * 0.35f, pitchJitter);
                    promptEvents.fire = true;
                    // Noise wakes sleeping enemies nearby: a gunshot carries, a punch barely does.
                    enemies.alert(player.position(), w.stats().infiniteAmmo ? enemies.activation().meleeAlertRadius
                                                                           : enemies.activation().shotAlertRadius);
                }
                if (e.dryFired)       audio::play(audio::Sfx::DryFire, 0.7f, side * 0.3f);
                if (e.reloadStarted)  audio::play(audio::Sfx::Reload, 0.8f, side * 0.3f);
                if (e.reloadFinished) audio::play(audio::Sfx::ReloadDone, 0.8f, side * 0.3f);
                if (e.fired) {
                    const float t01 = w.stats().trauma;
                    trauma.add(t01);
                    feel.onFire(std::clamp(t01 * 2.0f, 0.2f, 1.5f), side);
                    if (w.stats().flashSize > 0.0f)
                        blind.add(w.stats().flashSize * 2.2f * menu.settings().flash * flashLimits(menu.settings().reduceFlashing).blindScale);
                    effects.onShot(w.stats(), aim.origin + q * ejectionPortLocal(w.stats(), hand),
                                   aim.right, aim.up, aim.forward, player.velocity());
                }
            };
            fireHand(weapon, trig, Hand::Right);
            if (left) {
                TriggerInput lt;
                lt.held    = kDown(Action::FireLeft);
                lt.pressed = kPressed(Action::FireLeft);
                lt.reload  = kPressed(Action::ReloadLeft);
                if (!alive || driving) lt = TriggerInput{};
                fireHand(*left, lt, Hand::Left);
            }
            blind.update(fdt);

            // Grab / hurl (E) and bludgeon (left click while holding something).
            {
                // Living enemies: E throws a held one, or grabs a staggered one in
                // reach. Either consumes the press so Interact doesn't also react.
                bool grabPress = grabPressed;
                if (grabPress && enemies.heldIndex() >= 0) {
                    enemies.throwHeld(aim.forward * 17.0f + glm::vec3(0.0f, 5.0f, 0.0f) +
                                      player.velocity() * 0.5f);
                    audio::play(audio::Sfx::Throw, 1.0f, 0.0f, 0.7f);
                    promptEvents.thrown = true;
                    trauma.add(0.35f);
                    feel.onFire(1.2f, -1.0f);
                    grabPress = false;
                } else if (grabPress && !interact.holding()) {
                    const int idx = enemies.findStaggered(aim.origin, aim.forward);
                    if (idx >= 0) {
                        enemies.grab(idx);
                        promptEvents.grab = true;
                        audio::play(audio::Sfx::Pickup, 0.9f, 0.0f, 0.7f);
                        trauma.add(0.15f);
                        grabPress = false;
                    }
                }
                if (enemies.heldIndex() >= 0) {
                    // Carry point: just ahead of the player, below eye level, not inside walls.
                    float dist = 1.1f;
                    if (const auto h = world.raycast(aim.origin, aim.forward, 1.4f))
                        dist = std::clamp(h->t - 0.5f, 0.3f, 1.1f);
                    enemies.setCarryPoint(aim.origin + aim.forward * dist - glm::vec3(0.0f, 1.2f, 0.0f));
                }
                InteractInput ii;
                ii.grabPressed  = grabPress;
                ii.swingPressed = alive && holdingItem && kPressed(Action::FireRight);
                InteractContext ic;
                ic.eye       = aim.origin;
                ic.forward   = aim.forward;
                ic.right     = aim.right;
                ic.playerVel = player.velocity();
                const InteractEvents ie = interact.tick(fdt, ii, ic, combat, world);
                if (ie.grabbed) { audio::play(audio::Sfx::Pickup, 0.8f); promptEvents.grab = true; }
                if (ie.thrown)  { audio::play(audio::Sfx::Throw, 0.9f);  promptEvents.thrown = true; }
                if (ie.swung)   audio::play(audio::Sfx::Swing, 0.9f, 0.2f);
                if (ie.hit)     audio::play(audio::Sfx::Impact, 0.5f + 0.5f * ie.impact);
                if (const float ti = enemies.takeImpact(); ti > 0.0f) {
                    audio::play(audio::Sfx::Explosion, 0.5f + 0.4f * ti, 0.0f, 1.3f);
                    trauma.add(0.2f + 0.4f * ti);
                }
                if (ie.swung || ie.thrown || ie.hit || ie.exploded) {
                    trauma.add(0.25f * ie.impact + (ie.exploded ? 0.5f : 0.0f));
                    feel.onFire(1.2f * ie.impact, -1.0f);
                }
                if (ie.hit) hud.hitMarker(false);
            }
            combat.update(fdt);
            if (driving) {
                if (Vehicle* dv = vehicles.driven()) {
                    const Vehicle::RamResult rr = dv->ram(combat, fdt);
                    if (rr.hits > 0) {
                        hitStop = std::max(hitStop, rr.hitStop);
                        trauma.add(rr.trauma);
                        feel.onFire(1.4f, -1.0f);
                        audio::play(audio::Sfx::Impact, 1.0f, 0.0f, 0.7f);
                    }
                }
            }
            // Applies damage to the player and fans it out to the feel systems.
            const auto hurt = [&](float amount, glm::vec3 from, bool blast) {
                    if (const Vehicle* dv = vehicles.driven()) amount *= dv->spec().damageScale;  // armour
                    if (dev.god || !health.damage(amount, blast)) return;
                    const glm::vec3 rel   = from - player.position();
                    const glm::vec3 right = viewRot(1.0f) * glm::vec3(1.0f, 0.0f, 0.0f);
                    const float     side  = glm::dot(rel, right) >= 0.0f ? 1.0f : -1.0f;
                    const float     k     = std::clamp(amount / 25.0f, 0.2f, 1.0f);
                    if (float arc = 0.0f; attackAngle(player.position(), worldYaw(), from, arc)) damageArcs.add(arc, k);
                    trauma.add(0.25f + 0.5f * k);
                    feel.onDamage(k, side);
                    blind.add((0.08f + 0.2f * k) * flashLimits(menu.settings().reduceFlashing).blindScale);
                    dmgFlash = std::max(dmgFlash, 0.5f + 0.5f * k);
                    audio::play(audio::Sfx::HitBody, 0.9f);
                    if (health.dead) {
                        trauma.add(1.0f);
                        audio::play(audio::Sfx::Kill, 1.0f, 0.0f, 0.6f);
                    }
                };

                const bool aiRan = !dev.freezeAI;
                if (aiRan) enemies.tick(fdt, combat, world, player.position(), 1.7f);
                if (aiRan) for (const glm::vec3& fp : enemies.footsteps())
                    playAt3(footstepFor(groundUnder(fp)), fp + glm::vec3(0.0f, 0.1f, 0.0f), 0.8f,
                                  0.75f + 0.15f * gameplayRng.uniform());
                if (aiRan) for (const EnemyAttack& a : enemies.attacks()) {
                    if (a.ranged) {
                        HitEvent h;
                        h.kind   = a.blocked ? HitKind::World : HitKind::Miss;
                        h.pos    = a.to;
                        h.normal = a.normal;
                        h.from   = a.from;
                        h.tracer = true;
                        effects.onHit(h, world);
                        playAt3(audio::Sfx::Pistol, a.from, 0.9f, 0.7f);
                    }
                    if (a.damage > 0.0f) hurt(a.damage, a.from, false);
                    else if (!a.ranged)  playAt3(audio::Sfx::Swing, a.from, 0.8f);
                }

            // Combat events drive feedback and knockback; combat itself stays
            // unaware of any of it.
            for (const HitEvent& e : combat.events()) {
                effects.onHit(e, world);
                // A heavy melee hit at close range staggers a still-living enemy so it
                // can be seized, instead of simply dying.
                if (e.melee && !e.killed && e.target >= 0 &&
                    (e.kind == HitKind::Body || e.kind == HitKind::Head) &&
                    glm::length(e.pos - player.position()) < 2.6f) {
                    enemies.staggerOnHit(combat, static_cast<std::size_t>(e.target), e.damage);
                }
                if (e.kind == HitKind::Body)  playAt3(audio::Sfx::HitBody, e.pos, 0.9f);
                if (e.kind == HitKind::Head)  playAt3(audio::Sfx::HitHead, e.pos, 1.0f);
                if (e.kind == HitKind::World) playAt3(audio::Sfx::Impact, e.pos, 0.5f);
                if (e.kind == HitKind::Explosion) {
                    playAt3(audio::Sfx::Explosion, e.pos, 1.4f);
                    enemies.alert(e.pos, enemies.activation().blastAlertRadius);
                }
                if (e.killed) playAt3(audio::Sfx::Kill, e.pos, 0.9f);
                if (e.kind == HitKind::Body || e.kind == HitKind::Head) hud.hitMarker(e.killed);
                if (e.kind == HitKind::Explosion) {
                    const glm::vec3 body = player.position() + glm::vec3(0.0f, 0.9f, 0.0f);
                    if (!driving) player.impulse(blastImpulse(e, body));
                    const float d = glm::length(body - e.pos);
                    if (d < e.radius * 2.0f) {
                        const float k = 1.0f - d / (e.radius * 2.0f);
                        hurt(60.0f * k, e.pos, true);
                    }
                }
            }
            combat.clearEvents();

            // Objective triggers: sector clears open doors, volumes set checkpoints.
            std::optional<std::pair<std::string, std::string>> portal;  // level id, spawn name
            for (const TriggerEvent& te : triggers.update(player.position(), [&](int s) {
                     return enemies.aliveInSector(combat, s);
                 })) {
                switch (te.action) {
                    case TriggerAction::OpenDoor:
                        world.setDoorOpen(te.param, true);
                        audio::play(audio::Sfx::Slide, 0.9f, 0.0f, 0.5f);
                        trauma.add(0.3f);
                        if (te.condition == TriggerCondition::SectorCleared) say("SECTOR CLEARED - DOOR OPEN");
                        break;
                    case TriggerAction::Checkpoint:
                        say(session.reachCheckpoint(te.point, worldYaw()) ? "CHECKPOINT SAVED" : "CHECKPOINT");
                        break;
                    case TriggerAction::Complete:
                        session.markComplete();
                        say("LEVEL COMPLETE");
                        break;
                    case TriggerAction::Prompt:
                        prompts.show(expandPromptText(te.text, km), te.time, te.clearOn);
                        speak(te.text);
                        break;
                    case TriggerAction::Portal:
                        portal = {te.target, te.targetSpawn};  // acted on after the loop: it replaces the level
                        break;
                    case TriggerAction::Respawn:
                        // A hazard (freezing sea): back to the last checkpoint, keeping health and the level
                        // state. A vehicle in the water goes back to where it was parked.
                        backToCheckpoint(true);
                        trauma.add(0.6f);
                        audio::play(audio::Sfx::Land, 0.8f);
                        say("FREEZING WATER - BACK AT THE CHECKPOINT");
                        break;
                }
            }
            if (portal) {
                // A mission gate: leave this level for another, arriving at the gate's spawn. If the
                // level cannot be loaded the session falls back to the main menu on a fresh first level.
                if (session.travel(portal->first, portal->second) == PortalResult::Traveled) {
                    applySession();
                    audio::play(audio::Sfx::Pickup, 0.8f, 0.0f, 0.6f);
                    std::string title = currentLevelId;
                    std::transform(title.begin(), title.end(), title.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    say(("ENTERING " + title).c_str());
                } else {
                    applySession();
                    menu.showMain();
                    input::setCursorCaptured(false);
                }
                input::endTick();
                ++ticks;
                return;
            }
            effects.update(fdt, world);
            hud.update(fdt);

            // Movement feeds the camera feedback system.
            static const MoveEvents kNoMoveEvents{};
            const MoveEvents& ev = driving ? kNoMoveEvents : player.events();
            promptEvents.jump    = ev.jumped || ev.wallJumped;
            promptEvents.slide   = ev.slideStarted;
            promptEvents.vault   = ev.vaultStarted;
            promptEvents.wallRun = ev.wallRunStarted;
            prompts.update(fdt, promptEvents);
            if (ev.landImpact > 3.0f)
                audio::play(audio::Sfx::Land, std::clamp(ev.landImpact / 14.0f, 0.3f, 1.2f));
            if (ev.jumped || ev.wallJumped) audio::play(audio::Sfx::Jump, 0.6f);
            if (ev.slideStarted)   audio::play(audio::Sfx::Slide, 0.7f);
            if (ev.wallRunStarted) audio::play(audio::Sfx::WallRun, 0.6f);
            if (ev.vaultStarted)   audio::play(audio::Sfx::Vault, 0.8f);
            if (ev.landImpact > 7.0f) trauma.add(std::clamp((ev.landImpact - 7.0f) / 20.0f, 0.0f, 0.6f));
            if (ev.slideStarted)      trauma.add(0.10f);
            if (ev.wallRunStarted)    trauma.add(0.12f);
            if (ev.wallJumped)        trauma.add(0.20f);
            if (ev.jumped)            trauma.add(0.04f);
            feel.setBobScale(menu.settings().headBob);
            if (!driving) {
                feel.tick(fdt, {player.velocity(), camera.yaw(), player.state(),
                                player.grounded(), ev});
                if (feel.footstep() && player.grounded())
                    audio::play(footstepFor(groundUnder(player.position())), 0.45f, 0.0f, 0.9f + 0.2f * gameplayRng.uniform());
            }

            // Speed-driven FOV kick, smoothed in the tick and interpolated on render. In a vehicle it
            // grows from 45% of the top speed to the boost speed, with a little extra while boosting.
            float speedT = std::clamp((player.horizontalSpeed() - 6.0f) / 10.0f, 0.0f, 1.0f);
            float extraKick = 0.0f;
            if (const Vehicle* dv = vehicles.driven()) {
                const float lo = 0.45f * dv->topSpeed();
                speedT    = std::clamp((dv->speed() - lo) / std::max(dv->boostTopSpeed() - lo, 1.0f), 0.0f, 1.0f);
                extraKick = dv->boosting() ? 6.0f : 0.0f;

                // Engine and surface vibration: a low rumble that grows with speed, and is rougher
                // when boosting or on snow. Brought up to a level rather than piled on every tick.
                const float s01 = std::clamp(dv->speed() / dv->boostTopSpeed(), 0.0f, 1.0f);
                float vib = dv->grounded() ? 0.04f + 0.20f * s01 : 0.0f;
                if (dv->boosting()) vib += 0.12f;
                if (dv->surfaceMaterial() == Material::SnowPacked) vib += 0.05f * s01;
                if (trauma.trauma() < vib) trauma.add(std::min(vib - trauma.trauma(), 0.03f));

                const VehicleEvents& ve = dv->events();
                if (ve.landImpact > 4.0f) {
                    audio::play(audio::Sfx::Land, std::clamp(ve.landImpact / 14.0f, 0.4f, 1.2f), 0.0f, 0.7f);
                    trauma.add(std::clamp(ve.landImpact / 30.0f, 0.1f, 0.6f));
                }
                if (ve.crashImpact > 0.0f) {
                    audio::play(audio::Sfx::Impact, std::clamp(ve.crashImpact / 12.0f, 0.4f, 1.0f), 0.0f, 0.6f);
                    trauma.add(std::clamp(ve.crashImpact / 25.0f, 0.15f, 0.7f));
                }
                if (ve.boostStarted) audio::play(audio::Sfx::Slide, 0.8f, 0.0f, 1.5f);
            }
            const float fovTarget = menu.settings().fov + (kFovKick * speedT + extraKick) * menu.settings().fovKick;
            fovPrev = fovCur;
            fovCur += (fovTarget - fovCur) * (1.0f - std::exp(-6.0f * fdt));

            if (player.state() != lastState) {
                log::debug("{} -> {}", name(lastState), name(player.state()));
                lastState = player.state();
            }

            trauma.update(fdt);
            input::endTick();
            ++ticks;
        },
        [&](double alpha) {
            // Whatever way this frame ends (menu, briefing, cutscene, game), wait out the rest of the FPS limit.
            const OnExit pace{[&] {
                const double now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
                const double wait = pacer.wait(now, menu.settings().video.fpsLimit);
                if (wait <= 0.0) return;
                const auto target = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(wait));
                // Sleep for most of it (sleeps overshoot by a millisecond or more), then spin the last stretch for accuracy.
                if (wait > 0.002) std::this_thread::sleep_for(std::chrono::duration<double>(wait - 0.0015));
                while (Clock::now() < target) std::this_thread::yield();
            }};
            const auto tFrame = Clock::now();
            dev::FrameProfile::ema(prof.frameMs,
                std::chrono::duration<float, std::milli>(tFrame - lastFrameStart).count());
            lastFrameStart = tFrame;
            if (briefing.active()) {
                // Lore screen: backdrop image (or plain dark), then the text overlay.
                overlay.clear();
                renderer::drawBriefingBackdrop(std::chrono::duration<float>(Clock::now() - startTime).count());
                buildBriefingOverlay(briefing, renderer::aspect(), overlay);
                if (dev.consoleOpen)
                    dev::drawConsole(console, renderer::aspect(), std::fmod(std::chrono::duration<float>(Clock::now() - startTime).count(), 1.0f) < 0.5f, overlay);
                renderer::drawOverlay(overlay);
                renderer::endFrame();
                ++frames;
                return;
            }
            if (session.extraction.active()) {
                // The helicopter pickup: a scripted camera over the level, the helicopter and Vance drawn as boxes,
                // cinema bars, subtitles and the fade (see game/Extraction.hpp).
                const ExtractionFrame ef = session.extraction.frame(static_cast<float>(alpha));
                const Environment env = renderer::effectiveEnvironment(level.environment);   // the view-distance setting applies here too
                renderer::SceneParams sp;
                sp.view                = glm::lookAt(ef.eye, ef.target, glm::vec3(0.0f, 1.0f, 0.0f));
                sp.projection          = perspectiveReverseZ(glm::radians(ef.fovDegrees), renderer::aspect(), 0.1f, env.farPlane);
                sp.viewmodelProjection = perspectiveReverseZ(glm::radians(65.0f), renderer::aspect(), 0.01f, 10.0f);
                sp.time = std::chrono::duration<float>(Clock::now() - startTime).count();
                sp.env  = level.environment;
                sp.clearedGates = session.clearedGates();
                boxes.clear();
                appendExtractionBoxes(ef, boxes);
                for (const Block& b : world.blocks()) {   // closed doors are boxes too
                    if (b.door < 0 || !b.enabled) continue;
                    const float top = b.topHeight();
                    boxes.push_back({{(b.min.x + b.max.x) * 0.5f, (top + b.base) * 0.5f, (b.min.y + b.max.y) * 0.5f},
                                     {(b.max.x - b.min.x) * 0.5f, (top - b.base) * 0.5f, (b.max.y - b.min.y) * 0.5f},
                                     glm::mat3(1.0f), b.color, false, b.material});
                }
                lights.clear();
                lights.push_back({ef.lightPos, glm::vec3(6.0f, 6.0f, 5.5f) * ef.lightPower, 30.0f});
                {
                    const auto wl = world.lights();
                    (void)selectLights(wl, ef.eye, 3, 40.0f, lightPick);
                    for (const std::size_t i : lightPick) lights.push_back({wl[i].pos, wl[i].color, wl[i].radius});
                }
                sp.lights = lights;
                renderer::renderScene(sp, boxes, std::span<const DrawBox>{});

                overlay.clear();
                const float asp = renderer::aspect();
                const float bar = 0.16f * ef.letterbox;   // cinema bars, in NDC-y
                if (bar > 0.0f) {
                    overlay.push_back({{-1.0f, 1.0f - bar}, {1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}});
                    overlay.push_back({{-1.0f, -1.0f}, {1.0f, -1.0f + bar}, {0.0f, 0.0f, 0.0f, 1.0f}});
                }
                if (ef.subtitleText && ef.subtitleAlpha > 0.0f && menu.settings().subtitles)
                    ui::drawSubtitle(overlay, ef.subtitleText, asp, bar, ef.subtitleAlpha, menu.settings().subtitleSize,
                                     menu.settings().subtitleBackground);
                {
                    constexpr std::string_view kHint = "SPACE / ESC: SKIP";
                    const float px = 0.0042f;
                    ui::drawText(overlay, kHint, {0.97f - ui::textWidth(kHint, px, asp), -0.97f + bar + 0.05f}, px, asp, {0.9f, 0.9f, 0.9f, 0.55f});
                }
                if (ef.fade > 0.0f) overlay.push_back({{-1.0f, -1.0f}, {1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, ef.fade}});
                drawFps(overlay, asp);
                renderer::drawOverlay(overlay);
                renderer::endFrame();
                ++frames;
                return;
            }
            const float   a      = static_cast<float>(alpha);
            const Weapon& weapon = *weapons[current];
            const Weapon* left   = (offhand && !interact.holding()) ? offhand.get() : nullptr;
            camera.fovDegrees = fovPrev + (fovCur - fovPrev) * a;
            camera.farPlane   = renderer::effectiveEnvironment(level.environment).farPlane;   // shortened by the view-distance setting
            ShakeOffset shakeOff = trauma.sample(a);
            const ShakeOffset fo = feel.sample(a);
            shakeOff.translation += fo.translation;
            shakeOff.rotation    += fo.rotation;
            shakeOff.translation *= menu.settings().shake;
            shakeOff.rotation    *= menu.settings().shake;
            const Vehicle* drv = vehicles.driven();
            const glm::vec2 recoilSum = drv ? glm::vec2(0.0f)
                                            : weapon.recoil().offset(a) + (left ? left->recoil().offset(a) : glm::vec2(0.0f));
            // In a vehicle the view rides on its heading, pitch and roll; the camera's own angles are relative to it.
            const glm::vec3 eyeP = drv ? vehicles.eye(a) : player.eyePosition(a);
            const glm::mat4 view = camera.view(eyeP, shakeOff, drv ? 0.0f : player.cameraRoll(a), recoilSum,
                                               drv ? drv->orientation(a) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
            const glm::mat4 proj = camera.projection(renderer::aspect());

            renderer::SceneParams sp;
            sp.view                = view;
            sp.projection          = proj;
            sp.viewmodelProjection = perspectiveReverseZ(glm::radians(65.0f), renderer::aspect(), 0.01f, 10.0f);
            sp.time  = std::chrono::duration<float>(Clock::now() - startTime).count();
            sp.env   = level.environment;
            sp.clearedGates = session.clearedGates();   // finished mission gates are drawn in a different tint
            sp.shake = trauma.shake() * menu.settings().shake;
            const FlashLimits limits = flashLimits(menu.settings().reduceFlashing);
            sp.flash = blind.sample(a);
            sp.flashCap        = limits.postFlashCap;
            sp.speedLinesRoll  = limits.speedLinesRoll;
            {
                static const MovementConfig moveCfg{};  // the player runs on the defaults
                // The speed lines start 10% above a vehicle's plain top speed, so they show when it boosts.
                // "Reduce flashing" also takes the low-health heartbeat out of the vignette.
                const float pulseHealth = limits.heartbeat ? health.health : PlayerHealth::kMaxHealth;
                sp.fx = drv ? computePostFx(drv->speed(), drv->topSpeed(), drv->boostTopSpeed(), sp.shake, pulseHealth, sp.time)
                            : computePostFx(player.horizontalSpeed(), moveCfg.sprintSpeed, moveCfg.maxSpeed, sp.shake,
                                            pulseHealth, sp.time);
            }

            boxes.clear();
            // 3D Player Character body (visible in shadows & when looking down)
            gfx::HumanoidPose playerPose;
            playerPose.position = player.position();
            playerPose.yaw      = camera.yaw();
            playerPose.time     = sp.time;
            playerPose.speed    = player.horizontalSpeed();
            playerPose.state    = player.state();
            playerPose.hideHead = true;  // prevent camera clipping inside head
            if (!drv) gfx::buildPlayerBodyBoxes(playerPose, boxes);
            vehicles.collect(a, boxes);

            combat.collect(a, boxes);
            effects.collect(a, boxes);
            effects.collectDecals(eyeP, boxes);
            interact.collect(a, boxes);

            // Doors are dynamic boxes: drawn only while closed (solid).
            for (const Block& b : world.blocks()) {
                if (b.door < 0 || !b.enabled) continue;
                const float top = b.topHeight();
                boxes.push_back({{(b.min.x + b.max.x) * 0.5f, (top + b.base) * 0.5f, (b.min.y + b.max.y) * 0.5f},
                                 {(b.max.x - b.min.x) * 0.5f, (top - b.base) * 0.5f, (b.max.y - b.min.y) * 0.5f},
                                 glm::mat3(1.0f), b.color, false, b.material});
            }

            lights.clear();
            // Room lights: the nearest few of the level's fixtures (kMaxLights is
            // 8 and muzzle/explosion lights need headroom).
            {
                const auto wl = world.lights();
                const LightSelection sel = selectLights(wl, eyeP, 4, 40.0f, lightPick);
                for (const std::size_t i : lightPick) lights.push_back({wl[i].pos, wl[i].color, wl[i].radius});
                statsInfo.lightsSubmitted = static_cast<int>(sel.picked);
                statsInfo.lightsTotal     = static_cast<int>(sel.considered);
            }
            auto flashLight = [&](const Weapon& w, Hand h) {
                if (!w.flashing()) return;
                const glm::vec3 muzzle =
                    glm::vec3(glm::inverse(view) * glm::vec4(muzzleLocal(w.stats(), h), 1.0f));
                lights.push_back({muzzle, glm::vec3(5.0f, 3.2f, 1.4f) * w.flashT() * limits.lightScale, 9.0f});
            };
            flashLight(weapon, Hand::Right);
            if (left) flashLight(*left, Hand::Left);
            if (const auto hl = vehicles.headlight(a)) lights.push_back(*hl);
            combat.collectLights(a, lights);
            effects.collectLights(a, lights);
            sp.lights = lights;

            viewBoxes.clear();
            if (drv) {
                vehicles.buildCockpit(a, camera.orientation({0.0f, 0.0f}), viewBoxes);
            } else {
                buildViewmodel(weapon, a, viewBoxes, Hand::Right, left != nullptr);
                if (left) buildViewmodel(*left, a, viewBoxes, Hand::Left, true);
                interact.buildHeld(a, viewBoxes);
            }
            const auto tCollected = Clock::now();
            if (menu.atMainMenu()) renderer::drawMenuBackground(sp.time);  // skip the 3D pass entirely
            else                   renderer::renderScene(sp, boxes, viewBoxes);
            const auto tScene = Clock::now();

            overlay.clear();
            const ui::Settings& hs = menu.settings();
            // HUD scale: each piece grows or shrinks about the edge of the screen it is attached to (top, bottom or the
            // centre), so it never leaves the screen at 150% or drifts into the middle at 75%.
            const glm::vec2 kTop{0.0f, 1.0f}, kBottom{0.0f, -1.0f}, kCentre{0.0f, 0.0f};
            const auto scaled = [&](glm::vec2 anchor, auto&& draw) {
                const std::size_t from = overlay.size();
                draw();
                scaleRects(overlay, from, anchor, hs.hudScale);
            };
            if (!menu.active()) {
                hud.build(weapon, left, effects, proj * view, renderer::aspect(), overlay, drv == nullptr, hs.hudOptions());
                const std::string grabKey = keyName(menu.settings().keys.key(Action::Grab));  // a string, not a view: keyName returns a temporary
                const bool holdingEnemy = enemies.heldIndex() >= 0;
                const bool staggeredInReach =
                    !holdingEnemy && !interact.holding() &&
                    enemies.findStaggered(player.eyePosition(1.0f),
                                          camera.orientation({0.0f, 0.0f}) * glm::vec3(0.0f, 0.0f, -1.0f)) >= 0;
                float shieldHp = 0.0f, shieldMax = 0.0f;
                if (holdingEnemy)
                    if (const Target* held = combat.targetAt(enemies.enemies()[static_cast<std::size_t>(enemies.heldIndex())].target)) {
                        shieldHp  = held->hp;
                        shieldMax = held->maxHp;
                    }
                if (!health.dead) {
                    // A vehicle in reach (or the one being driven) takes the prompt slot from the grab prompt.
                    VehicleHud vh;
                    if (drv) {
                        vh = vehicleHud(true, false, drv->type(), drv->speed(), drv->topSpeed(), drv->boostTopSpeed(),
                                        drv->boost01(), drv->boosting(), drv->boostLocked());
                    } else if (!holdingEnemy && !staggeredInReach && !interact.holding()) {
                        const glm::vec3 look = camera.orientation({0.0f, 0.0f}) * glm::vec3(0.0f, 0.0f, -1.0f);
                        if (const int vi = vehicles.enterable(player.eyePosition(1.0f), look); vi >= 0)
                            vh = vehicleHud(false, true, vehicles.at(static_cast<std::size_t>(vi)).type(), 0.0f, 0.0f, 1.0f, 0.0f, false, false);
                    }
                    if (!drv) {
                        scaled(kCentre, [&] {
                            Hud::seize(seizeHud(holdingEnemy, staggeredInReach, shieldHp, shieldMax, heldSeconds), grabKey,
                                       renderer::aspect(), overlay);
                            if (!holdingEnemy && !staggeredInReach && !interact.holding() && interact.canGrab() &&
                                vh.state == VehicleHudState::None)
                                Hud::prompt(grabKey, "GRAB", renderer::aspect(), overlay);
                        });
                        scaled(kBottom, [&] { Hud::momentum(momentumGauge(player.horizontalSpeed()), renderer::aspect(), overlay); });
                    }
                    // The "enter" prompt sits by the crosshair; the driving gauges sit on the bottom edge.
                    scaled(vh.state == VehicleHudState::CanEnter ? kCentre : kBottom,
                           [&] { Hud::vehicle(vh, grabKey, renderer::aspect(), overlay); });
                    // The objective marker and the mission gate under the crosshair: values from the session, rules in
                    // HudState (a marker is derived from the live state each frame, so a load resets it by itself).
                    {
                        const GameSession::ObjectiveTarget ot = session.objective();
                        const MarkerContext mc{ot.valid, drv != nullptr, health.dead, menu.active(), briefing.active(), levelComplete};
                        if (hs.objectiveMarker)
                            scaled(kTop, [&] {
                                Hud::objectiveMarker(objectiveMarker(player.position(), worldYaw(), ot.pos, ot.radius, mc), renderer::aspect(), overlay);
                            });
                        if (!drv && !levelComplete)
                            if (const GameSession::GateView gv = session.gateInView(eyeP, camera.orientation({0.0f, 0.0f}) * glm::vec3(0.0f, 0.0f, -1.0f)); gv.valid)
                                scaled(kCentre, [&] { Hud::gate(gv.text(), gv.cleared, renderer::aspect(), overlay); });
                    }
                    if (hs.damageArcs) scaled(kCentre, [&] { Hud::damageArcs(damageArcs.arcs(), renderer::aspect(), overlay); });
                    if (!drv) Hud::crosshairWarning(crosshairWarning(health.health, sp.time), renderer::aspect(), overlay);
                }
                if (!health.dead && !levelComplete && prompts.active() && hs.tutorialPrompts)
                    scaled(kTop, [&] { Hud::tutorial(prompts.text(), prompts.alpha(), renderer::aspect(), overlay); });
                if (!health.dead) {
                    if (levelComplete) {
                        scaled(kTop, [&] { Hud::objective("LEVEL COMPLETE", renderer::aspect(), overlay); });
                    } else if (objectiveMsgTime > 0.0f) {
                        scaled(kTop, [&] { Hud::objective(objectiveMsg, renderer::aspect(), overlay); });
                    } else if (const int s = session.hudSector(); s >= 0) {
                        const int total = enemies.totalInSector(s);
                        const int left  = enemies.aliveInSector(combat, s);
                        scaled(kTop, [&] {
                            Hud::objective("CLEAR THE SECTOR: " + std::to_string(total - left) + "/" + std::to_string(total),
                                           renderer::aspect(), overlay);
                        });
                    }
                }
            }
            if (!menu.active()) {
                Hud::vitals(health.health01(), health.armor01(), dmgFlash * limits.damageFlash, health.deathFade(),
                            health.dead, renderer::aspect(), overlay, hs.hudScale);
            }
            menu.draw(overlay);
            drawFps(overlay, renderer::aspect());
            if (dev.menuOpen)
                dev::drawMenu(dev, input::cursorNdc(), renderer::aspect(), overlay);
            if (!menu.active() || dev.consoleOpen || dev.menuOpen)
                dev::drawStats(dev, prof, statsInfo, renderer::aspect(), overlay);
            if (dev.consoleOpen)
                dev::drawConsole(console, renderer::aspect(), std::fmod(sp.time, 1.0f) < 0.5f, overlay);
            renderer::drawOverlay(overlay);
            {
                const auto tEnd = Clock::now();
                const auto ms = [](auto d) { return std::chrono::duration<float, std::milli>(d).count(); };
                dev::FrameProfile::ema(prof.collectMs, ms(tCollected - tFrame));
                dev::FrameProfile::ema(prof.sceneMs,   ms(tScene - tCollected));
                dev::FrameProfile::ema(prof.overlayMs, ms(tEnd - tScene));
                dev::FrameProfile::ema(prof.cpuMs,     ms(tEnd - tFrame));
                prof.boxes        = static_cast<int>(boxes.size() + viewBoxes.size());
                prof.overlayRects = static_cast<int>(overlay.size());
            }

            renderer::endFrame();
            ++frames;

            const auto now = Clock::now();
            if (now - lastReport >= std::chrono::seconds(1)) {
                log::info("{} ticks/s | {} fps | {} | {:.1f} m/s | {} {}/{} | {} particles",
                          ticks - lastTicks, frames - lastFrames, name(player.state()),
                          player.horizontalSpeed(), weapon.stats().name, weapon.ammo(),
                          weapon.magSize(), effects.particleCount());
                statsInfo.ticksPerSec  = static_cast<int>(ticks - lastTicks);
                statsInfo.fps          = static_cast<int>(frames - lastFrames);
                statsInfo.particles    = static_cast<int>(effects.particleCount());
                statsInfo.decals       = static_cast<int>(effects.decalCount());
                statsInfo.enemiesAlive = 0;
                for (const Target& t : combat.targets()) statsInfo.enemiesAlive += t.alive() ? 1 : 0;
                statsInfo.enemiesAwake  = enemies.activity().awake;
                statsInfo.enemiesAsleep = enemies.activity().asleep;
                {
                    const World::QueryStats q = world.queryStats();
                    statsInfo.worldQueriesPerSec  = static_cast<int>(q.queries);
                    statsInfo.worldBlocksPerQuery = q.queries ? static_cast<float>(q.blocksTested) / static_cast<float>(q.queries) : 0.0f;
                    world.resetQueryStats();
                }
                lastTicks = ticks; lastFrames = frames; lastReport = now;
            }
        },
        [] { return renderer::shouldClose(); });

    log::info("Exiting after {} ticks, {} frames", stats.ticks, stats.frames);
    return EXIT_SUCCESS;
}
