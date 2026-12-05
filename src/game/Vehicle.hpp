#pragma once
#include "core/DrawTypes.hpp"
#include "core/Material.hpp"
#include "game/Combat.hpp"
#include "game/World.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace carnage {

// Arcade drivable vehicles. There is no wheel or suspension simulation: a vehicle is one body
// that follows the World's ground under four corner samples (so it climbs ramps, steps onto roads
// and bridges, leaves the ground off a crest), and is kept out of walls by three circles along
// its length through World::resolveWalls (the same broadphase the player uses). Everything is a
// pure function of the inputs and the fixed 60 Hz step, so it is deterministic and testable.
//
// Heading follows the engine's yaw convention: 0 faces -Z, +pi/2 faces -X, so forward is
// (-sin yaw, -cos yaw) and right is (cos yaw, -sin yaw). Steering right therefore lowers the yaw.

enum class VehicleType {
    Snowcat,        // tracked all-terrain recon: quick, tight turns, climbs anything, turbo boost, light armour
    SyndicateJeep,  // armoured truck: faster on roads, wide turns, heavy, rams hard, slow on snow and ice
};

// `vehicle type=snowcat|syndicate_jeep pos=x,y,z yaw=<deg>` in a .lvl file. `pos` is on the
// ground (the centre of the underside); `yaw` is in radians here.
struct VehicleSpawn {
    VehicleType type = VehicleType::Snowcat;
    glm::vec3   pos{0.0f};
    float       yaw = 0.0f;
};

std::optional<VehicleType> parseVehicleType(std::string_view text);  // "snowcat" / "syndicate_jeep"
std::string_view           vehicleTypeName(VehicleType t);           // the .lvl spelling
std::string_view           vehicleLabel(VehicleType t);              // what the HUD calls it: SNOWCAT, JEEP

// Every tuning number of one archetype. Speeds are m/s, lengths metres.
struct VehicleSpec {
    float cruiseSpeed;      // top speed without boost, on tarmac
    float boostSpeed;       // top speed while boosting
    float reverseSpeed;
    float accel;            // m/s^2 from a standstill (tapers towards the top speed)
    float boostAccel;
    float brake;            // m/s^2 when braking or when parked
    float handbrake;        // m/s^2 extra deceleration with the handbrake held
    float coastDrag;        // 1/s speed loss with the throttle released
    float turnRate;         // rad/s at full lock at low speed
    float turnFalloff;      // speed at which steering has dropped to a half
    float pivot;            // 0..1 steering that still works at a standstill (tracks can pivot)
    float grip;             // 1/s: how fast sideways slip is killed
    float driftGrip;        // the same with the handbrake held
    float hillPenalty;      // 0..1 share of gravity along a slope that slows (or speeds) the vehicle
    float stepUp;           // tallest ledge it drives straight onto
    float halfLength, halfWidth, height;
    float seatX, seatY, seatZ;     // driver eye, relative to the underside centre (x right, y up, z back)
    float boostDrain;       // boost tank (0..1) used per second
    float boostRefill;      // refill per second once off boost
    float ramDamage;        // damage per m/s of speed on a roadkill
    float ramSlowdown;      // share of the speed lost per roadkill
    float damageScale;      // share of the damage the driver takes (armour)
    float mass;             // relative collision mass
    float snowSpeed, iceSpeed, snowGrip, iceGrip;  // cruise-speed and grip multipliers on SnowPacked / WaterIce
    float otherSpeed;       // cruise-speed multiplier on every surface that is not tarmac, snow or ice
};

const VehicleSpec& vehicleSpec(VehicleType t);

// How a surface changes a vehicle's top speed and grip.
struct SurfaceFeel {
    float speed = 1.0f;
    float grip  = 1.0f;
};
SurfaceFeel vehicleSurface(VehicleType t, Material m);

inline constexpr float kRamMinSpeed   = 10.0f;  // m/s: slower than this a vehicle only bumps
inline constexpr float kRamCooldown   = 0.5f;   // s before the same target can be hit again
inline constexpr float kEnterReach    = 3.2f;   // m from the eye to the body to get in
inline constexpr float kEnterMaxSpeed = 5.0f;   // m/s: a moving vehicle cannot be boarded
inline constexpr float kExitMaxSpeed  = 8.0f;   // m/s: nor left
inline constexpr float kSeatBlend     = 0.35f;  // s for the view to settle into the driver's seat
inline constexpr float kLookLimit     = 1.9198622f;  // 110 degrees: how far the head turns from straight ahead
inline constexpr float kVehicleKillY  = -8.0f;  // a vehicle that falls this low goes back to its spawn

