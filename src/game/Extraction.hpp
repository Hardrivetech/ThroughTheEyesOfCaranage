#pragma once
// The mission-end cutscene: Operations Manager Maya Vance picks the player up in a helicopter and flies them
// to HQ. It replaces the fade to black. It is one fixed, scripted shot sequence, not a general cutscene system:
// a pure function of time (sampleExtraction) gives the camera, the helicopter, Vance and the subtitle for any
// moment, so it is deterministic at the 60 Hz tick and testable with no window, GPU or audio. The helicopter
// and Vance are built from boxes (appendExtractionBoxes); the renderer just draws them with the level.
//
// Where it happens: the helicopter lands kExtractionLandDistance metres ahead of the player, in whatever
// direction they were facing. A level can name its own spot (a `pickup` spawn: see GameSession), so the
// helicopter comes down on open ground wherever the level was finished.
//
// The RESCUE variant is for a level where the helicopter cannot come to the player (Level 01 is all indoors):
// Vance comes into the building on foot, walks to the player, grabs them and pulls them out; the scene then
// cuts to the open yard where the helicopter waits, they run aboard, and it lifts off. It needs the room
// (where the player stands, and the way in) and the yard (where the helicopter lands); see ExtractionSetup.
#include "core/DrawTypes.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace carnage {

inline constexpr int kExtractionPathPoints = 16;

struct ExtractionSetup {
    // The stage where the helicopter lands: the player stands at playerFeet facing `yaw` and it comes down 14 m ahead.
    glm::vec3 playerFeet{0.0f};
    float     eyeHeight = 1.7f;
    float     yaw       = 0.0f;   // the way the player faces: 0 is -Z, +pi/2 is -X (the camera's convention)
    float     landingY  = 0.0f;   // ground height where the helicopter sets down

    // The rescue variant only. The stage above is then the open yard outside; `path` is the floor Vance walks, from
    // where she comes in (path[0]) to where the player stands (the last point), following the ground (stairs and all).
    bool      rescue = false;
    glm::vec3 roomFeet{0.0f};   // where the player stands inside the building
    float     roomYaw = 0.0f;   // the way they face
    int       pathCount = 0;    // how many of `path` are used; 0 turns the rescue off (the standard pickup plays)
    glm::vec3 path[kExtractionPathPoints]{};
};

// Whether this setup plays the rescue variant (it needs at least one path point).
inline bool isRescue(const ExtractionSetup& s) { return s.rescue && s.pathCount >= 1; }

inline constexpr float kExtractionDuration     = 15.0f;   // seconds, start to the black at the end (the standard pickup)
inline constexpr float kRescueDuration         = 17.6f;   // the rescue variant
inline constexpr float kRescueCutTime          = 11.0f;   // the cut from the room to the yard in the rescue variant
// How long this setup's sequence runs.
inline constexpr float extractionDuration(bool rescue) { return rescue ? kRescueDuration : kExtractionDuration; }
inline constexpr float kExtractionLandDistance = 14.0f;   // metres ahead of the player
inline constexpr float kExtractionCutTime      = 11.0f;   // the cut from the player's view to the outside shot

// One subtitle. Every character must be one the HUD font can draw (a test checks).
struct ExtractionLine {
    const char* text;
    float       start, end;   // seconds
};
std::span<const ExtractionLine> extractionLines(bool rescue = false);

struct ExtractionFrame {
    float     time = 0.0f;
    // camera
    glm::vec3 eye{0.0f};
    glm::vec3 target{0.0f};
    float     fovDegrees = 70.0f;
    // the helicopter: its feet-level origin, orientation (columns: right, up, nose) and moving parts
    glm::vec3 heliPos{0.0f};
    glm::mat3 heliAxes{1.0f};
    float     rotorAngle = 0.0f;   // radians
    float     tailAngle  = 0.0f;
    float     doorOpen   = 0.0f;   // 0 shut .. 1 fully slid back
    bool      grounded   = false;  // the skids are on the ground
    bool      heliVisible = true;  // (the rescue variant hides it while the scene is inside the building)
    // Vance: standing in the doorway
    bool      vanceVisible = false;
    glm::vec3 vancePos{0.0f};      // her feet
    float     vanceYaw = 0.0f;
    // the player as a figure, seen from outside in the rescue variant (running to the helicopter with Vance)
    bool      playerVisible = false;
    glm::vec3 playerPos{0.0f};     // feet
    float     playerYaw = 0.0f;
    // subtitles, screen and sound
    int       subtitle = -1;       // index into extractionLines(rescue), or -1
    const char* subtitleText = nullptr;   // that line's text (a string with static lifetime), or nullptr
    float     vanceReach = 0.0f;   // 0..1: Vance's right arm reaching out to grab the player (the rescue)
    float     subtitleAlpha = 0.0f;
    float     fade      = 1.0f;    // black overlay, 0 clear .. 1 black
    float     letterbox = 0.0f;    // cinema bars, 0 none .. 1 full
    float     rotorLoudness = 0.0f;   // 0..1, for the sound
    glm::vec3 lightPos{0.0f};      // the helicopter's searchlight
    float     lightPower = 0.0f;   // 0..1
};

// The whole sequence at time `t` seconds (clamped to 0..extractionDuration(setup.rescue); NaN gives 0). A NaN or infinite
// number in `setup` is replaced by a default, so the result is always finite.
ExtractionFrame sampleExtraction(const ExtractionSetup& setup, float t);

// The helicopter (with its pilot, spinning rotors and sliding door) and, when she is visible, Vance.
// Appends to `out`; allocates nothing if `out` has the capacity (kExtractionMaxBoxes is enough).
inline constexpr std::size_t kExtractionMaxBoxes = 64;
void appendExtractionBoxes(const ExtractionFrame& frame, std::vector<DrawBox>& out);

// Plays the sequence on the 60 Hz tick.
class ExtractionPlayer {
public:
    void start(const ExtractionSetup& s);
    bool active() const { return active_; }
    float duration() const { return extractionDuration(isRescue(setup_)); }
    // Advances by `dt`. `skip` ends it at once. Returns true on the tick it ends (and only then).
    bool update(float dt, bool skip);
    // Ends it now without playing the rest.
    void stop() { active_ = false; }
    float time() const { return t_; }
    const ExtractionSetup& setup() const { return setup_; }
    // The frame between the last two ticks (`alpha` 0..1), for a render rate above the tick rate.
    ExtractionFrame frame(float alpha) const;

private:
    ExtractionSetup setup_;
    float           t_ = 0.0f, prev_ = 0.0f;
    bool            active_ = false;
};

} // namespace carnage
