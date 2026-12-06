#pragma once
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

// Small pure pieces behind the gameplay and accessibility settings: hold-or-toggle for sprint and crouch, mouse
// smoothing, weapon cycling and the limits "reduce flashing" puts on strobing effects. No globals, no GL.

namespace carnage {

enum class ToggleMode : int { Hold = 0, Toggle = 1 };

// Turns a key's state into "is the action on". Hold: on while the key is down. Toggle: each press flips it.
// A toggled-on action can end by itself: with `active` (the thing the action serves, e.g. "the player is
// moving") given, it switches off when that stops after it had started, so a toggled sprint ends when you let
// go of the movement keys but can still be armed while standing still. reset() clears it (death, menus).
class HoldToggle {
public:
    bool update(bool held, bool pressed, ToggleMode mode, bool active = true) {
        if (mode == ToggleMode::Hold) { on_ = false; seen_ = false; return held; }
        if (on_ && active) seen_ = true;
        bool ended = false;
        if (on_ && seen_ && !active) { on_ = false; seen_ = false; ended = true; }
        // A press on the very tick it ends by itself was meant to switch it off: it must not switch it back on.
        if (pressed && !ended) { on_ = !on_; seen_ = false; }
        return on_;
    }
    bool on() const { return on_; }
    void reset() { on_ = false; seen_ = false; }
private:
    bool on_ = false, seen_ = false;
};

// Mouse smoothing: look movement is spread over a short time instead of applied at once. The filter keeps what
// has not been applied yet, so no movement is ever lost, and it is frame-rate independent. `amount` 0 turns it
// off (and releases anything pending); 1 spreads movement over about 60 ms.
class MouseSmoother {
public:
    static constexpr float kMaxTau = 0.060f;
    glm::vec2 filter(glm::vec2 raw, float dt, float amount) {
        if (!std::isfinite(raw.x) || !std::isfinite(raw.y)) raw = {0.0f, 0.0f};
        const float a = std::isfinite(amount) ? std::clamp(amount, 0.0f, 1.0f) : 0.0f;
        pending_ += raw;
        if (a <= 0.0f) { const glm::vec2 out = pending_; pending_ = {0.0f, 0.0f}; return out; }
        if (!std::isfinite(dt) || dt <= 0.0f) return {0.0f, 0.0f};
        const float k = 1.0f - std::exp(-dt / (a * kMaxTau));
        const glm::vec2 out = pending_ * k;
        pending_ -= out;
        return out;
    }
    glm::vec2 pending() const { return pending_; }
    void reset() { pending_ = {0.0f, 0.0f}; }
private:
    glm::vec2 pending_{0.0f};
};

// Next (+1) or previous (-1) weapon slot, wrapping round.
constexpr std::size_t cycleWeapon(std::size_t current, int dir, std::size_t count) {
    if (count == 0) return 0;
    const std::size_t c = current % count;
    return dir >= 0 ? (c + 1) % count : (c + count - 1) % count;
}

// "Reduce flashing": what each strobing or flashing effect is limited to.
struct FlashLimits {
    float blindScale    = 1.0f;   // muzzle-flash blind added per shot or hit
    float postFlashCap  = 1e9f;   // the blind's top strength in the post pass
    float lightScale    = 1.0f;   // muzzle-flash point lights
    float damageFlash   = 1.0f;   // the red damage vignette
    bool  heartbeat     = true;   // the low-health pulse in the vignette
    bool  speedLinesRoll = true;  // speed lines re-rolled 24 times a second (off = a steady pattern)
};
inline FlashLimits flashLimits(bool reduce) {
    if (!reduce) return {};
    return {0.4f, 0.30f, 0.4f, 0.5f, false, false};
}

} // namespace carnage
