#include "core/AmbientSynth.hpp"

#include <algorithm>
#include <cmath>

namespace carnage::audio {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi    = 3.14159265358979323846f;

struct Noise {
    std::uint32_t s;
    explicit Noise(std::uint32_t seed) : s(seed) {}
    float next() {  // -1..1
        s = s * 1664525u + 1013904223u;
        return static_cast<float>(static_cast<std::int32_t>(s)) * (1.0f / 2147483648.0f);
    }
};

struct OnePole {
    float y = 0.0f, k;
    explicit OnePole(float coeff) : k(coeff) {}
    float run(float x) { y += (x - y) * k; return y; }
};

// A resonant band-pass (Chamberlin state-variable filter). `fc` may change every sample.
struct BandPass {
    float low = 0.0f, band = 0.0f, damp;
    float rate;
    BandPass(float q, float sampleRate) : damp(1.0f / q), rate(sampleRate) {}
    float run(float x, float fc) {
        const float f = 2.0f * std::sin(kPi * std::min(fc, rate / 6.0f) / rate);
        low += f * band;
        const float high = x - low - damp * band;
        band += f * high;
        return band;
    }
};

float env(float t, float k) { return std::exp(-t * k); }

// Scales `v` so its RMS is `rms`.
void normalise(std::vector<float>& v, float rms) {
    double sum = 0.0;
    for (const float x : v) sum += static_cast<double>(x) * static_cast<double>(x);
    const double now = std::sqrt(sum / static_cast<double>(std::max<std::size_t>(v.size(), 1)));
    if (now <= 1e-12) return;
    const float k = static_cast<float>(rms / now);
    for (float& x : v) x *= k;
}

void normalisePeak(std::vector<float>& v, float peak) {
    float m = 0.0f;
    for (const float x : v) m = std::max(m, std::abs(x));
    if (m <= 1e-12f) return;
    const float k = peak / m;
    for (float& x : v) x *= k;
}

// Slow, irregular 0..1 swells made of a few sines whose frequencies are whole cycles per loop, so the pattern
// repeats exactly. `phase` shifts it so the roar, the howl and the surf do not move together.
float gust(float t, float loop, float phase) {
    const float a = std::sin(kTwoPi * 2.0f * t / loop + 0.7f + phase);
    const float b = std::sin(kTwoPi * 5.0f * t / loop + 2.1f + phase * 1.7f);
    const float c = std::sin(kTwoPi * 11.0f * t / loop + 4.0f + phase * 2.3f);
    return std::clamp(0.5f + 0.5f * (0.55f * a + 0.30f * b + 0.15f * c), 0.0f, 1.0f);
}

// A far-off gull: a rising and falling cry with a wobble, softened by distance.
float gull(float u, float dur) {
    if (u < 0.0f || u > dur) return 0.0f;
    const float p = u / dur;
    const float hz = 1350.0f + 1100.0f * std::sin(kPi * std::pow(p, 0.8f)) + 70.0f * std::sin(kTwoPi * 38.0f * u);
    return std::sin(kTwoPi * hz * u) * std::pow(std::sin(kPi * p), 1.6f);
}

} // namespace

std::vector<float> synthRotorLoop(std::uint32_t rateHz) {
    const float rate = static_cast<float>(rateHz);
    const std::size_t n = static_cast<std::size_t>(kRotorLoopSeconds * rate);
    std::vector<float> out(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / rate;
        // The thump: the harmonics of the blade-pass rate with a pulse-like spectrum (a sharp slap every beat).
        float thump = 0.0f;
        for (int k = 1; k <= 14; ++k)
            thump += std::sin(kTwoPi * kRotorBladePassHz * static_cast<float>(k) * t + 0.4f * static_cast<float>(k)) /
                     std::pow(static_cast<float>(k), 0.85f);
        const float beat = 0.5f + 0.5f * std::sin(kTwoPi * kRotorBladePassHz * t);          // swells with each blade
        const float rumble = 0.55f * std::sin(kTwoPi * 28.0f * t) + 0.35f * std::sin(kTwoPi * 42.0f * t + 1.0f);
        const float whine  = 0.05f * std::sin(kTwoPi * 1120.0f * t) * (0.6f + 0.4f * beat);
        out[i] = thump * 0.16f * (0.5f + 0.5f * beat) + rumble * 0.20f + whine;
    }
    float peak = 0.0f;
    for (const float v : out) peak = std::max(peak, std::abs(v));
    if (peak > 0.0f)
        for (float& v : out) v *= 0.85f / peak;
    return out;
}