struct VehicleInput {
    float throttle  = 0.0f;   // -1 (brake / reverse) .. 1
    float steer     = 0.0f;   // -1 (left) .. 1 (right)
    bool  handbrake = false;
    bool  boost     = false;
};

// What happened during the last update, for sound and camera shake.
struct VehicleEvents {
    float landImpact   = 0.0f;   // downward speed on touchdown (m/s)
    float crashImpact  = 0.0f;   // speed lost hitting a wall this tick (m/s)
    bool  boostStarted = false;
    bool  boostEmpty   = false;
};

class Vehicle {
public:
    Vehicle(VehicleType type, glm::vec3 pos, float yaw);

    // Advances one fixed step. Without driver input a vehicle parks: it brakes to a halt.
    void update(float dt, const VehicleInput& in, const World& world);

    // Back to where it was spawned, stopped, with a full boost tank.
    void resetToSpawn();
    // Test and dev hooks.
    void setVelocity(glm::vec2 v) { vel_ = v; }
    void setBoost(float tank01) { boost_ = std::clamp(tank01, 0.0f, 1.0f); }

    VehicleType        type() const { return type_; }
    const VehicleSpec& spec() const { return *spec_; }
    glm::vec3 position() const { return {pos_.x, y_, pos_.y}; }   // centre of the underside
    glm::vec3 position(float alpha) const;
    glm::vec3 spawnPosition() const { return spawn_; }
    float     yaw() const { return yaw_; }
    float     pitch() const { return pitch_; }
    float     roll() const { return roll_; }
    glm::vec2 velocity() const { return vel_; }
    float     speed() const { return glm::length(vel_); }
    float     forwardSpeed() const;
    glm::vec2 forward() const { return {-std::sin(yaw_), -std::cos(yaw_)}; }
    glm::vec2 right() const { return {std::cos(yaw_), -std::sin(yaw_)}; }
    bool      grounded() const { return grounded_; }
    float     verticalSpeed() const { return vy_; }
    float     boost01() const { return boost_; }
    bool      boosting() const { return boosting_; }
    bool      boostLocked() const { return boostLocked_; }   // emptied: refill past a threshold before it fires again
    bool      drifting() const { return drift_; }
    float     steerAngle() const { return steer_; }           // smoothed steering, -1..1, for the wheel
    Material  surfaceMaterial() const { return surface_; }
    float     topSpeed() const;                                // current top speed on this surface (without boost)
    float     boostTopSpeed() const;
    const VehicleEvents& events() const { return events_; }

    // Orientation: heading, pitch (nose up) and roll. The interpolated overload blends the last two ticks.
    glm::quat orientation() const;
    glm::quat orientation(float alpha) const;
    glm::quat heading(float alpha) const;                      // yaw only
    glm::vec3 seatEye(float alpha) const;                      // the driver's eye in the world
    glm::vec3 driverFeet() const;                              // where the driver stands (on the floor, at the seat)

    // The body as a box standing on the ground (yaw only), for reach and clearance tests.
    float     distanceTo(const glm::vec3& p) const;           // from a point to the body box (0 inside)

    // Roadkill. Damages every live, free target the vehicle is driving into at kRamMinSpeed or
    // more, scaled by speed, and slows the vehicle. Call once per tick for the driven vehicle.
    struct RamResult {
        int   hits     = 0;
        int   kills    = 0;
        float damage   = 0.0f;   // total dealt
        float speed    = 0.0f;   // the speed it hit at
        float hitStop  = 0.0f;   // seconds the game should freeze for
        float trauma   = 0.0f;   // camera trauma to add
    };
    RamResult ram(Combat& combat, float dt);

    // The oriented hull, as drawn in the world. `driven` leaves out the roof so the camera sits in the open.
    void collect(float alpha, bool driven, std::vector<DrawBox>& out) const;

private:
    void  circles(glm::vec2 out[3], float& radius) const;
    void  steerAndDrive(float dt, const VehicleInput& in);
    void  move(float dt, const World& world);
    void  follow(float dt, const World& world);

    VehicleType  type_;
    const VehicleSpec* spec_;
    glm::vec3    spawn_{0.0f};
    float        spawnYaw_ = 0.0f;

