# Status: *Through the Eyes of Carnage*  (2026-12-06)
Custom C++23 / OpenGL 4.6 FPS. The previous long report is in git: `git show HEAD:STATUS.md`. All work below is **uncommitted**.

## Completed
- **Voices** (Vance): `assets/voice/lines.txt` (clip | speaker | exact subtitle | spoken text | max s) -> 16 clips in
  `assets/audio/voice/*.wav`, made offline by `scripts/gen_voices.py` (Kokoro-82M, Apache-2.0; the model lives in git-ignored `.cache/tts`).
  Engine: `src/core/Voice.*` (manifest, WAV header), a dialogue channel in `core/Audio.*` (`playVoice/stopVoice`, own volume, ducks beds).
  Hooked in `main.cpp`: cutscene subtitles and level prompts whose text matches a manifest line are spoken. Cutscene subtitle timings and
  two lines in `game/Extraction.cpp` were retimed/shortened to fit natural speech.
- **Settings overhaul** (sub-agent, reviewed): `ui/Settings.*`, `ui/Options.*`, `ui/Menu.*`, `core/{Video,Hud,Gameplay}Settings.hpp`, `core/AudioMix.hpp`,
  `InputMap` (2 bindings/action, mouse + wheel). 6 tabs, scrolling, keyboard nav; display mode/resolution (10 s revert), FPS cap, render scale,
  MSAA, shadow quality, view distance, anisotropy, brightness, grain/aberration/vignette, presets, HUD/crosshair/accessibility, 5 volumes + ducking.
- **Realistic models**: `gfx/Json.hpp` + `gfx/Gltf.*` (glTF 2.0 loader), PBR model path in `scene.frag`/`mesh.vert`, `renderer::loadModel/addModel`
  (mipmaps, anisotropy, shadows, snow, distance culling). 24 CC0 Poly Haven props in `assets/models/` (`scripts/fetch_models.py`, `CREDITS.txt`).
  New level record `prop model= pos= [yaw scale snow solid=w,d,h]` (`Level.*`, `Block::decor`). The HQ (`kodiak_hub.lvl`) is dressed with ~75 props.
- **HQ test track / outpost**: already present as someone's uncommitted work in `kodiak_hub.lvl` + `test_hub.cpp`; verified (tests pass, vehicles can leave the pool).

## Verification
- `cmake --build build` 0 warnings; tests via `build-linux` (the `build-tests` dir is a stale Windows cache): **730 cases, all pass**.
- New tests: voice (manifest, clip files, subtitle sync), glTF/JSON (fuzz, traversal, every shipped model), props, settings (80 cases).
- Mutation checks: 13 deliberate breaks, 2 gaps found and closed; settings agent did 15. Dialogue channel run on a null audio device.
- Offscreen GL (llvmpipe): shaders compile; stills of the models and the real HQ were inspected.

## Blockers / Notes
- **Nothing has been heard or played by a human**: voice quality, ducking level, fullscreen/resolution switching, FPS cap, raw mouse are unverified.
- **Still boxes**: characters (Vance, enemies, player), helicopter, snowcat/jeep, weapons. No CC0 source was reachable (Quaternius = Google Drive,
  Sketchfab = login). Characters also need skinned animation in the engine (not built). Needs asset files from the owner or an agreed paid pack.
- Only Vance is voiced (no enemies, briefings are text). Cutscene lines Vance speaks now differ slightly from the old text.
- `assets/models` adds ~70 MB (1k textures) to the repo. Windows/MinGW build not run. `prop solid=` is an axis-aligned box.
- Default display is now borderless at native resolution; windowed mode is decorated.

## Ready for PM Review
Voices, the full settings screen and the glTF/PBR realistic-prop pipeline (with a dressed HQ) are done and tested; the remaining "blocks to realistic"
work is characters, helicopter, vehicles and weapons, which need model assets and a skeletal-animation system.
