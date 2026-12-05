#include "game/Vehicle.hpp"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <limits>

namespace carnage {

namespace {

constexpr float kGravity         = 24.0f;   // matches MovementConfig::gravity
constexpr float kGlue            = 0.30f;   // m the ground may fall away under a vehicle before it leaves it (as the player's snap-down)
constexpr float kBoostRelock     = 0.25f;   // tank level an emptied boost must refill to before it fires again
constexpr float kBoostRefillWait = 0.8f;    // s off boost before the tank starts to refill
constexpr float kOverspeedBleed  = 7.0f;    // m/s^2 lost above the current top speed (boost over, soft ground)
constexpr float kMaxSubstep      = 0.30f;   // m of travel per collision pass: well under the body, so nothing tunnels
constexpr float kMaxTilt         = 0.6f;    // rad
constexpr float kWallAlignRate   = 4.0f;    // rad/s the nose swings along a wall after a glancing hit
constexpr glm::vec3 kUp{0.0f, 1.0f, 0.0f};
constexpr glm::vec3 kRightAxis{1.0f, 0.0f, 0.0f};
constexpr glm::vec3 kBackAxis{0.0f, 0.0f, 1.0f};

// Snowcat: quick, tight, climbs anything, light armour. Jeep: heavy, quicker on tarmac, wide turns,
// rams hard, and loses its grip and speed on snow and ice.
constexpr VehicleSpec kSnowcat{
    /*cruise*/ 21.0f, /*boost*/ 32.0f, /*reverse*/ 7.0f,
    /*accel*/ 14.0f, /*boostAccel*/ 22.0f, /*brake*/ 30.0f, /*handbrake*/ 9.0f, /*coastDrag*/ 0.35f,
    /*turnRate*/ 2.6f, /*turnFalloff*/ 28.0f, /*pivot*/ 0.35f, /*grip*/ 16.0f, /*driftGrip*/ 3.0f,
    /*hillPenalty*/ 0.30f, /*stepUp*/ 1.0f,
    /*hl*/ 2.2f, /*hw*/ 1.15f, /*height*/ 1.9f,
    /*seat*/ -0.35f, 1.55f, 0.35f,
    /*boostDrain*/ 0.22f, /*boostRefill*/ 0.12f,
    /*ramDamage*/ 5.0f, /*ramSlowdown*/ 0.12f, /*damageScale*/ 0.85f, /*mass*/ 1.3f,
    /*snow*/ 1.0f, /*ice*/ 0.9f, /*snowGrip*/ 0.9f, /*iceGrip*/ 0.7f, /*other*/ 1.0f};

constexpr VehicleSpec kJeep{
    /*cruise*/ 27.0f, /*boost*/ 31.0f, /*reverse*/ 8.0f,
    /*accel*/ 9.0f, /*boostAccel*/ 14.0f, /*brake*/ 26.0f, /*handbrake*/ 8.0f, /*coastDrag*/ 0.30f,
    /*turnRate*/ 1.9f, /*turnFalloff*/ 26.0f, /*pivot*/ 0.0f, /*grip*/ 12.0f, /*driftGrip*/ 3.5f,
    /*hillPenalty*/ 1.0f, /*stepUp*/ 0.55f,
    /*hl*/ 2.45f, /*hw*/ 1.05f, /*height*/ 2.1f,
    /*seat*/ -0.40f, 1.70f, 0.30f,
    /*boostDrain*/ 0.35f, /*boostRefill*/ 0.10f,
    /*ramDamage*/ 7.5f, /*ramSlowdown*/ 0.04f, /*damageScale*/ 0.5f, /*mass*/ 3.2f,
    /*snow*/ 0.70f, /*ice*/ 0.55f, /*snowGrip*/ 0.7f, /*iceGrip*/ 0.45f, /*other*/ 0.92f};

glm::mat3 rotX(float a) { return glm::mat3(glm::rotate(glm::mat4(1.0f), a, kRightAxis)); }
glm::mat3 rotZ(float a) { return glm::mat3(glm::rotate(glm::mat4(1.0f), a, kBackAxis)); }

glm::quat frame(float yaw, float pitch, float roll) {
    return glm::angleAxis(yaw, kUp) * glm::angleAxis(pitch, kRightAxis) * glm::angleAxis(roll, kBackAxis);
}

float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

// ---- names and tuning ------------------------------------------------------------------------

std::optional<VehicleType> parseVehicleType(std::string_view t) {
    if (t == "snowcat")        return VehicleType::Snowcat;
    if (t == "syndicate_jeep") return VehicleType::SyndicateJeep;
    return std::nullopt;
}

std::string_view vehicleTypeName(VehicleType t) {
    return t == VehicleType::Snowcat ? "snowcat" : "syndicate_jeep";
}

std::string_view vehicleLabel(VehicleType t) {
    return t == VehicleType::Snowcat ? "SNOWCAT" : "JEEP";
}

const VehicleSpec& vehicleSpec(VehicleType t) {
    return t == VehicleType::Snowcat ? kSnowcat : kJeep;
}

SurfaceFeel vehicleSurface(VehicleType t, Material m) {
    const VehicleSpec& s = vehicleSpec(t);
    switch (m) {
        case Material::AsphaltWet: return {1.0f, 1.0f};
        case Material::SnowPacked: return {s.snowSpeed, s.snowGrip};
        case Material::WaterIce:   return {s.iceSpeed, s.iceGrip};
        default:                   return {s.otherSpeed, 1.0f};
    }
}

// ---- Vehicle ---------------------------------------------------------------------------------

Vehicle::Vehicle(VehicleType type, glm::vec3 pos, float yaw)
    : type_(type), spec_(&vehicleSpec(type)), spawn_(pos), spawnYaw_(yaw) {
    resetToSpawn();
}

void Vehicle::resetToSpawn() {
    pos_ = {spawn_.x, spawn_.z};
    y_   = spawn_.y;
    vel_ = glm::vec2(0.0f);
    vy_  = 0.0f;
    yaw_ = spawnYaw_;
    pitch_ = roll_ = 0.0f;
    grounded_ = true;
    lastGroundY_ = spawn_.y;
    surface_ = Material::Concrete;
    steer_ = 0.0f;
    boost_ = 1.0f;
    boostIdle_ = 0.0f;
    boosting_ = boostLocked_ = drift_ = false;
    events_ = {};
    prevPos_ = position();
    prevYaw_ = yaw_;
    prevPitch_ = prevRoll_ = 0.0f;
    std::fill(ramCooldown_.begin(), ramCooldown_.end(), 0.0f);
}

float Vehicle::forwardSpeed() const { return glm::dot(vel_, forward()); }

float Vehicle::topSpeed() const {
    return spec_->cruiseSpeed * vehicleSurface(type_, surface_).speed;
}

float Vehicle::boostTopSpeed() const {
    return spec_->boostSpeed * vehicleSurface(type_, surface_).speed;
}

glm::vec3 Vehicle::position(float alpha) const {
    return glm::mix(prevPos_, position(), alpha);
}

glm::quat Vehicle::orientation() const { return frame(yaw_, pitch_, roll_); }

glm::quat Vehicle::orientation(float alpha) const {
    return frame(glm::mix(prevYaw_, yaw_, alpha), glm::mix(prevPitch_, pitch_, alpha), glm::mix(prevRoll_, roll_, alpha));
}

glm::quat Vehicle::heading(float alpha) const {
    return glm::angleAxis(glm::mix(prevYaw_, yaw_, alpha), kUp);
}

glm::vec3 Vehicle::seatEye(float alpha) const {
    return position(alpha) + orientation(alpha) * glm::vec3(spec_->seatX, spec_->seatY, spec_->seatZ);
}

glm::vec3 Vehicle::driverFeet() const {
    const glm::quat h = glm::angleAxis(yaw_, kUp);
    return position() + h * glm::vec3(spec_->seatX, 0.0f, spec_->seatZ);
}

float Vehicle::distanceTo(const glm::vec3& p) const {
    const glm::vec2 d{p.x - pos_.x, p.z - pos_.y};
    const float lx = glm::dot(d, right()), lf = glm::dot(d, forward()), ly = p.y - y_;
    const glm::vec3 out{lx - std::clamp(lx, -spec_->halfWidth, spec_->halfWidth),
                        ly - std::clamp(ly, 0.0f, spec_->height),
                        lf - std::clamp(lf, -spec_->halfLength, spec_->halfLength)};
    return glm::length(out);
}

void Vehicle::circles(glm::vec2 out[3], float& radius) const {
    radius = spec_->halfWidth;
    const float off = std::max(0.0f, spec_->halfLength - radius);
    const glm::vec2 f = forward();
    out[0] = pos_ + f * off;
    out[1] = pos_;
    out[2] = pos_ - f * off;
}

void Vehicle::update(float dt, const VehicleInput& in, const World& world) {
    events_   = {};
    prevPos_  = position();
    prevYaw_  = yaw_;
    prevPitch_ = pitch_;
    prevRoll_ = roll_;
    for (float& c : ramCooldown_) c = std::max(0.0f, c - dt);

    steerAndDrive(dt, in);
    move(dt, world);
    follow(dt, world);

    if (y_ < kVehicleKillY) resetToSpawn();
}

void Vehicle::steerAndDrive(float dt, const VehicleInput& in) {
    const VehicleSpec& s = *spec_;
    const float throttle = std::clamp(in.throttle, -1.0f, 1.0f);
    const float steerIn  = std::clamp(in.steer, -1.0f, 1.0f);

    // Steering eases towards the input (snappy, but the wheel is not a switch).
    const float steerRate = (steerIn == 0.0f || steerIn * steer_ < 0.0f) ? 8.0f : 5.0f;
    steer_ += std::clamp(steerIn - steer_, -steerRate * dt, steerRate * dt);

    // Boost: needs throttle, drains while held, refills after a pause, and an emptied tank has to
    // refill a little before it fires again so it does not stutter.
    const bool wasBoosting = boosting_;
    if (boostLocked_ && boost_ >= kBoostRelock) boostLocked_ = false;
    boosting_ = in.boost && throttle > 0.0f && !boostLocked_ && boost_ > 0.0f;
    if (boosting_) {
        boostIdle_ = 0.0f;
        boost_ -= s.boostDrain * dt;
        if (boost_ <= 0.0f) {
            boost_ = 0.0f;
            boostLocked_ = true;
            boosting_ = false;
            events_.boostEmpty = true;
        }
    } else {
        boostIdle_ += dt;
        if (boostIdle_ >= kBoostRefillWait) boost_ = std::min(1.0f, boost_ + s.boostRefill * dt);
    }
    if (boosting_ && !wasBoosting) events_.boostStarted = true;

    // Steering first, from the speed along the old heading: authority is none without motion (except
    // a tracked pivot), most at low speed, and fades as the vehicle gets quick. Reversing turns the
    // nose the other way, like a car. The velocity itself does not turn with the nose; the part of it
    // that is now sideways is what grip fights (and what a drift is).
    const float vf0  = glm::dot(vel_, forward());
    const float sp   = std::abs(vf0);
    const float fade = 1.0f / (1.0f + (sp / s.turnFalloff) * (sp / s.turnFalloff));
    const float lock = std::max(std::clamp(sp / 2.5f, 0.0f, 1.0f) * fade, s.pivot * fade);
    float rate = -steer_ * s.turnRate * lock * (vf0 < -0.3f ? -1.0f : 1.0f);
    if (!grounded_) rate *= 0.25f;
    else if (in.handbrake && sp > 4.0f) rate *= 1.5f;
    yaw_ += rate * dt;

    drift_ = false;
    if (!grounded_) return;   // in the air the velocity is simply kept

    float vf = glm::dot(vel_, forward());
    float vl = glm::dot(vel_, right());
    const SurfaceFeel sf = vehicleSurface(type_, surface_);
    const float top   = s.cruiseSpeed * sf.speed;
    const float limit = boosting_ ? s.boostSpeed * sf.speed : top;

    if (throttle > 0.0f) {
        if (vf < 0.0f) {
            vf = std::min(0.0f, vf + s.brake * throttle * dt);        // brake out of a reverse first
        } else if (vf < limit) {
            const float a = (boosting_ ? s.boostAccel : s.accel) * throttle *
                            (1.0f - 0.55f * std::clamp(vf / limit, 0.0f, 1.0f));
            vf = std::min(vf + a * dt, limit);
        }
    } else if (throttle < 0.0f) {
        if (vf > 0.3f) vf = std::max(0.0f, vf - s.brake * -throttle * dt);
        else           vf = std::max(vf + throttle * s.accel * 0.6f * dt, -s.reverseSpeed * sf.speed);
    } else {
        const float decel = (s.coastDrag * std::abs(vf) + 0.8f) * dt;
        vf -= std::copysign(std::min(std::abs(vf), decel), vf);
    }
    if (vf > limit) vf = std::max(limit, vf - kOverspeedBleed * dt);

    if (in.handbrake) vf -= std::copysign(std::min(std::abs(vf), s.handbrake * dt), vf);

    // Gravity along the slope: slows a climb, speeds a descent (the jeep feels it, the snowcat hardly).
    vf -= kGravity * std::sin(pitch_) * s.hillPenalty * dt;

    drift_ = in.handbrake && std::abs(vf) > 4.0f;
    vl *= std::exp(-(in.handbrake ? s.driftGrip : s.grip) * sf.grip * dt);
    vel_ = forward() * vf + right() * vl;
}

void Vehicle::move(float dt, const World& world) {
    const VehicleSpec& s = *spec_;
    const float before = glm::length(vel_);
    const int   steps  = std::max(1, static_cast<int>(std::ceil(before * dt / kMaxSubstep)));
    glm::vec2   pushed{0.0f};   // everything the walls pushed the body out by this tick
    for (int i = 0; i < steps; ++i) {
        pos_ += vel_ * (dt / static_cast<float>(steps));
        for (int pass = 0; pass < 2; ++pass) {
            glm::vec2 c[3];
            float     radius = 0.0f;
            circles(c, radius);
            bool any = false;
            for (const glm::vec2& centre : c) {
                glm::vec2 p = centre;
                if (world.resolveWalls(p, y_, radius, s.stepUp, vel_)) {
                    pos_ += p - centre;
                    pushed += p - centre;
                    any = true;
                }
            }
            if (!any) break;
        }
    }
    if (glm::dot(pushed, pushed) <= 1e-10f) return;

    // Scraping along a wall costs a little; a head-on hit has already lost its speed to the wall.
    vel_ *= std::exp(-0.4f * dt);
    const float lost = before - glm::length(vel_);
    if (lost > 3.0f) events_.crashImpact = lost;

    // A glancing hit turns the nose along the wall (a car is deflected, it does not keep pushing
    // into it, which would grind all its speed away). Head-on hits are left alone.
    const glm::vec2 n = glm::normalize(pushed);
    const float speed = glm::length(vel_);
    if (speed > 1.0f && glm::dot(forward(), vel_) > 0.0f && glm::dot(forward(), n) < 0.0f) {
        const float target = std::atan2(-vel_.x, -vel_.y);
        const float delta  = std::remainder(target - yaw_, glm::two_pi<float>());
        if (std::abs(delta) < 0.7f) yaw_ += std::clamp(delta, -kWallAlignRate * dt, kWallAlignRate * dt);
    }
}

void Vehicle::follow(float dt, const World& world) {
    const VehicleSpec& s = *spec_;
    const float yOld = y_;
    const glm::vec2 f = forward(), r = right();
    // The four samples sit inside the front and rear collision circles, so a wall that stops the
    // circles never reaches a sample. On the ground they see surfaces up to a slope of about 30
    // degrees above the centre as well as a step, so a long climb is followed instead of mistaken
    // for a cliff.
    const float la = s.halfLength * 0.8f, wa = s.halfWidth * 0.7f;
    const std::array<glm::vec2, 4> off{{{la, -wa}, {la, wa}, {-la, -wa}, {-la, wa}}};  // FL FR RL RR
    const float maxSurface = grounded_ ? yOld + std::max(s.stepUp, 0.6f * la) : yOld + 0.3f;

    std::array<float, 4> h{};
    std::array<bool, 4>  ok{};
    float hi = -std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < 4; ++i) {
        if (const auto g = world.ground(pos_ + f * off[i].x + r * off[i].y, maxSurface)) {
            h[i] = g->height;
            ok[i] = true;
            hi = std::max(hi, h[i]);
        }
    }
    // A corner hanging over a drop (the edge of a bridge, a cliff) has nothing under it; it does
    // not pull the body down. Slopes up to about 33 degrees stay well inside this.
    float sum = 0.0f;
    int   n   = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        if (ok[i] && h[i] >= hi - 2.4f) { sum += h[i]; ++n; }
        else ok[i] = false;
    }
    const bool  haveGround = n > 0;
    const float gy = haveGround ? sum / static_cast<float>(n) : 0.0f;
    if (grounded_ && haveGround)
        if (const auto c = world.ground(pos_, maxSurface)) surface_ = c->material;

