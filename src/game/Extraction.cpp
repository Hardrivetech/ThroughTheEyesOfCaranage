#include "game/Extraction.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace carnage {

namespace {

constexpr float kPi = 3.14159265358979f;

// The beats, in seconds from the start:
//   0.0-0.9   fade in from black, the player looks up at the helicopter coming in over the horizon
//   0.9-6.0   it flies in, flares and slows to a hover over the landing spot
//   6.0-8.0   it settles on the ground
//   8.1-8.9   the cabin door slides open; Vance is in the doorway from 8.5
//   9.0-11.0  the player walks up to the door (the camera moves with them)
//  11.0       cut to a wide shot from outside; the door closes (11.0-11.6)
//  11.2-15.0  the helicopter lifts off and climbs away; fade to black over the last second
constexpr float kLandStart = 6.0f, kLandEnd = 8.0f, kLiftStart = 11.2f;

const ExtractionLine kLines[] = {
    {"VANCE: HQ TO CARNAGE. I SEE YOU. HOLD POSITION, I AM COMING IN.", 2.0f, 5.2f},
    {"VANCE: THAT WAS THE LAST OF THEM. GOOD WORK, CARNAGE. GET IN.", 8.8f, 11.0f},
    {"VANCE: THE BRIEFING TABLE IS WAITING. BUCKLE UP, WE ARE GOING HOME.", 11.2f, 14.4f},
};

float smooth(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
float finiteOr(float v, float def) { return std::isfinite(v) ? v : def; }
float wrapPi(float a) {
    a = std::fmod(a, 2.0f * kPi);
    if (a > kPi) a -= 2.0f * kPi;
    if (a < -kPi) a += 2.0f * kPi;
    return a;
}

// Right-handed basis for a heading in the camera's yaw convention: forward (-sin, 0, -cos), right (cos, 0, -sin).
glm::mat3 headingAxes(float heading) {
    const float s = std::sin(heading), c = std::cos(heading);
    return glm::mat3(glm::vec3(c, 0.0f, -s), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(-s, 0.0f, -c));
}
glm::mat3 rotX(float a) { return glm::mat3(glm::rotate(glm::mat4(1.0f), a, glm::vec3(1.0f, 0.0f, 0.0f))); }
glm::mat3 rotY(float a) { return glm::mat3(glm::rotate(glm::mat4(1.0f), a, glm::vec3(0.0f, 1.0f, 0.0f))); }
glm::mat3 rotZ(float a) { return glm::mat3(glm::rotate(glm::mat4(1.0f), a, glm::vec3(0.0f, 0.0f, 1.0f))); }

ExtractionSetup sane(ExtractionSetup s) {
    s.playerFeet.x = finiteOr(s.playerFeet.x, 0.0f);
    s.playerFeet.y = finiteOr(s.playerFeet.y, 0.0f);
    s.playerFeet.z = finiteOr(s.playerFeet.z, 0.0f);
    s.eyeHeight    = std::clamp(finiteOr(s.eyeHeight, 1.7f), 0.5f, 3.0f);
    s.yaw          = wrapPi(finiteOr(s.yaw, 0.0f));
    s.landingY     = finiteOr(s.landingY, s.playerFeet.y);
    return s;
}

} // namespace

std::span<const ExtractionLine> extractionLines() { return kLines; }

ExtractionFrame sampleExtraction(const ExtractionSetup& in, float t) {
    const ExtractionSetup s = sane(in);
    t = std::clamp(finiteOr(t, 0.0f), 0.0f, kExtractionDuration);
    const glm::vec3 up{0.0f, 1.0f, 0.0f};
    const glm::vec3 f{-std::sin(s.yaw), 0.0f, -std::cos(s.yaw)};   // the way the player faces
    const glm::vec3 r{std::cos(s.yaw), 0.0f, -std::sin(s.yaw)};

    ExtractionFrame o;
    o.time = t;

    // ---- the helicopter's path -----------------------------------------------------------------------
    const glm::vec3 land{s.playerFeet.x + f.x * kExtractionLandDistance, s.landingY, s.playerFeet.z + f.z * kExtractionLandDistance};
    const glm::vec3 start = land + f * 95.0f - r * 28.0f + up * 42.0f;
    const glm::vec3 hover = land + up * 7.5f;
    glm::vec3 nose;   // horizontal heading while it flies away
    {
        // Final heading: the left (door) side faces the player, so the nose points along (-f) x up.
        const glm::vec3 fin = glm::cross(-f, up);
        nose = glm::normalize(fin);
    }
    const glm::vec3 approach = glm::normalize(glm::vec3(land.x - start.x, 0.0f, land.z - start.z));
    const float headA = std::atan2(-approach.x, -approach.z);
    const float headF = std::atan2(-nose.x, -nose.z);

    glm::vec3 pos;
    if (t < kLandStart) {
        const float u = t / kLandStart;
        pos = glm::mix(start, hover, 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u));   // fast, then braking
    } else if (t < kLandEnd) {
        pos = glm::mix(hover, land, smooth((t - kLandStart) / (kLandEnd - kLandStart)));
    } else if (t < kLiftStart) {
        pos = land;
    } else {
        const float lift = smooth((t - kLiftStart) / (kExtractionDuration - kLiftStart));
        pos = land + up * (75.0f * lift) + nose * (60.0f * lift * lift);
    }
    const float heading = headA + wrapPi(headF - headA) * smooth((t - 3.2f) / 3.0f);
    const float bump    = smooth((t - 0.5f) / 1.5f) * (1.0f - smooth((t - 4.2f) / 1.8f));
    const float noseDown = 0.28f * bump + 0.20f * smooth((t - 12.0f) / 2.5f);   // positive tilts the nose down
    const float roll = 0.06f * std::sin(1.3f * t) * (1.0f - smooth((t - 6.0f) / 2.0f));
    o.heliPos   = pos;
    o.heliAxes  = headingAxes(heading) * rotX(noseDown) * rotZ(roll);
    o.rotorAngle = 28.0f * t;
    o.tailAngle  = 55.0f * t;
    o.grounded   = t >= kLandEnd && t < kLiftStart;
    o.doorOpen   = std::clamp(smooth((t - 8.1f) / 0.8f) - smooth((t - 11.0f) / 0.6f), 0.0f, 1.0f);

