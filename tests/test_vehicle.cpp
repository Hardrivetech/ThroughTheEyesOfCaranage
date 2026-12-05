#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "core/PostFx.hpp"
#include "game/Camera.hpp"
#include "game/Combat.hpp"
#include "game/Effects.hpp"
#include "game/Hud.hpp"
#include "game/HudState.hpp"
#include "game/Level.hpp"
#include "game/Movement.hpp"
#include "game/PlayerHealth.hpp"
#include "game/SaveSystem.hpp"
#include "game/Vehicle.hpp"
#include "game/Weapons.hpp"
#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace carnage;
using namespace carnage::test;
using Catch::Approx;

namespace {

constexpr float kPi = 3.14159265358979f;
// The smallest level that loads without a complaint.
constexpr const char* kBase = "level name=t\nspawn pos=0,0,0\nblock min=-5,-5 max=5,5 top=0\n";
const std::string kIslandPath = std::string(CARNAGE_ASSET_DIR) + "/levels/kodiak_island.lvl";

// A long straight road (x -40..40, z +60 .. -length) at height 0 made of `m`.
World road(Material m = Material::AsphaltWet, float length = 1500.0f) {
    World w;
    Block b = solid(-40.0f, -length, 40.0f, 60.0f, 0.0f);
    b.material = m;
    w.add(b);
    return w;
}

VehicleInput gas(float steer = 0.0f) {
    VehicleInput in;
    in.throttle = 1.0f;
    in.steer = steer;
    return in;
}

void run(Vehicle& v, const World& w, const VehicleInput& in, int ticks) {
    for (int i = 0; i < ticks; ++i) v.update(kDt, in, w);
}

// A vehicle at the origin facing -Z, settled onto the ground.
Vehicle settled(VehicleType t, const World& w, glm::vec3 pos = {0.0f, 0.0f, 0.0f}, float yaw = 0.0f) {
    Vehicle v{t, pos, yaw};
    run(v, w, VehicleInput{}, 2);
    return v;
}

// Steers towards a point on the XZ plane, like a player holding W and nudging A / D.
VehicleInput steerTo(const Vehicle& v, glm::vec2 target, float throttle) {
    const glm::vec2 d = target - glm::vec2(v.position().x, v.position().z);
    const float want = std::atan2(-d.x, -d.y);
    const float err  = std::remainder(want - v.yaw(), 2.0f * kPi);
    VehicleInput in;
    in.throttle = throttle;
    in.steer    = std::clamp(-err * 2.5f, -1.0f, 1.0f);
    return in;
}

glm::vec2 xz(const Vehicle& v) { return {v.position().x, v.position().z}; }

float lateralSpeed(const Vehicle& v) { return glm::dot(v.velocity(), v.right()); }

std::string issuesOf(const LevelLoad& r) {
    std::string out;
    for (const LevelIssue& i : r.issues) out += std::to_string(i.line) + ": " + i.message + "\n";
    return out;
}

std::size_t count(const Combat& c, HitKind k) {
    return static_cast<std::size_t>(std::count_if(c.events().begin(), c.events().end(),
                                                  [&](const HitEvent& e) { return e.kind == k; }));
}

} // namespace

// ---------------------------------------------------------------------------
// The `vehicle` record
// ---------------------------------------------------------------------------

TEST_CASE("vehicle record parses both archetypes with pos and yaw in degrees", "[vehicle][level]") {
    const LevelLoad r = parseLevel(std::string(kBase) +
                                   "vehicle type=snowcat pos=1,0.02,-2 yaw=90\n"
                                   "vehicle type=syndicate_jeep pos=-3,0,4.5\n");
    INFO(issuesOf(r));
    REQUIRE(r.clean());
    REQUIRE(r.level.vehicles.size() == 2);
    CHECK(r.level.vehicles[0].type == VehicleType::Snowcat);
    CHECK(r.level.vehicles[0].pos == glm::vec3(1.0f, 0.02f, -2.0f));
    CHECK(r.level.vehicles[0].yaw == Approx(kPi / 2.0f));
    CHECK(r.level.vehicles[1].type == VehicleType::SyndicateJeep);
    CHECK(r.level.vehicles[1].pos == glm::vec3(-3.0f, 0.0f, 4.5f));
    CHECK(r.level.vehicles[1].yaw == 0.0f);   // yaw is optional
}

TEST_CASE("malformed vehicle records are skipped and reported", "[vehicle][level]") {
    const char* bad[] = {
        "vehicle type=tractor pos=0,0,0",          // unknown type
        "vehicle pos=0,0,0",                       // missing type
        "vehicle type=snowcat",                    // missing pos
        "vehicle type=snowcat pos=0,0",            // short vector
        "vehicle type=snowcat pos=0,0,0 yaw=north",// not a number
        "vehicle type=snowcat pos=0,0,0 wheels=4", // unknown key
    };
    for (const char* line : bad) {
        INFO(line);
        const LevelLoad r = parseLevel(std::string(kBase) + line + "\n");
        INFO(issuesOf(r));
        CHECK_FALSE(r.clean());
        CHECK(r.level.vehicles.empty());
    }
    // One bad line does not stop the good ones around it.
    const LevelLoad mixed = parseLevel(std::string(kBase) + "vehicle type=nope pos=0,0,0\nvehicle type=snowcat pos=1,0,1\n");
    CHECK(mixed.level.vehicles.size() == 1);
    INFO(issuesOf(mixed));
    CHECK(mixed.issues.size() == 1);
    CHECK(mixed.issues[0].line == 4);
}

TEST_CASE("an included file's vehicles are turned and moved with the include", "[vehicle][level][include]") {
    const IncludeReader reader = [](std::string_view path) -> std::optional<std::string> {
        if (path == "levels/pois/garage.lvl") return std::string("vehicle type=syndicate_jeep pos=10,0,0 yaw=0\n");
        return std::nullopt;
    };
    const LevelLoad r = parseLevel(std::string(kBase) +
                                   "include path=levels/pois/garage.lvl offset=100,0,-50 yaw=90 prefix=g\n", reader);
    INFO(issuesOf(r));
    REQUIRE(r.clean());
    REQUIRE(r.level.vehicles.size() == 1);
    // One quarter turn: (x, z) -> (z, -x), so (10, 0) -> (0, -10), then the offset.
    CHECK(r.level.vehicles[0].pos.x == Approx(100.0f));
    CHECK(r.level.vehicles[0].pos.z == Approx(-60.0f));
    CHECK(r.level.vehicles[0].yaw == Approx(kPi / 2.0f));   // a vehicle that faced -Z now faces -X
}

TEST_CASE("vehicle type names round trip", "[vehicle]") {
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        const auto parsed = parseVehicleType(vehicleTypeName(t));
        REQUIRE(parsed.has_value());
        CHECK(*parsed == t);
    }
    CHECK_FALSE(parseVehicleType("").has_value());
    CHECK_FALSE(parseVehicleType("Snowcat").has_value());   // exact spelling
    CHECK(vehicleLabel(VehicleType::Snowcat) == "SNOWCAT");
    CHECK(vehicleLabel(VehicleType::SyndicateJeep) == "JEEP");
}

// ---------------------------------------------------------------------------
// Driving: kinematics
// ---------------------------------------------------------------------------

TEST_CASE("throttle accelerates along the heading", "[vehicle][kinematics]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w);
    float last = 0.0f;
    for (int i = 0; i < 60; ++i) {
        v.update(kDt, gas(), w);
        CHECK(v.forwardSpeed() >= last);   // never lets off
        last = v.forwardSpeed();
    }
    CHECK(v.forwardSpeed() > 8.0f);
    CHECK(v.forwardSpeed() < v.spec().cruiseSpeed);
    CHECK(v.position().z < -5.0f);                  // -Z is straight ahead at yaw 0
    CHECK(std::abs(v.position().x) < 1e-3f);        // and no drift sideways
    CHECK(v.grounded());
}

TEST_CASE("top speeds: cruise without boost, more with it", "[vehicle][kinematics]") {
    const World w = road();
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(t));
        Vehicle v = settled(t, w);
        float peak = 0.0f;
        for (int i = 0; i < 60 * 12; ++i) { v.update(kDt, gas(), w); peak = std::max(peak, v.speed()); }
        CHECK(peak == Approx(v.spec().cruiseSpeed).margin(0.05f));
        CHECK(peak <= v.spec().cruiseSpeed + 0.01f);

        Vehicle b = settled(t, w);
        VehicleInput in = gas();
        in.boost = true;
        float bpeak = 0.0f;
        for (int i = 0; i < 60 * 8; ++i) { b.update(kDt, in, w); bpeak = std::max(bpeak, b.speed()); }
        CHECK(bpeak > v.spec().cruiseSpeed + 3.0f);
        CHECK(bpeak <= v.spec().boostSpeed + 0.01f);
    }
}

TEST_CASE("the snowcat out-accelerates and out-boosts the jeep; the jeep is quicker on tarmac", "[vehicle][kinematics]") {
    const World w = road();
    Vehicle cat = settled(VehicleType::Snowcat, w), jeep = settled(VehicleType::SyndicateJeep, w);
    run(cat, w, gas(), 60);
    run(jeep, w, gas(), 60);
    CHECK(cat.speed() > jeep.speed());                 // snappier off the line
    run(cat, w, gas(), 60 * 10);
    run(jeep, w, gas(), 60 * 10);
    CHECK(jeep.speed() > cat.speed() + 4.0f);          // higher road top speed
    CHECK(vehicleSpec(VehicleType::Snowcat).boostSpeed > vehicleSpec(VehicleType::SyndicateJeep).boostSpeed);
}

