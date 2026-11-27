# Project Status Report: *Through the Eyes of Carnage*

**Date:** 2026-11-27
**Repo:** github.com/Hardrivetech/ThroughTheEyesOfCaranage, branch `main`. All work up to `6970b6f` is committed and pushed; this status update follows it.
**Studio:** Hardrive Technologies / Driveby Studios
**Genre:** High-octane first-person shooter in the *Hardcore Henry* style
**Stack:** Custom C++23 engine, OpenGL 4.6, GLFW 3.4, GLM 1.0.1, GLAD2. Vendored stb_image and miniaudio. Catch2 v3.7.1 for tests. CMake with Ninja.

---

## Summary for the Project Manager

**Where we are.** A pre-alpha vertical slice (v0.1.0). The engine, combat, level pipeline, menus and saves are built and automatically tested. A player can go: main menu -> Level 01 (escape gauntlet) -> briefing -> Kodiak Island hub -> mission gates, and can save, continue and pause. The open-world Kodiak Island map exists as a first skeleton (about 1 km by 1.4 km, two points of interest).

**The one thing that matters most: nobody has played it.** Everything is verified by 362 automated tests and by rendering still frames on a real GPU. No person has run the game with a keyboard, mouse and speakers. Feel, balance, audio and the real flow through the menus are untested by a human. The next real milestone is a **playtest**, and several decisions below depend on it.

**This reporting period** (since the last status, three work packages, all done):

| Work package | Outcome |
|---|---|
| Floor flicker and snow on indoor floors (P0) | **Fixed and guarded by tests.** The flicker was two surfaces at the exact same height. Indoor floors no longer get snow. Distant surfaces no longer flicker either (new depth buffer scheme). |
| Checkpoint and progression saves (P1) | **Done.** Auto-saves at checkpoints, portals and level completion; Continue, Save and Load work; damaged save files are handled safely. |
| Combat HUD and menu upgrade (P1) | **Done.** Momentum gauge, seize and human-shield display, damage direction arcs, low-health warning; new main and pause menus with mouse and keyboard. |

**Health at a glance**

| Area | Status |
|---|---|
| Automated tests | **362, all passing** (Debug and Release, three random orders) |
| Compiler warnings | **0** |
| Build | Clean on Linux; Windows cross-build exists (added by another contributor) but was not run on Windows |
| Content | Thin: one real mission, a hub, a practice range, an island skeleton |
| Game balance | **Deliberately untouched** until a playtest |
| Overall risk | **Medium**, driven by "no human playtest yet" and thin content, not by engineering quality |

---

## Decisions and Input Needed

1. **Can someone play through the current build and report back?** This is the single biggest blocker. It unblocks balance tuning, hub and island layout, and confirms the new menus, saves and HUD actually work on screen. (Rebuild first: the `build/Carnage` binary in the repo folder is older than the latest work.)
2. **Throw control.** Throwing a human shield is on the **E** key (the Grab key), not the left mouse button. The HUD shows the real bound key. Do you want left mouse to throw as well? It would change combat feel, so it needs a design decision and a playtest.
3. **Next content priority:** a second mission, new enemy types, or a boss? Is there a target date for a demo? (This decides where the next work goes.)
4. **Target platforms:** Windows only, or Linux too? Should the Windows playtest zips stay in the repository (they are large binaries)?
5. **Briefing text.** The committed briefing text, images and its heading are placeholders until the narrative owner signs off. Who owns this?
6. **Hub progress display.** Should finished missions be shown on the hub gates (marked cleared, or others locked)? Today only the Select Level menu entry is gated.

---

## Roadmap Status