    // ---- Vance, in the doorway (the door is on the helicopter's left; she faces the player) -----------
    o.vanceVisible = t >= 8.5f && t < 11.2f && o.doorOpen > 0.5f;
    o.vancePos     = o.heliPos + o.heliAxes * glm::vec3(-0.55f, 0.62f, -0.25f);
    o.vanceYaw     = s.yaw + kPi;

    // ---- the camera ----------------------------------------------------------------------------------
    o.rotorLoudness = t < kLiftStart ? 0.15f + 0.85f * smooth(t / 5.0f) : 1.0f - smooth((t - 11.5f) / 3.5f);
    if (t < kExtractionCutTime) {
        const glm::vec3 eye0 = s.playerFeet + up * s.eyeHeight;
        const glm::vec3 stand = glm::vec3(land.x, s.landingY + s.eyeHeight, land.z) - f * 3.0f;
        glm::vec3 eye = glm::mix(eye0, stand, smooth((t - 9.0f) / 2.0f));
        const float shake = 0.012f * o.rotorLoudness;   // the downwash
        eye += glm::vec3(std::sin(t * 31.0f), 0.7f * std::sin(t * 23.0f + 1.0f), std::sin(t * 27.0f + 2.0f)) * shake;
        const glm::vec3 track = o.heliPos + up * 1.0f;
        const glm::vec3 door  = o.heliPos - f * 1.0f + up * 1.5f;
        o.eye        = eye;
        o.target     = glm::mix(track, door, smooth((t - 7.0f) / 2.0f));
        o.fovDegrees = 70.0f;
    } else {
        o.eye        = s.playerFeet + up * 2.6f + r * 2.5f - f * 2.0f;
        o.target     = o.heliPos + up * 1.5f;
        o.fovDegrees = 48.0f;
    }

