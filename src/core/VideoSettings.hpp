#pragma once
#include "core/Environment.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

// Everything about the display and the quality of the picture that can be decided without a GL context:
// the settings themselves, the presets, how a request is clamped against what the GPU supports (the
// limits are passed in as plain numbers), the frame limiter, the resolution list and the "keep these
// display settings?" countdown. The renderer (core/Renderer.cpp) applies the result; nothing here
// touches GL or GLFW, so all of it is unit-tested.

namespace carnage {

enum class DisplayMode : int { Windowed = 0, Borderless = 1, Fullscreen = 2 };
inline constexpr int kDisplayModeCount = 3;

enum class ShadowQuality : int { Off = 0, Low = 1, Medium = 2, High = 3, Ultra = 4 };
inline constexpr int kShadowQualityCount = 5;

enum class GraphicsPreset : int { Low = 0, Medium = 1, High = 2, Ultra = 3, Custom = 4 };
inline constexpr int kGraphicsPresetCount = 5;

// The values the pickers offer. 0 means off / unlimited.
inline constexpr std::array<int, 8> kFpsLimits{30, 60, 90, 120, 144, 165, 240, 0};
inline constexpr std::array<int, 4> kMsaaLevels{0, 2, 4, 8};
inline constexpr std::array<int, 4> kAnisoLevels{0, 4, 8, 16};

inline constexpr float kMinRenderScale = 0.5f, kMaxRenderScale = 1.5f;
inline constexpr float kMinViewDistance = 0.5f, kMaxViewDistance = 1.0f;
inline constexpr float kMinBrightness = 0.5f, kMaxBrightness = 1.5f;
inline constexpr int   kMinResolutionW = 640, kMinResolutionH = 360, kMaxResolution = 16384;

struct VideoSettings {
    // Display
    DisplayMode displayMode = DisplayMode::Borderless;   // the old build ran an undecorated 1920x1080 window
    int         width  = 1920;                            // window size / fullscreen mode (ignored when borderless)
    int         height = 1080;
    bool        vsync  = false;
    int         fpsLimit = 0;                             // frames per second, 0 = unlimited
    float       brightness = 1.0f;                        // exposure multiplier
    // Quality
    float         renderScale = 1.0f;                     // 3D scene resolution / window resolution
    int           msaa        = 4;                        // samples: 0, 2, 4, 8
    ShadowQuality shadows     = ShadowQuality::High;
    float         viewDistance = 1.0f;                    // fraction of the level's far plane and fog distance
    int           anisotropy  = 8;                        // 0 (off), 4, 8, 16
    // Post-processing (1 = the look the game always had)
    float grain      = 1.0f;
    float aberration = 1.0f;
    float vignette   = 1.0f;
    bool  speedLines = true;