TEST_CASE("boost drains while held, locks when empty and refills when off", "[vehicle][boost]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w);
    VehicleInput in = gas();
    in.boost = true;

    v.update(kDt, in, w);
    CHECK(v.boosting());
    CHECK(v.events().boostStarted);
    run(v, w, in, 59);
    const float after1s = v.boost01();
    CHECK(after1s == Approx(1.0f - v.spec().boostDrain).margin(0.01f));

    // Held to the end of the tank: boosting stops, the tank is locked, speed bleeds back to cruise.
    bool emptied = false;
    for (int i = 0; i < 60 * 8 && !emptied; ++i) { v.update(kDt, in, w); emptied = v.events().boostEmpty; }
    CHECK(emptied);
    CHECK(v.boost01() == 0.0f);
    CHECK(v.boostLocked());
    CHECK_FALSE(v.boosting());
    run(v, w, in, 40);                                 // inside the refill delay: nothing comes back yet
    CHECK(v.boost01() == 0.0f);
    CHECK(v.boostLocked());
    run(v, w, in, 80);                                 // refilling, but still under the relock level while Shift is held
    CHECK(v.boost01() > 0.0f);
    CHECK(v.boostLocked());
    CHECK_FALSE(v.boosting());
    CHECK(v.speed() <= v.spec().cruiseSpeed + 0.05f);  // the boost speed has bled back to cruise

    // Let go: it keeps refilling and the lock clears once there is enough in the tank.
    VehicleInput off = gas();
    run(v, w, off, 60 * 3);
    CHECK(v.boost01() > 0.25f);
    CHECK_FALSE(v.boostLocked());
    run(v, w, off, 60 * 10);
    CHECK(v.boost01() == 1.0f);
}

TEST_CASE("boost needs the throttle", "[vehicle][boost]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w);
    VehicleInput in;
    in.boost = true;
    run(v, w, in, 30);
    CHECK_FALSE(v.boosting());
    CHECK(v.boost01() == 1.0f);
}

TEST_CASE("steering right turns the nose right (yaw falls), left raises it", "[vehicle][steering]") {
    const World w = road();
    Vehicle r = settled(VehicleType::SyndicateJeep, w);
    run(r, w, gas(), 60);
    const float y0 = r.yaw();
    run(r, w, gas(+1.0f), 30);
    CHECK(r.yaw() < y0 - 0.2f);
    CHECK(r.position().x > 0.5f);          // it ended up to the right of where it started

    Vehicle l = settled(VehicleType::SyndicateJeep, w);
    run(l, w, gas(), 60);
    run(l, w, gas(-1.0f), 30);
    CHECK(l.yaw() > 0.2f);
    CHECK(l.position().x < -0.5f);
}

TEST_CASE("steering fades with speed, and the snowcat turns tighter than the jeep", "[vehicle][steering]") {
    const World w = road();
    // Turn rate (rad/s) at a fixed speed, measured over half a second of full lock.
    const auto turnRate = [&](VehicleType t, float speed) {
        Vehicle v = settled(t, w);
        v.setVelocity({0.0f, -speed});
        run(v, w, gas(0.0f), 1);
        const float y0 = v.yaw();
        VehicleInput in;
        in.steer = 1.0f;
        in.throttle = 0.0f;
        run(v, w, in, 30);
        return std::abs(v.yaw() - y0) / 0.5f;
    };
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(t));
        const float slow = turnRate(t, 8.0f), fast = turnRate(t, 25.0f);
        CHECK(slow > fast);
        CHECK(fast > 0.1f);
    }
    // Radius = speed / turn rate: a bigger number is a wider turn.
    const float catRadius = 15.0f / turnRate(VehicleType::Snowcat, 15.0f);
    const float jeepRadius = 15.0f / turnRate(VehicleType::SyndicateJeep, 15.0f);
    CHECK(catRadius < jeepRadius);
}

TEST_CASE("only tracks pivot on the spot", "[vehicle][steering]") {
    const World w = road();
    VehicleInput in;
    in.steer = 1.0f;
    Vehicle cat = settled(VehicleType::Snowcat, w);
    run(cat, w, in, 30);
    CHECK(cat.yaw() < -0.1f);
    Vehicle jeep = settled(VehicleType::SyndicateJeep, w);
    run(jeep, w, in, 30);
    CHECK(jeep.yaw() == 0.0f);
}

TEST_CASE("reversing: backwards, capped, and the steering reverses too", "[vehicle][kinematics]") {
    const World w = road();
    VehicleInput back;
    back.throttle = -1.0f;
    Vehicle v = settled(VehicleType::Snowcat, w);
    run(v, w, back, 60 * 5);
    CHECK(v.forwardSpeed() == Approx(-v.spec().reverseSpeed).margin(0.05f));
    CHECK(v.position().z > 10.0f);   // +Z is behind

    back.steer = 1.0f;               // wheel right while backing up: the nose swings left, like a car
    const float y0 = v.yaw();
    run(v, w, back, 30);
    CHECK(v.yaw() > y0 + 0.1f);
}

TEST_CASE("braking stops quickly, then the same key reverses; coasting is gentle", "[vehicle][kinematics]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w);
    run(v, w, gas(), 60 * 4);
    REQUIRE(v.forwardSpeed() > 20.0f);

    Vehicle coast = v;
    run(coast, w, VehicleInput{}, 60);
    CHECK(coast.forwardSpeed() > 12.0f);          // a second of coasting loses little
    CHECK(coast.forwardSpeed() < v.forwardSpeed());

    VehicleInput brake;
    brake.throttle = -1.0f;
    run(v, w, brake, 60);                         // ~30 m/s^2: a full stop in under a second...
    CHECK(v.forwardSpeed() < 0.0f);               // ...then it is already backing up
    CHECK(v.forwardSpeed() > -v.spec().reverseSpeed - 0.1f);
}

TEST_CASE("the handbrake turns a corner into a drift", "[vehicle][drift]") {
    const World w = road();
    const auto slip = [&](bool handbrake) {
        Vehicle v = settled(VehicleType::Snowcat, w);
        v.setVelocity({0.0f, -20.0f});
        run(v, w, gas(0.0f), 2);
        VehicleInput in = gas(1.0f);
        in.handbrake = handbrake;
        float worst = 0.0f;
        bool drifted = false;
        for (int i = 0; i < 45; ++i) {
            v.update(kDt, in, w);
            worst = std::max(worst, std::abs(lateralSpeed(v)));
            drifted = drifted || v.drifting();
        }
        return std::pair{worst, drifted};
    };
    const auto gripped = slip(false), drifting = slip(true);
    CHECK_FALSE(gripped.second);
    CHECK(drifting.second);
    CHECK(drifting.first > gripped.first + 2.0f);   // slides sideways instead of turning on rails
    CHECK(drifting.first > 4.0f);
}

TEST_CASE("surfaces: the jeep is fast on tarmac and slow on snow and ice, the snowcat hardly cares", "[vehicle][surface]") {
    const auto top = [](VehicleType t, Material m) {
        const World w = road(m);
        Vehicle v = settled(t, w);
        run(v, w, gas(), 60 * 12);
        return v.speed();
    };
    const float jeepTarmac = top(VehicleType::SyndicateJeep, Material::AsphaltWet);
    const float jeepSnow   = top(VehicleType::SyndicateJeep, Material::SnowPacked);
    const float jeepIce    = top(VehicleType::SyndicateJeep, Material::WaterIce);
    const float catTarmac  = top(VehicleType::Snowcat, Material::AsphaltWet);
    const float catSnow    = top(VehicleType::Snowcat, Material::SnowPacked);
    const float catIce     = top(VehicleType::Snowcat, Material::WaterIce);

    CHECK(jeepTarmac > catTarmac);
    CHECK(jeepSnow < jeepTarmac - 6.0f);
    CHECK(jeepIce < jeepSnow);
    CHECK(jeepSnow < catSnow);                       // on snow the tracked cat wins
    CHECK(catSnow == Approx(catTarmac).margin(0.1f));
    CHECK(catIce == Approx(catTarmac * 0.9f).margin(0.2f));
    CHECK(vehicleSurface(VehicleType::SyndicateJeep, Material::SnowPacked).grip <
          vehicleSurface(VehicleType::SyndicateJeep, Material::AsphaltWet).grip);
}

TEST_CASE("a long climb slows the jeep far more than the snowcat, and neither is thrown back", "[vehicle][terrain]") {
    World w = road();
    Block ramp = slope(-40.0f, -300.0f, 40.0f, -20.0f, 1, 70.0f, 0.0f);   // 0 at z=-20 rising to 70 at z=-300: about 14 degrees
    ramp.material = Material::AsphaltWet;                                // same grip as the road: only the slope differs
    w.add(ramp);
    const auto climb = [&](VehicleType t) {
        Vehicle v = settled(t, w);
        v.setVelocity({0.0f, -v.spec().cruiseSpeed});                    // arrives at full speed
        float zMin = 0.0f;
        for (int i = 0; i < 60 * 8; ++i) {
            v.update(kDt, gas(), w);
            REQUIRE(v.events().crashImpact == 0.0f);                     // the slope is never mistaken for a wall
            REQUIRE(v.position().z <= zMin + 0.01f);                     // and it never rolls back
            zMin = std::min(zMin, v.position().z);
        }
        CHECK(v.position().y > 30.0f);                                   // a long way up
        CHECK(v.grounded());
        return v.speed();
    };
    const float cat = climb(VehicleType::Snowcat), jeep = climb(VehicleType::SyndicateJeep);
    CHECK(cat > vehicleSpec(VehicleType::Snowcat).cruiseSpeed - 2.0f);                   // the cat holds its speed uphill
    CHECK(jeep < vehicleSpec(VehicleType::SyndicateJeep).cruiseSpeed - 6.0f);            // the jeep labours
    CHECK(jeep > 8.0f);                                                                   // but it gets there
}

