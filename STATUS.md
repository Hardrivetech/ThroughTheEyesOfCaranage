# Project Status Report: *Through the Eyes of Carnage*

**Date:** 2026-12-05
**Repo:** github.com/Hardrivetech/ThroughTheEyesOfCaranage, branch `main`. All work up to `42e1908` is committed (the island landscape is `34a5b08`, the vehicles `3664857`, the session-flow extraction `f28aa32`, the island mission `8c9c035`, the outdoor ambience and sector counter `42e1908`); the objective marker and hub gate display are committed together with this status update.
**Studio:** Hardrive Technologies / Driveby Studios
**Genre:** High-octane first-person shooter in the *Hardcore Henry* style
**Stack:** Custom C++23 engine, OpenGL 4.6, GLFW 3.4, GLM 1.0.1, GLAD2. Vendored stb_image and miniaudio. Catch2 v3.7.1 for tests. CMake with Ninja.

---

## Summary for the Project Manager

**Where we are.** A pre-alpha vertical slice (v0.1.0). The engine, combat, level pipeline, menus and saves are built and automatically tested. A player can go: main menu -> Level 01 (escape gauntlet) -> briefing -> Kodiak Island hub -> mission gates, and can save, continue and pause. The open-world Kodiak Island is now a real landscape (about 1 km by 1.4 km: natural coast, freezing sea, a ravine with two bridges, roads, six points of interest), and **you can drive on it**: a snowcat and a Syndicate jeep, in first person, with roadkill.

**The one thing that matters most: nobody has played it.** Everything is verified by 531 automated tests and by rendering still frames on a real GPU. No person has run the game with a keyboard, mouse and speakers. Feel, balance, audio and the real flow through the menus are untested by a human, and **vehicle handling is the most feel-dependent thing we have added**: the numbers were set by reasoning and unit tests, not by driving. The next real milestone is a **playtest**, and several decisions below depend on it.

**This reporting period** (since the last status, five work packages, all done; the last three have never been played):

| Work package | Outcome |
|---|---|
| Island landscape (Milestone A) | **Done.** The boxy perimeter walls are gone. The island is ringed by jagged stepped rock and a freezing sea; stepping or driving into the sea puts you back at your last checkpoint instead of falling forever. A ravine cuts the island with two bridges wide enough for a vehicle. Stepped ridges, boulder and container cover, and four new points of interest (fuel depot, cannery, radar station, old bunker) are blocked out and linked by a flush road network. Guarded by about 30 new tests. |
| Drivable vehicles (Milestone B) | **Done.** Snowcat (fast, tight turns, climbs anything, turbo boost, light armour) and Syndicate jeep (heavy, quicker on tarmac, wide turns, rams hard, slow on snow and ice). `E` to get in and out, first-person cockpit, speed and boost gauges, roadkill at 10 m/s or more. Three are parked on the island (arrival road, docks, relay tower). Guarded by 66 new tests. |
| Island mission: Operation Blackout | **Done in data and tests, never played.** The island now has a mission and ending: silence the **radar station** (its crew drops the lockdown on the relay tower gate), then clear the **relay tower compound**, which completes the mission, plays a skippable placeholder briefing and returns to the hub. All six points of interest have a garrison (5 to 8 guards each, 34 in total, up from 26) and loot (a barrel, bat or pipe cache; four of them behind a door). Each has a checkpoint before the fight and one past the yard (the relay tower has only the one before it, outside its gate). **Two soft-locks in the existing content were found and fixed**: the relay tower's guards were all inside the fence that only their own death could open, and two of the bunker's guards were inside the room behind the door their death opens. No new geometry; no balance number touched. 7 new tests and 3 updated, mutation-checked (20 deliberate breaks of the objective, the gate, the checkpoints, the guards and the loot were all caught). **Nobody has played it: difficulty, pacing, how long the drive takes, and whether the fights are fun or fair are unknown.** |
| Outdoor ambience and sector counter fix | **Done, not heard.** The only background sound was a dark dripping building, played everywhere including the open island. A level can now say `environment ambience=outdoor` (the island and the hub do): a gusting wind with a howl, surf every 8 seconds, far-off gulls, a ship's horn and sea-ice groans, as a seamless loop that cross-fades with the indoor bed over 2 seconds; footsteps on snow and ice crunch. Separately, the "CLEAR THE SECTOR 0/6" counter was pinned to the radar crew (the mission's first step) wherever you were, so clearing any other sector never moved it; it now counts the sector you are fighting in and falls back to the objective. 10 new tests, mutation-checked. The sounds are procedural and checked only by measurement (spectrum, loudness swings, loop seam), never by listening. |
| Objective marker and hub gate display | **Done, unplayed; the drawing was checked by logic tests and two still frames only.** A compass strip at the top of the screen with a diamond and the distance in metres to the current objective: the radar crew first, then the relay compound once the radar crew is down (always the first unfinished sector, the same one the sector counter falls back to). It slides along the strip up to 90 degrees either side, sits at the edge with an arrow when you must turn round, turns amber when you face it, and hides when you are inside the objective's area, driving, dead, in a menu or briefing, finishing the level, or when nothing is left. Looking at a mission gate in the hub (or anywhere) shows its level and `[CLEARED]` if that mission is in the saved progress list (a missing or damaged save shows nothing cleared; New Game keeps it). No level data, geometry or balance changed. 20 new tests, 30 deliberate breaks tried (sector order, angle wrap, gate and HUD rules), all caught or shown equivalent. |

