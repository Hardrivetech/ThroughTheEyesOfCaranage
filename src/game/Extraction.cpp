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

// The rescue variant (Level 01): Vance comes in on foot, grabs the player and pulls them out, then the helicopter in the yard.
//   0.0-0.9    fade in; the player, standing where the level ended, looks along the way Vance will come
//   1.5-6.5    Vance walks in along the level's route (rescue_0, rescue_1 ... spawns) to the player
//   6.5-7.3    she reaches out and grabs their wrist (the arm, a jolt of the camera), and turns to lead
//   7.3-11.0   she pulls them out along the same route backwards: the camera is the player, dragged after her
//   11.0       cut (through a dip) to the yard outside: the helicopter is down, its door sliding open
//   11.2-13.5  Vance and the player run across the yard and aboard
//   13.6-14.2  the door shuts; 13.8-17.6 it lifts off and climbs away; fade to black over the last second
constexpr float kRescueYardShift = 2.6f;   // yard time t is the standard pickup's time t - 2.6 (door already opening, skids down)
const ExtractionLine kRescueLines[] = {
    {"VANCE: CARNAGE! STAY WITH ME. THIS PLACE IS LOCKING DOWN.", 2.0f, 5.0f},
    {"VANCE: ON YOUR FEET. I AM GETTING YOU OUT. MOVE!", 6.7f, 8.9f},
    {"VANCE: KEEP RUNNING. THE YARD IS CLEAR AND THE BIRD IS WAITING.", 9.0f, 10.9f},
    {"VANCE: IN! GO, GO, GO!", 11.3f, 13.3f},
    {"VANCE: HQ, I HAVE HIM. WE ARE LEAVING.", 14.4f, 16.5f},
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

// A coordinate that is finite and within a hundred kilometres (so the squares in a length cannot overflow).
float coord(float v, float def) { return std::isfinite(v) ? std::clamp(v, -1.0e5f, 1.0e5f) : def; }

ExtractionSetup sane(ExtractionSetup s) {
    s.playerFeet.x = coord(s.playerFeet.x, 0.0f);
    s.playerFeet.y = coord(s.playerFeet.y, 0.0f);
    s.playerFeet.z = coord(s.playerFeet.z, 0.0f);
    s.eyeHeight    = std::clamp(finiteOr(s.eyeHeight, 1.7f), 0.5f, 3.0f);
    s.yaw          = wrapPi(finiteOr(s.yaw, 0.0f));
    s.landingY     = coord(s.landingY, s.playerFeet.y);
    s.roomFeet.x   = coord(s.roomFeet.x, s.playerFeet.x);
    s.roomFeet.y   = coord(s.roomFeet.y, s.playerFeet.y);
    s.roomFeet.z   = coord(s.roomFeet.z, s.playerFeet.z);
    s.roomYaw      = wrapPi(finiteOr(s.roomYaw, 0.0f));
    s.pathCount    = std::clamp(s.pathCount, 0, kExtractionPathPoints);
    for (int i = 0; i < kExtractionPathPoints; ++i) {   // a bad point is where the player stands
        glm::vec3& p = s.path[i];
        p = {coord(p.x, s.roomFeet.x), coord(p.y, s.roomFeet.y), coord(p.z, s.roomFeet.z)};
    }
    return s;
}

} // namespace

std::span<const ExtractionLine> extractionLines(bool rescue) {
    return rescue ? std::span<const ExtractionLine>(kRescueLines) : std::span<const ExtractionLine>(kLines);
}

