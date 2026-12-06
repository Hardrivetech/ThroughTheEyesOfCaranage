#pragma once
#include <algorithm>
#include <cmath>

namespace carnage {

// Small pure rules behind the audio settings, kept out of Audio.cpp so they can be tested without a sound device.

// The dialogue-ducking setting is how far music and ambience are pushed DOWN while a spoken line plays:
// 0 = not at all, 1 = silent. The mixer wants the level they duck TO. The default strength, 0.65, gives the
// 0.35 the game always used. A non-finite value gives that default.
inline constexpr float kDefaultDuckStrength = 0.65f;
inline float duckLevel(float strength) {
    if (!std::isfinite(strength)) strength = kDefaultDuckStrength;
    return 1.0f - std::clamp(strength, 0.0f, 1.0f);
}

// Gain of the whole mix: 1 normally, 0 while the window is in the background and the player asked for that.
inline float focusGainTarget(bool muteWhenUnfocused, bool windowFocused) {
    return (muteWhenUnfocused && !windowFocused) ? 0.0f : 1.0f;
}

} // namespace carnage