    bool operator==(const VideoSettings&) const = default;
};

// ---- clamping -----------------------------------------------------------------------------------

inline float finiteOr(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

constexpr int absDiff(int a, int b) { return a > b ? a - b : b - a; }

// The value of `table` closest to `v` (ties go to the larger).
template <std::size_t N>
constexpr int nearestOf(const std::array<int, N>& table, int v) {
    int best = table[0];
    for (const int t : table)
        if (absDiff(t, v) < absDiff(best, v) || (absDiff(t, v) == absDiff(best, v) && t > best)) best = t;
    return best;
}

// fpsLimit 0 (unlimited) is a value of its own, not "closest to zero": 0 or less, or far above the top of
// the list (a hand-edited 1000), means unlimited; anything else snaps to the nearest offered limit.
constexpr int snapFpsLimit(int v) {
    if (v <= 0 || v > 480) return 0;
    int best = kFpsLimits[0];
    for (const int t : kFpsLimits)
        if (t > 0 && absDiff(t, v) < absDiff(best, v)) best = t;
    return best;
}

// Every field forced into its allowed range; MSAA, anisotropy and the FPS limit snap to the offered values.
inline VideoSettings clamped(VideoSettings v) {
    v.displayMode = static_cast<DisplayMode>(std::clamp(static_cast<int>(v.displayMode), 0, kDisplayModeCount - 1));
    v.width       = std::clamp(v.width, kMinResolutionW, kMaxResolution);
    v.height      = std::clamp(v.height, kMinResolutionH, kMaxResolution);
    v.fpsLimit    = snapFpsLimit(v.fpsLimit);
    v.brightness  = std::clamp(finiteOr(v.brightness, 1.0f), kMinBrightness, kMaxBrightness);
    v.renderScale = std::clamp(finiteOr(v.renderScale, 1.0f), kMinRenderScale, kMaxRenderScale);
    v.msaa        = nearestOf(kMsaaLevels, v.msaa);
    v.shadows     = static_cast<ShadowQuality>(std::clamp(static_cast<int>(v.shadows), 0, kShadowQualityCount - 1));
    v.viewDistance = std::clamp(finiteOr(v.viewDistance, 1.0f), kMinViewDistance, kMaxViewDistance);
    v.anisotropy  = nearestOf(kAnisoLevels, v.anisotropy);
    v.grain       = std::clamp(finiteOr(v.grain, 1.0f), 0.0f, 1.5f);
    v.aberration  = std::clamp(finiteOr(v.aberration, 1.0f), 0.0f, 2.0f);
    v.vignette    = std::clamp(finiteOr(v.vignette, 1.0f), 0.0f, 1.5f);
    return v;
}

// ---- what the GPU can do --------------------------------------------------------------------------

// The multisample count to really use: the largest offered level that is <= both the request and what the
// GPU reports (GL_MAX_SAMPLES). A GPU that reports less than 2 gets no multisampling.
constexpr int clampMsaa(int requested, int glMaxSamples) {
    int best = 0;
    for (const int level : kMsaaLevels)
        if (level <= requested && level <= glMaxSamples) best = std::max(best, level);
    return best;
}

// Side of the square shadow map in texels; 0 = shadows off. Never above GL_MAX_TEXTURE_SIZE (rounded down to
// a power of two) and never below 256, so a bad driver value cannot give a useless or illegal size.
constexpr int shadowMapSize(ShadowQuality q, int glMaxTextureSize) {
    int want = 0;
    switch (q) {
        case ShadowQuality::Off:    return 0;
        case ShadowQuality::Low:    want = 1024; break;
        case ShadowQuality::Medium: want = 2048; break;
        case ShadowQuality::High:   want = 4096; break;
        case ShadowQuality::Ultra:  want = 8192; break;
    }
    int cap = 256;
    while (cap * 2 <= glMaxTextureSize && cap < 16384) cap *= 2;
    return std::clamp(std::min(want, cap), 256, 8192);
}

// Anisotropy level to really use (0 = off): the largest offered level <= the request and <= what the GPU
// reports (GL_MAX_TEXTURE_MAX_ANISOTROPY; 0 or 1 means unsupported).
constexpr int clampAnisotropy(int requested, float glMaxAniso) {
    int best = 0;
    for (const int level : kAnisoLevels)
        if (level >= 2 && level <= requested && static_cast<float>(level) <= glMaxAniso) best = std::max(best, level);
    return best;
}

// ---- presets --------------------------------------------------------------------------------------

// The quality fields a preset sets: render scale, MSAA, shadows, view distance, anisotropy. Everything else
// (display, V-Sync, FPS limit, brightness, post effects) is the player's taste and is left alone.
inline VideoSettings withPreset(VideoSettings v, GraphicsPreset p) {
    switch (p) {
        case GraphicsPreset::Low:
            v.renderScale = 0.75f; v.msaa = 0; v.shadows = ShadowQuality::Low;    v.viewDistance = 0.5f;  v.anisotropy = 0;  break;
        case GraphicsPreset::Medium:
            v.renderScale = 1.0f;  v.msaa = 2; v.shadows = ShadowQuality::Medium; v.viewDistance = 0.75f; v.anisotropy = 4;  break;
        case GraphicsPreset::High:
            v.renderScale = 1.0f;  v.msaa = 4; v.shadows = ShadowQuality::High;   v.viewDistance = 1.0f;  v.anisotropy = 8;  break;
        case GraphicsPreset::Ultra:
            v.renderScale = 1.0f;  v.msaa = 8; v.shadows = ShadowQuality::Ultra;  v.viewDistance = 1.0f;  v.anisotropy = 16; break;
        case GraphicsPreset::Custom: break;
    }
    return v;
}

// Which preset the quality fields match exactly, or Custom. (So changing any one field shows Custom.)
inline GraphicsPreset detectPreset(const VideoSettings& v) {
    for (const GraphicsPreset p : {GraphicsPreset::Low, GraphicsPreset::Medium, GraphicsPreset::High, GraphicsPreset::Ultra}) {
        const VideoSettings w = withPreset(v, p);
        const auto close = [](float a, float b) { return std::abs(a - b) < 1e-3f; };   // sliders store rounded decimals
        if (close(w.renderScale, v.renderScale) && w.msaa == v.msaa && w.shadows == v.shadows &&
            close(w.viewDistance, v.viewDistance) && w.anisotropy == v.anisotropy)
            return p;
    }
    return GraphicsPreset::Custom;
}

// ---- render resolution and view distance ----------------------------------------------------------------

struct Size { int w = 0, h = 0; bool operator==(const Size&) const = default; };

// Size of the 3D scene's buffers for a window of w x h at `scale` (never smaller than 64 x 64 or larger than 16384).
inline Size renderSize(int w, int h, float scale) {
    const float s = std::clamp(finiteOr(scale, 1.0f), kMinRenderScale, kMaxRenderScale);
    const auto  f = [&](int v) { return std::clamp(static_cast<int>(std::lround(static_cast<double>(std::max(v, 1)) * static_cast<double>(s))), 64, kMaxResolution); };
    return {f(w), f(h)};
}

// The level's atmosphere seen from `scale` of the full distance: the far plane shrinks and the fog thickens by
// the same factor, so the far plane is exactly as hidden by fog as it was (haze * farPlane is unchanged).
// The result stays inside the sanitised ranges. Level files are untouched; this is applied on the way to the GPU.
inline Environment applyViewDistance(Environment e, float scale) {
    e = sanitized(e);
    const float s = std::clamp(finiteOr(scale, 1.0f), kMinViewDistance, kMaxViewDistance);
    if (s >= 1.0f) return e;
    const float farNew = std::max(e.farPlane * s, Environment::kMinFar);
    const float k      = farNew / e.farPlane;
    e.farPlane = farNew;
    e.haze     = std::min(e.haze / k, Environment::kOpaqueExponent / Environment::kMinVisibility);
    return e;
}

// ---- frame limiter --------------------------------------------------------------------------------------

// Tells the render loop how long to wait at the end of each frame so frames come at most `limit` times a second
// (0 = no limit). Call wait() once per frame, after the frame's work, with a monotonic clock in seconds, and
// sleep for what it returns. Frames keep an exact cadence (no drift from sleeps that overshoot); a frame that
// ran late is not made up for by a burst of fast ones, and after a stall (a loading hitch, a breakpoint) or a
// change of limit the pacing starts over.
class FramePacer {
public:
    double wait(double now, int limit) {
        if (limit <= 0 || !std::isfinite(now)) { valid_ = false; return 0.0; }
        const double period = 1.0 / static_cast<double>(limit);
        if (!valid_ || limit != limit_) { valid_ = true; limit_ = limit; next_ = now; }   // this frame is on time by definition
        const double w = std::max(0.0, next_ - now);
        next_ = (w > 0.0 ? next_ : now) + period;   // on time: keep the cadence; late: restart from here
        return std::min(w, period);
    }
private:
    double next_ = 0.0;
    int    limit_ = 0;
    bool   valid_ = false;
};

// ---- resolutions ----------------------------------------------------------------------------------------

struct VideoMode { int w = 0, h = 0, hz = 0; };
struct Resolution {
    int w = 0, h = 0;
    bool operator==(const Resolution&) const = default;
};

// The monitor's video modes plus the usual window sizes that fit on it, without duplicates, smallest first
// (by pixel count, then width). Modes below 640 x 360 are dropped. Never empty.
inline std::vector<Resolution> buildResolutionList(std::span<const VideoMode> modes, int monitorW, int monitorH) {
    std::vector<Resolution> out;
    const auto add = [&](int w, int h) {
        if (w < kMinResolutionW || h < kMinResolutionH || w > kMaxResolution || h > kMaxResolution) return;
        const Resolution r{w, h};
        if (std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
    };
    for (const VideoMode& m : modes) add(m.w, m.h);
    constexpr std::array<Resolution, 8> kWindowed{{{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1080},
                                                   {2560, 1440}, {3440, 1440}, {3840, 2160}}};
    const bool knownMonitor = monitorW > 0 && monitorH > 0;
    for (const Resolution& r : kWindowed)
        if (knownMonitor ? (r.w <= monitorW && r.h <= monitorH) : (r.w <= 1920 && r.h <= 1080)) add(r.w, r.h);
    if (out.empty()) { add(1280, 720); add(1920, 1080); }
    std::sort(out.begin(), out.end(), [](const Resolution& a, const Resolution& b) {
        const long long pa = static_cast<long long>(a.w) * a.h, pb = static_cast<long long>(b.w) * b.h;
        return pa != pb ? pa < pb : a.w < b.w;
    });
    return out;
}

// Index of the list entry equal to w x h, or the one with the nearest pixel count (then nearest aspect).
inline std::size_t nearestResolution(std::span<const Resolution> list, int w, int h) {
    std::size_t best = 0;
    double bestScore = 1e300;
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].w == w && list[i].h == h) return i;
        const double dp = std::abs(static_cast<double>(list[i].w) * list[i].h - static_cast<double>(w) * h);
        const double da = std::abs(static_cast<double>(list[i].w) / list[i].h - static_cast<double>(w) / std::max(h, 1));
        const double score = dp + da * 1e3;
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}

// Highest refresh rate the monitor offers at w x h (0 = unknown: let the driver choose).
inline int bestRefreshRate(std::span<const VideoMode> modes, int w, int h) {
    int hz = 0;
    for (const VideoMode& m : modes)
        if (m.w == w && m.h == h) hz = std::max(hz, m.hz);
    return hz;
}

// ---- "keep these display settings?" -----------------------------------------------------------------------------

// A display change (mode or resolution) can leave the player with a black or unreadable screen, so it is
// applied at once and then must be confirmed within kSeconds; ESC or the timeout puts the old settings back.
class RevertCountdown {
public:
    static constexpr float kSeconds = 10.0f;
    enum class Outcome { None, Kept, Reverted };