    const auto avg = [&](std::size_t a, std::size_t b) {
        float t = 0.0f;
        int   c = 0;
        if (ok[a]) { t += h[a]; ++c; }
        if (ok[b]) { t += h[b]; ++c; }
        return c ? t / static_cast<float>(c) : gy;
    };
    float pitchT = std::clamp(std::atan2(avg(0, 1) - avg(2, 3), 2.0f * la), -kMaxTilt, kMaxTilt);
    float rollT  = std::clamp(std::atan2(avg(1, 3) - avg(0, 2), 2.0f * wa), -kMaxTilt, kMaxTilt);
    float tiltRate = 14.0f;

    bool settled = false;
    if (grounded_) {
        if (!haveGround) {
            grounded_ = false;
        } else {
            // A vehicle that finds the ground falling away from under its flight path by more than
            // kGlue leaves the ground: off a ramp's lip, a ledge, a cliff. A crest or a plateau edge
            // is only a bend in the slope and stays glued; steps and curbs up never launch.
            const float dg         = gy - lastGroundY_;
            const float slopeLimit = 0.15f + glm::length(vel_) * dt * 0.7f;
            const float vySlope    = std::abs(dg) <= slopeLimit ? std::clamp(dg / dt, -14.0f, 14.0f) : 0.0f;
            const float ballistic  = yOld + vy_ * dt - 0.5f * kGravity * dt * dt;
            if (ballistic > gy + kGlue) {
                grounded_ = false;
            } else {
                const float climb = (10.0f + 0.7f * glm::length(vel_)) * dt;
                y_ = gy > y_ ? std::min(gy, y_ + climb) : gy;
                vy_ = vySlope;
                lastGroundY_ = gy;
                settled = true;
            }
        }
    }
    if (!settled) {
        vy_ -= kGravity * dt;
        y_  += vy_ * dt;
        pitchT = std::clamp(std::atan2(vy_, std::max(glm::length(vel_), 1.0f)) * 0.8f, -kMaxTilt, kMaxTilt);
        rollT  = 0.0f;
        tiltRate = 4.0f;
        if (haveGround && y_ <= gy) {
            events_.landImpact = std::max(0.0f, -vy_);
            y_ = gy;
            vy_ = 0.0f;
            lastGroundY_ = gy;
            grounded_ = true;
        }
    }
    const float k = std::min(1.0f, tiltRate * dt);
    pitch_ += (pitchT - pitch_) * k;
    roll_  += (rollT - roll_) * k;
}