| Item | State |
|---|---|
| Repo hygiene, line endings, build artifacts, README | Done |
| Unit tests for movement, combat, world | Done |
| Level data moved out of code into plain-text files | Done |
| Tutorial prompts and level transitions | Done |
| Skippable lore briefings | Done |
| Kodiak hub, portals, level network checker | Done |
| Performance: spatial grid for world queries (about 157x faster rays) | Done |
| Performance: far-away enemies and lights sleep | Done |
| Modular level pieces (`include`) and open-world fog and shadows | Done |
| Procedural industrial materials, snow, animated gates (Phase 4) | Done |
| Floor flicker, indoor snow, depth precision (Milestone 1) | **Done** |
| Checkpoint and progression saves (Milestone 2) | **Done** |
| Combat HUD and menu upgrade (Milestone 3) | **Done** |
| Human playtest | **Not started (blocker for tuning)** |
| Balance tuning | Waiting on the playtest |
| More missions, enemy types, boss | Not started |
| Remaining island points of interest (fuel depot, cannery, radar, bunker) | Not started (sites reserved) |
| CI (automatic builds and tests) | Not started (local build and release scripts exist) |

---

## Risks

| Risk | Likelihood / impact | Mitigation |
|---|---|---|
| Feel and balance are wrong; the live game has never been played | High / High | Run a playtest next; balance numbers were intentionally left untouched |
| New menu, save and HUD wiring has only been tested as logic, not in the live loop | Medium / Medium | Playtest checklist below; the logic itself has 100+ dedicated tests |
| Thin content: one real mission behind three hub gates | High / Medium | Prioritise a second mission (decision 3) |
| Windows build never run on Windows | Medium / Medium | Have someone run the Windows playtest build |
| `main.cpp` keeps growing (1290 lines) and holds the whole game loop | Medium / Low now, rising | Schedule a refactor before adding large features |
| Dark, noisy interiors (hub command post, Level 01) | Medium / Low | Art pass; Level 01 still uses the older materials |

---

## Suggested Playtest Checklist (for whoever plays)

1. Start from the main menu: New Game; walk Level 01 and finish it; read the briefing; arrive at the hub.
2. Die once on purpose; confirm the checkpoint reload.
3. Quit to the main menu; confirm **Continue** appears and shows the saved level; load it.
4. Pause (`Esc`): try Save Checkpoint, Load Last Checkpoint, Restart Level; try the keyboard (Up/Down, Enter).
5. Use a hub gate to the island; walk the road; look for flickering floors or odd snow.
6. In a fight: check the momentum bar while sprinting, the damage arrows when shot, the pulse below 25 HP, the seize prompt on a staggered enemy, and the shield bar while holding one.
7. Note anything that feels wrong: movement, damage, enemy toughness, weapon feel, menu behaviour.

---

## Recommended Next Steps (priority order)

1. **Human playtest** using the checklist above, and log findings.
2. **Tune balance** from that playtest (enemy damage and speed, throw damage, weapon feel). This is the first time the numbers can change.
3. **Content:** give the island a mission objective, fill its reserved sites, add enemy variety and a boss (depends on decision 3).
4. **Hub and art pass:** brighten the dark interiors, refine layout and lighting, finalise briefing text and images.
5. **Split up `main.cpp`** so level switching, saves and menu actions are easier to test.
6. **CI** so builds and tests run automatically on Linux and Windows.

---

# Technical Detail

## Overall Stage
**Vertical slice, pre-alpha (v0.1.0).** Flow: main menu -> Level 01 (escape gauntlet) -> briefing -> Kodiak Island hub -> mission gates (Level 01, practice range, open island). The island is a single contiguous basin with modular points of interest, no streaming.

