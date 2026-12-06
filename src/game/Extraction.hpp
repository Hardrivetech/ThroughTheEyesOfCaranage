#pragma once
// The mission-end cutscene: Operations Manager Maya Vance picks the player up in a helicopter and flies them
// to HQ. It replaces the fade to black. It is one fixed, scripted shot sequence, not a general cutscene system:
// a pure function of time (sampleExtraction) gives the camera, the helicopter, Vance and the subtitle for any
// moment, so it is deterministic at the 60 Hz tick and testable with no window, GPU or audio. The helicopter
// and Vance are built from boxes (appendExtractionBoxes); the renderer just draws them with the level.
//
// Where it happens: the helicopter lands kExtractionLandDistance metres ahead of the player, in whatever
// direction they were facing, so it works anywhere a level can end (an indoor level will show it through
// the walls: there is no per-level pickup point yet).
#include "core/DrawTypes.hpp"

#include <glm/glm.hpp>

#include <span>
#include <vector>

namespace carnage {

struct ExtractionSetup {
    glm::vec3 playerFeet{0.0f};
    float     eyeHeight = 1.7f;
    float     yaw       = 0.0f;   // the way the player faces: 0 is -Z, +pi/2 is -X (the camera's convention)
    float     landingY  = 0.0f;   // ground height where the helicopter sets down
};

inline constexpr float kExtractionDuration     = 15.0f;   // seconds, start to the black at the end
inline constexpr float kExtractionLandDistance = 14.0f;   // metres ahead of the player
inline constexpr float kExtractionCutTime      = 11.0f;   // the cut from the player's view to the outside shot

// One subtitle. Every character must be one the HUD font can draw (a test checks).
struct ExtractionLine {
    const char* text;
    float       start, end;   // seconds
};
std::span<const ExtractionLine> extractionLines();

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
    // Vance: standing in the doorway
    bool      vanceVisible = false;
    glm::vec3 vancePos{0.0f};      // her feet
    float     vanceYaw = 0.0f;
    // subtitles, screen and sound
    int       subtitle = -1;       // index into extractionLines(), or -1
    float     subtitleAlpha = 0.0f;
    float     fade      = 1.0f;    // black overlay, 0 clear .. 1 black
    float     letterbox = 0.0f;    // cinema bars, 0 none .. 1 full
    float     rotorLoudness = 0.0f;   // 0..1, for the sound
    glm::vec3 lightPos{0.0f};      // the helicopter's searchlight
    float     lightPower = 0.0f;   // 0..1
};

// The whole sequence at time `t` seconds (clamped to 0..kExtractionDuration; NaN gives 0). A NaN or infinite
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
