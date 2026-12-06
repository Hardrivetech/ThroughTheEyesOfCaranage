#pragma once
#include <cstdint>
#include <vector>

namespace carnage::audio {

// Procedural sound for the open, snowy outdoors, as mono float PCM at `rate` Hz. Pure and deterministic
// (no device, no clock, a fixed noise seed), so it can be tested without any audio hardware. Audio.cpp
// loads these into the sound bank at start-up; a file assets/audio/<name>.wav still replaces either.

inline constexpr float kOutdoorLoopSeconds = 24.0f;

// A seamless loop of a cold coast: a gusting wind with a low roar and a whistling howl that rises with each
// gust, slow surf breaking on a distant shore, the odd far-off gull, a ship's horn across the water and a
// groan of shifting sea ice. Peaks at about 0.85, so play it at a gain below 1.
std::vector<float> synthOutdoorBed(std::uint32_t rate);

// A footstep in packed snow: a soft thud and a few fine crunches of ice grains.
std::vector<float> synthSnowStep(std::uint32_t rate);

// A helicopter's rotor: a seamless two-second loop of the blade-pass thump (14 beats a second, so 28 whole
// beats in the loop and no seam), with a low turbine rumble and a faint whine. Every part is a whole number
// of hertz, so the loop repeats exactly. Peaks at about 0.85. Deterministic, no noise generator.
inline constexpr float kRotorLoopSeconds = 2.0f;
inline constexpr float kRotorBladePassHz = 14.0f;
std::vector<float> synthRotorLoop(std::uint32_t rate);

} // namespace carnage::audio