## Health Check (verified 2026-11-27)
| Item | Result |
|---|---|
| Unit tests | **362 test cases, all passing.** On a fresh checkout of the commit: 100% pass in Debug and Release, stable in 3 random orders, and via `ctest` |
| Compiler warnings | **0** in project code (game and tests, Debug and Release, GCC on Linux) |
| Working tree | Clean. `saves/` (player saves) and `build-*/` are git-ignored |
| Game launched or played | **Not played.** Offscreen frames of the world, the combat HUD and both menus were rendered through the real renderer on the GPU (RX 6700 XT, Mesa, GL 4.6): shaders compile with no GL errors and the images were inspected. Input, audio, feel, and the live game loop (including the save, Continue and pause-menu actions in `main.cpp`) are unverified; only their logic is unit-tested |
| Linux binary | `build/Carnage` in the repo folder predates the latest work; rebuild before playing |
| Code size | About 14.0k lines in `src/` and 9.8k in `tests/`. Largest: `main.cpp` 1290, `Renderer.cpp` 856, `Level.cpp` 644 |
| Open TODO/FIXME markers | None |

## Completed Features
- **Engine:** fixed 60 Hz timestep loop, custom global allocator, rebindable input saved to an INI settings file, PBR-style renderer (materials, shadows, sky, post-processing, room lights), O(1) particle pool and decal ring buffer.
- **Audio:** 3D spatial mixer with distance attenuation, panning and occlusion. One music track (*Steel and Sinew* by Byt3TuneZ), which also plays during briefings.
- **Player:** momentum movement (sprint, slide, jump and vault, wall-run, ramps, ledges), camera feel (trauma shake, recoil), viewmodel, HUD, health with armor and i-frames, death and checkpoint respawn.
- **Combat:** hitscan and melee, five weapons (Fists, Pistol, SMG, Shotgun, Rocket Launcher with explosions), dual-wield, throwable and swingable pickups (pipe, bat, explosive barrel).
- **Enemy AI:** melee (lunge) and ranged (hitscan) enemies with line-of-sight, vision cone and hearing, plus **seize -> human shield -> throw** on staggered enemies.
- **Data-driven levels** (`assets/levels/*.lvl`, plain text, shared parser in `src/core/Record.hpp`): blocks (flat and ramps), doors, lights, targets, enemies, pickups, triggers (open door, checkpoint, complete, tutorial prompt, portal) and spawns. The loader skips malformed lines with `file:line: message`, rejects typo'd keys, and drops triggers that could never work.
- **Tutorial prompts:** `do=prompt` triggers show a hint that fades on a timer or once the player does the taught action; `{action}` placeholders show the player's current keys. Level 01 has 11 prompts.
- **Level transitions and briefings:** `next_level`, `next_spawn` and `briefing` on the level record; skippable lore screens (`assets/briefings/*.brf`) with typewriter text, optional images and sound. A failed load falls back to the menu.
- **Kodiak hub and level network:** `kodiak_hub.lvl` (landing pad, plaza, command post, east yard) with three animated portal gates; `kodiak_range.lvl` practice level. `LevelGraph` checks every portal, `next_level`, spawn and briefing at startup.
- **Performance:** a uniform-grid broadphase for world queries (bit-identical results, about 157x faster rays and 387x faster collision at 3000 blocks), and AI sleep/wake with light culling (wake 50 m, sleep 65 m; `EnemyConfig` untouched).
- **Modular levels and open-world environment:** an `include` record places POI files with offset and quarter-turn rotation, with cycle and collision reporting; `environment visibility= far= shadow= snow=` sets fog, far plane, shadow reach and weather per level.
- **Kodiak Island** (`kodiak_island.lvl`): 1 km x 1.4 km basin with roads, ridges, boulders, 21 lights, 17 enemies and two POIs (docks, relay tower). Reached from Level 01 and from the hub.
- **Materials and shaders:** six texture-backed materials (`concrete_worn`, `metal_rusted`, `asphalt_wet`, `snow_packed`, `hazard_trim`, `grate_industrial`) and an animated `portal`, chosen with `mat=<name>`; textures are generated on the CPU and can be replaced from `assets/textures/`. Triplanar world-space sampling, snow on upward-facing weathered surfaces, animated hazard and portal light, speed lines and crimson vignette.
- **Floor and depth fixes:** no two drawn top faces share a plane (roads sit 2 cm above the ground; overlapping footprints were carved apart), enforced by `LevelAudit` (`findCoplanarTops`, `findSnowyInteriors`) in the tests. Interiors (hub command post, docks warehouse) have their own tile floors so snow does not settle indoors. The camera uses a reversed-Z projection: at 1 km the old projection could not separate surfaces closer than 1.6 m, the new one separates 1 mm.
- **Saves** (`src/game/SaveSystem`): one `save` record at `saves/slot<N>.sav` (slots 1-9): level, last checkpoint, health and armor, weapons and ammo, off hand, completed missions. Written on a checkpoint, a portal, a level transition and a level completion, and by the pause menu or `save [slot]`; read by Continue or `load [slot]`. It never stores entity state, so a load rebuilds the level at the checkpoint. Missing, empty, oversized, binary or mangled files are rejected with a `[WRN]` (a fuzz test checks every truncation and byte change); out-of-range values are clamped and unknown weapons dropped. Completed missions persist across New Game and unlock Select Level / Hub.
- **Combat HUD** (`src/game/HudState` rules, `Hud.cpp` drawing): momentum gauge (full at twice sprint speed; the overdrive tier starts where the speed lines do), `[E] SEIZE` prompt, human-shield integrity bar with the throw prompt, fading directional damage arcs, and below 25 HP a heartbeat vignette and pulsing crosshair brackets. Crimson / amber / steel palette.
- **Menus:** main (New Game, Continue with the saved level shown, Select Level / Hub, Settings, Quit) and pause (Resume, Load Last Checkpoint, Save Checkpoint, Restart Level, Settings, Quit to Main Menu). Mouse and keyboard (`Up`/`Down`/`W`/`S` + `Enter`/`Space`, `Esc` resumes); unavailable rows are dimmed and cannot be chosen.
- **Dev tools:** backtick console (`god`, `infammo`, `noclip`, `freeze`, `stats`, `spawn`, `kill_all`, `tp`, `open_door`/`close_door`, `level`, `briefing`, `save`/`load [slot]`, `progress`, `timescale`, `win`, and others), F3 dev menu, F4 profiler.
- **Tests:** 362 cases across movement, combat and weapons, levels, prompts, briefings, the hub, broadphase, sleep/wake, includes, materials and textures, post effects, the floor audit and depth, saves, the HUD state and the menus. Each work package's tests were mutation-checked (deliberate bugs injected to confirm the suite catches them).