    // ---- subtitles, screen ---------------------------------------------------------------------------
    for (std::size_t i = 0; i < std::size(kLines); ++i) {
        if (t >= kLines[i].start && t < kLines[i].end) {
            o.subtitle      = static_cast<int>(i);
            o.subtitleAlpha = smooth((t - kLines[i].start) / 0.25f) * (1.0f - smooth((t - (kLines[i].end - 0.25f)) / 0.25f));
        }
    }
    const float fadeIn  = 1.0f - smooth(t / 0.9f);
    const float fadeOut = smooth((t - (kExtractionDuration - 1.0f)) / 1.0f);
    const float cutDip  = 0.85f * (1.0f - smooth(std::abs(t - kExtractionCutTime) / 0.15f));
    o.fade      = std::max({fadeIn, fadeOut, cutDip});
    o.letterbox = smooth(t / 0.8f) * (1.0f - smooth((t - (kExtractionDuration - 0.5f)) / 0.5f));

    o.lightPos   = o.heliPos + o.heliAxes * glm::vec3(0.0f, 0.5f, 2.4f);
    o.lightPower = 1.0f;
    return o;
}

void appendExtractionBoxes(const ExtractionFrame& fr, std::vector<DrawBox>& out) {
    const glm::mat3& A = fr.heliAxes;
    const auto part = [&](glm::vec3 c, glm::vec3 half, glm::vec3 color, Material m, const glm::mat3& local = glm::mat3(1.0f)) {
        out.push_back({fr.heliPos + A * c, half, A * local, color, m == Material::Emissive, m});
    };
    const glm::vec3 hull{0.17f, 0.19f, 0.23f}, dark{0.06f, 0.07f, 0.08f}, glass{0.10f, 0.16f, 0.22f}, red{0.55f, 0.08f, 0.06f};

    // cabin: floor, roof, back wall, right wall, and the left wall in two pieces with the door gap between them
    part({0.0f, 0.55f, -0.3f}, {1.15f, 0.07f, 1.9f}, dark, Material::Steel);
    part({0.0f, 2.75f, -0.3f}, {1.15f, 0.08f, 1.9f}, hull, Material::Steel);
    part({0.0f, 1.65f, -2.2f}, {1.15f, 1.10f, 0.06f}, hull, Material::Steel);
    part({1.10f, 1.65f, -0.3f}, {0.06f, 1.10f, 1.9f}, hull, Material::Steel);
    part({-1.10f, 1.65f, 1.20f}, {0.06f, 1.10f, 0.70f}, hull, Material::Steel);
    part({-1.10f, 1.65f, -1.60f}, {0.06f, 1.10f, 0.60f}, hull, Material::Steel);
    // the sliding door: it closes the gap (z -1.0..0.5) and slides forward and outward when open
    part({-1.22f, 1.65f, -0.25f + 1.45f * fr.doorOpen}, {0.05f, 1.07f, 0.77f}, red, Material::Steel);
    // nose, windscreen and seats
    part({0.0f, 1.20f, 1.95f}, {1.0f, 0.65f, 0.55f}, hull, Material::Steel);
    part({0.0f, 2.05f, 2.20f}, {0.95f, 0.40f, 0.35f}, glass, Material::Plastic);
    part({0.5f, 0.95f, 1.35f}, {0.30f, 0.30f, 0.25f}, dark, Material::Plastic);
    part({-0.5f, 0.95f, 1.35f}, {0.30f, 0.30f, 0.25f}, dark, Material::Plastic);
    part({0.6f, 0.85f, -1.6f}, {0.40f, 0.20f, 0.40f}, dark, Material::Plastic);
    // the pilot, seated at the right controls: torso, head, helmet
    part({0.5f, 1.45f, 1.30f}, {0.22f, 0.32f, 0.15f}, {0.18f, 0.22f, 0.14f}, Material::Plastic);
    part({0.5f, 1.97f, 1.32f}, {0.14f, 0.15f, 0.14f}, {0.75f, 0.55f, 0.42f}, Material::Plastic);
    part({0.5f, 2.04f, 1.30f}, {0.16f, 0.10f, 0.16f}, dark, Material::Steel);
    // tail boom, fin, stabiliser and tail rotor
    part({0.0f, 1.95f, -4.8f}, {0.22f, 0.28f, 2.6f}, hull, Material::Steel);
    part({0.0f, 2.60f, -7.2f}, {0.08f, 0.60f, 0.50f}, red, Material::Steel);
    part({0.0f, 2.00f, -6.8f}, {0.80f, 0.05f, 0.30f}, hull, Material::Steel);
    part({0.35f, 2.55f, -7.3f}, {0.04f, 0.70f, 0.06f}, dark, Material::Steel, rotX(fr.tailAngle));
    part({0.35f, 2.55f, -7.3f}, {0.04f, 0.06f, 0.70f}, dark, Material::Steel, rotX(fr.tailAngle));
    // mast, hub and the two crossed main blades
    part({0.0f, 3.10f, -0.3f}, {0.12f, 0.30f, 0.12f}, dark, Material::Steel);
    part({0.0f, 3.45f, -0.3f}, {0.20f, 0.08f, 0.20f}, dark, Material::Steel);
    part({0.0f, 3.55f, -0.3f}, {5.50f, 0.03f, 0.18f}, dark, Material::Steel, rotY(fr.rotorAngle));
    part({0.0f, 3.55f, -0.3f}, {5.50f, 0.03f, 0.18f}, dark, Material::Steel, rotY(fr.rotorAngle + kPi * 0.5f));
    // skids and struts
    for (const float x : {-0.95f, 0.95f}) {
        part({x, 0.12f, -0.2f}, {0.06f, 0.06f, 2.2f}, dark, Material::Steel);
        part({x, 0.35f, 1.00f}, {0.05f, 0.30f, 0.05f}, dark, Material::Steel);
        part({x, 0.35f, -1.40f}, {0.05f, 0.30f, 0.05f}, dark, Material::Steel);
    }
    // lights: a white searchlight under the nose, a red beacon on the tail
    part({0.0f, 0.50f, 2.45f}, {0.12f, 0.10f, 0.08f}, {4.0f, 4.0f, 3.5f}, Material::Emissive);
    part({0.0f, 3.25f, -7.3f}, {0.08f, 0.08f, 0.08f}, {3.2f, 0.2f, 0.1f}, Material::Emissive);

    if (fr.vanceVisible) {
        const glm::mat3 V = headingAxes(fr.vanceYaw);
        const auto body = [&](glm::vec3 c, glm::vec3 half, glm::vec3 color) {
            out.push_back({fr.vancePos + V * c, half, V, color, false, Material::Plastic});
        };
        body({-0.10f, 0.40f, 0.0f}, {0.09f, 0.40f, 0.10f}, {0.07f, 0.08f, 0.10f});    // legs
        body({0.10f, 0.40f, 0.0f}, {0.09f, 0.40f, 0.10f}, {0.07f, 0.08f, 0.10f});
        body({0.0f, 1.12f, 0.0f}, {0.21f, 0.32f, 0.12f}, {0.10f, 0.20f, 0.22f});      // jacket
        body({-0.29f, 1.10f, 0.0f}, {0.06f, 0.30f, 0.07f}, {0.10f, 0.20f, 0.22f});    // arms
        body({0.29f, 1.10f, 0.0f}, {0.06f, 0.30f, 0.07f}, {0.10f, 0.20f, 0.22f});
        body({0.0f, 1.46f, -0.02f}, {0.23f, 0.06f, 0.14f}, {0.55f, 0.08f, 0.06f});    // red scarf
        body({0.0f, 1.66f, 0.0f}, {0.11f, 0.13f, 0.11f}, {0.70f, 0.52f, 0.40f});      // head
        body({0.0f, 1.80f, 0.01f}, {0.12f, 0.05f, 0.12f}, {0.10f, 0.07f, 0.06f});     // dark hair
    }
}

void ExtractionPlayer::start(const ExtractionSetup& s) {
    setup_  = s;
    t_      = 0.0f;
    prev_   = 0.0f;
    active_ = true;
}

bool ExtractionPlayer::update(float dt, bool skip) {
    if (!active_) return false;
    prev_ = t_;
    if (skip) {
        active_ = false;
        t_      = kExtractionDuration;
        return true;
    }
    t_ += std::isfinite(dt) ? std::max(dt, 0.0f) : 0.0f;
    if (t_ >= kExtractionDuration) {
        t_      = kExtractionDuration;
        active_ = false;
        return true;
    }
    return false;
}

ExtractionFrame ExtractionPlayer::frame(float alpha) const {
    const float a = std::clamp(finiteOr(alpha, 1.0f), 0.0f, 1.0f);
    return sampleExtraction(setup_, prev_ + (t_ - prev_) * a);
}

} // namespace carnage