Vehicle::RamResult Vehicle::ram(Combat& combat, float dt) {
    (void)dt;
    RamResult res;
    const float speed = glm::length(vel_);
    if (!grounded_ || !(speed >= kRamMinSpeed)) return res;

    const std::span<const Target> targets = combat.targets();
    if (ramCooldown_.size() < targets.size()) ramCooldown_.resize(targets.size(), 0.0f);

    const glm::vec2 dir = vel_ / speed;
    const glm::vec2 f = forward(), r = right();
    const glm::vec3 from = position() + glm::vec3(0.0f, 0.8f, 0.0f);

    for (std::size_t i = 0; i < targets.size(); ++i) {
        const Target& t = targets[i];
        if (!t.alive() || t.held || ramCooldown_[i] > 0.0f) continue;
        if (t.max().y < y_ || t.min().y > y_ + spec_->height) continue;

        const glm::vec2 d{t.center.x - pos_.x, t.center.z - pos_.y};
        const float lx = glm::dot(d, r), lf = glm::dot(d, f);
        const float reach = std::max(t.half.x, t.half.z) + 0.1f;
        if (std::abs(lx) > spec_->halfWidth + reach || std::abs(lf) > spec_->halfLength + reach) continue;
        const float dl = glm::length(d);
        if (dl > 1e-3f && glm::dot(dir, d / dl) < 0.25f) continue;   // not driving into it

        const float damage = spec_->ramDamage * speed;
        const glm::vec3 normal = dl > 1e-3f ? glm::normalize(glm::vec3(-d.x, 0.0f, -d.y)) : glm::vec3(0.0f, 1.0f, 0.0f);
        const bool killed = combat.damageTarget(i, damage, t.center, normal, from);
        ramCooldown_[i] = kRamCooldown;
        ++res.hits;
        if (killed) ++res.kills;
        res.damage += damage;
    }
    if (res.hits > 0) {
        res.speed   = speed;
        res.hitStop = res.kills > 0 ? 0.10f : 0.06f;
        res.trauma  = std::clamp(0.25f + 0.35f * speed / spec_->boostSpeed, 0.0f, 0.7f);
        vel_ *= 1.0f - spec_->ramSlowdown;
    }
    return res;
}