    // Starts the countdown. `previous` is what to go back to. Calling it again while pending (another change
    // before the first was confirmed) restarts the clock but keeps the first, known-good, snapshot.
    void begin(const VideoSettings& previous) {
        if (!pending_) previous_ = previous;
        pending_ = true;
        left_    = kSeconds;
    }
    bool  pending() const { return pending_; }
    float secondsLeft() const { return pending_ ? left_ : 0.0f; }
    int   wholeSecondsLeft() const { return pending_ ? static_cast<int>(std::ceil(left_)) : 0; }
    const VideoSettings& previous() const { return previous_; }

    // Advances the clock. Reverted when it runs out. Bad (negative / NaN) steps are ignored.
    Outcome tick(float dt) {
        if (!pending_) return Outcome::None;
        if (std::isfinite(dt) && dt > 0.0f) left_ -= dt;
        if (left_ <= 0.0f) return revert();
        return Outcome::None;
    }
    Outcome keep()   { if (!pending_) return Outcome::None; pending_ = false; return Outcome::Kept; }
    Outcome revert() { if (!pending_) return Outcome::None; pending_ = false; return Outcome::Reverted; }

private:
    VideoSettings previous_;
    bool  pending_ = false;
    float left_ = 0.0f;
};

// Whether a change needs the confirmation above.
constexpr bool displayChanged(const VideoSettings& a, const VideoSettings& b) {
    return a.displayMode != b.displayMode || (a.displayMode != DisplayMode::Borderless && (a.width != b.width || a.height != b.height));
}

} // namespace carnage