## Work Done in This Roadmap
| Commit | What |
|---|---|
| `a62c8ce` | Repo hygiene: line endings, untracked build artifacts, README rewrite |
| `3afa3ac` | Unit tests for World, Movement, Combat and Weapons |
| `23e6936` | Level data moved out of C++ into `level01_escape.lvl` and a loader |
| `2f71356` | Tutorial prompts and level-completion transitions |
| `f2b1946` | Fix: jumping under low ceilings shoved the player sideways |
| `68bd54b` | Skippable lore briefings |
| `e97f65b` | Kodiak hub, portals, named spawns, level network checker |
| `63c6952` | Phase 1: broadphase grid for `World` queries |
| `b1d2de7` | Phase 2: enemy sleep/wake and light culling |
| `5f673d4` | Phase 3: modular `.lvl` includes, environment record, shadow/fog tuning, Kodiak Island skeleton and POIs |
| `a8c6dd5` | Phase 4: procedural industrial materials, triplanar world shader, snow, animated portal/hazard, post effects, **fix: floors were lit from below** |
| `1a2ab61` | (another contributor) Windows cross-build, packaging and the briefing content |
| `a24deb6` | Milestone 1: fix z-fighting and interior snow; reverse-Z depth; level audit |
| `124d5b8` | Milestone 2: checkpoint and mission-progress saves (`SaveSystem`) |
| `dab7ada` | Restore the briefing header the rewrite dropped |
| `ed6bdb3` | (another contributor) Milestone 3: combat HUD state, low-health pulse, menu rows, `scripts/release.sh` |
| `643286e` | Milestone 3 follow-up: fixes `throwReady` (a mutation-test value was committed in `ed6bdb3`), a menu refocus edge case, tests, README |
| `6970b6f` | STATUS.md update |