// ---- drawing the hull ------------------------------------------------------------------------

void Vehicle::collect(float alpha, bool driven, std::vector<DrawBox>& out) const {
    const glm::quat q   = orientation(alpha);
    const glm::mat3 rot = glm::mat3_cast(q);
    const glm::vec3 p   = position(alpha);
    const auto add = [&](glm::vec3 c, glm::vec3 half, glm::vec3 color, Material m, bool emissive = false,
                         const glm::mat3& local = glm::mat3(1.0f)) {
        out.push_back({p + rot * c, half, rot * local, color, emissive, m});
    };
    const glm::vec3 steel{0.10f, 0.11f, 0.12f};
    const glm::vec3 lamp{1.0f, 0.92f, 0.7f};

    if (type_ == VehicleType::Snowcat) {
        const glm::vec3 paint{0.90f, 0.42f, 0.07f};
        for (const float x : {-0.85f, 0.85f}) {
            add({x, 0.38f, 0.0f}, {0.30f, 0.38f, 2.2f}, steel, Material::Steel);          // track
            add({x, 0.78f, 0.0f}, {0.33f, 0.04f, 2.25f}, {0.16f, 0.17f, 0.18f}, Material::Steel);   // fender
        }
        add({0.0f, 0.70f, 0.0f}, {0.95f, 0.30f, 2.0f}, paint, Material::PaintedMetal);    // hull
        add({0.0f, 1.05f, -1.35f}, {0.85f, 0.18f, 0.85f}, paint, Material::PaintedMetal);  // hood
        add({0.0f, 0.65f, -2.28f}, {0.95f, 0.14f, 0.08f}, steel, Material::Steel);          // plough bar
        add({-0.62f, 0.95f, -2.2f}, {0.14f, 0.07f, 0.05f}, lamp, Material::Emissive, true);
        add({0.62f, 0.95f, -2.2f}, {0.14f, 0.07f, 0.05f}, lamp, Material::Emissive, true);
        add({0.0f, 0.62f, 2.22f}, {0.4f, 0.05f, 0.04f}, {0.9f, 0.1f, 0.1f}, Material::Emissive, true);   // tail light bar
        if (!driven) {
            add({0.0f, 1.25f, 0.45f}, {0.90f, 0.50f, 1.0f}, paint, Material::PaintedMetal);   // cab
            add({0.0f, 1.72f, 0.45f}, {0.95f, 0.05f, 1.05f}, steel, Material::Steel);         // roof
            add({0.0f, 1.28f, -0.57f}, {0.80f, 0.34f, 0.04f}, {0.35f, 0.5f, 0.6f}, Material::Plastic);  // windscreen
        }
    } else {
        const glm::vec3 paint{0.19f, 0.22f, 0.18f};
        const glm::vec3 stripe{0.78f, 0.12f, 0.16f};
        for (const float x : {-1.0f, 1.0f})
            for (const float z : {-1.5f, 1.5f})
                add({x, 0.46f, z}, {0.22f, 0.46f, 0.46f}, steel, Material::Steel);          // wheel
        add({0.0f, 0.78f, 0.0f}, {0.95f, 0.22f, 2.4f}, {0.14f, 0.15f, 0.15f}, Material::Steel);   // chassis
        add({0.0f, 1.18f, 0.25f}, {0.98f, 0.30f, 2.1f}, paint, Material::PaintedMetal);     // body
        add({0.0f, 1.42f, -1.7f}, {0.92f, 0.18f, 0.74f}, paint, Material::PaintedMetal);    // hood
        add({0.0f, 1.37f, -0.9f}, {0.94f, 0.03f, 0.04f}, stripe, Material::Emissive, true);  // stripe where the hood ends
        add({0.0f, 0.88f, -2.6f}, {1.05f, 0.22f, 0.10f}, steel, Material::Steel);           // ram bumper
        add({0.0f, 1.25f, -2.55f}, {0.85f, 0.04f, 0.06f}, steel, Material::Steel);          // grille bar
        add({-0.68f, 1.38f, -2.45f}, {0.14f, 0.08f, 0.05f}, lamp, Material::Emissive, true);
        add({0.68f, 1.38f, -2.45f}, {0.14f, 0.08f, 0.05f}, lamp, Material::Emissive, true);
        add({0.0f, 0.95f, 2.45f}, {0.45f, 0.05f, 0.04f}, {0.9f, 0.1f, 0.1f}, Material::Emissive, true);
        if (!driven) {
            add({0.0f, 1.95f, 0.5f}, {0.96f, 0.06f, 1.1f}, paint, Material::PaintedMetal);   // roof
            for (const float x : {-0.9f, 0.9f}) {
                add({x, 1.6f, -0.5f}, {0.05f, 0.35f, 0.05f}, steel, Material::Steel);         // pillars
                add({x, 1.6f, 1.6f}, {0.05f, 0.35f, 0.05f}, steel, Material::Steel);
            }
        }
    }
}