namespace {

// The standard pickup (everything in the helicopter's own story), for a sanitised setup.
ExtractionFrame sampleStandard(const ExtractionSetup& s, float t) {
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
            o.subtitleText  = kLines[i].text;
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

// ---- the rescue ------------------------------------------------------------------------------------

// The route a figure walks: points[0..n-1], linear between them (the ground, stairs and all).
struct Route {
    const glm::vec3* pts;
    int n;
    float length() const {
        float l = 0.0f;
        for (int i = 1; i < n; ++i) l += glm::length(pts[i] - pts[i - 1]);
        return l;
    }
    // The point `d` metres along (clamped to the ends) and the direction of travel there.
    glm::vec3 at(float d, glm::vec3* dir = nullptr) const {
        d = std::max(d, 0.0f);
        glm::vec3 last = n >= 2 ? glm::normalize(pts[n - 1] - pts[n - 2] + glm::vec3(0, 1e-6f, 0)) : glm::vec3(0, 0, -1);
        for (int i = 1; i < n; ++i) {
            const glm::vec3 seg = pts[i] - pts[i - 1];
            const float len = glm::length(seg);
            if (d <= len || i == n - 1) {
                if (dir) *dir = len > 1e-5f ? seg / len : last;
                return len > 1e-5f ? pts[i - 1] + seg * std::min(d / len, 1.0f) : pts[i];
            }
            d -= len;
        }
        if (dir) *dir = last;
        return pts[n > 0 ? n - 1 : 0];
    }
};

float headingOf(const glm::vec3& dir, float fallback) {
    return (std::abs(dir.x) + std::abs(dir.z) > 1e-4f) ? std::atan2(-dir.x, -dir.z) : fallback;
}

ExtractionFrame sampleRescue(const ExtractionSetup& s, float t) {
    t = std::clamp(finiteOr(t, 0.0f), 0.0f, kRescueDuration);
    const glm::vec3 up{0.0f, 1.0f, 0.0f};
    const float T = kRescueDuration;

    // The helicopter, its door and the rotor come from the standard sequence, in the yard (shifted in time).
    ExtractionFrame o = sampleStandard(s, std::max(t - kRescueYardShift, 0.0f));
    o.time = t;
    o.heliVisible = t >= kRescueCutTime - 0.1f;
    o.vanceVisible = false;

    // ---- the yard: the player's stage (the spawn) and the way to the door
    const glm::vec3 f{-std::sin(s.yaw), 0.0f, -std::cos(s.yaw)};
    const glm::vec3 r{std::cos(s.yaw), 0.0f, -std::sin(s.yaw)};
    const glm::vec3 land{s.playerFeet.x + f.x * kExtractionLandDistance, s.landingY, s.playerFeet.z + f.z * kExtractionLandDistance};
    const glm::vec3 doorStand = land - f * 1.6f;

    // ---- the room: Vance's route in, and the way back out (the same points, reversed)
    glm::vec3 fwd[kExtractionPathPoints + 1];
    glm::vec3 back[kExtractionPathPoints + 1];
    const int n = std::clamp(s.pathCount, 1, kExtractionPathPoints);
    for (int i = 0; i < n; ++i) fwd[i] = s.path[i];
    fwd[n] = s.roomFeet;                                // the last step is to the player
    const int nf = n + 1;
    for (int i = 0; i < nf; ++i) back[i] = fwd[nf - 1 - i];
    const Route in{fwd, nf}, out{back, nf};
    const float L = in.length();
    const glm::vec3 eyeUp = up * s.eyeHeight;
    const float gap = 1.0f;                             // she stops this far short of the player
    const float walkLen = std::max(L - gap, 0.0f);

    if (t < kRescueCutTime) {
        // Vance's position and heading in the room.
        glm::vec3 dir{0.0f, 0.0f, -1.0f};
        glm::vec3 vp = fwd[0];
        float heading = s.roomYaw + kPi;
        if (t >= 1.5f && t < 7.3f) {
            vp = in.at(walkLen * smooth((t - 1.5f) / 5.0f), &dir);
            heading = headingOf(dir, heading);
        } else if (t >= 7.3f) {
            const float u = smooth((t - 7.3f) / 3.7f);          // eased pull out
            const float d = std::min(L * u, L);                 // how far the player has been dragged back along the route
            const glm::vec3 lead = out.at(std::min(d + 1.3f, L), &dir);   // she runs ahead of them
            vp = lead;
            heading = headingOf(dir, heading);
        }
        o.vancePos = vp;
        o.vanceYaw = heading;
        o.vanceVisible = t >= 1.5f;
        o.vanceReach = smooth((t - 6.4f) / 0.5f) * (1.0f - smooth((t - 10.8f) / 0.2f));

        // Her turn at the grab: she faces the player until 7.0, then leads the way out.
        if (t >= 6.2f && t < 7.3f) {
            const glm::vec3 toPlayer = s.roomFeet - vp;
            const float face = headingOf(toPlayer, heading);
            const float lead = headingOf(out.at(0.0f + 1.3f, &dir), heading);
            o.vanceYaw = face + wrapPi(lead - face) * smooth((t - 7.0f) / 0.3f);
        }

        // The camera is the player's eyes.
        const float eyeBob = t >= 7.3f ? 0.04f * std::sin(t * 12.0f) : 0.0f;
        if (t < 7.3f) {
            o.eye = s.roomFeet + eyeUp;
            const glm::vec3 ahead = o.eye + glm::vec3(-std::sin(s.roomYaw), 0.0f, -std::cos(s.roomYaw)) * 12.0f;
            const glm::vec3 she   = o.vancePos + up * 1.4f;
            o.target = glm::mix(ahead, she, smooth((t - 1.6f) / 1.0f));
            const float jolt = 0.06f * smooth((t - 6.5f) / 0.1f) * (1.0f - smooth((t - 6.6f) / 0.5f));
            o.eye += glm::vec3(std::sin(t * 60.0f), std::sin(t * 47.0f + 1.0f), std::sin(t * 53.0f + 2.0f)) * jolt;
        } else {
            const float u = smooth((t - 7.3f) / 3.7f);
            glm::vec3 d2;
            o.eye    = out.at(std::min(L * u, L), &d2) + eyeUp + up * eyeBob;
            o.target = o.vancePos + up * 1.45f;
        }
        o.fovDegrees = 72.0f + (t >= 7.3f ? 6.0f * smooth((t - 7.3f) / 1.0f) : 0.0f);
        o.rotorLoudness = 0.12f + 0.35f * smooth(t / 10.0f);
        o.playerVisible = false;
    } else {
        // The yard. Vance leads, the player follows, across to the door and aboard.
        const float run = smooth((t - 11.2f) / 2.3f);
        const bool visible = t >= 11.2f && t < 13.5f;
        o.vanceVisible  = visible;
        o.vancePos      = glm::mix(s.playerFeet, doorStand, run);
        o.vanceYaw      = s.yaw;
        o.playerVisible = visible;
        o.playerPos     = glm::mix(s.playerFeet - f * 1.2f, doorStand - f * 1.2f, run);
        o.playerYaw     = s.yaw;
        o.eye    = s.playerFeet + up * 1.7f + r * 7.5f - f * 1.0f;
        const glm::vec3 runners = glm::mix(o.playerPos + up * 1.2f, o.heliPos + up * 1.5f, smooth((t - 13.3f) / 0.8f));
        o.target     = runners;
        o.fovDegrees = 52.0f;
    }

    // ---- subtitles and screen
    o.subtitle = -1;
    o.subtitleText = nullptr;
    o.subtitleAlpha = 0.0f;
    for (std::size_t i = 0; i < std::size(kRescueLines); ++i) {
        if (t >= kRescueLines[i].start && t < kRescueLines[i].end) {
            o.subtitle      = static_cast<int>(i);
            o.subtitleText  = kRescueLines[i].text;
            o.subtitleAlpha = smooth((t - kRescueLines[i].start) / 0.25f) * (1.0f - smooth((t - (kRescueLines[i].end - 0.25f)) / 0.25f));
        }
    }
    const float fadeIn  = 1.0f - smooth(t / 0.9f);
    const float fadeOut = smooth((t - (T - 1.0f)) / 1.0f);
    const float cutDip  = 0.85f * (1.0f - smooth(std::abs(t - kRescueCutTime) / 0.15f));
    o.fade      = std::max({fadeIn, fadeOut, cutDip});
    o.letterbox = smooth(t / 0.8f) * (1.0f - smooth((t - (T - 0.5f)) / 0.5f));
    return o;
}

} // namespace

ExtractionFrame sampleExtraction(const ExtractionSetup& in, float t) {
    const ExtractionSetup s = sane(in);
    return isRescue(s) ? sampleRescue(s, t) : sampleStandard(s, t);
}

namespace {
void appendHelicopter(const ExtractionFrame& fr, std::vector<DrawBox>& out);
}

void appendExtractionBoxes(const ExtractionFrame& fr, std::vector<DrawBox>& out) {
    if (fr.heliVisible) appendHelicopter(fr, out);
    // A standing figure (Vance in her jacket and scarf, or the player in dark armour) from boxes, feet at `pos`.
    const auto figure = [&](glm::vec3 pos, float yaw, glm::vec3 jacket, glm::vec3 trim, glm::vec3 skin, glm::vec3 hair,
                            float reach, bool glow) {
        const glm::mat3 V = headingAxes(yaw);
        const auto body = [&](glm::vec3 c, glm::vec3 half, glm::vec3 color, const glm::mat3& local = glm::mat3(1.0f),
                              Material m = Material::Plastic) { out.push_back({pos + V * c, half, V * local, color, m == Material::Emissive, m}); };
        body({-0.10f, 0.40f, 0.0f}, {0.09f, 0.40f, 0.10f}, {0.07f, 0.08f, 0.10f});    // legs
        body({0.10f, 0.40f, 0.0f}, {0.09f, 0.40f, 0.10f}, {0.07f, 0.08f, 0.10f});
        body({0.0f, 1.12f, 0.0f}, {0.21f, 0.32f, 0.12f}, jacket);                     // torso
        body({-0.29f, 1.10f, 0.0f}, {0.06f, 0.30f, 0.07f}, jacket);                   // left arm hangs
        // The right arm swings out to grab: its long axis turns from down to forward by `reach`.
        const float a = reach * 1.45f;
        body({0.29f, 1.38f - 0.30f * std::cos(a), 0.30f * std::sin(a)}, {0.06f, 0.30f, 0.07f}, jacket, rotX(a));
        body({0.0f, 1.46f, -0.02f}, {0.23f, 0.06f, 0.14f}, trim);                     // scarf / collar
        body({0.0f, 1.66f, 0.0f}, {0.11f, 0.13f, 0.11f}, skin);                       // head
        body({0.0f, 1.80f, 0.01f}, {0.12f, 0.05f, 0.12f}, hair);
        if (glow) body({0.0f, 1.20f, 0.125f}, {0.06f, 0.06f, 0.01f}, {3.0f, 0.2f, 0.1f}, glm::mat3(1.0f), Material::Emissive);   // chest light
    };
    if (fr.vanceVisible)
        figure(fr.vancePos, fr.vanceYaw, {0.10f, 0.20f, 0.22f}, {0.55f, 0.08f, 0.06f}, {0.70f, 0.52f, 0.40f}, {0.10f, 0.07f, 0.06f}, fr.vanceReach, false);
    if (fr.playerVisible)
        figure(fr.playerPos, fr.playerYaw, {0.13f, 0.13f, 0.15f}, {0.30f, 0.30f, 0.32f}, {0.60f, 0.50f, 0.45f}, {0.05f, 0.05f, 0.05f}, 0.0f, true);
}

namespace {
void appendHelicopter(const ExtractionFrame& fr, std::vector<DrawBox>& out) {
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

}
} // namespace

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
        t_      = duration();
        return true;
    }
    t_ += std::isfinite(dt) ? std::max(dt, 0.0f) : 0.0f;
    if (t_ >= duration()) {
        t_      = duration();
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