TEST_CASE("vehicle updates are deterministic", "[vehicle][determinism]") {
    const World w = road();
    Vehicle a{VehicleType::SyndicateJeep, {0, 0, 0}, 0.3f}, b = a;
    for (int i = 0; i < 600; ++i) {
        VehicleInput in;
        in.throttle  = (i % 200) < 150 ? 1.0f : -0.5f;
        in.steer     = std::sin(static_cast<float>(i) * 0.05f);
        in.handbrake = (i % 97) < 10;
        in.boost     = (i % 150) < 40;
        a.update(kDt, in, w);
        b.update(kDt, in, w);
    }
    CHECK(a.position() == b.position());
    CHECK(a.velocity() == b.velocity());
    CHECK(a.yaw() == b.yaw());
    CHECK(a.boost01() == b.boost01());
}

// ---------------------------------------------------------------------------
// Driving: terrain and collision
// ---------------------------------------------------------------------------

TEST_CASE("a ramp is climbed, the body pitches with it and levels on the top", "[vehicle][terrain]") {
    World w = road();
    w.add(slope(-6.0f, -40.0f, 6.0f, -20.0f, 1, 6.0f, 0.0f));   // 6 m up over 20 m
    w.add(solid(-6.0f, -400.0f, 6.0f, -40.0f, 6.0f));
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, -2.0f});
    float maxPitch = 0.0f;
    for (int i = 0; i < 60 * 6; ++i) {
        v.update(kDt, gas(), w);
        maxPitch = std::max(maxPitch, v.pitch());
        REQUIRE(v.grounded());          // a ramp onto a plateau is a bend, not a jump
    }
    CHECK(v.position().y == Approx(6.0f).margin(0.05f));
    CHECK(v.position().z < -45.0f);
    CHECK(maxPitch > 0.15f);                         // nose up on the way
    CHECK(maxPitch < 0.4f);
    CHECK(std::abs(v.pitch()) < 0.02f);              // flat on top
}

TEST_CASE("driving onto a road two centimetres up, or over a curb, is smooth and never launches", "[vehicle][terrain]") {
    World w;
    w.add(solid(-40.0f, -400.0f, 40.0f, 60.0f, 0.0f));
    w.add(solid(-5.0f, -300.0f, 5.0f, -100.0f, 0.02f));    // a road laid on the ground
    w.add(solid(-30.0f, -250.0f, 30.0f, -240.0f, 0.25f));  // a curb across the way
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, -2.0f});
    VehicleInput in = gas();
    in.boost = true;
    for (int i = 0; i < 60 * 12; ++i) {
        v.update(kDt, in, w);
        REQUIRE(v.grounded());                    // not a single airborne tick
        CHECK(v.position().y <= 0.25f + 1e-4f);
    }
    CHECK(v.position().z < -255.0f);              // it drove over the curb
}

TEST_CASE("a ledge higher than the step-up is a wall: the snowcat climbs 0.8 m, the jeep does not", "[vehicle][terrain]") {
    World w = road();
    w.add(solid(-30.0f, -62.0f, 30.0f, -60.0f, 0.8f));
    w.add(solid(-30.0f, -400.0f, 30.0f, -62.0f, 0.8f));
    Vehicle cat = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, 0.0f});
    run(cat, w, gas(), 60 * 8);
    CHECK(cat.position().y == Approx(0.8f).margin(0.05f));
    CHECK(cat.position().z < -62.0f);

    Vehicle jeep = settled(VehicleType::SyndicateJeep, w, {0.0f, 0.0f, 0.0f});
    run(jeep, w, gas(), 60 * 8);
    CHECK(jeep.position().y == Approx(0.0f).margin(0.05f));
    CHECK(jeep.position().z > -60.0f + jeep.spec().halfLength - 0.1f);   // stopped at the foot of it
}

TEST_CASE("a wall stops a head-on hit with an impact event, and the body stays outside it", "[vehicle][collision]") {
    World w = road();
    w.add(solid(-30.0f, -110.0f, 30.0f, -100.0f, 6.0f));
    Vehicle v = settled(VehicleType::SyndicateJeep, w, {0.0f, 0.0f, 0.0f});
    float impact = 0.0f;
    float nose = -1e9f;
    for (int i = 0; i < 60 * 12; ++i) {
        v.update(kDt, gas(), w);
        impact = std::max(impact, v.events().crashImpact);
        nose = std::max(nose, -(v.position().z - v.spec().halfLength));   // how far the front has got along -Z
    }
    CHECK(impact > 10.0f);
    CHECK(nose <= 100.0f + 0.05f);                // never past the wall face at z = -100
    CHECK(v.speed() < 0.5f);
    CHECK(v.position().z == Approx(-100.0f + v.spec().halfLength).margin(0.1f));
}

TEST_CASE("a thin wall is not tunnelled at boost speed, even across a long frame", "[vehicle][collision]") {
    World w = road();
    w.add(solid(-30.0f, -200.3f, 30.0f, -200.0f, 4.0f));
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(t));
        Vehicle v = settled(t, w);
        VehicleInput in = gas();
        in.boost = true;
        for (int i = 0; i < 60 * 15; ++i) {
            v.update(kDt, in, w);
            REQUIRE(v.position().z > -200.0f);    // always on this side
        }
    }
    // A hitch: 0.25 s steps carry the vehicle 7.5 m at a time, far more than the wall is thick, and
    // wherever the steps happen to land relative to the wall it must still be caught.
    for (int offset = 0; offset < 15; ++offset) {
        INFO("start offset " << offset * 0.5f);
        Vehicle v{VehicleType::Snowcat, {0.0f, 0.0f, -static_cast<float>(offset) * 0.5f}, 0.0f};
        v.setVelocity({0.0f, -30.0f});
        for (int i = 0; i < 40; ++i) {
            v.update(0.25f, gas(), w);
            REQUIRE(v.position().z > -200.0f);
        }
    }
}

TEST_CASE("sliding along two adjacent wall blocks keeps the speed", "[vehicle][collision]") {
    World w = road();
    // One long wall to the right of the road, cut into two blocks at z = -200.
    w.add(solid(6.0f, -200.0f, 40.0f, 0.0f, 6.0f));
    w.add(solid(6.0f, -400.0f, 40.0f, -200.0f, 6.0f));
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(t));
        Vehicle v{t, {0.0f, 0.0f, 20.0f}, -0.12f};            // nose angled into the wall
        run(v, w, VehicleInput{}, 2);
        v.setVelocity(v.forward() * 20.0f);
        float entry = 0.0f, minSpeed = 1e9f;
        bool touched = false;
        for (int i = 0; i < 60 * 25 && v.position().z > -380.0f; ++i) {
            v.update(kDt, gas(), w);
            REQUIRE(v.position().x + v.spec().halfWidth <= 6.0f + 0.06f);   // never inside the wall
            if (!touched && v.position().x + v.spec().halfWidth > 5.9f) { touched = true; entry = v.speed(); }
            if (touched) minSpeed = std::min(minSpeed, v.speed());
        }
        REQUIRE(touched);
        CHECK(v.position().z < -380.0f);                         // it got to the far end: never stuck on the seam
        CHECK(minSpeed > 0.8f * entry);
    }
}

TEST_CASE("touching a wall costs a little speed", "[vehicle][collision]") {
    World wall = road();
    wall.add(solid(6.0f, -300.0f, 40.0f, 0.0f, 6.0f));
    const World open = road();
    const auto after = [](const World& w) {
        Vehicle v{VehicleType::Snowcat, {6.0f - 1.15f + 0.1f, 0.0f, -100.0f}, 0.0f};   // 10 cm into the wall
        v.setVelocity({0.0f, -10.0f});
        v.update(kDt, VehicleInput{}, w);
        return v.speed();
    };
    CHECK(after(wall) < after(open) - 0.03f);
}

TEST_CASE("a ramp's lip launches the vehicle, it lands with an impact and carries on", "[vehicle][terrain]") {
    World w = road();
    w.add(slope(-6.0f, -50.0f, 6.0f, -30.0f, 1, 5.0f, 0.0f));   // up to 5 m at z = -50, then nothing
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, -2.0f});
    VehicleInput in = gas();
    in.boost = true;
    int airborne = 0;
    float landed = 0.0f, peakY = 0.0f, peakVy = 0.0f;
    for (int i = 0; i < 60 * 8; ++i) {
        v.update(kDt, in, w);
        if (!v.grounded()) { ++airborne; peakVy = std::max(peakVy, v.verticalSpeed()); }
        landed = std::max(landed, v.events().landImpact);
        peakY = std::max(peakY, v.position().y);
    }
    CHECK(airborne > 20);                // a real jump
    CHECK(peakVy > 3.0f);                // thrown upwards by the ramp
    CHECK(peakY > 5.0f);
    CHECK(landed > 4.0f);
    CHECK(v.grounded());
    CHECK(v.position().y == Approx(0.0f).margin(0.01f));
    CHECK(v.position().z < -80.0f);
}