**Health at a glance**

| Area | Status |
|---|---|
| Automated tests | **531, all passing** |
| Compiler warnings | **0** |
| Build | Clean on Linux; Windows cross-build exists (added by another contributor) but was not run on Windows |
| Content | Thin: one real mission, a hub, a practice range, a built-out island with a mission on it (Operation Blackout, **unplayed**) |
| Game balance | **Deliberately untouched** until a playtest |
| Overall risk | **Medium**, driven by "no human playtest yet" and thin content, not by engineering quality |

---

## Decisions and Input Needed

1. **Can someone play through the current build and report back?** This is the single biggest blocker. It unblocks balance tuning, hub and island layout, and confirms the new menus, saves and HUD actually work on screen. (Rebuild first: the `build/Carnage` binary in the repo folder is older than the latest work.)
2. **Throw control.** Throwing a human shield is on the **E** key (the Grab key), not the left mouse button. The HUD shows the real bound key. Do you want left mouse to throw as well? It would change combat feel, so it needs a design decision and a playtest.
3. **Next content priority:** a second mission, new enemy types, or a boss? Is there a target date for a demo? (This decides where the next work goes.)
4. **Target platforms:** Windows only, or Linux too? Should the Windows playtest zips stay in the repository (they are large binaries)?
5. **Briefing text.** The committed briefing text, images and its heading are placeholders until the narrative owner signs off. Who owns this?
6. **Hub progress display.** *Partly done.* A mission gate now says `[CLEARED]` when you look at it if that mission is in the progress list. Still open: should the glowing gate frames themselves change colour, and should some gates be locked (not just marked) until others are finished? Select Level / Hub in the main menu is still gated as before.
7. **Vehicle sound.** There is no engine sound: the game has no engine sample, and driving reuses the existing slide and impact sounds. Do we commission or source an engine loop (idle, revving, boost)?
8. **Parked vehicles are not solid.** On foot you can walk straight through a parked vehicle (it is only a trigger for `E`), and enemies ignore it. Making them solid means adding rotated boxes to the collision system. Worth doing before a demo?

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
| Human playtest | **Not started (blocker for tuning and for vehicle handling)** |
| Balance tuning | Waiting on the playtest |
| More missions, enemy types, boss | Not started |
| Island landscape: coast, sea hazard, ravine, bridges, four more points of interest (Milestone A) | **Done** (the mission was added afterwards, see below) |
| Drivable vehicles (Milestone B) | **Done** (handling unverified by a human) |
| Island mission, Operation Blackout (garrisons, loot, checkpoints, objective, outro briefing) | **Done in data and tests; unplayed** |
| Outdoor ambience for the island and hub; sector counter follows the fight | **Done; not heard** |
| Objective marker (compass strip and distance) and hub gate `[CLEARED]` display | **Done; unplayed** |
| CI (automatic builds and tests) | Not started (local build and release scripts exist) |

