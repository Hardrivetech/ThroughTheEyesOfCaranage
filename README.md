[![Gemini PM Handoff](https://github.com/Hardrivetech/ThroughTheEyesOfCaranage/actions/workflows/pm-handoff.yml/badge.svg)](https://github.com/Hardrivetech/ThroughTheEyesOfCaranage/actions/workflows/pm-handoff.yml)
# Through the Eyes of Carnage

**Through the Eyes of Carnage** is a high-octane, hyper-kinetic first-person action game in the *Hardcore Henry* style, built on a custom C++23 engine. It features momentum movement, dual-wield and melee combat, enemy seize / human-shield / throw mechanics, multi-sector level progression, and an industrial cybergrind soundtrack.

**Status:** pre-alpha vertical slice (v0.1.0). See [`STATUS.md`](STATUS.md) for the current project report.

---

## Key Architectural Features

- **Custom C++23 engine** on OpenGL 4.6, with a small set of focused libraries instead of a commercial engine (see [Dependencies](#dependencies)).
- **Deterministic 60 Hz loop:** fixed-timestep simulation for consistent physics, combat timing and state updates.
- **O(1) particle and decal systems:** fixed memory pools for blood, sparks and world decals, with automatic culling and ring-buffer management.
- **3D spatial audio:** a custom mixer with distance attenuation, panning and occlusion, relative to the player camera.
- **Developer suite:** a unit-tested console command registry, a live dev menu and an F4 profiler.

---

## Current Feature Set (Vertical Slice)

- **Momentum movement:** sprint, slide, jump / vault, wall-run, ramps and ledges.
- **Combat:**
  - Hitscan weapons: Pistol, SMG and Shotgun.
  - A Rocket Launcher with explosions.
  - Fists and picked-up melee items (pipe, bat, barrel).
  - **Dual-wield:** an optional left-hand weapon, with a modifier key for left-hand actions.
- **Enemies:** melee (lunge), ranged (hitscan) and **Heavy** AI with line-of-sight, vision-cone and hearing checks. The Heavy shoots like the ranged enemy but is slow, turns slowly, has over three times the hit points and is much harder to stagger (Fists do not stagger a fresh one). It is drawn almost black and a little larger than the others so you can pick it out.
- **Seize / grab / human shield / throw:** a heavy melee hit staggers an enemy. A staggered enemy can be grabbed, used as a human shield that absorbs hitscan fire, or thrown to damage others.
- **3-sector level flow:** corridor, arena and pit. Clearing a sector opens its door or gate, clearing the pit completes the level, and checkpoints are placed along the way.
- **Player health:** health and armor with i-frames, plus a death and checkpoint-respawn flow.
- **Kodiak Island:** an open 1 km x 1.4 km basin (no streaming) ringed by stepped coastal rock and a freezing sea, cut by a frozen ravine with two vehicle-wide bridges, a road network, glacial ridges and cover, and six points of interest (docks, relay tower, fuel depot, cannery, radar station, old bunker). Stepping or driving into the sea puts you back at your last checkpoint. It has a mission, **Operation Blackout**: silence the radar station, which drops the lockdown on the relay tower, then clear the tower compound. The other four sites are optional, with loot behind their doors.
- **Operation Whiteout:** a second mission through a door in the HQ briefing hall: a snowbound mountain pass, one road north between rock walls. Break the Syndicate roadblock (a Heavy trooper and its squad; clearing it opens an armoury hut with loot), then take the stronghold at the far end (two Heavies and a garrison) to finish. The fuel depot and old bunker stand beside the road as optional garrisons.
- **Vehicles:** drive a **snowcat** (fast tracked recon, tight turns, climbs anything, turbo boost) or a **Syndicate jeep** (armoured truck, quicker on tarmac, wide turns, rams hard, slow on snow and ice) in first person. Roadkill at 10 m/s or more damages enemies in proportion to speed. Three are parked on the island.
- **Combat HUD:** a momentum gauge that fills towards sprint and turns crimson in the speed-line tier, a `[E] SEIZE` prompt for a staggered enemy, a human-shield integrity bar with the throw prompt, fading directional damage arcs around the crosshair, and a heartbeat vignette and crosshair warning below 25 HP.
- **Objective marker and gates:** a compass strip at the top of the screen shows a diamond and the distance in metres to the level's current objective (on the island, the radar station first, then the relay tower); it hides when you are among the guards, driving, dead or in a menu. Looking at a hub mission gate shows its level and `[CLEARED]` once you have finished that mission.
- **Menus:** the main menu (New Game, Continue, Select Level / Hub, Settings, Quit) and the pause menu (`Esc`: Resume, Load Last Checkpoint, Save Checkpoint, Restart Level, Settings, Quit to Main Menu), usable by mouse or keyboard (`Up`/`Down` or `W`/`S`, then `Enter` or `Space`). Rebindable keys are saved to `carnage_settings.ini`.
- **Saves:** checkpoint and mission-progress saves (below).

---

## Project Structure

```text
src/
├── core/         # Fixed-timestep loop, renderer, input, spatial audio, memory, logging
├── dev/          # Header-only command console, DevState and dev UI overlays
├── game/         # Movement, camera feel, weapons, combat, enemy AI, vehicles, interaction, triggers, world, level loader, session flow (levels, saves, menus, briefings; no GL)
├── gfx/          # Meshes, shaders, humanoid model, particle system and decals
└── ui/           # Menus and text rendering
sdk/              # MIT-licensed modding headers, sample configs, and level/briefing templates
assets/           # Shaders, meshes, audio, levels (assets/levels/*.lvl) and briefings (assets/briefings/*.brf)
third_party/      # Vendored single-header libraries (stb_image, miniaudio)
tests/            # Catch2 unit tests
CMakeLists.txt    # CMake configuration
```

---

## Level Files

Levels are plain-text `.lvl` files in `assets/levels/`, one record per line, so they can be edited without touching C++. The shipped level is `assets/levels/level01_escape.lvl` (three sectors: corridor, arena and pit).

```text
# record key=value key=value ...      (vectors are comma-separated, '#' starts a comment)
level   name=level01_escape
spawn   pos=0,0,10
spawn   name=from_level01_escape pos=0,0.2,40 yaw=0      # a named arrival point
block   min=-6,-75 max=6,15 top=0 material=tile color=0.38,0.38,0.36
block   min=10,-100 max=14,-84 h0=3.5 h1=0 axis=z          # a ramp
block   min=-3,-76 max=3,-75 top=4.8 visible=0 door=0      # a door
light   pos=0,4.4,-5 color=9,7.4,5.4 radius=16
target  pos=0,0,2 patrol=2
enemy   pos=0,0,-6 type=melee sector=0                     # type=melee, ranged or heavy (kind= also works)
pickup  kind=pipe pos=1.6,0.06,4 yaw=0.4
trigger when=sector_cleared sector=0 do=open_door door=0
trigger when=enter min=-16,-1,-92 max=16,6,-77 do=checkpoint point=0,0,-80
trigger when=sector_cleared sector=2 do=complete
trigger when=enter min=-2,-1,-57 max=2,4,-55 do=portal level=level01_escape   # a mission gate
trigger when=enter min=-4,-1,-32 max=4,4,-26 do=prompt time=10 clear_on=wall_run text="SPRINT + JUMP AT A WALL TO WALL-RUN"
```

**Materials and weather:** `mat=<name>` on a `block` (flat block, ramp or door) picks its surface (`material=` is the older spelling; leave it out for `concrete`). Textured outdoor set: `concrete_worn`, `metal_rusted`, `asphalt_wet`, `snow_packed`, `hazard_trim` (yellow/black stripes with a slow chase light, for doors and wall-run lanes) and `grate_industrial`; `portal` is an animated glow for mission gates. These are sampled in world space, so a block of any size gets the same texel density, and the block's `color` tints the texture (the default 0.6 grey leaves it unchanged). An unknown name keeps the block as `concrete` and reports an issue. The textures are generated at startup; to replace one, put `assets/textures/<name>_albedo.png`, `_normal.png` or `_mask.png` (roughness, metallic, AO, glow in R, G, B, A) next to it. `environment snow=0..1` lets snow settle on upward-facing concrete, metal and tarmac (0, the default, is none). `environment fog=r,g,b` (each 0..1) sets the colour of the horizon, the distance haze and the sky overhead, for example a cold white `0.80,0.84,0.88` for a snowstorm; leave it out for the default dusty tan. Snow does not settle on `steel`, `tile` or `hazard_trim`, which makes them good for a road that must stay dark in a snowy level.

**Vehicles, hazards and water:** `vehicle type=snowcat|syndicate_jeep pos=x,y,z [yaw=<degrees>]` parks a drivable vehicle on the ground at `pos` (inside an `include` it is turned and moved with the piece, like everything else). `trigger when=enter ... do=respawn` is a hazard volume: whoever is inside it every tick (the freezing sea) is put back at the last checkpoint, and a vehicle in it goes back to where it was parked. `mat=water_ice` is the deep freezing-water surface (animated ripples and ice floes, shader only); it is not a weathered material, so snow never settles on it.

**Tutorial prompts** (`do=prompt`) show a short hint when the player enters a volume. The text fades after `time` seconds, or sooner once the player does what it teaches (`clear_on=jump|slide|vault|wall_run|fire|grab|throw`). `{name}` placeholders show the player's current key for an action (`{grab}`, `{sprint}`, `{weapon1}`, `{lmb}`, ...). The loader checks the text, so a typo'd placeholder, a character the HUD font can't draw, or a line that is too long (90 characters once keys are filled in) is reported instead of showing garbage.

**Spawn points and portals:** a `spawn` without a name is the level's default start. Named spawns (`name=from_level01_escape`) are the places other levels send you to, and `yaw=` is the facing in degrees (0 faces north, -Z; 90 faces -X). A `do=portal level=<id> [spawn=<name>]` trigger loads another level when the player walks into its volume, arriving at that spawn. Entering a level always resets your checkpoint to the arrival point, so a checkpoint never carries over between levels.

**Level transitions:** put `next_level=<id>` (and optionally `next_spawn=<name>`) on the `level` record to continue into `assets/levels/<id>.lvl` when the level is completed (by clearing its `complete` sector or the `win` console command). Without it the game returns to the main menu. If the next level can't be loaded the game logs an error and falls back to the menu. Add `briefing=<id>` to play a briefing (below) first. Completing a level first plays the helicopter pickup cutscene (see the HQ section), then the briefing, then the next level.

---

## Kodiak HQ (the mission briefing headquarters)

`assets/levels/kodiak_hub.lvl` (the level id is still `kodiak_hub`) is Operations Manager Maya Vance's HQ, the hub between missions: one level with an outdoor half and an indoor half, and no streaming.

```text
OUTDOOR  helipad (south) -> courtyard (a small training course) -> training yard (east, door 1) -> gate: Proving Ground (practice range)
INDOOR   briefing hall (north, door 0): the mission table, and three mission doors on the back wall:
           Level 01 - Escape  |  Operation Blackout (the open island)  |  Operation Whiteout (the mountain pass)
```

- Doors open by themselves when you walk up to them (an `enter` trigger with `do=open_door`), from either side. Each zone has a checkpoint.
- The glowing gates are portals. `kodiak_range.lvl` is a small practice level (targets, enemies, pickups, cover) with a gate back to the hub.
- The flow: new game -> Level 01 -> **helicopter pickup** -> its briefing -> the HQ helipad -> walk into the briefing hall and pick a mission door. Every mission ends the same way. Quitting to the main menu always makes New Game start Level 01 again; Continue and Select Level use the save.
- **The pickup cutscene.** When a mission is completed the screen no longer just fades to black: Vance flies in by helicopter, lands in front of you, slides the door open and takes you to HQ (about 15 seconds, subtitled, with a rotor sound; `Esc`, `Space` or `Enter` skips it). The helicopter and Vance are drawn from boxes and the camera is scripted (`src/game/Extraction.hpp`); the mission is recorded and autosaved the moment it starts. A level names where it plays with `spawn name=pickup pos=... yaw=...` (the player stands there, the helicopter lands 14 m ahead; keep 6 m of flat bare ground round the landing spot); without one it lands 14 m ahead of wherever you were standing. **Level 01 is all indoors, so it plays a rescue instead:** Vance walks in along a route of spawns `rescue_0`, `rescue_1` ... down to the pit, grabs you by the wrist and pulls you out, and the helicopter waits in an evacuation yard (its `pickup` spawn) just beyond the pit.
- A mission door whose mission you have finished glows gold instead of cyan (and says `[CLEARED]` when you look at it).
- Missions end at the `helipad` spawn: set `next_level=kodiak_hub next_spawn=helipad` on a mission's `level` record.
- At startup the game checks the whole network (every portal and `next_level` target exists, every arrival spawn exists, every briefing loads, every level has a way back) and logs anything broken.

---

## Briefings

A briefing is a skippable lore screen shown between levels: a few "beats", each with an optional background image and a few lines of text that type out on screen. Files live in `assets/briefings/<id>.brf`, in the same plain-text style as levels, so they can be edited without touching C++. The shipped example is `assets/briefings/level01_outro.brf` (placeholder lore, rewrite it freely).

```text
briefing name=level01_outro title="LEVEL 01 - ESCAPE" music=1
beat text="You made it out of the facility.\nNobody was supposed to." sfx=impact hold=3
beat text="Every door behind you is sealed." image=briefings/level01_a.png hold=4
```

- `text` is up to 360 characters and 8 explicit lines (`\n` is a line break); long lines word-wrap automatically. Only characters the HUD font can draw are allowed (letters, digits and `. - + : ! % / < > [ ] , _ = ( ) ' ? * ; | @ ~`).
- `image` is optional and relative to `assets/` (`.png`, `.jpg`, `.jpeg`, `.bmp`). A missing image shows a plain dark background and logs a warning.
- `hold` is how many seconds a beat stays after its text has finished appearing (default 4). `sfx` is `none`, `click`, `impact` or `explosion`. `music=1` plays the title-screen track while the briefing runs.
- **Controls:** `SPACE` / `ENTER` finish the text, then move to the next beat; `ESC` skips the whole briefing at any time. `SPACE` / `ENTER` are ignored for the first 0.3 s so keys mashed at the end of a fight don't skip it by accident.
- To preview one in game, open the console and run `briefing <id>`, then close the console.

Malformed lines are skipped and reported in the log (`file:line: message`), exactly like level files.

The loader (`src/game/Level.hpp`) never aborts on a bad line: it skips the line, logs `file:line: message`, and keeps loading. It also rejects typo'd keys, and drops triggers that could never work (a door id that doesn't exist, or a sector with no enemies). See the header for the full record reference.

---

## Saves

The game saves automatically to `saves/slot1.sav` when you reach a checkpoint, go through a portal, or finish a mission, and the pause menu's **Save Checkpoint** writes it on demand. **Continue** on the main menu loads it; **Select Level / Hub** unlocks once Level 01 is complete. **New Game** starts Level 01 again but keeps your finished missions.

A save holds your last checkpoint, health and armor, weapons and ammo, the off-hand weapon, and the missions you have completed. It does **not** hold the state of the world: loading rebuilds the level and puts you at the checkpoint, so enemies, doors and cleared sectors start fresh.

The file is plain text in the same `key=value` style as the level files, one `save` line (it is safe to edit):

```text
save version=1 level_id=kodiak_hub spawn_pos=0,0.2,40 spawn_yaw=0 health=80 armor=25 weapons=fists,pistol,smg active_weapon=pistol ammo=pistol:7,smg:30 completed_levels=level01_escape
```

A missing, empty or damaged save is reported in the log (`[WRN]`) and ignored; out-of-range values are clamped and unknown weapons dropped. `saves/` is git-ignored.

---

## Controls

Default bindings (all rebindable in the settings menu):

| Action | Key |
|---|---|
| Move | `W` `A` `S` `D` |
| Sprint | `Left Shift` |
| Crouch / slide | `C` or `Left Ctrl` |
| Jump / vault | `Space` |
| Fire right hand | Left mouse button |
| Fire left hand (when dual-wielding) | Right mouse button |
| Reload right / left | `R` / `Q` |
| Left-hand modifier | `Left Alt` |
| Weapons | `1` Fists, `2` Pistol, `3` SMG, `4` Shotgun, `5` Rocket Launcher |
| Grab / throw | `E` |
| Respawn | `T` |

**In a vehicle:** `E` boards the vehicle you are near and looking at (it must be nearly stopped) and leaves it again if there is room and you are slow and on the ground (the driver's side first, then the other sides; it says so if it cannot). `W` / `S` throttle and brake (the same key reverses once stopped), `A` / `D` steer (less at speed), `Space` handbrake and drift, `Left Shift` turbo (needs the throttle; the tank drains, then refills when off). The mouse turns your head up to 110 degrees either way. Weapons are put away; dying, falling in the sea, or loading a save always leaves you on foot.

Developer keys: `` ` `` (backtick) opens the console, `F3` toggles the dev menu and `F4` shows the performance profiler.

### Console commands

- `god`: toggle invulnerability
- `infammo`: infinite ammunition
- `noclip`: fly through geometry (`Space` ascend, `Ctrl` descend, `Shift` fast)
- `freeze`: toggle enemy AI updates
- `stats`: render telemetry and performance readouts
- `spawn <melee|ranged|heavy> [n]`: spawn enemies
- `kill_all`: kill all active enemies
- `tp x y z` / `tp <spawn name>`: teleport the player to coordinates or to one of the level's spawns (`tp` with a bad name lists them)
- `open_door <id>` / `close_door <id>`: control doors and gates (an unknown id lists the level's doors)
- `timescale <val>`: scale simulation speed
- `win`: trigger level completion (the helicopter pickup, then the level's briefing, then the HQ helipad)
- `level <id> [spawn]`: jump to a level, e.g. `level kodiak_hub`, `level kodiak_range from_kodiak_hub`
- `briefing <id>`: preview a briefing from `assets/briefings/`
- `save [slot]` / `load [slot]`: write or load a save (slots 1-9, default 1). `load` rebuilds the saved level at its checkpoint
- `progress`: list the completed missions and whether the hub is unlocked
- `vehicle` / `vehicle <n>`: list the level's vehicles, or teleport beside one (then press `E`)

---

## Dependencies

| Dependency | Version | How it is obtained |
|---|---|---|
| C++23 compiler | GCC 13+, Clang 16+ or MSVC 2022 | system |
| CMake | 3.24+ | system |
| Ninja | any recent | system (recommended generator) |
| OpenGL | 4.6 capable GPU and drivers | system |
| Python 3 + `jinja2` | any recent | system; needed to generate the GLAD loader at configure time |
| GLFW | 3.4 | CMake `FetchContent` |
| GLM | 1.0.1 | CMake `FetchContent` |
| GLAD2 | v2.0.8 | CMake `FetchContent` |
| stb_image, miniaudio | vendored | `third_party/` |
| Catch2 | v3.7.1 | CMake `FetchContent`, only when tests are enabled |

`FetchContent` downloads GLFW, GLM, GLAD2 and (for tests) Catch2 on the first configure, so that step needs network access.

---

## Building from Source

### Linux

```bash
git clone https://github.com/Hardrivetech/ThroughTheEyesOfCaranage.git
cd ThroughTheEyesOfCaranage

# Configure and build
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Run (from the repo root, so carnage_settings.ini is written there)
./build/Carnage
```

### Windows

```bat
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build\Carnage.exe
```

On Windows with MinGW the C++ runtime is linked statically, because the engine replaces global `operator new/delete` (`src/core/Memory.cpp`).

Assets are loaded from the source tree's `assets/` directory. Its path is baked into the binary at configure time (`CARNAGE_ASSET_DIR`).

### Running the tests

```bash
cmake -B build-tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCARNAGE_BUILD_TESTS=ON
cmake --build build-tests --target CarnageTests
ctest --test-dir build-tests --output-on-failure
```

---

## Soundtrack & Identity
The aggressive industrial death metal and cybergrind soundtrack is composed and produced by **Byt3TuneZ**.

---

## License
**Through the Eyes of Carnage** uses a split-licensing model by **Hardrive Technologies / Drive-By Studios** ([hardrivetech.net](https://hardrivetech.net)):

- **Core Engine, Game Code, Levels, Briefings & Soundtrack (Byt3TuneZ):** Proprietary — **All Rights Reserved** (see [`LICENSE`](LICENSE)). Unauthorized copying, commercial redistribution, or asset extraction is prohibited.
- **Modding SDK (`sdk/` & Modding Templates):** Licensed under the **MIT License** (see [`sdk/LICENSE`](sdk/LICENSE)), allowing players and creators to build, modify, and share community mods and custom configurations.
- **Third-Party Libraries:** Open-source attributions are listed in [`third_party_licenses.txt`](third_party_licenses.txt).
