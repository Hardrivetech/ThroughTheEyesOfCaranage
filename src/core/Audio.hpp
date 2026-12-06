#pragma once

#include "core/Environment.hpp"

#include <glm/glm.hpp>

#include <string_view>

namespace carnage::audio {

// Every sound the game can trigger. Names (see Audio.cpp) double as the
// override filenames: assets/audio/<name>.wav replaces the synthesized sound.
enum class Sfx {
    Punch, Swing, Pistol, Smg, Shotgun, Rocket, DryFire, Reload, ReloadDone,
    Footstep, Land, Slide, Jump, Vault, WallRun,
    SnowStep,  // a footstep in packed snow (see game/Footsteps.hpp)
    HitBody, HitHead, Kill, Explosion, Impact,
    Pickup, Throw,
    UiHover, UiClick,
    Hum,   // looping indoor ambience (a dark, dripping building), started by init()
    Wind,  // looping outdoor ambience (wind, surf, gulls, sea ice), started by init()
    Rotor, // looping helicopter rotor, silent until setRotorLevel() raises it (the pickup cutscene)
    Count
};

// Subsystem hooks. init() succeeds even if no output device exists: the game
// then runs silently rather than refusing to start.
bool init();
void shutdown();

// Thread-safe for a single producer (the game thread). Never blocks or
// allocates. `pan` is -1 (left) .. +1 (right); `pitch` is a playback ratio.
void play(Sfx sfx, float gain = 1.0f, float pan = 0.0f, float pitch = 1.0f,
          float lpCoeff = 1.0f);

// 3D sounds. setListener() is called once per tick with the camera pose;
// playAt() derives distance attenuation and panning on the game thread and
// enqueues an ordinary voice, so the audio thread and 48-voice mixer are
// untouched. `occlusion` (0..1) lowers gain and applies a per-voice low-pass (muffling).
void setListener(const glm::vec3& pos, const glm::vec3& forward, const glm::vec3& right);
void playAt(Sfx sfx, const glm::vec3& pos, float gain = 1.0f, float pitch = 1.0f,
            float occlusion = 0.0f);

// Fades the main-menu track in (and the ambience out), or the reverse. The
// track restarts from the top each time it fades back in.
void setMenuMusic(bool on);

// Which ambience bed is heard: indoor (Hum) or outdoor (Wind). The two cross-fade over about two seconds, so
// walking through a level change or a menu never cuts. The level's `environment ambience=` sets it.
void setAmbience(Ambience a);

// How loud the helicopter rotor is, 0 (silent, the default) to 1. It eases to the new level over about a
// quarter of a second. Out-of-range and NaN values are clamped (NaN is silent).
void setRotorLevel(float level);

// Dialogue: one spoken line at a time, on its own channel (it is not one of the 48 effect voices and not
// affected by the effects volume). `clip` is a file name under assets/audio/voice/ without the extension; the
// file is decoded on the first use and kept. Starting a line cuts off the one before it. While a line plays the
// ambience, rotor and music duck so it stays clear. Returns false when the clip is missing or unreadable (the
// subtitle still shows) or there is no output device. Game thread only.
bool playVoice(std::string_view clip, float gain = 1.0f);
void stopVoice();                 // cuts the current line (it ends with a short fade)
bool voiceActive();               // a line is playing (as of the last audio block)
void setVoiceVolume(float v);     // 0..1
float voiceVolume();

void  setMasterVolume(float v);  // 0..1
void  setMusicVolume(float v);   // 0..1, menu track only
void  setSfxVolume(float v);     // 0..1, effects (one-shots)
void  setAmbienceVolume(float v);  // 0..1, the looping beds: hum, wind, helicopter rotor
void  setDuckStrength(float s);  // 0..1: how far music and ambience drop while dialogue plays (0 none, 1 silent)
void  setSuspended(bool on);     // fade the whole mix out / in (the window lost / regained focus)
float masterVolume();

} // namespace carnage::audio