---

## Risks

| Risk | Likelihood / impact | Mitigation |
|---|---|---|
| Feel and balance are wrong; the live game has never been played | High / High | Run a playtest next; balance numbers were intentionally left untouched |
| New menu, save and HUD wiring has only been tested as logic, not in the live loop | Medium / Medium | Playtest checklist below; the logic itself has 100+ dedicated tests |
| Vehicles feel wrong (too twitchy, too floaty, camera too shaky, jeep too slow on snow) | High / Medium | All handling numbers are in one table at the top of `Vehicle.cpp`; tune after a playtest. Driving was exercised only in simulation and still frames |
| Thin content: one real mission behind three hub gates | High / Medium | Prioritise a second mission (decision 3) |
| Windows build never run on Windows | Medium / Medium | Have someone run the Windows playtest build |
| `main.cpp` still holds the whole game loop (1290 lines) | Low | Level switching, saves, menu actions and briefings now live in `SessionFlow` and are unit-tested; the loop itself (input, audio, rendering) remains |
| Dark, noisy interiors (hub command post, Level 01) | Medium / Low | Art pass; Level 01 still uses the older materials |

---

## Suggested Playtest Checklist (for whoever plays)

1. Start from the main menu: New Game; walk Level 01 and finish it; read the briefing; arrive at the hub.
2. Die once on purpose; confirm the checkpoint reload.
3. Quit to the main menu; confirm **Continue** appears and shows the saved level; load it.
4. Pause (`Esc`): try Save Checkpoint, Load Last Checkpoint, Restart Level; try the keyboard (Up/Down, Enter).
5. Use a hub gate to the island; walk the road; look for flickering floors or odd snow.
6. In a fight: check the momentum bar while sprinting, the damage arrows when shot, the pulse below 25 HP, the seize prompt on a staggered enemy, and the shield bar while holding one.
7. Drive: from the island's arrival beach, walk up to the snowcat on the road and press `E`. Check: the prompt appears; getting in settles the view; handling (throttle, steering, `Space` drift, `Shift` turbo); the speed lines at turbo; driving over the ravine bridge; running an enemy down (should hurt, freeze for a beat, shake the camera); getting out (`E`, slowly); driving off the coast (should return you to the checkpoint on foot). Try the jeep at the docks and the second snowcat at the relay tower; `vehicle` in the console lists them and `vehicle 2` teleports beside one.
8. **Island mission (Operation Blackout).** From the arrival beach read the prompt, then drive or run north. Go to the relay tower first on purpose: the gate should be locked and a prompt should say the radar station controls it. Then go west along the road at about z -1150 to the radar station and kill its crew (the objective line at the top shows the sector count): the radar hut and the relay gate should open and a message should say so. Cross back to the relay tower, clear the compound (including the guard on the first landing of the tower): the screen should fade, the briefing should play (try skipping it with `ESC`), and you should arrive in the hub; the island should then show as completed in `progress`. Also: die in the middle of the radar fight and confirm the reload puts you at a sensible checkpoint with everyone alive again; visit each of the four optional sites (docks, fuel depot, cannery, old bunker), clear the yard and confirm its door opens onto loot; check that none of the checkpoints feels like a trap; and note how long the whole thing takes and which fight is too hard or too easy.
9. **Objective marker and gates.** On the island beach, check the diamond and distance at the top of the screen point at the radar station (north-west), turn amber when you face it, and show an arrow at the edge when you face away. Walk or drive towards it and watch the distance fall; it should vanish when you are among the guards. Kill the radar crew: it should swing to the relay tower. Get in a vehicle (it should hide), die (hidden), open the pause menu (hidden). Load a save (it should point at the radar again). In the hub, look at the Level 01 gate and the island gate from about 15 m: neither says `[CLEARED]` on a fresh save; finish Level 01 and the island mission and both should. Also: does the counter at the top now change when you clear *any* sector?
10. **Island sound.** On the island and in the hub the wind should be audible, with surf swelling every few seconds, the occasional gull and a faint ship's horn; indoors (Level 01) it should still be the dark dripping building. Check footsteps crunch on snow and thump on the road and indoors, and that the wind is neither too loud over gunfire nor too faint to notice. This was never listened to.
11. Note anything that feels wrong: movement, damage, enemy toughness, weapon feel, vehicle handling, menu behaviour.