**Bugs found and fixed this roadmap:** the ceiling shove; `World::setDoorOpen(-1)` disabling every ordinary block; the player starting at the controller's default position; enter-triggered doors announcing "SECTOR CLEARED"; a POI spawn 0.3 m above ground; **all floors were lit as if facing down** (a shader sidedness bug found by rendering real frames, which unit tests could not see); road slabs coplanar with the ground (flicker); and an injected-bug value that slipped into commit `ed6bdb3` (fixed in `643286e`).

## Known Issues and Tech Debt
1. **Balance is untuned.** `EnemyConfig` in `src/game/Enemy.hpp` is labelled "all values are untuned guesses", and weapon, movement and throw numbers are unreviewed. Deliberately untouched until a playtest.
2. **Unverified in the live game.** The tutorial HUD, briefing backdrop and text layout, audio, portals, level switching, and the save / Continue / pause-menu wiring in `main.cpp` compile and their logic is unit-tested, but none of it has been seen or heard in a running game.
3. **Hub and range are first passes.** Layout, dimensions, lighting and pacing were authored from the level format alone.
4. **Briefing text and heading are placeholders.** The four-beat briefing and its images are committed; the title is a stand-in.
5. **`main.cpp` is large** (1290 lines) and holds the whole game loop, level switching, save handling and console commands.
6. **Build needs the network.** CMake fetches dependencies through FetchContent, and GLAD generation needs Python with jinja2.
7. **Saves are checkpoint-only.** Loading rebuilds the level, so enemies, doors and cleared sectors start fresh (by design). Hub gates are not visually locked or marked cleared; only Select Level / Hub is gated. One autosave slot; slots 2-9 are console-only. The weapon list is stored but every weapon is always available (no unlock mechanic exists).
8. **The throw key is the grab key (`E`), not the left mouse button.** Left mouse still fires the weapon while holding a shield. The shield HUD shows the real bound key; its "READY / GRIP" pip is cosmetic (the throw has no charge).
9. **Coplanar faces are prevented only in the shipped levels.** Reverse-Z fixes distance flicker, but two faces in exactly the same plane would still z-fight at any distance; the audit tests catch this for shipped levels, and new levels must keep to the rule.
10. **The shader has no notion of a roof**, so snow settles on any upward-facing weathered surface in a level that sets `snow=`. Shipped levels use tile for interiors and a test enforces it; new levels must follow suit.
11. **Interiors are dark and noisy** (hub command post, Level 01), and Level 01 still uses the older materials. Grating is opaque (holes are drawn dark, not see-through, and solid for collision).

## Not Yet Started or Missing
- More mission levels. Only Level 01 is a real mission; the hub's gates lead to it, the practice range and the open island (two POIs, no mission objective yet).
- The remaining Kodiak POIs (the island file reserves sites for a fuel depot, cannery, radar station and old bunker).
- Enemy variety beyond Melee and Ranged (no heavy, shielded, charger or boss), and a boss encounter.
- Art: one humanoid mesh and one pillar prop. Audio: one music track; sound effects appear to be code-generated (not confirmed).
- Visible mission progress on the hub gates, more save slots in the menu, and saving mid-level world state (deliberately out of scope).
- CI. Local build and release scripts exist (`scripts/build.sh` for Linux and a MinGW-w64 Windows build, `scripts/release.sh` to package and publish), but nothing runs automatically.

---
*Status was derived from the git history, the source, and test runs (fresh-checkout Debug and Release builds, 362 test cases, plus offscreen GPU renders). It was not derived from a gameplay session.*