// ---- getting in and out ----------------------------------------------------------------------

bool vehicleInReach(const Vehicle& v, const glm::vec3& eye, const glm::vec3& forward) {
    if (v.speed() > kEnterMaxSpeed) return false;
    const float d = v.distanceTo(eye);
    if (d > kEnterReach) return false;
    if (d < 1.0f) return true;   // right beside it: no need to aim
    const glm::vec3 centre = v.position() + glm::vec3(0.0f, v.spec().height * 0.5f, 0.0f);
    const glm::vec3 to = centre - eye;
    const float len = glm::length(to);
    if (len < 1e-3f) return true;
    return glm::dot(glm::normalize(forward), to / len) >= 0.5f;
}

std::optional<glm::vec3> findExitSpot(const World& world, const Vehicle& v) {
    const VehicleSpec& s = v.spec();
    const glm::vec2 c = {v.position().x, v.position().z};
    const glm::vec2 f = v.forward(), r = v.right();
    const float vy = v.position().y;

    // Driver side (left) first, then the right, the rear and the front; two distances each.
    struct Dir { glm::vec2 d; float half; };
    const std::array<Dir, 4> dirs{{{-r, s.halfWidth}, {r, s.halfWidth}, {-f, s.halfLength}, {f, s.halfLength}}};
    for (const float extra : {0.9f, 1.7f}) {
        for (const Dir& dir : dirs) {
            const glm::vec2 p2 = c + dir.d * (dir.half + extra);
            const auto g = world.ground(p2, vy + 0.9f);
            if (!g || g->height < vy - 0.8f || g->material == Material::WaterIce) continue;
            const float gy = g->height;

            glm::vec2 settled = p2, vel{0.0f};
            if (world.resolveWalls(settled, gy, 0.45f, 0.4f, vel) && glm::length(settled - p2) > 0.02f) continue;
            if (world.ceiling(p2, gy, gy + 1.9f)) continue;

            // A thin wall between the seat and the spot would pass the checks above.
            const glm::vec3 from{c.x, vy + 0.9f, c.y};
            const glm::vec3 to{p2.x, gy + 0.9f, p2.y};
            const glm::vec3 delta = to - from;
            const float len = glm::length(delta);
            if (len > 1e-3f && world.raycast(from, delta / len, len)) continue;
            return glm::vec3{p2.x, gy, p2.y};
        }
    }
    return std::nullopt;
}