---

## Recommended Next Steps (priority order)

1. **Human playtest** using the checklist above, and log findings.
2. **Tune balance** from that playtest (enemy damage and speed, throw damage, weapon feel). This is the first time the numbers can change.
3. **Content:** tune the island mission from the playtest, write the real briefing, then add enemy variety and a boss (depends on decision 3).
4. **Hub and art pass:** brighten the dark interiors, refine layout and lighting, finalise briefing text and images.
5. ~~Split up `main.cpp`~~ Done for the session flow (`SessionFlow`). What remains in `main.cpp` is the per-tick simulation, the render pass and the console commands.
6. **CI** so builds and tests run automatically on Linux and Windows.

---

# Technical Detail

## Overall Stage
**Vertical slice, pre-alpha (v0.1.0).** Flow: main menu -> Level 01 (escape gauntlet) -> briefing -> Kodiak Island hub -> mission gates (Level 01, practice range, open island). The island is a single contiguous basin with modular points of interest, no streaming.

## Health Check (verified 2026-12-05)
| Item | Result |
|---|---|
| Unit tests | **531 test cases, all passing** via `ctest` |
| Compiler warnings | **0** in project code (game and tests, GCC on Linux) |
| Working tree | Clean. `saves/` (player saves) and `build-*/` are git-ignored |
| Game launched or played | **Not played.** Offscreen frames of the world, the combat HUD, both menus and the driver's view (cockpit, gauges, speed lines, head turned, the enter prompt) were rendered through the real renderer on the GPU (RX 6700 XT, Mesa, GL 4.6): shaders compile with no GL errors and the images were inspected. Input, audio, feel, and the live game loop (the save, Continue and pause-menu actions, boarding and leaving a vehicle, the hit-stop on roadkill, all in `main.cpp`) are unverified; only their logic is unit-tested |
| Linux binary | `build/Carnage` in the repo folder predates the latest work; rebuild before playing. |
| Code size | About 15.3k lines in `src/` and 12.0k in `tests/`. Largest: `main.cpp` 1290, `Renderer.cpp` 856, `Vehicle.cpp` 674 |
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
- **Kodiak Island** (`kodiak_island.lvl`, generated once and now edited by hand): a 1 km x 1.4 km basin with no perimeter wall. Stepped jagged coastal rock (about 1.5 m per ledge, no two neighbours alike) drops into a freezing `water_ice` sea; headlands and sea stacks frame it. A frozen ravine at z -565..-535 cuts it east-west with ice ramps and two bridges (rusted deck, hazard-striped guardrails, 10 m clear). A road network (all tops 2 cm above ground) links six POIs: docks, relay tower, fuel depot, cannery, radar station, old bunker. 592 blocks, glacial ridges, boulder, scrap and container cover, road lamps, patrols and pickups. A world query touches about 29 of the 592 blocks. Reached from Level 01 and from the hub.
- **Island mission, Operation Blackout** (`kodiak_island.lvl`, `pois/*.lvl`, `briefings/island_outro.brf`): using only existing records, no loader or code change. Two triggers at the top of the island file (before the includes, so the HUD's "first unfinished sector" shows the mission): the radar crew (sector 4) opens the relay compound gate (door 20, the compound's own opener was removed), and clearing the compound (sector 1) fires the island's one `do=complete`. The level record continues to `kodiak_hub` at `from_kodiak_island` through the `island_outro` briefing (three placeholder beats reusing existing images), so completion records `kodiak_island` in the progress list and autosaves like any level. Garrisons: docks 5, relay 7, fuel depot 5, cannery 6, radar 6, bunker 5 (34; the 14 free patrols are unchanged). Loot: every POI has 3 or more pickups, with a cache inside each of the docks warehouse, pump office, radar hut and bunker room. Checkpoints stay outside doors (a load rebuilds the level with every door shut and every enemy alive, so a checkpoint behind a door that needs enemies outside would strand the player). Tests walk the real world with a grid search to prove that every guard is reachable from its POI gate with all doors shut (the relay compound with its gate open), that the compound really is sealed while the gate is shut, that every checkpoint is reachable from the arrival beach with all doors shut, and that each cache is unreachable until its door opens; and play the whole mission headless over the shipped assets, with and without skipping the briefing, including `Continue` afterwards.
- **Objective marker and gate display** (`HudState` rules, `Hud.cpp` drawing, `SessionFlow` values): `objectiveMarker()` turns a player position, a yaw and an objective position into a bearing in (-pi, pi] (positive on the right, the same convention as the damage arcs), a ground distance and a visible flag, with a context saying when it must be hidden. `GameSession::objective()` gives the centre of the first unfinished sector's living guards and a "you are inside" radius (at least 20 m), rebuilt from the live state each call, so a load or restart resets it by itself. `GameSession::gateInView()` finds the portal volume within 20 m and 22 degrees of the view, with the level id upper-cased in a fixed buffer; `isCleared()` reads the progress list. The HUD digits go into a fixed buffer, nothing is allocated per frame, and the overlay buffer is reused. `main.cpp` only passes these values to the HUD.
- **Ambience** (`core/AmbientSynth`, `Audio`): `environment ambience=indoor|outdoor` (default indoor, so existing levels are unchanged). Two looping beds cross-fade over 2 s; the outdoor one and the snow footstep are synthesised deterministically at start-up (the files `assets/audio/wind.wav` and `snowstep.wav` replace them, like every other sound). `footstepFor(material)` picks the snow crunch on packed snow and ice.
- **Sea hazard:** the new `do=respawn` trigger (repeating while you stand in it) sits along every coast and as a catch-all under the island: whoever or whatever ends up in the water is put back at the last checkpoint, health kept, level state kept; a vehicle in it goes back where it was parked.
- **Vehicles** (`src/game/Vehicle.hpp/.cpp`, `vehicle` record in `.lvl`): no wheel or suspension simulation. One body follows the ground under four corner samples (climbs ramps up to about 30 degrees, steps onto roads and bridges, leaves the ground off a lip and lands with an impact) and is kept out of walls by three circles through the same broadphase `World` the player uses, in sub-steps so nothing tunnels even across a long frame. Throttle, brake, reverse, speed-scaled steering, lateral grip that the handbrake releases into a drift, a boost tank that drains, locks when empty and refills after a pause, surface-dependent top speed and grip (the jeep is quick on tarmac and slow on snow and ice), gravity along slopes (the jeep labours uphill, the snowcat barely notices), a small scrape cost against walls, and a glancing hit swings the nose along the wall instead of grinding to a halt. `E` boards a nearby vehicle you are looking at (when it is nearly stopped); leaving picks the driver's side, then the other sides, checking for ground, water, walls, a thin wall in between and headroom, and refuses (with a message) if you are fast, airborne or boxed in. The camera rides on the vehicle's frame with a 110 degree head turn, a speed-dependent FOV kick, engine and surface rumble and speed lines at turbo; a procedural roll-cage, dash with speed and boost gauges, and steering wheel are drawn in view space. Roadkill (10 m/s or more, in the direction of travel, 0.5 s per-target cooldown) deals damage proportional to speed (snowcat 5 per m/s, jeep 7.5), slows the vehicle a little (the jeep less), freezes the game briefly, shakes the camera and splatters decals through the normal hit events. The jeep takes half the damage a driver would, the snowcat 85%. A save taken while driving is identical to one on foot, and every load, death, teleport and sea hazard leaves you on foot. HUD: `[E] ENTER SNOWCAT` / `[E] ENTER JEEP`, then speed (km/h), turbo bar and `[E] EXIT`; the crosshair, ammo and momentum bar are hidden while driving.
- **Materials and shaders:** six texture-backed materials (`concrete_worn`, `metal_rusted`, `asphalt_wet`, `snow_packed`, `hazard_trim`, `grate_industrial`) and an animated `portal`, chosen with `mat=<name>`; textures are generated on the CPU and can be replaced from `assets/textures/`. Triplanar world-space sampling, snow on upward-facing weathered surfaces, animated hazard and portal light, speed lines and crimson vignette.
- **Floor and depth fixes:** no two drawn top faces share a plane (roads sit 2 cm above the ground; overlapping footprints were carved apart), enforced by `LevelAudit` (`findCoplanarTops`, `findSnowyInteriors`) in the tests. Interiors (hub command post, docks warehouse) have their own tile floors so snow does not settle indoors. The camera uses a reversed-Z projection: at 1 km the old projection could not separate surfaces closer than 1.6 m, the new one separates 1 mm.
- **Saves** (`src/game/SaveSystem`): one `save` record at `saves/slot<N>.sav` (slots 1-9): level, last checkpoint, health and armor, weapons and ammo, off hand, completed missions. Written on a checkpoint, a portal, a level transition and a level completion, and by the pause menu or `save [slot]`; read by Continue or `load [slot]`. It never stores entity state, so a load rebuilds the level at the checkpoint. Missing, empty, oversized, binary or mangled files are rejected with a `[WRN]` (a fuzz test checks every truncation and byte change); out-of-range values are clamped and unknown weapons dropped. Completed missions persist across New Game and unlock Select Level / Hub.
- **Combat HUD** (`src/game/HudState` rules, `Hud.cpp` drawing): momentum gauge (full at twice sprint speed; the overdrive tier starts where the speed lines do), `[E] SEIZE` prompt, human-shield integrity bar with the throw prompt, fading directional damage arcs, and below 25 HP a heartbeat vignette and pulsing crosshair brackets. Crimson / amber / steel palette.
- **Menus:** main (New Game, Continue with the saved level shown, Select Level / Hub, Settings, Quit) and pause (Resume, Load Last Checkpoint, Save Checkpoint, Restart Level, Settings, Quit to Main Menu). Mouse and keyboard (`Up`/`Down`/`W`/`S` + `Enter`/`Space`, `Esc` resumes); unavailable rows are dimmed and cannot be chosen.
- **Session flow** (`src/game/SessionFlow.hpp/.cpp`, no window, GPU, input or audio): one `GameSession` owns the loaded level, the systems that run in it, the checkpoint, loadout, progress and briefing, and decides everything about moving between levels: main- and pause-menu actions (a row that is not available does nothing even if asked), autosaves (checkpoint, portal, level completion, briefing end), Continue and Load Last Checkpoint, `next_level` / `next_spawn` / briefing transitions and mission gates. A level switch or save load is all-or-nothing, and anything that cannot continue falls back to the main menu on a freshly reset first level. Anything that moves the player (a load, death, teleport, the sea hazard) leaves a vehicle first. `main.cpp` drives it and does only the presentation (upload the world, reset the camera and effects) from a small event bitmask.
- **Dev tools:** backtick console (`vehicle`, `god`, `infammo`, `noclip`, `freeze`, `stats`, `spawn`, `kill_all`, `tp`, `open_door`/`close_door`, `level`, `briefing`, `save`/`load [slot]`, `progress`, `timescale`, `win`, and others), F3 dev menu, F4 profiler.
- **Tests:** 531 cases across movement, combat and weapons, levels, prompts, briefings, the hub, broadphase, sleep/wake, includes, materials and textures, post effects, the floor audit and depth, saves, the HUD state and the menus, the island (audits, coast, bridges, hazards, broadphase cost) and vehicles. Each work package's tests were mutation-checked (deliberate bugs injected to confirm the suite catches them).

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
| `34a5b08` | Milestone A: Kodiak Island natural coast and freezing sea, ravine with two bridges, four new POIs, `do=respawn` hazard, `water_ice` material |
| `3664857` | Milestone B: drivable snowcat and Syndicate jeep, cockpit view, roadkill, vehicle HUD |
| `f28aa32` | Extract the headless session flow (`GameSession`) from `main.cpp`; 37 tests |
| `8c9c035` | Island mission: Operation Blackout, garrisons, loot, checkpoints, outro briefing; soft-lock fixes in the relay tower and bunker |
| `42e1908` | Outdoor ambience for the open levels, snow footsteps, and a sector counter that follows the fight |
| (this update) | Objective marker (compass strip and distance) and `[CLEARED]` hub gate display |

