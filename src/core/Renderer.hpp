#pragma once
#include "core/DrawTypes.hpp"
#include "core/Environment.hpp"
#include "core/PostFx.hpp"
#include "core/VideoSettings.hpp"

#include <glm/mat4x4.hpp>

#include <span>
#include <vector>

struct GLFWwindow;

namespace carnage {
class World;
}

namespace carnage::renderer {

// Owns GLFW, the window, the GL core context and every GPU resource: HDR/MSAA
// targets, the sun shadow map, shaders, the static level mesh, props and the
// dynamic box / overlay batches.
//
// setInitialVideo() (optional, before init()) says which kind of window to create; init() uses the defaults
// otherwise. After init the display and picture quality are changed with applyVideo().
void        setInitialVideo(const VideoSettings& v);
bool        init();
void        shutdown();
GLFWwindow* window();

void  pollEvents();
bool  shouldClose();
void  requestClose();
float aspect();      // of the window (the HUD and menus are drawn at the native size)
bool  focused();     // the window is the one the player is using

// What the GPU and the monitor offer. Valid after init(); the limits are what applyVideo() clamps against.
struct Capabilities {
    int   maxSamples     = 0;       // GL_MAX_SAMPLES
    int   maxTextureSize = 0;       // GL_MAX_TEXTURE_SIZE
    float maxAnisotropy  = 0.0f;    // GL_MAX_TEXTURE_MAX_ANISOTROPY (< 2 = not supported)
    int   monitorW = 0, monitorH = 0;
    std::vector<VideoMode> modes;   // glfwGetVideoModes of the primary monitor
};
const Capabilities& capabilities();

// Applies display mode, resolution, V-Sync, render scale, anti-aliasing, shadow quality, texture filtering,
// brightness and the post-process strengths. Cheap to call: only what differs from the last call is redone
// (the window is only touched when the mode or size changed, the render targets only when their size or sample
// count did, the shadow map only when its size did). Requests the GPU cannot honour are clamped, not refused.
void applyVideo(const VideoSettings& v);
// What is really in use after clamping (e.g. msaa 8 on a GPU that stops at 4 gives 4).
struct VideoInUse { int msaa = 0; int shadowMapSize = 0; int anisotropy = 0; Size renderSize; Size windowSize; };
VideoInUse videoInUse();

// The level's atmosphere as it is drawn: sanitised and scaled by the view-distance setting (far plane and fog
// distance together). The camera's projection and the renderer's fog must both use this.
Environment effectiveEnvironment(const Environment& level);

// Builds the static level mesh (per-face normals + per-block material).
bool uploadWorld(const World& world);

// Loads an .obj/.cmesh under assets/ (cached as .cmesh). Returns a mesh id
// or -1 on failure.
int  loadMesh(const char* relativePath);
void addProp(int meshId, const glm::mat4& model, const glm::vec3& color, Material material);
void clearProps();  // drops every prop (call before building a new level's props)

// Realistic 3D models (glTF with PBR textures, from assets/models/<name>/<name>.gltf). Unlike a prop, a model
// brings its own colour, normal and roughness/metal maps and is lit and shadowed like the rest of the world.
// Every model's origin is the bottom centre of its bounding box. `name` is lower-case letters, digits and _.
//   loadModel: returns a model id, or -1 (logged once per name) if it cannot be loaded.
//   addModel:  draws one instance each frame until clearModels(). `snow` (0..1) is how much of the level's
//              weather settles on it: 1 in the open, 0 under a roof.
//   modelSize: its width, height and depth in metres (0,0,0 for a bad id).
int       loadModel(const char* name);
void      addModel(int modelId, const glm::mat4& transform, float snow = 1.0f);
void      clearModels();
glm::vec3 modelSize(int modelId);

// Briefing backdrop. One image is kept at a time; asking for another frees the
// previous one, and shutdown frees whatever is left.
//   setBriefingImage: path relative to assets/ ("" = none). Returns true if an image is
//                     now shown; false means a plain dark background is used.
//   drawBriefingBackdrop: clears the screen and draws the image (cover-fit, slow drift)
//                     or the plain background. Draw overlay rects on top afterwards.
bool setBriefingImage(const char* relativePath);
void clearBriefingImage();
void drawBriefingBackdrop(float timeSeconds);

// Re-reads every shader from disk; a shader that fails to compile keeps its
// previous program. Bound to F5 in main.
void reloadShaders();

struct SceneParams {
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    glm::mat4 viewmodelProjection{1.0f};
    float     time  = 0.0f;
    float     shake = 0.0f;  // trauma^2, drives chromatic aberration
    float     flash = 0.0f;  // muzzle blind, 0..1
    std::span<const PointLight> lights;  // first 8 are used
    Environment env;                     // fog, shadow reach and snow (sanitized before use)
    PostFx      fx;                      // speed lines and crimson vignette strength, 0..1
    float       flashCap = 1e9f;         // upper limit of `flash` in the post pass ("reduce flashing" lowers it)
    bool        speedLinesRoll = true;   // false = the speed-line pattern stays still instead of re-rolling 24 times a second
    ClearedGates clearedGates;           // finished mission gates: their frames are tinted (count 0 = none)
};

// Renders the whole 3D frame: sun shadow pass, HDR sky + level + props +
// boxes, viewmodel, then resolve and post-process into the window.
// `viewmodel` boxes are in camera space.
void renderScene(const SceneParams& params, std::span<const DrawBox> boxes,
                 std::span<const DrawBox> viewmodel);

// Screen-space alpha-blended rectangles in NDC, drawn after the post pass.
void drawOverlay(std::span<const OverlayRect> rects);

// Full-screen main-menu backdrop (assets/ui/menu_background.png|jpg, or a
// procedural corridor if absent). Replaces renderScene on the main menu.
void drawMenuBackground(float timeSeconds);

void endFrame();

} // namespace carnage::renderer