float clampLookYaw(float relYaw) {
    const float w = std::remainder(relYaw, glm::two_pi<float>());
    return std::clamp(w, -kLookLimit, kLookLimit);
}

// ---- the fleet -------------------------------------------------------------------------------

void Vehicles::reset(std::span<const VehicleSpawn> spawns) {
    fleet_.clear();
    fleet_.reserve(spawns.size());
    for (const VehicleSpawn& sp : spawns) fleet_.emplace_back(sp.type, sp.pos, sp.yaw);
    driving_ = -1;
    blend_ = prevBlend_ = 1.0f;
}

int Vehicles::enterable(const glm::vec3& eye, const glm::vec3& forward) const {
    int   best = -1;
    float bestD = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < fleet_.size(); ++i) {
        if (!vehicleInReach(fleet_[i], eye, forward)) continue;
        const float d = fleet_[i].distanceTo(eye);
        if (d < bestD) { bestD = d; best = static_cast<int>(i); }
    }
    return best;
}

bool Vehicles::enter(int i, const glm::vec3& eye) {
    if (driving() || i < 0 || static_cast<std::size_t>(i) >= fleet_.size()) return false;
    driving_ = i;
    enterEye_ = eye;
    blend_ = prevBlend_ = 0.0f;
    return true;
}