TEST_CASE("a vehicle that falls out of the world goes back to its spawn", "[vehicle][terrain]") {
    World w;
    w.add(solid(-20.0f, -60.0f, 20.0f, 20.0f, 0.0f));   // a platform with nothing beyond it
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, 0.0f});
    bool fell = false, reset = false;
    for (int i = 0; i < 60 * 15 && !reset; ++i) {
        v.update(kDt, gas(), w);
        fell = fell || v.position().y < -3.0f;
        reset = fell && v.position().z == 0.0f && v.speed() == 0.0f;
    }
    CHECK(fell);
    CHECK(reset);
    CHECK(v.position().y == 0.0f);
    CHECK(v.grounded());
}

TEST_CASE("a cross slope rolls the body, and an edge under one side does not tip it", "[vehicle][terrain]") {
    World w;
    w.add(solid(-40.0f, -40.0f, 40.0f, 40.0f, 0.0f));
    w.add(slope(-6.0f, -10.0f, 6.0f, 10.0f, 0, 0.0f, 1.5f));      // the right (+X) side is higher
    Vehicle v = settled(VehicleType::Snowcat, w);
    run(v, w, VehicleInput{}, 60);
    CHECK(v.roll() > 0.05f);
    CHECK(v.grounded());

    // Half the body hanging over a drop: it rests on what supports it instead of dropping, whether
    // there is nothing beyond the edge or a floor far below.
    World nothing;
    nothing.add(solid(0.0f, -40.0f, 40.0f, 40.0f, 0.0f));
    World ravine = nothing;
    ravine.add(solid(-40.0f, -40.0f, 0.0f, 40.0f, -5.0f, -8.0f));
    for (const World* edge : {&nothing, &ravine}) {
        Vehicle e{VehicleType::Snowcat, {0.3f, 0.0f, 0.0f}, 0.0f};   // the left half is over the drop
        run(e, *edge, VehicleInput{}, 60);
        CHECK(e.grounded());
        CHECK(e.position().y == Approx(0.0f).margin(0.01f));
    }
}

// ---------------------------------------------------------------------------
// Getting in and out
// ---------------------------------------------------------------------------

TEST_CASE("a vehicle can be boarded from close, looking its way, when it is slow", "[vehicle][enter]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, 0.0f});
    const glm::vec3 eye{3.5f, 1.7f, 0.0f};                  // 2.3 m from the body's side
    const glm::vec3 toward = glm::normalize(glm::vec3(0.0f, 0.9f, 0.0f) - eye);
    CHECK(vehicleInReach(v, eye, toward));
    CHECK_FALSE(vehicleInReach(v, eye, -toward));            // looking away
    CHECK_FALSE(vehicleInReach(v, {7.0f, 1.7f, 0.0f}, glm::vec3(-1, 0, 0)));   // too far
    CHECK(vehicleInReach(v, {1.9f, 1.7f, 0.0f}, glm::vec3(1, 0, 0)));         // right against it: no aiming needed
    v.setVelocity({0.0f, -kEnterMaxSpeed - 0.5f});
    CHECK_FALSE(vehicleInReach(v, eye, toward));             // moving too fast to hop in
}

TEST_CASE("the nearest boardable vehicle is the one offered", "[vehicle][enter]") {
    const VehicleSpawn spawns[] = {{VehicleType::SyndicateJeep, {10.0f, 0.0f, 0.0f}, 0.0f},
                                   {VehicleType::Snowcat, {0.0f, 0.0f, -10.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    const glm::vec3 eye{0.0f, 1.7f, -6.5f};   // 1.3 m behind the snowcat's tail, looking at it
    CHECK(fleet.enterable(eye, glm::vec3(0.0f, 0.0f, -1.0f)) == 1);
    CHECK(fleet.enterable({0.0f, 1.7f, 40.0f}, glm::vec3(0.0f, 0.0f, -1.0f)) == -1);
    CHECK(fleet.enterable({9.0f, 1.7f, 4.5f}, glm::vec3(0.0f, 0.0f, -1.0f)) == 0);   // now the jeep is the close one
}

TEST_CASE("entering and leaving", "[vehicle][enter]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    CHECK_FALSE(fleet.driving());
    CHECK_FALSE(fleet.enter(3, {0, 1.7f, 4}));     // no such vehicle
    CHECK_FALSE(fleet.enter(-1, {0, 1.7f, 4}));
    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    CHECK(fleet.driving());
    CHECK(fleet.drivingIndex() == 0);
    CHECK_FALSE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));   // already in one

    for (int i = 0; i < 4; ++i) fleet.tick(kDt, VehicleInput{}, w);
    const ExitOutcome out = fleet.exit(w);
    REQUIRE(out.result == ExitResult::Ok);
    CHECK_FALSE(fleet.driving());
    CHECK(out.feet.y == Approx(0.0f).margin(0.01f));
}

TEST_CASE("the driver's side is tried first, then the other sides", "[vehicle][exit]") {
    const World w = road();
    Vehicle v = settled(VehicleType::Snowcat, w, {0.0f, 0.0f, 0.0f});
    const VehicleSpec& s = v.spec();

    const auto left = findExitSpot(w, v);
    REQUIRE(left.has_value());
    CHECK(left->x == Approx(-(s.halfWidth + 0.9f)).margin(0.01f));   // left = -X at yaw 0
    CHECK(left->z == Approx(0.0f).margin(0.01f));
    CHECK(left->y == Approx(0.0f).margin(0.01f));

    // A wall on the left: the right side.
    World blockedLeft = road();
    blockedLeft.add(solid(-6.0f, -10.0f, -2.0f, 10.0f, 4.0f));
    const auto right = findExitSpot(blockedLeft, v);
    REQUIRE(right.has_value());
    CHECK(right->x == Approx(s.halfWidth + 0.9f).margin(0.01f));

    // Both sides walled: the rear.
    World sides = blockedLeft;
    sides.add(solid(2.0f, -10.0f, 6.0f, 10.0f, 4.0f));
    const auto rear = findExitSpot(sides, v);
    REQUIRE(rear.has_value());
    CHECK(rear->z == Approx(s.halfLength + 0.9f).margin(0.01f));

    // ...and with the rear closed too, the front.
    sides.add(solid(-3.0f, 2.5f, 3.0f, 8.0f, 4.0f));
    const auto front = findExitSpot(sides, v);
    REQUIRE(front.has_value());
    CHECK(front->z == Approx(-(s.halfLength + 0.9f)).margin(0.01f));
}

TEST_CASE("a spot is rejected for a drop, water, a low ceiling and a thin wall in between", "[vehicle][exit]") {
    const auto leftX = [](const World& w, const Vehicle& v) { return findExitSpot(w, v)->x; };

    {   // The left side is a cliff: nothing to stand on.
        World w;
        w.add(solid(-0.5f, -60.0f, 40.0f, 60.0f, 0.0f));
        Vehicle v{VehicleType::Snowcat, {1.0f, 0.0f, 0.0f}, 0.0f};
        run(v, w, VehicleInput{}, 4);
        REQUIRE(findExitSpot(w, v).has_value());
        CHECK(leftX(w, v) > v.position().x);          // went to the right
    }
    {   // The left side drops into a ravine 3.5 m down: there is ground, but not one to step out onto.
        World w;
        w.add(solid(-0.5f, -60.0f, 40.0f, 60.0f, 0.0f));
        w.add(solid(-40.0f, -60.0f, -0.5f, 60.0f, -3.5f, -6.0f));
        Vehicle v{VehicleType::Snowcat, {1.0f, 0.0f, 0.0f}, 0.0f};
        run(v, w, VehicleInput{}, 4);
        REQUIRE(findExitSpot(w, v).has_value());
        CHECK(leftX(w, v) > v.position().x);
    }
    {   // A wall just beyond the left spot, out of the line from the seat: too close to stand by.
        World w = road();
        w.add(solid(-2.5f, -3.0f, -2.3f, 3.0f, 3.0f));
        Vehicle v = settled(VehicleType::Snowcat, w);
        CHECK(leftX(w, v) > 0.0f);
    }
    {   // The left side is freezing water.
        World w = road();
        Block water = solid(-40.0f, -60.0f, -1.8f, 60.0f, 0.01f);
        water.material = Material::WaterIce;
        w.add(water);
        Vehicle v{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f};
        run(v, w, VehicleInput{}, 4);
        CHECK(leftX(w, v) > 0.0f);
    }
    {   // A low overhead slab above the left spot: no headroom.
        World w = road();
        w.add(solid(-4.0f, -3.0f, -1.5f, 3.0f, 3.0f, 1.9f));   // underside 1.9: not a wall, but no headroom
        Vehicle v = settled(VehicleType::Snowcat, w);
        CHECK(leftX(w, v) > 0.0f);
    }
    {   // A thin wall between the seat and the left spot: the spot itself is clear, the way to it is not.
        World w = road();
        w.add(solid(-1.55f, -3.0f, -1.45f, 3.0f, 3.0f));
        Vehicle v = settled(VehicleType::Snowcat, w);
        CHECK(leftX(w, v) > 0.0f);
    }
}

TEST_CASE("boxed in: no exit, and the driver stays in", "[vehicle][exit]") {
    World w = road();
    w.add(solid(-3.0f, -10.0f, -2.0f, 10.0f, 4.0f));    // left
    w.add(solid(2.0f, -10.0f, 3.0f, 10.0f, 4.0f));      // right
    w.add(solid(-3.0f, 2.5f, 3.0f, 4.5f, 4.0f));        // behind
    w.add(solid(-3.0f, -4.5f, 3.0f, -2.5f, 4.0f));      // ahead
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    REQUIRE(fleet.enter(0, {0.0f, 1.7f, 1.0f}));
    for (int i = 0; i < 4; ++i) fleet.tick(kDt, VehicleInput{}, w);
    CHECK_FALSE(findExitSpot(w, fleet.at(0)).has_value());
    CHECK(fleet.exit(w).result == ExitResult::Blocked);
    CHECK(fleet.driving());
}

TEST_CASE("no leaving while fast or in the air", "[vehicle][exit]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    fleet.at(0).setVelocity({0.0f, -(kExitMaxSpeed + 2.0f)});
    CHECK(fleet.exit(w).result == ExitResult::TooFast);
    CHECK(fleet.driving());

    // In the air.
    const VehicleSpawn high[] = {{VehicleType::Snowcat, {0.0f, 6.0f, 0.0f}, 0.0f}};
    fleet.reset(high);
    REQUIRE(fleet.enter(0, {3.0f, 7.7f, 0.0f}));
    fleet.tick(kDt, VehicleInput{}, w);
    CHECK_FALSE(fleet.at(0).grounded());
    CHECK(fleet.exit(w).result == ExitResult::Airborne);
    CHECK(fleet.driving());
}

TEST_CASE("force-exit and reset always leave the player on foot", "[vehicle][exit][save]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::SyndicateJeep, {0.0f, 0.0f, -20.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);

    REQUIRE(fleet.enter(0, {3.0f, 1.7f, -20.0f}));
    for (int i = 0; i < 120; ++i) fleet.tick(kDt, gas(), w);
    REQUIRE(fleet.at(0).position().z < -22.0f);

    fleet.forceExit(false);                         // death, a console teleport...
    CHECK_FALSE(fleet.driving());
    CHECK(fleet.at(0).position().z < -22.0f);       // ...leaves the vehicle where it is

    REQUIRE(fleet.enter(0, {3.0f, 1.7f, -30.0f}));
    fleet.forceExit(true);                          // the sea: it goes home
    CHECK_FALSE(fleet.driving());
    CHECK(fleet.at(0).position() == glm::vec3(0.0f, 0.0f, -20.0f));
    CHECK(fleet.at(0).speed() == 0.0f);

    REQUIRE(fleet.enter(0, {3.0f, 1.7f, -20.0f}));  // a level load / save load: everything parked, on foot
    fleet.reset(spawns);
    CHECK_FALSE(fleet.driving());
    CHECK(fleet.driven() == nullptr);
    CHECK(fleet.size() == 1);
    fleet.reset(std::span<const VehicleSpawn>{});
    CHECK(fleet.size() == 0);
}

TEST_CASE("a save taken while driving is the same as one taken on foot and loads on foot", "[vehicle][save]") {
    const World w = road();
    WeaponSet weapons{makeFists(), makePistol(), makeSmg(), makeShotgun(), makeRocketLauncher()};
    const PlayerHealth health;
    const SpawnPoint checkpoint{{0.0f, 0.0f, 12.0f}, 0.0f};

    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    const std::string onFoot = serializeSave(captureSave("kodiak_island", checkpoint, health, weapons, 0, nullptr, Progress{}));
    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    for (int i = 0; i < 30; ++i) fleet.tick(kDt, gas(), w);
    const std::string driving = serializeSave(captureSave("kodiak_island", checkpoint, health, weapons, 0, nullptr, Progress{}));
    CHECK(driving == onFoot);                       // vehicle state is not part of a save

    // Loading goes through reset(): the player is on foot and the vehicle is parked at its spawn.
    const auto parsed = parseSave(driving);
    REQUIRE(parsed.data.has_value());
    fleet.reset(spawns);
    CHECK_FALSE(fleet.driving());
    CHECK(fleet.at(0).position() == glm::vec3(0.0f));
    CHECK(saveSpawn(*parsed.data).pos == checkpoint.pos);
}

TEST_CASE("the view settles into the seat over kSeatBlend", "[vehicle][enter][camera]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    const glm::vec3 start{3.0f, 1.7f, 2.0f};
    REQUIRE(fleet.enter(0, start));
    CHECK(fleet.seatBlend(1.0f) == 0.0f);
    CHECK(glm::length(fleet.eye(1.0f) - start) < 1e-4f);

    int ticks = 0;
    float last = 0.0f;
    while (fleet.seatBlend(1.0f) < 1.0f && ticks < 100) {
        fleet.tick(kDt, VehicleInput{}, w);
        ++ticks;
        CHECK(fleet.seatBlend(1.0f) >= last);
        last = fleet.seatBlend(1.0f);
    }
    CHECK(ticks == static_cast<int>(std::ceil(kSeatBlend / kDt)));
    CHECK(glm::length(fleet.eye(1.0f) - fleet.at(0).seatEye(1.0f)) < 1e-4f);
    const glm::vec3 seat = fleet.eye(1.0f);
    CHECK(seat.x < -0.2f);                                                      // the driver sits left of the centreline (-X at yaw 0)
    CHECK(seat.y == Approx(fleet.at(0).spec().seatY).margin(0.05f));
    CHECK(fleet.at(0).driverFeet().x < -0.2f);
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) CHECK(vehicleSpec(t).seatX < 0.0f);
}