std::vector<float> synthOutdoorBed(std::uint32_t rateHz) {
    const float rate = static_cast<float>(rateHz);
    const float loop = kOutdoorLoopSeconds;
    const std::size_t n  = static_cast<std::size_t>(loop * rate);
    const std::size_t xf = static_cast<std::size_t>(2.0f * rate);   // the loop seam is cross-faded over 2 s
    const std::size_t total = n + xf;

    std::vector<float> raw(total, 0.0f), part(total);
    const auto mix = [&](float rms) {
        normalise(part, rms);
        for (std::size_t i = 0; i < total; ++i) raw[i] += part[i];
    };
    const auto time = [&](std::size_t i) { return static_cast<float>(i) / rate; };

    {   // The roar: deep, broad wind that swells and falls with the gusts, with some hiss in the strong ones.
        Noise nz{101};
        OnePole a{0.055f}, b{0.055f}, c{0.055f}, hiss{0.12f};
        for (std::size_t i = 0; i < total; ++i) {
            const float t = time(i), g = gust(t, loop, 0.0f);
            const float x = nz.next();
            const float body = c.run(b.run(a.run(x)));
            part[i] = body * (0.30f + 0.70f * g) + hiss.run(x) * 0.05f * g * g;
        }
        mix(0.36f);
    }
    {   // The howl: wind finding an edge. A narrow band of noise whose pitch climbs as a gust builds.
        Noise nz{202};
        BandPass bp{14.0f, rate};
        for (std::size_t i = 0; i < total; ++i) {
            const float t = time(i), g = gust(t, loop, 1.3f);
            part[i] = bp.run(nz.next(), 330.0f + 330.0f * g) * (g * g * g);
        }
        mix(0.20f);
    }
    {   // Surf: a slow swell every 8 seconds, a low boom with a hiss of foam along the crest, and a quiet murmur.
        Noise nz{303};
        OnePole lowA{0.075f}, lowB{0.075f}, foam{0.22f}, murmur{0.03f};
        for (std::size_t i = 0; i < total; ++i) {
            const float t = time(i);
            const float wave = std::pow(std::max(0.0f, std::sin(kTwoPi * 3.0f * t / loop)), 2.5f) *
                               (0.75f + 0.25f * std::sin(kTwoPi * 7.0f * t / loop + 1.0f));
            const float x = nz.next();
            part[i] = lowB.run(lowA.run(x)) * (0.04f + 0.96f * wave) * 3.0f + foam.run(nz.next()) * wave * wave * 0.20f +
                      murmur.run(nz.next()) * 0.6f;
        }
        mix(0.55f);
    }
    {   // A gull far away, twice.
        OnePole soft{0.40f};
        for (std::size_t i = 0; i < total; ++i) {
            const float t = time(i);
            const float s = gull(t - 5.5f, 0.85f) + 0.7f * gull(t - 6.5f, 0.55f) + gull(t - 14.8f, 0.7f) + 0.8f * gull(t - 15.7f, 0.9f);
            part[i] = soft.run(s);
        }
        // Not normalised: a fixed, very quiet level (the rest of the bed is what sets the scale).
        for (std::size_t i = 0; i < total; ++i) raw[i] += part[i] * 1.40f;
    }
    {   // A ship's horn across the water, once: a low note with a slow rise and fall.
        OnePole soft{0.09f};
        for (std::size_t i = 0; i < total; ++i) {
            const float u = time(i) - 9.3f;
            float s = 0.0f;
            if (u > 0.0f && u < 3.0f) {
                const float e = std::min(u / 0.3f, 1.0f) * std::min((3.0f - u) / 1.1f, 1.0f);
                s = (std::sin(kTwoPi * 117.0f * u) + 0.5f * std::sin(kTwoPi * 234.0f * u) + 0.22f * std::sin(kTwoPi * 351.0f * u)) * e * e;
            }
            part[i] = soft.run(s);
        }
        for (std::size_t i = 0; i < total; ++i) raw[i] += part[i] * 0.40f;
    }
    {   // Sea ice shifting: a slow, low groan.
        OnePole soft{0.06f};
        float ph = 0.0f;
        for (std::size_t i = 0; i < total; ++i) {
            const float u = time(i) - 19.0f;
            float s = 0.0f;
            if (u > 0.0f && u < 1.6f) {
                const float hz = 64.0f + 14.0f * u + 8.0f * std::sin(kTwoPi * 2.3f * u);
                ph += kTwoPi * hz / rate;
                if (ph > kTwoPi) ph -= kTwoPi;
                const float e = std::sin(kPi * u / 1.6f);
                s = (ph / kPi - 1.0f) * e * e;
            }
            part[i] = soft.run(s);
        }
        for (std::size_t i = 0; i < total; ++i) raw[i] += part[i] * 0.15f;
    }

    normalisePeak(raw, 0.85f);

    // Join the end to the start with an equal-power cross-fade so the loop has no seam.
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        if (i >= xf) { out[i] = raw[i]; continue; }
        const float a = 0.5f * kPi * static_cast<float>(i) / static_cast<float>(xf);
        out[i] = raw[i] * std::sin(a) + raw[n + i] * std::cos(a);
    }
    return out;
}

std::vector<float> synthSnowStep(std::uint32_t rateHz) {
    const float rate = static_cast<float>(rateHz);
    const std::size_t n = static_cast<std::size_t>(0.20f * rate);
    std::vector<float> out(n, 0.0f);
    Noise nz{505};
    BandPass crunch{3.0f, rate};
    OnePole thud{0.10f};
    const float grains[] = {0.000f, 0.011f, 0.026f, 0.047f, 0.075f};
    const float gains[]  = {1.00f, 0.80f, 0.65f, 0.40f, 0.22f};
    for (std::size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / rate;
        float g = 0.0f;
        for (int k = 0; k < 5; ++k)
            if (t >= grains[k]) g += gains[k] * env(t - grains[k], 110.0f);
        const float x = nz.next();
        const float body = std::sin(kTwoPi * 85.0f * t) * env(t, 34.0f) * 0.55f + thud.run(x) * env(t, 30.0f) * 1.2f;
        out[i] = crunch.run(x, 2600.0f + 900.0f * nz.next()) * g * 2.2f + body;
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(n, 96); ++i) out[n - 1 - i] *= static_cast<float>(i) / 96.0f;
    normalisePeak(out, 0.85f);
    return out;
}

} // namespace carnage::audio