**Bugs found and fixed this roadmap:** the ceiling shove; two bugs found by the first look at the driving build: the `[E] EXIT` / `[E] SEIZE` prompts could show a different key while moving (the key name was a view into a temporary string that had already been freed; it now owns the text), and textures slid across anything that moved, because every surface pattern was sampled from world position (moving objects now sample from their own frame, so vehicle, enemy and weapon patterns stay put when they move or turn); while building vehicles, mutation testing exposed two real flaws before they shipped: on a long steep slope the ground samples dropped out, so the body lost its footing and the ramp was treated as a wall that threw the jeep 5 m back (now samples allow for slope and sit inside the collision circles, covered by a regression test), and the drift did not work because velocity was turned along with the heading (so grip never had anything to fight); and the earlier ones: `World::setDoorOpen(-1)` disabling every ordinary block; the player starting at the controller's default position; enter-triggered doors announcing "SECTOR CLEARED"; a POI spawn 0.3 m above ground; **all floors were lit as if facing down** (a shader sidedness bug found by rendering real frames, which unit tests could not see); road slabs coplanar with the ground (flicker); and an injected-bug value that slipped into commit `ed6bdb3` (fixed in `643286e`).

## Known Issues and Tech Debt
1. **Balance is untuned.** `EnemyConfig` in `src/game/Enemy.hpp` is labelled "all values are untuned guesses", and weapon, movement and throw numbers are unreviewed. Deliberately untouched until a playtest.
2. **Unverified in the live game.** The tutorial HUD, briefing backdrop and text layout, audio, portals, level switching, and the save / Continue / pause-menu wiring in `main.cpp` compile and their logic is unit-tested, but none of it has been seen or heard in a running game.
3. **Hub and range are first passes.** Layout, dimensions, lighting and pacing were authored from the level format alone.
4. **Briefing text and heading are placeholders.** The four-beat briefing and its images are committed; the title is a stand-in.
5. **`main.cpp` is still large** (1290 lines: the per-tick simulation, the render pass and the console commands). Session flow was extracted to `src/game/SessionFlow`.
6. **Build needs the network.** CMake fetches dependencies through FetchContent, and GLAD generation needs Python with jinja2.
7. **Saves are checkpoint-only.** Loading rebuilds the level, so enemies, doors and cleared sectors start fresh (by design). Hub gates are not visually locked or marked cleared; only Select Level / Hub is gated. One autosave slot; slots 2-9 are console-only. The weapon list is stored but every weapon is always available (no unlock mechanic exists).
8. **The throw key is the grab key (`E`), not the left mouse button.** Left mouse still fires the weapon while holding a shield. The shield HUD shows the real bound key; its "READY / GRIP" pip is cosmetic (the throw has no charge).
9. **Coplanar faces are prevented only in the shipped levels.** Reverse-Z fixes distance flicker, but two faces in exactly the same plane would still z-fight at any distance; the audit tests catch this for shipped levels, and new levels must keep to the rule.
10. **The shader has no notion of a roof**, so snow settles on any upward-facing weathered surface in a level that sets `snow=`. Shipped levels use tile for interiors and a test enforces it; new levels must follow suit.
11. **Interiors are dark and noisy** (hub command post, Level 01), and Level 01 still uses the older materials. Grating is opaque (holes are drawn dark, not see-through, and solid for collision).
12. **Vehicles: handling is untuned and unfelt.** Every number is in the `kSnowcat` / `kJeep` tables in `Vehicle.cpp`. Parked vehicles are not solid to the player or enemies; there is no engine or tyre sound; vehicles do not collide with each other; a driver takes no damage from crashes (only from enemies, scaled by armour); boost on the jeep is the weaker of the two; the only vehicle light is a headlight added while one is driven.
13. **The island mission is unplayed and untuned.** Operation Blackout exists in data and tests only. Unknown: how hard each garrison is (guard counts are placeholders and `EnemyConfig` is still untuned), how long the drive and the two fights take, whether the loot (barrels, bats, pipes only: no new weapon or health pickups exist yet) feels like a reward, and whether the lockdown prompt makes the order clear. The outro briefing is placeholder text. The order is enforced only by the locked gate: a player who gets over the 3.2 m fence (not tried) and clears the compound completes the mission without the radar station. The objective marker (a compass strip and distance, always pointing at the first unfinished sector) and the `[CLEARED]` gate prompt now exist but are unplayed: the marker points at the centre of the living guards, not at a door or an entrance, so it may lead you to a wall; it does not know about the locked relay gate; and the hub gate frames themselves do not change, only the prompt does. The island file's one-off generator script was deleted: the `.lvl` files are the source of truth and are hand-edited.
14. **Behaviour changed by the session extraction** (decide if you disagree): a mission gate to a level that cannot be loaded now returns to the main menu (before: stayed in the level with "PORTAL OFFLINE"); a level file that opens but has no geometry is refused like a missing one; Continue / Load Last Checkpoint with a save that exists but is unusable (corrupt, or naming a level that is gone) now returns to the main menu on a fresh first level; New Game from the main menu explicitly resets to a fresh first level (progress kept). Load Last Checkpoint with **no save at all** still reloads this run's own checkpoint rather than dumping to the main menu, so pausing before the first autosave does not throw the run away.

## Not Yet Started or Missing
- More mission levels. Level 01 and the island mission are real missions (the island's is unplayed); the hub's gates lead to them and to the practice range.
- Island mission polish: a real briefing, new pickup types (health, ammo or a weapon: only pipe, bat and barrel exist), and balance from a playtest. *Done but unplayed:* an objective marker on the HUD, `[CLEARED]` on hub gates (the gate frames and locking are not done).
- Enemy variety beyond Melee and Ranged (no heavy, shielded, charger or boss), and a boss encounter.
- Art: one humanoid mesh and one pillar prop. Audio: one music track; sound effects appear to be code-generated (not confirmed).
- Visible mission progress on the hub gates, more save slots in the menu, and saving mid-level world state (deliberately out of scope).
- CI. Local build and release scripts exist (`scripts/build.sh` for Linux and a MinGW-w64 Windows build, `scripts/release.sh` to package and publish), but nothing runs automatically.

---
*Status was derived from the git history, the source, and test runs (531 test cases, plus offscreen GPU renders). It was not derived from a gameplay session.*