TEST_CASE("the head turns only so far from straight ahead", "[vehicle][camera]") {
    CHECK(clampLookYaw(0.0f) == 0.0f);
    CHECK(clampLookYaw(1.0f) == 1.0f);
    CHECK(clampLookYaw(2.5f) == Approx(kLookLimit));
    CHECK(clampLookYaw(-2.5f) == Approx(-kLookLimit));
    CHECK(clampLookYaw(kPi) == Approx(kLookLimit));
    CHECK(clampLookYaw(2.0f * kPi + 0.3f) == Approx(0.3f).margin(1e-5f));    // wraps first
    CHECK(kLookLimit == Approx(110.0f * kPi / 180.0f));
}

TEST_CASE("the camera can ride on a vehicle's frame", "[vehicle][camera]") {
    Camera cam;
    const ShakeOffset none;
    const glm::vec3 eye{1.0f, 2.0f, 3.0f};
    const glm::mat4 plain = cam.view(eye, none, 0.0f);
    const glm::mat4 same  = cam.view(eye, none, 0.0f, glm::vec2(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) CHECK(plain[c][r] == Approx(same[c][r]).margin(1e-6f));

    // A frame turned a quarter turn left: straight ahead is now -X.
    const glm::quat quarter = glm::angleAxis(kPi / 2.0f, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 turned = cam.view(eye, none, 0.0f, glm::vec2(0.0f), quarter);
    const glm::vec3 ahead = glm::vec3(glm::inverse(turned) * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
    CHECK(ahead.x == Approx(-1.0f).margin(1e-5f));
    CHECK(ahead.z == Approx(0.0f).margin(1e-5f));

    // setYaw keeps the pitch, face() levels it.
    cam.look({0.0f, -200.0f});
    const glm::vec3 pitched = cam.forward();
    cam.setYaw(1.0f);
    CHECK(cam.yaw() == Approx(1.0f));
    CHECK(cam.forward().y == Approx(pitched.y).margin(1e-5f));
    cam.face(1.0f);
    CHECK(cam.forward().y == Approx(0.0f).margin(1e-5f));
}

// ---------------------------------------------------------------------------
// Roadkill
// ---------------------------------------------------------------------------

namespace {

// A snowcat at z = -6 heading -Z at `speed`, a thousand-hit-point dummy ahead of it.
struct RamScene {
    World   world = road();
    Combat  combat{world};
    Vehicle vehicle;
    std::size_t target = 0;

    explicit RamScene(VehicleType t = VehicleType::Snowcat, float speed = 15.0f, glm::vec3 targetFeet = {0.0f, 0.0f, -8.0f})
        : vehicle(t, {0.0f, 0.0f, -6.0f}, 0.0f) {
        target = combat.addTarget(Target::dummy(targetFeet));
        combat.targetAt(target)->hp = combat.targetAt(target)->maxHp = 1000.0f;
        vehicle.setVelocity({0.0f, -speed});
    }
    float hp() const { return combat.targets()[target].hp; }
};

} // namespace

TEST_CASE("roadkill needs 10 m/s: nothing at 9.9, damage from 10", "[vehicle][ram]") {
    {
        RamScene s(VehicleType::Snowcat, kRamMinSpeed - 0.1f);
        const auto r = s.vehicle.ram(s.combat, kDt);
        CHECK(r.hits == 0);
        CHECK(r.damage == 0.0f);
        CHECK(s.hp() == 1000.0f);
        CHECK(s.combat.events().empty());
    }
    {
        RamScene s(VehicleType::Snowcat, kRamMinSpeed);
        const auto r = s.vehicle.ram(s.combat, kDt);
        CHECK(r.hits == 1);
        CHECK(r.damage == Approx(s.vehicle.spec().ramDamage * kRamMinSpeed));
        CHECK(s.hp() == Approx(1000.0f - r.damage));
        CHECK(count(s.combat, HitKind::Body) == 1);   // the hit feeds the blood decals and the hit marker
    }
}

TEST_CASE("roadkill damage scales with speed and with the vehicle's weight class", "[vehicle][ram]") {
    const auto dealt = [](VehicleType t, float speed) {
        RamScene s(t, speed);
        return s.vehicle.ram(s.combat, kDt).damage;
    };
    CHECK(dealt(VehicleType::Snowcat, 20.0f) == Approx(2.0f * dealt(VehicleType::Snowcat, 10.0f)));
    CHECK(dealt(VehicleType::Snowcat, 15.0f) > dealt(VehicleType::Snowcat, 12.0f));
    CHECK(dealt(VehicleType::SyndicateJeep, 15.0f) > dealt(VehicleType::Snowcat, 15.0f));
    CHECK(dealt(VehicleType::SyndicateJeep, 15.0f) == Approx(vehicleSpec(VehicleType::SyndicateJeep).ramDamage * 15.0f));
}

TEST_CASE("roadkill kills, reports it, freezes the game for longer and shakes the camera", "[vehicle][ram]") {
    RamScene soft(VehicleType::Snowcat, 12.0f);
    const auto hit = soft.vehicle.ram(soft.combat, kDt);
    RamScene kill(VehicleType::SyndicateJeep, 25.0f);
    kill.combat.targetAt(kill.target)->hp = 100.0f;
    const auto dead = kill.vehicle.ram(kill.combat, kDt);

    CHECK(hit.kills == 0);
    CHECK(hit.hitStop > 0.0f);
    CHECK(hit.trauma > 0.0f);
    CHECK(dead.kills == 1);
    CHECK_FALSE(kill.combat.targets()[kill.target].alive());
    CHECK(dead.hitStop > hit.hitStop);
    CHECK(dead.trauma > hit.trauma);
    CHECK(dead.trauma <= 0.7f);
    bool killedEvent = false;
    for (const HitEvent& e : kill.combat.events()) killedEvent = killedEvent || e.killed;
    CHECK(killedEvent);
}

TEST_CASE("a roadkill costs speed; the heavy jeep keeps more of it", "[vehicle][ram]") {
    RamScene cat(VehicleType::Snowcat, 20.0f), jeep(VehicleType::SyndicateJeep, 20.0f);
    (void)cat.vehicle.ram(cat.combat, kDt);
    (void)jeep.vehicle.ram(jeep.combat, kDt);
    CHECK(cat.vehicle.speed() < 20.0f);
    CHECK(jeep.vehicle.speed() < 20.0f);
    CHECK(jeep.vehicle.speed() > cat.vehicle.speed());
    CHECK(vehicleSpec(VehicleType::SyndicateJeep).mass > vehicleSpec(VehicleType::Snowcat).mass);
}

TEST_CASE("the same target is not hit again until the cooldown is over", "[vehicle][ram]") {
    RamScene s(VehicleType::Snowcat, 15.0f);
    CHECK(s.vehicle.ram(s.combat, kDt).hits == 1);
    s.vehicle.setVelocity({0.0f, -15.0f});
    CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);        // right away: still cooling down

    // Park the vehicle (no movement) and let the cooldown run out.
    const int ticks = static_cast<int>(std::ceil(kRamCooldown / kDt)) + 1;
    for (int i = 0; i < ticks; ++i) {
        s.vehicle.setVelocity({0.0f, 0.0f});
        s.vehicle.update(kDt, VehicleInput{}, s.world);
    }
    s.vehicle.setVelocity({0.0f, -15.0f});
    CHECK(s.vehicle.ram(s.combat, kDt).hits == 1);
}

TEST_CASE("roadkill ignores the dead, the held, things beside or behind, and things overhead", "[vehicle][ram]") {
    {   // dead
        RamScene s;
        s.combat.targetAt(s.target)->hp = 0.0f;
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // carried as a human shield
        RamScene s;
        s.combat.targetAt(s.target)->held = true;
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
        CHECK(s.hp() == 1000.0f);
    }
    {   // behind: right at the tail, but driving away from it
        RamScene s(VehicleType::Snowcat, 15.0f, {0.0f, 0.0f, -4.0f});
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // alongside the body, within reach but not in its path
        RamScene s(VehicleType::Snowcat, 15.0f, {1.5f, 0.0f, -6.0f});
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // well to the side
        RamScene s(VehicleType::Snowcat, 15.0f, {3.5f, 0.0f, -6.0f});
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // ahead but out of reach
        RamScene s(VehicleType::Snowcat, 15.0f, {0.0f, 0.0f, -12.0f});
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // on a ledge above the roof
        RamScene s(VehicleType::Snowcat, 15.0f, {0.0f, 3.5f, -8.0f});
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 0);
    }
    {   // control: the same scene with the target in the way does hit
        RamScene s;
        CHECK(s.vehicle.ram(s.combat, kDt).hits == 1);
    }
}

TEST_CASE("reversing into someone counts too, and one pass can hit several", "[vehicle][ram]") {
    World w = road();
    Combat combat{w};
    const std::size_t a = combat.addTarget(Target::dummy({-0.5f, 0.0f, -8.0f}));
    const std::size_t b = combat.addTarget(Target::dummy({0.5f, 0.0f, -8.5f}));
    Vehicle v{VehicleType::SyndicateJeep, {0.0f, 0.0f, -6.0f}, 0.0f};
    v.setVelocity({0.0f, -14.0f});
    const auto r = v.ram(combat, kDt);
    CHECK(r.hits == 2);
    CHECK(combat.targets()[a].hp < combat.targets()[a].maxHp);
    CHECK(combat.targets()[b].hp < combat.targets()[b].maxHp);

    // Backing up into someone behind the tail: it is "ahead of the motion", so it counts.
    Combat c2{w};
    c2.addTarget(Target::dummy({0.0f, 0.0f, -8.5f}));
    Vehicle rev{VehicleType::Snowcat, {0.0f, 0.0f, -6.0f}, kPi};   // the nose points +Z...
    rev.setVelocity({0.0f, -12.0f});                               // ...but it is moving towards -Z, tail first
    CHECK(rev.ram(c2, kDt).hits == 1);
}

// ---------------------------------------------------------------------------
// The HUD
// ---------------------------------------------------------------------------

TEST_CASE("vehicle prompts use the exact wording", "[vehicle][hud]") {
    const VehicleHud cat = vehicleHud(false, true, VehicleType::Snowcat, 0, 0, 1, 0, false, false);
    const VehicleHud jeep = vehicleHud(false, true, VehicleType::SyndicateJeep, 0, 0, 1, 0, false, false);
    const VehicleHud drive = vehicleHud(true, false, VehicleType::Snowcat, 10, 21, 32, 1, false, false);
    const VehicleHud none = vehicleHud(false, false, VehicleType::Snowcat, 0, 0, 1, 0, false, false);

    CHECK(vehiclePrompt(cat, "E") == "[E] ENTER SNOWCAT");
    CHECK(vehiclePrompt(jeep, "E") == "[E] ENTER JEEP");
    CHECK(vehiclePrompt(drive, "E") == "[E] EXIT");
    CHECK(vehiclePrompt(none, "E").empty());
    CHECK(vehiclePrompt(cat, "F") == "[F] ENTER SNOWCAT");     // the player's bound key
    CHECK(vehiclePrompt(drive, "F") == "[F] EXIT");
}

TEST_CASE("vehicle HUD state transitions", "[vehicle][hud]") {
    CHECK(vehicleHud(false, false, VehicleType::Snowcat, 0, 0, 1, 0, false, false).state == VehicleHudState::None);
    CHECK(vehicleHud(false, true, VehicleType::Snowcat, 0, 0, 1, 0, false, false).state == VehicleHudState::CanEnter);
    CHECK(vehicleHud(true, false, VehicleType::Snowcat, 0, 21, 32, 1, false, false).state == VehicleHudState::Driving);
    CHECK(vehicleHud(true, true, VehicleType::Snowcat, 0, 21, 32, 1, false, false).state == VehicleHudState::Driving);   // driving wins
    // Not driving: no gauges, whatever was passed.
    const VehicleHud h = vehicleHud(false, true, VehicleType::Snowcat, 30, 21, 32, 1, true, true);
    CHECK(h.speed01 == 0.0f);
    CHECK(h.boost01 == 0.0f);
    CHECK_FALSE(h.boosting);
}

TEST_CASE("vehicle HUD gauges: speed ratio, km/h, boost, and bad values", "[vehicle][hud]") {
    const VehicleHud h = vehicleHud(true, false, VehicleType::Snowcat, 16.0f, 21.0f, 32.0f, 0.5f, true, false);
    CHECK(h.speed01 == Approx(0.5f));
    CHECK(h.cruise01 == Approx(21.0f / 32.0f));
    CHECK(h.kmh == Approx(16.0f * 3.6f));
    CHECK(h.boost01 == Approx(0.5f));
    CHECK(h.boosting);
    CHECK_FALSE(h.boostLocked);

    CHECK(vehicleHud(true, false, VehicleType::Snowcat, 99.0f, 21, 32, 5.0f, false, true).speed01 == 1.0f);   // clamped
    CHECK(vehicleHud(true, false, VehicleType::Snowcat, 99.0f, 21, 32, 5.0f, false, true).boost01 == 1.0f);
    CHECK(vehicleHud(true, false, VehicleType::Snowcat, 99.0f, 21, 32, 5.0f, false, true).boostLocked);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const VehicleHud bad = vehicleHud(true, false, VehicleType::Snowcat, nan, nan, 32.0f, -3.0f, false, false);
    CHECK(bad.speed01 == 0.0f);
    CHECK(bad.kmh == 0.0f);
    CHECK(bad.boost01 == 0.0f);
    const VehicleHud zeroTop = vehicleHud(true, false, VehicleType::Snowcat, 10.0f, 21.0f, 0.0f, 1.0f, false, false);
    CHECK(zeroTop.speed01 == 0.0f);                              // no division by zero
}

TEST_CASE("the vehicle HUD draws its prompt and its gauges, only when there is something to show", "[vehicle][hud][draw]") {
    std::vector<OverlayRect> none, enter, driving;
    Hud::vehicle(vehicleHud(false, false, VehicleType::Snowcat, 0, 0, 1, 0, false, false), "E", 16.0f / 9.0f, none);
    Hud::vehicle(vehicleHud(false, true, VehicleType::Snowcat, 0, 0, 1, 0, false, false), "E", 16.0f / 9.0f, enter);
    Hud::vehicle(vehicleHud(true, false, VehicleType::Snowcat, 20.0f, 21.0f, 32.0f, 0.8f, false, false), "E", 16.0f / 9.0f, driving);
    CHECK(none.empty());
    CHECK_FALSE(enter.empty());
    CHECK(driving.size() > enter.size());
    for (const auto* v : {&enter, &driving})
        for (const OverlayRect& r : *v) {
            CHECK(r.min.x <= r.max.x);
            CHECK(r.min.y <= r.max.y);
            CHECK(std::abs(r.min.x) <= 1.0f);
            CHECK(std::abs(r.max.x) <= 1.0f);
            CHECK(std::abs(r.min.y) <= 1.0f);
            CHECK(std::abs(r.max.y) <= 1.0f);
        }

    // More speed, more bar: the same HUD at a higher speed covers more of the screen.
    std::vector<OverlayRect> slow, fast;
    Hud::vehicle(vehicleHud(true, false, VehicleType::Snowcat, 5.0f, 21.0f, 32.0f, 1.0f, false, false), "E", 16.0f / 9.0f, slow);
    Hud::vehicle(vehicleHud(true, false, VehicleType::Snowcat, 25.0f, 21.0f, 32.0f, 1.0f, false, false), "E", 16.0f / 9.0f, fast);
    const auto area = [](const std::vector<OverlayRect>& v) {
        float a = 0.0f;
        for (const OverlayRect& r : v) a += (r.max.x - r.min.x) * (r.max.y - r.min.y);
        return a;
    };
    CHECK(area(fast) > area(slow) + 0.0005f);
}

TEST_CASE("driving hides the crosshair and the ammo but keeps hit markers", "[vehicle][hud][draw]") {
    const auto weapon = makePistol();
    Effects fx;
    Hud hud;
    hud.hitMarker(false);
    std::vector<OverlayRect> foot, wheel;
    hud.build(*weapon, nullptr, fx, glm::mat4(1.0f), 16.0f / 9.0f, foot, true);
    hud.build(*weapon, nullptr, fx, glm::mat4(1.0f), 16.0f / 9.0f, wheel, false);

    const auto centre = [](const OverlayRect& r) { return (r.min + r.max) * 0.5f; };
    const auto hasCrosshairDot = [&](const std::vector<OverlayRect>& v) {
        return std::any_of(v.begin(), v.end(), [&](const OverlayRect& r) { return glm::length(centre(r)) < 0.002f; });
    };
    const auto hasAmmoPips = [&](const std::vector<OverlayRect>& v) {
        return std::any_of(v.begin(), v.end(), [&](const OverlayRect& r) { return centre(r).x > 0.5f && centre(r).y < -0.8f; });
    };
    const auto hasHitMarker = [&](const std::vector<OverlayRect>& v) {
        return std::any_of(v.begin(), v.end(), [&](const OverlayRect& r) {
            const float d = glm::length(centre(r));
            return d > 0.02f && d < 0.07f;
        });
    };
    CHECK(hasCrosshairDot(foot));
    CHECK(hasAmmoPips(foot));
    CHECK_FALSE(hasCrosshairDot(wheel));
    CHECK_FALSE(hasAmmoPips(wheel));
    CHECK(hasHitMarker(wheel));          // a roadkill still shows its hit marker
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

TEST_CASE("the hull is drawn from boxes; the driven one leaves out its roof", "[vehicle][draw]") {
    for (const VehicleType t : {VehicleType::Snowcat, VehicleType::SyndicateJeep}) {
        INFO(vehicleTypeName(t));
        const Vehicle v{t, {10.0f, 0.0f, -4.0f}, 0.5f};
        std::vector<DrawBox> parked, driven;
        v.collect(1.0f, false, parked);
        v.collect(1.0f, true, driven);
        CHECK(parked.size() > 6);
        CHECK(driven.size() < parked.size());
        for (const DrawBox& b : parked) {
            CHECK(std::isfinite(b.center.x + b.center.y + b.center.z));
            CHECK(glm::all(glm::greaterThan(b.half, glm::vec3(0.0f))));
            CHECK(glm::determinant(b.axes) == Approx(1.0f).margin(1e-4f));   // a proper rotation
            CHECK(glm::length(b.center - v.position()) < 4.0f);              // stays on the vehicle
        }
    }
}

TEST_CASE("the fleet draws the driven vehicle without its roof", "[vehicle][draw]") {
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    std::vector<DrawBox> parked, driven;
    fleet.collect(1.0f, parked);
    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    fleet.collect(1.0f, driven);
    CHECK(driven.size() < parked.size());
    CHECK(driven.size() > 4);
}

TEST_CASE("the cockpit exists only while driving and once the seat has settled", "[vehicle][draw]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::SyndicateJeep, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    const glm::quat look(1.0f, 0.0f, 0.0f, 0.0f);

    std::vector<DrawBox> out;
    fleet.buildCockpit(1.0f, look, out);
    CHECK(out.empty());                                  // on foot

    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    fleet.buildCockpit(1.0f, look, out);
    CHECK(out.empty());                                  // still sliding into the seat
    for (int i = 0; i < 30; ++i) fleet.tick(kDt, VehicleInput{}, w);
    fleet.buildCockpit(1.0f, look, out);
    CHECK(out.size() > 10);
    for (const DrawBox& b : out) {
        CHECK(glm::length(b.center) < 1.5f);             // within arm's reach of the eye (the viewmodel range)
        CHECK(std::isfinite(b.center.x + b.center.y + b.center.z));
        CHECK(glm::determinant(b.axes) == Approx(1.0f).margin(1e-4f));
    }

    // The gauges move with the numbers: a full boost tank draws a longer emissive bar than a low one.
    const auto emissiveLength = [&](float tank) {
        fleet.at(0).setBoost(tank);
        std::vector<DrawBox> boxes;
        fleet.buildCockpit(1.0f, look, boxes);
        float longest = 0.0f;
        for (const DrawBox& b : boxes)
            if (b.emissive && b.color.b > 0.9f) longest = std::max(longest, b.half.x);   // the boost gauge is cyan
        return longest;
    };
    CHECK(emissiveLength(1.0f) > emissiveLength(0.2f));
    CHECK(emissiveLength(0.2f) > 0.0f);
}

TEST_CASE("the cockpit stays with the vehicle while the head turns", "[vehicle][draw][camera]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    REQUIRE(fleet.enter(0, {3.0f, 1.7f, 0.0f}));
    for (int i = 0; i < 30; ++i) fleet.tick(kDt, VehicleInput{}, w);
    std::vector<DrawBox> ahead, left;
    fleet.buildCockpit(1.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), ahead);
    fleet.buildCockpit(1.0f, glm::angleAxis(kPi / 2.0f, glm::vec3(0.0f, 1.0f, 0.0f)), left);
    REQUIRE(ahead.size() == left.size());
    // Looking 90 degrees left, the dash (straight ahead of the driver) is off to the right of the view.
    const auto meanX = [](const std::vector<DrawBox>& v) {
        float s = 0.0f;
        for (const DrawBox& b : v) s += b.center.x;
        return s / static_cast<float>(v.size());
    };
    CHECK(meanX(left) > meanX(ahead) + 0.2f);
}

// ---------------------------------------------------------------------------
// Fleet: parked vehicles and the dev path
// ---------------------------------------------------------------------------

TEST_CASE("a parked vehicle brakes to a halt and stays put", "[vehicle][fleet]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {0.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    fleet.at(0).setVelocity({0.0f, -15.0f});
    for (int i = 0; i < 60 * 3; ++i) fleet.tick(kDt, gas(), w);   // the driver input is not for a parked one
    CHECK(fleet.at(0).speed() < 0.01f);
    const glm::vec3 where = fleet.at(0).position();
    for (int i = 0; i < 120; ++i) fleet.tick(kDt, VehicleInput{}, w);
    CHECK(fleet.at(0).position() == where);
}

TEST_CASE("the driven vehicle gets the driver's input, the others do not", "[vehicle][fleet]") {
    const World w = road();
    const VehicleSpawn spawns[] = {{VehicleType::Snowcat, {-10.0f, 0.0f, 0.0f}, 0.0f},
                                   {VehicleType::Snowcat, {10.0f, 0.0f, 0.0f}, 0.0f}};
    Vehicles fleet;
    fleet.reset(spawns);
    REQUIRE(fleet.enter(1, {13.0f, 1.7f, 0.0f}));
    for (int i = 0; i < 90; ++i) fleet.tick(kDt, gas(), w);
    CHECK(fleet.at(1).speed() > 10.0f);
    CHECK(fleet.at(0).position() == glm::vec3(-10.0f, 0.0f, 0.0f));
    CHECK(fleet.driven() == &fleet.at(1));
}

TEST_CASE("the driver is carried along: the driver's feet follow the seat", "[vehicle][fleet]") {
    const World w = road();
    Vehicle v = settled(VehicleType::SyndicateJeep, w, {0.0f, 0.0f, 0.0f}, kPi / 2.0f);   // facing -X
    const glm::vec3 feet0 = v.driverFeet();
    run(v, w, gas(), 60);
    const glm::vec3 feet1 = v.driverFeet();
    CHECK(feet1.x < feet0.x - 2.0f);                              // moved along -X with the vehicle
    CHECK(glm::length(feet1 - v.position()) == Approx(glm::length(feet0 - glm::vec3(0.0f))).margin(0.01f));  // same spot in the cab
    CHECK(feet1.y == Approx(v.position().y));
}

// ---------------------------------------------------------------------------
// Kodiak Island placement
// ---------------------------------------------------------------------------

TEST_CASE("kodiak_island has two or three vehicles, both archetypes, parked on the road", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const LevelData& level = r.level;
    REQUIRE(level.vehicles.size() >= 2);
    REQUIRE(level.vehicles.size() <= 3);

    int cats = 0, jeeps = 0;
    for (const VehicleSpawn& sp : level.vehicles) {
        (sp.type == VehicleType::Snowcat ? cats : jeeps)++;
        INFO("vehicle at " << sp.pos.x << " " << sp.pos.y << " " << sp.pos.z);

        const Vehicle v{sp.type, sp.pos, sp.yaw};
        const auto g = level.world.ground({sp.pos.x, sp.pos.z}, sp.pos.y + 1.0f);
        REQUIRE(g.has_value());
        CHECK(g->height == Approx(sp.pos.y).margin(0.03f));          // on the ground, not floating or buried
        CHECK(g->material == Material::AsphaltWet);                  // on the road

        // Every corner of the body is on that road, and no wall touches the three body circles.
        const float la = v.spec().halfLength, wa = v.spec().halfWidth;
        for (const glm::vec2 c : {glm::vec2(la, wa), glm::vec2(la, -wa), glm::vec2(-la, wa), glm::vec2(-la, -wa)}) {
            const glm::vec2 p = glm::vec2(sp.pos.x, sp.pos.z) + v.forward() * c.x + v.right() * c.y;
            const auto cg = level.world.ground(p, sp.pos.y + 1.0f);
            REQUIRE(cg.has_value());
            CHECK(cg->height == Approx(sp.pos.y).margin(0.03f));
        }
        Vehicle probe{sp.type, sp.pos, sp.yaw};
        const glm::vec2 before{probe.position().x, probe.position().z};
        run(probe, level.world, VehicleInput{}, 1);
        CHECK(glm::length(glm::vec2(probe.position().x, probe.position().z) - before) < 1e-4f);   // nothing pushed it
    }
    CHECK(cats >= 1);
    CHECK(jeeps >= 1);
}

TEST_CASE("the island's vehicles are at logical places", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const LevelData& level = r.level;
    const auto nearest = [&](glm::vec2 p) {
        float best = 1e9f;
        for (const VehicleSpawn& sp : level.vehicles) best = std::min(best, glm::length(glm::vec2(sp.pos.x, sp.pos.z) - p));
        return best;
    };
    const SpawnPoint arrival = level.spawnPoint("from_level01_escape");
    CHECK(nearest({arrival.pos.x, arrival.pos.z}) < 40.0f);       // by the arrival road
    CHECK(nearest({380.0f, -300.0f}) < 80.0f);                    // the docks
    CHECK(nearest({-120.0f, -1050.0f}) < 80.0f);                  // the relay tower
    // At the docks it is a Syndicate vehicle.
    for (const VehicleSpawn& sp : level.vehicles)
        if (glm::length(glm::vec2(sp.pos.x, sp.pos.z) - glm::vec2(380.0f, -300.0f)) < 80.0f)
            CHECK(sp.type == VehicleType::SyndicateJeep);
}

TEST_CASE("parked on the island, the vehicles stay where they were put", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    Vehicles fleet;
    fleet.reset(r.level.vehicles);
    for (int i = 0; i < 180; ++i) fleet.tick(kDt, VehicleInput{}, r.level.world);
    for (std::size_t i = 0; i < fleet.size(); ++i) {
        INFO("vehicle " << i);
        CHECK(glm::length(fleet.at(i).position() - r.level.vehicles[i].pos) < 0.01f);
        CHECK(fleet.at(i).grounded());
    }
}

TEST_CASE("a snowcat drives the main road and crosses the ravine bridge", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const World& w = r.level.world;
    Vehicle v{VehicleType::Snowcat, {0.0f, 0.02f, 30.0f}, 0.0f};
    VehicleInput in = gas();
    in.boost = true;
    bool onBridge = false;
    for (int i = 0; i < 60 * 40 && v.position().z > -620.0f; ++i) {
        // Keep to the middle of the road like a player would.
        in.steer = std::clamp(-v.position().x * 0.4f + v.yaw() * 2.0f, -1.0f, 1.0f);
        v.update(kDt, in, w);
        REQUIRE(v.position().y > -0.5f);                       // never fell into the ravine
        onBridge = onBridge || (v.position().z < -540.0f && v.position().z > -560.0f);
    }
    CHECK(onBridge);
    CHECK(v.position().z <= -620.0f);                          // got across
    CHECK(v.grounded());
    CHECK(v.position().y == Approx(0.02f).margin(0.05f));
}

TEST_CASE("the docks jeep turns round on the spur road and drives inland", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const World& w = r.level.world;
    const VehicleSpawn* start = nullptr;
    for (const VehicleSpawn& sp : r.level.vehicles) if (sp.type == VehicleType::SyndicateJeep) start = &sp;
    REQUIRE(start != nullptr);

    Vehicle v{start->type, start->pos, start->yaw};            // parked facing the quay
    const glm::vec2 goal{150.0f, -300.0f};
    int ticks = 0;
    for (; ticks < 60 * 60 && glm::length(goal - xz(v)) > 8.0f; ++ticks) {
        // Crawl through the turn, then open up on the straight.
        const VehicleInput in = steerTo(v, goal, v.speed() < 6.0f ? 0.5f : (std::abs(v.yaw() - kPi / 2.0f) < 0.4f ? 1.0f : 0.0f));
        v.update(kDt, in, w);
        REQUIRE(v.position().y > -0.5f);
    }
    CHECK(glm::length(goal - xz(v)) <= 8.0f);
    CHECK(v.grounded());
}

TEST_CASE("a jeep drives the east service road across the second bridge", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const World& w = r.level.world;
    Vehicle v{VehicleType::SyndicateJeep, {300.0f, 0.02f, -330.0f}, 0.0f};
    VehicleInput in = gas();
    bool onBridge = false;
    for (int i = 0; i < 60 * 30 && v.position().z > -620.0f; ++i) {
        in.steer = std::clamp(-(v.position().x - 300.0f) * 0.4f + v.yaw() * 2.0f, -1.0f, 1.0f);
        v.update(kDt, in, w);
        REQUIRE(v.position().y > -0.5f);
        onBridge = onBridge || (v.position().z < -540.0f && v.position().z > -560.0f);
    }
    CHECK(onBridge);
    CHECK(v.position().z <= -620.0f);
    CHECK(v.grounded());
    CHECK(v.position().y == Approx(0.02f).margin(0.05f));
}

TEST_CASE("driving off the coast reaches a respawn hazard long before the vehicle is lost", "[vehicle][island]") {
    const LevelLoad r = loadLevelFile(kIslandPath);
    REQUIRE(r.clean());
    const LevelData& level = r.level;
    const auto inHazard = [&](glm::vec3 feet) {
        return std::any_of(level.triggers.begin(), level.triggers.end(), [&](const TriggerVolume& t) {
            return t.action == TriggerAction::Respawn && t.contains(feet);
        });
    };
    // East from the road at full boost, over the stepped coast and into the sea.
    Vehicle v{VehicleType::Snowcat, {0.0f, 0.02f, 0.0f}, -kPi / 2.0f};
    VehicleInput in = gas();
    in.boost = true;
    bool hazard = false;
    float hazardY = 0.0f;
    for (int i = 0; i < 60 * 60 && !hazard; ++i) {
        v.update(kDt, in, level.world);
        if (inHazard(v.driverFeet())) { hazard = true; hazardY = v.position().y; }
    }
    REQUIRE(hazard);
    CHECK(hazardY > kVehicleKillY);        // caught by the hazard, not by the safety net
    CHECK(hazardY <= -1.0f);
    CHECK(v.position().x > 400.0f);        // it really did leave the island
}