ExitOutcome Vehicles::exit(const World& world) {
    const Vehicle* v = driven();
    if (!v) return {};
    if (!v->grounded()) return {ExitResult::Airborne, {}};
    if (v->speed() > kExitMaxSpeed) return {ExitResult::TooFast, {}};
    const auto spot = findExitSpot(world, *v);
    if (!spot) return {ExitResult::Blocked, {}};
    driving_ = -1;
    blend_ = prevBlend_ = 1.0f;
    return {ExitResult::Ok, *spot};
}

void Vehicles::forceExit(bool resetVehicle) {
    if (Vehicle* v = driven(); v && resetVehicle) v->resetToSpawn();
    driving_ = -1;
    blend_ = prevBlend_ = 1.0f;
}

void Vehicles::tick(float dt, const VehicleInput& driverInput, const World& world) {
    prevBlend_ = blend_;
    blend_ = std::min(1.0f, blend_ + dt / kSeatBlend);
    VehicleInput parked;
    parked.handbrake = true;
    for (std::size_t i = 0; i < fleet_.size(); ++i)
        fleet_[i].update(dt, static_cast<int>(i) == driving_ ? driverInput : parked, world);
}

float Vehicles::seatBlend(float alpha) const {
    return glm::mix(prevBlend_, blend_, alpha);
}

glm::vec3 Vehicles::eye(float alpha) const {
    const Vehicle* v = driven();
    if (!v) return enterEye_;
    return glm::mix(enterEye_, v->seatEye(alpha), smoothstep01(seatBlend(alpha)));
}

void Vehicles::collect(float alpha, std::vector<DrawBox>& out) const {
    for (std::size_t i = 0; i < fleet_.size(); ++i)
        fleet_[i].collect(alpha, static_cast<int>(i) == driving_, out);
}

std::optional<PointLight> Vehicles::headlight(float alpha) const {
    const Vehicle* v = driven();
    if (!v) return std::nullopt;
    const glm::vec3 fwd = v->orientation(alpha) * glm::vec3(0.0f, 0.0f, -1.0f);
    return PointLight{v->position(alpha) + glm::vec3(0.0f, 1.2f, 0.0f) + fwd * 5.0f, {3.4f, 3.1f, 2.6f}, 16.0f};
}