    glm::vec2    pos_{0.0f};      // x, z
    float        y_ = 0.0f;
    glm::vec2    vel_{0.0f};
    float        vy_ = 0.0f;
    float        yaw_ = 0.0f, pitch_ = 0.0f, roll_ = 0.0f;
    glm::vec3    prevPos_{0.0f};
    float        prevYaw_ = 0.0f, prevPitch_ = 0.0f, prevRoll_ = 0.0f;

    bool         grounded_ = true;
    float        lastGroundY_ = 0.0f;
    Material     surface_ = Material::Concrete;
    float        steer_ = 0.0f;
    float        boost_ = 1.0f;
    float        boostIdle_ = 0.0f;   // s since boost was last used
    bool         boosting_ = false;
    bool         boostLocked_ = false;
    bool         drift_ = false;
    VehicleEvents events_{};
    std::vector<float> ramCooldown_;  // per target index
};

// ---- getting in and out ----------------------------------------------------------------------

// Whether the player, standing with the given eye and look direction, can board `v`: within
// kEnterReach of the body, looking towards it (or right next to it), and it is not moving fast.
bool vehicleInReach(const Vehicle& v, const glm::vec3& eye, const glm::vec3& forward);

// Where the driver can step out: the driver's (left) side first, then the right, rear and front,
// at two distances each. A spot needs ground close to the vehicle's own level that is not water,
// no wall within a body radius, headroom, and a clear line from the seat. Nothing if boxed in.
std::optional<glm::vec3> findExitSpot(const World& world, const Vehicle& v);

enum class ExitResult { Ok, TooFast, Airborne, Blocked };
struct ExitOutcome {
    ExitResult result = ExitResult::Blocked;
    glm::vec3  feet{0.0f};   // where the player stands, when Ok
};

// The fleet of a level plus who is driving. Owns the seat transition, so main.cpp only
// forwards input and asks for the view.
class Vehicles {
public:
    // Parks every vehicle at its spawn and puts the player on foot (level load, restart, load game).
    void reset(std::span<const VehicleSpawn> spawns);

    std::size_t        size() const { return fleet_.size(); }
    const Vehicle&     at(std::size_t i) const { return fleet_[i]; }
    Vehicle&           at(std::size_t i) { return fleet_[i]; }
    bool               driving() const { return driving_ >= 0; }
    int                drivingIndex() const { return driving_; }
    Vehicle*           driven() { return driving_ >= 0 ? &fleet_[static_cast<std::size_t>(driving_)] : nullptr; }
    const Vehicle*     driven() const { return driving_ >= 0 ? &fleet_[static_cast<std::size_t>(driving_)] : nullptr; }

    // The nearest vehicle the player could board from here, or -1.
    int  enterable(const glm::vec3& eye, const glm::vec3& forward) const;
    // Boards vehicle `i`. `eye` is the player's eye, where the view starts before it settles into the seat.
    bool enter(int i, const glm::vec3& eye);
    // Steps out if there is room and the vehicle is slow and on the ground.
    ExitOutcome exit(const World& world);
    // Leaves at once with no checks (death, hazard, level load). `resetVehicle` also sends it home.
    void forceExit(bool resetVehicle = false);

    // One fixed step for every vehicle; only the driven one reads `driverInput`.
    void tick(float dt, const VehicleInput& driverInput, const World& world);

    glm::vec3 eye(float alpha) const;       // the driver's view point, blended in from where the player stood
    float     seatBlend(float alpha) const; // 0..1 how settled into the seat the view is

    // World boxes for every vehicle, then the driver's cockpit in camera space (viewmodel pass).
    // `lookRelative` is the camera's orientation relative to the vehicle (Camera::orientation()
    // while driving). The dash gauges show the driven vehicle's speed and boost tank.
    void collect(float alpha, std::vector<DrawBox>& out) const;
    void buildCockpit(float alpha, const glm::quat& lookRelative, std::vector<DrawBox>& out) const;
    // A headlight for the driven vehicle, or nothing.
    std::optional<PointLight> headlight(float alpha) const;

private:
    std::vector<Vehicle> fleet_;
    int                  driving_ = -1;
    glm::vec3            enterEye_{0.0f};
    float                blend_ = 1.0f, prevBlend_ = 1.0f;
};

// The camera look angle clamped to +-kLookLimit around straight ahead. `relYaw` is relative to the vehicle.
float clampLookYaw(float relYaw);

} // namespace carnage