void Vehicles::buildCockpit(float alpha, const glm::quat& lookRelative, std::vector<DrawBox>& out) const {
    const Vehicle* v = driven();
    if (!v || seatBlend(alpha) < 0.5f) return;

    // Everything below is placed in the vehicle's frame around the driver's eye (x right, y up,
    // z back), then turned into camera space, so it stays put while the head looks around.
    const glm::mat3 toCam = glm::mat3_cast(glm::inverse(lookRelative));
    const bool cat = v->type() == VehicleType::Snowcat;
    const glm::vec3 paint = cat ? glm::vec3(0.90f, 0.42f, 0.07f) : glm::vec3(0.19f, 0.22f, 0.18f);
    const glm::vec3 steel{0.09f, 0.10f, 0.11f};
    const auto add = [&](glm::vec3 c, glm::vec3 half, const glm::mat3& local, glm::vec3 color, Material m,
                         bool emissive = false) {
        out.push_back({toCam * c, half, toCam * local, color, emissive, m});
    };
    const glm::mat3 I(1.0f);

    // Roll cage: a header across the top of the windscreen, two A-pillars leaning back, two roof rails.
    add({0.0f, 0.52f, -0.62f}, {0.80f, 0.035f, 0.035f}, I, paint, Material::PaintedMetal);
    for (const float x : {-0.78f, 0.78f}) {
        add({x, 0.12f, -0.62f}, {0.035f, 0.46f, 0.035f}, rotZ(x < 0.0f ? 0.10f : -0.10f), paint, Material::PaintedMetal);
        add({x, 0.52f, 0.0f}, {0.03f, 0.03f, 0.64f}, I, steel, Material::Steel);
    }
    add({0.0f, 0.52f, 0.62f}, {0.80f, 0.03f, 0.03f}, I, steel, Material::Steel);

    // Dash with the two gauges: speed (left) and boost (right).
    const glm::vec3 dash{0.0f, -0.40f, -0.60f};
    add(dash, {0.80f, 0.10f, 0.20f}, rotX(0.18f), steel, Material::Steel);
    const float speed01 = std::clamp(v->speed() / std::max(v->boostTopSpeed(), 1.0f), 0.0f, 1.0f);
    const bool  over = v->speed() > v->topSpeed() * 1.02f;   // past the plain top speed: the boost range
    const glm::vec3 gaugeBack{0.05f, 0.05f, 0.06f};
    const float gw = 0.34f;
    add(dash + glm::vec3(-0.45f, 0.095f, -0.04f), {gw * 0.5f + 0.01f, 0.006f, 0.02f}, rotX(0.18f), gaugeBack, Material::Steel);
    add(dash + glm::vec3(0.45f, 0.095f, -0.04f), {gw * 0.5f + 0.01f, 0.006f, 0.02f}, rotX(0.18f), gaugeBack, Material::Steel);
    if (speed01 > 0.01f)
        add(dash + glm::vec3(-0.45f - gw * 0.5f + gw * 0.5f * speed01, 0.103f, -0.04f), {gw * 0.5f * speed01, 0.006f, 0.014f},
            rotX(0.18f), over ? glm::vec3(0.9f, 0.22f, 0.27f) : glm::vec3(0.96f, 0.64f, 0.38f), Material::Emissive, true);
    const float b = v->boost01();
    if (b > 0.01f)
        add(dash + glm::vec3(0.45f - gw * 0.5f + gw * 0.5f * b, 0.103f, -0.04f), {gw * 0.5f * b, 0.006f, 0.014f}, rotX(0.18f),
            v->boostLocked() ? glm::vec3(0.9f, 0.22f, 0.27f) : glm::vec3(0.35f, 0.8f, 1.0f), Material::Emissive, true);

    // Steering wheel: a ring of eight segments tilted towards the driver, turning with the wheel.
    const glm::mat3 tilt = rotX(-1.0f);
    const glm::vec3 hub{0.0f, -0.27f, -0.44f};
    const float turn = v->steerAngle() * -1.1f;
    for (int k = 0; k < 8; ++k) {
        const float a = glm::two_pi<float>() * static_cast<float>(k) / 8.0f + turn;
        const glm::vec3 p = tilt * glm::vec3(std::cos(a), std::sin(a), 0.0f) * 0.15f;
        add(hub + p, {0.062f, 0.014f, 0.014f}, tilt * rotZ(a + glm::half_pi<float>()), steel, Material::Leather);
    }
    add(hub, {0.025f, 0.025f, 0.02f}, tilt, paint, Material::PaintedMetal);
    add(hub, {0.14f, 0.012f, 0.012f}, tilt * rotZ(turn), steel, Material::Leather);
}

} // namespace carnage
