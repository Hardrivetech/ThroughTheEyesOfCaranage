#include "core/Renderer.hpp"
#include "core/Log.hpp"
#include "core/Shadow.hpp"
#include "game/World.hpp"
#include "gfx/MaterialTextures.hpp"
#include "gfx/Gltf.hpp"
#include "gfx/Mesh.hpp"
#include "gfx/Shader.hpp"

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#include <stb_image.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace carnage::renderer {

namespace {

constexpr int         kWidth   = 1920;
constexpr int         kHeight  = 1080;
constexpr int         kGlMajor = 4;
constexpr int         kGlMinor = 6;
constexpr const char* kTitle   = "Through the Eyes of Carnage";
constexpr float       kBottom  = -0.2f; // visual underside of every block

constexpr int   kMaxLights    = 8;

const glm::vec3 kSunDir   = glm::normalize(glm::vec3(0.50f, 0.55f, 0.40f));
const glm::vec3 kSunColor = glm::vec3(4.2f, 3.0f, 2.1f);
constexpr float kExposure = 1.0f;

GLFWwindow* g_window    = nullptr;
bool        g_glfwReady = false;
int         g_fbW = kWidth, g_fbH = kHeight;     // the window's framebuffer: the HUD, menus and the final image
float       g_aspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);

// The display and quality settings: what was asked for first, what applyVideo() last accepted, and what the GPU
// and monitor offer. g_renW x g_renH is the 3D scene's size (the window size times the render scale).
VideoSettings g_initialVideo;
VideoSettings g_video;
Capabilities  g_caps;
int           g_renW = kWidth, g_renH = kHeight;
int           g_samples = 0;        // multisample count in use (after clamping)
int           g_shadowSize = 0;     // shadow map side in texels, 0 = shadows off (a 1x1 map that is always lit)
int           g_aniso = -1;         // anisotropy level in use (-1 = not applied yet)

// ---- vertex formats -----------------------------------------------------------

struct SceneVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec3 color;
    float     material;
    glm::vec4 obj;       // where the surface pattern is sampled: xyz, and w = 1 when it is the object's own frame
};

void setSceneVertexFormat() {
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          reinterpret_cast<void*>(offsetof(SceneVertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          reinterpret_cast<void*>(offsetof(SceneVertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          reinterpret_cast<void*>(offsetof(SceneVertex, color)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          reinterpret_cast<void*>(offsetof(SceneVertex, material)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(SceneVertex),
                          reinterpret_cast<void*>(offsetof(SceneVertex, obj)));
}

float materialId(Material m) { return static_cast<float>(static_cast<int>(m)); }

// ---- shaders ------------------------------------------------------------------

gfx::Shader g_scene, g_meshShader, g_shadow, g_sky, g_post, g_overlay, g_menuBg;

// Texture units used by scene.frag: 5 = sun shadow map, 6/7/8 = material albedo / normal / mask arrays.
constexpr int kUnitAlbedo = 6, kUnitNormal = 7, kUnitMask = 8;
gfx::MaterialTextures g_materialTextures;

GLuint g_menuBgTex    = 0;
float  g_menuBgAspect = 16.0f / 9.0f;
bool   g_menuBgTried  = false;

// Loads an image file into an sRGB texture. Returns 0 (and creates nothing) if
// the file is missing, unreadable, or implausibly large.
GLuint loadTextureFile(const std::string& path, float& aspectOut, int* wOut = nullptr, int* hOut = nullptr) {
    constexpr int kMaxSide = 8192;  // refuse absurd sizes before allocating anything
    int w = 0, h = 0, n = 0;
    if (!stbi_info(path.c_str(), &w, &h, &n) || w <= 0 || h <= 0 || w > kMaxSide || h > kMaxSide) return 0;
    stbi_uc* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px) return 0;
    GLuint tex = 0;
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    glTextureStorage2D(tex, 1, GL_SRGB8_ALPHA8, w, h);
    glTextureSubImage2D(tex, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    stbi_image_free(px);
    aspectOut = static_cast<float>(w) / static_cast<float>(h);
    if (wOut) *wOut = w;
    if (hOut) *hOut = h;
    return tex;
}

void loadMenuBackground() {
    g_menuBgTried = true;
    for (const char* name : {"ui/menu_background.png", "ui/menu_background.jpg",
                             "ui/menu_background.jpeg", "ui/menu_background.bmp"}) {
        int w = 0, h = 0;
        g_menuBgTex = loadTextureFile(std::string(CARNAGE_ASSET_DIR) + "/" + name, g_menuBgAspect, &w, &h);
        if (!g_menuBgTex) continue;
        log::info("Menu background: {} ({}x{})", name, w, h);
        return;
    }
    log::info("No assets/ui/menu_background.png|jpg found; using procedural backdrop");
}

// The briefing backdrop: at most one image alive at a time.
GLuint      g_briefTex    = 0;
float       g_briefAspect = 16.0f / 9.0f;
std::string g_briefPath;  // what g_briefTex was loaded from ("" = nothing / plain background)

bool loadShaders() {
    bool ok = true;
    ok &= g_scene.load("scene.vert", "scene.frag");
    ok &= g_meshShader.load("mesh.vert", "scene.frag");
    ok &= g_shadow.load("shadow.vert", "shadow.frag");
    ok &= g_sky.load("fullscreen.vert", "sky.frag");
    ok &= g_post.load("fullscreen.vert", "post.frag");
    ok &= g_overlay.load("overlay.vert", "overlay.frag");
    ok &= g_menuBg.load("fullscreen.vert", "menu_bg.frag");
    return ok;
}

// ---- render targets -----------------------------------------------------------

GLuint g_msaaFbo = 0, g_msaaColor = 0, g_msaaDepth = 0;
GLuint g_resolveFbo = 0, g_resolveColor = 0;
GLuint g_shadowFbo = 0, g_shadowTex = 0;
GLuint g_emptyVao = 0;

void destroyTargets() {
    if (g_msaaFbo)      glDeleteFramebuffers(1, &g_msaaFbo);
    if (g_msaaColor)    glDeleteRenderbuffers(1, &g_msaaColor);
    if (g_msaaDepth)    glDeleteRenderbuffers(1, &g_msaaDepth);
    if (g_resolveFbo)   glDeleteFramebuffers(1, &g_resolveFbo);
    if (g_resolveColor) glDeleteTextures(1, &g_resolveColor);
    g_msaaFbo = g_msaaColor = g_msaaDepth = g_resolveFbo = g_resolveColor = 0;
}

bool createTargetsAt(int w, int h, int samples) {
    destroyTargets();

    glCreateRenderbuffers(1, &g_msaaColor);
    glNamedRenderbufferStorageMultisample(g_msaaColor, samples, GL_RGBA16F, w, h);   // 0 samples = a plain renderbuffer
    glCreateRenderbuffers(1, &g_msaaDepth);
    glNamedRenderbufferStorageMultisample(g_msaaDepth, samples, GL_DEPTH_COMPONENT32F, w, h);
    glCreateFramebuffers(1, &g_msaaFbo);
    glNamedFramebufferRenderbuffer(g_msaaFbo, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_msaaColor);
    glNamedFramebufferRenderbuffer(g_msaaFbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_msaaDepth);

    glCreateTextures(GL_TEXTURE_2D, 1, &g_resolveColor);
    glTextureStorage2D(g_resolveColor, 1, GL_RGBA16F, w, h);
    glTextureParameteri(g_resolveColor, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(g_resolveColor, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(g_resolveColor, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(g_resolveColor, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glCreateFramebuffers(1, &g_resolveFbo);
    glNamedFramebufferTexture(g_resolveFbo, GL_COLOR_ATTACHMENT0, g_resolveColor, 0);

    const bool ok =
        glCheckNamedFramebufferStatus(g_msaaFbo, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
        glCheckNamedFramebufferStatus(g_resolveFbo, GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!ok) log::error("HDR framebuffer incomplete ({}x{}, {} samples)", w, h, samples);
    return ok;
}

// (Re)creates the scene targets at g_renW x g_renH with g_samples. If the driver refuses that many samples it
// steps down (8, 4, 2, none) rather than leaving the game without a picture.
bool createTargets() {
    int s = g_samples;
    for (;;) {
        if (createTargetsAt(g_renW, g_renH, s)) { g_samples = s; return true; }
        const int next = s >= 8 ? 4 : (s >= 4 ? 2 : (s >= 2 ? 0 : -1));
        if (next < 0) return false;
        log::warn("{}x multisampling failed at {}x{}; trying {}", s, g_renW, g_renH, next);
        s = next;
    }
}

// Brings the scene targets in line with the native size and the video settings: only rebuilt when the size or
// the sample count really changed.
bool syncTargets() {
    const int  samples = clampMsaa(g_video.msaa, g_caps.maxSamples);
    const Size rs      = renderSize(g_fbW, g_fbH, g_video.renderScale);
    if (g_msaaFbo && rs.w == g_renW && rs.h == g_renH && samples == g_samples) return true;
    g_renW    = rs.w;
    g_renH    = rs.h;
    g_samples = samples;
    return createTargets();
}

void destroyShadowMap() {
    if (g_shadowFbo) glDeleteFramebuffers(1, &g_shadowFbo);
    if (g_shadowTex) glDeleteTextures(1, &g_shadowTex);
    g_shadowFbo = g_shadowTex = 0;
}

// size 0 = shadows off: a 1x1 map holding the far depth, so every surface passes the shadow test and is lit.
bool createShadowMap(int size) {
    destroyShadowMap();
    const int side = size > 0 ? size : 1;
    g_shadowSize   = size;
    glCreateTextures(GL_TEXTURE_2D, 1, &g_shadowTex);
    glTextureStorage2D(g_shadowTex, 1, GL_DEPTH_COMPONENT32F, side, side);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTextureParameterfv(g_shadowTex, GL_TEXTURE_BORDER_COLOR, border);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTextureParameteri(g_shadowTex, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    glCreateFramebuffers(1, &g_shadowFbo);
    glNamedFramebufferTexture(g_shadowFbo, GL_DEPTH_ATTACHMENT, g_shadowTex, 0);
    glNamedFramebufferDrawBuffer(g_shadowFbo, GL_NONE);
    glNamedFramebufferReadBuffer(g_shadowFbo, GL_NONE);
    if (glCheckNamedFramebufferStatus(g_shadowFbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        log::error("Shadow framebuffer incomplete");
        return false;
    }
    if (size == 0) {
        const float one = 1.0f;
        glClearNamedFramebufferfv(g_shadowFbo, GL_DEPTH, 0, &one);
    }
    return true;
}

// ---- static level mesh --------------------------------------------------------

GLuint  g_vao = 0, g_vbo = 0, g_ebo = 0;
GLsizei g_indexCount = 0;

void destroyLevel() {
    if (g_ebo) glDeleteBuffers(1, &g_ebo);
    if (g_vbo) glDeleteBuffers(1, &g_vbo);
    if (g_vao) glDeleteVertexArrays(1, &g_vao);
    g_ebo = g_vbo = g_vao = 0;
    g_indexCount = 0;
}

// ---- dynamic boxes ------------------------------------------------------------

constexpr std::size_t kMaxBoxes = 8192;

GLuint g_dynVao = 0, g_dynVbo = 0, g_dynEbo = 0;
std::vector<SceneVertex> g_dynVerts;

struct BoxBatch {
    std::size_t total   = 0;
    std::size_t casters = 0;  // first `casters` boxes cast sun shadows
};

bool createDynamic() {
    std::vector<GLuint> idx;
    idx.reserve(kMaxBoxes * 36);
    for (std::size_t b = 0; b < kMaxBoxes; ++b)
        for (GLuint f = 0; f < 6; ++f) {
            const GLuint base = static_cast<GLuint>(b * 24) + f * 4;
            for (GLuint k : {0u, 1u, 2u, 2u, 3u, 0u}) idx.push_back(base + k);
        }

    glGenVertexArrays(1, &g_dynVao);
    glGenBuffers(1, &g_dynVbo);
    glGenBuffers(1, &g_dynEbo);
    glBindVertexArray(g_dynVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_dynVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(kMaxBoxes * 24 * sizeof(SceneVertex)),
                 nullptr, GL_STREAM_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_dynEbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(GLuint)),
                 idx.data(), GL_STATIC_DRAW);
    setSceneVertexFormat();
    glBindVertexArray(0);
    g_dynVerts.reserve(kMaxBoxes * 24);
    return true;
}

void appendBox(const DrawBox& b) {
    const Material  mat = b.emissive ? Material::Emissive : b.material;
    const float     m   = materialId(mat);
    const glm::vec3 h   = b.half;
    const float     he[3] = {h.x, h.y, h.z};

    for (int a = 0; a < 3; ++a) {
        const int u = (a + 1) % 3, v = (a + 2) % 3;
        for (const float s : {-1.0f, 1.0f}) {
            const glm::vec3 n      = b.axes[a] * s;
            const glm::vec3 centre = b.center + n * he[a];
            const glm::vec3 du     = b.axes[u] * he[u];
            const glm::vec3 dv     = b.axes[v] * he[v];
            // The same corners in the box's own frame, for patterns that must not slide as it moves.
            const auto local = [&](float su, float sv) {
                glm::vec3 l(0.0f);
                l[a] = s * he[a];
                l[u] = su * he[u];
                l[v] = sv * he[v];
                return glm::vec4(l, 1.0f);
            };
            g_dynVerts.push_back({centre - du - dv, n, b.color, m, local(-1.0f, -1.0f)});
            g_dynVerts.push_back({centre + du - dv, n, b.color, m, local(1.0f, -1.0f)});
            g_dynVerts.push_back({centre + du + dv, n, b.color, m, local(1.0f, 1.0f)});
            g_dynVerts.push_back({centre - du + dv, n, b.color, m, local(-1.0f, 1.0f)});
        }
    }
}

bool castsShadow(const DrawBox& b) {
    return !b.emissive && b.material != Material::Emissive &&
           std::max({b.half.x, b.half.y, b.half.z}) >= 0.05f;
}

// Uploads boxes, shadow casters first. Returns counts.
BoxBatch uploadBoxes(std::span<const DrawBox> boxes) {
    BoxBatch batch;
    const std::size_t count = std::min(boxes.size(), kMaxBoxes);
    if (count == 0) return batch;

    g_dynVerts.clear();
    for (std::size_t i = 0; i < count; ++i)
        if (castsShadow(boxes[i])) appendBox(boxes[i]);
    batch.casters = g_dynVerts.size() / 24;
    for (std::size_t i = 0; i < count; ++i)
        if (!castsShadow(boxes[i])) appendBox(boxes[i]);
    batch.total = count;

    glBindBuffer(GL_ARRAY_BUFFER, g_dynVbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    static_cast<GLsizeiptr>(g_dynVerts.size() * sizeof(SceneVertex)),
                    g_dynVerts.data());
    return batch;
}

void drawBoxRange(std::size_t boxCount) {
    if (boxCount == 0) return;
    glBindVertexArray(g_dynVao);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(boxCount * 36), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

// ---- props --------------------------------------------------------------------

struct Prop {
    int       mesh;
    glm::mat4 model;
    glm::vec3 color;
    Material  material;
};

std::vector<gfx::GpuMesh> g_meshes;
std::vector<Prop>         g_props;

// ---- loaded models (glTF) -----------------------------------------------------

// Texture units for a model's maps (5 = shadow map, 6/7/8 = material arrays).
constexpr int kUnitModelAlbedo = 9, kUnitModelNormal = 10, kUnitModelOrm = 11, kUnitModelGlow = 12;

struct ModelPart {
    gfx::GpuMesh mesh;
    GLuint       albedo = 0, normal = 0, orm = 0, glow = 0;   // owned by g_modelTextures (or the fallbacks), not by the part
    glm::vec3    color{1.0f};
    float        rough = 1.0f, metal = 1.0f;
    glm::vec3    emissive{0.0f};
};
struct Model {
    std::vector<ModelPart> parts;
    glm::vec3              size{0.0f};
};
struct ModelInstance {
    int       model;
    glm::mat4 xf;
    float     snow;
};

std::vector<Model>                  g_models;
std::map<std::string, int>          g_modelIndex;     // name -> index in g_models, or -1 if loading it failed (so it is tried once)
std::map<std::string, GLuint>       g_modelTextures;  // "path#s" (sRGB) / "path#l" (linear) -> texture
std::vector<ModelInstance>          g_modelInstances;
GLuint g_texWhite = 0, g_texFlatNormal = 0, g_texOrmDefault = 0, g_texBlack = 0;   // stand-ins for a map the model does not have

GLuint solidTexture(unsigned char r, unsigned char g, unsigned char b, bool srgb) {
    GLuint tex = 0;
    const unsigned char px[4] = {r, g, b, 255};
    glCreateTextures(GL_TEXTURE_2D, 1, &tex);
    glTextureStorage2D(tex, 1, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, 1, 1);
    glTextureSubImage2D(tex, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return tex;
}

void ensureModelFallbacks() {
    if (g_texWhite) return;
    g_texWhite      = solidTexture(255, 255, 255, true);
    g_texFlatNormal = solidTexture(128, 128, 255, false);
    g_texOrmDefault = solidTexture(255, 255, 0, false);   // occlusion 1, roughness 1, metal 0
    g_texBlack      = solidTexture(0, 0, 0, true);
}

// A model's image, mip-mapped, repeating, anisotropic. 0 if the file cannot be read.
GLuint modelTexture(const std::string& path, bool srgb) {
    const std::string key = path + (srgb ? "#s" : "#l");
    if (const auto it = g_modelTextures.find(key); it != g_modelTextures.end()) return it->second;
    constexpr int kMaxSide = 8192;
    int w = 0, h = 0, n = 0;
    GLuint tex = 0;
    if (stbi_info(path.c_str(), &w, &h, &n) && w > 0 && h > 0 && w <= kMaxSide && h <= kMaxSide) {
        if (stbi_uc* px = stbi_load(path.c_str(), &w, &h, &n, 4)) {
            int levels = 1;
            for (int m = std::max(w, h); m > 1; m >>= 1) ++levels;
            glCreateTextures(GL_TEXTURE_2D, 1, &tex);
            glTextureStorage2D(tex, levels, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h);
            glTextureSubImage2D(tex, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glGenerateTextureMipmap(tex);
            glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTextureParameterf(tex, GL_TEXTURE_MAX_ANISOTROPY, g_aniso >= 2 ? static_cast<float>(g_aniso) : 1.0f);
            stbi_image_free(px);
        }
    }
    g_modelTextures[key] = tex;
    return tex;
}

// Models farther than this from the eye are not drawn (nor are they in the shadow pass beyond the sun box): a few
// hundred thousand triangles apiece add up across a whole level, and the far ones are fog by then.
constexpr float kModelDrawDistance = 260.0f;
bool modelNear(const ModelInstance& mi, const glm::vec3& eye, float maxDistance) {
    const glm::vec3 c(mi.xf[3]);
    const glm::vec3 size = g_models[static_cast<std::size_t>(mi.model)].size;
    const float reach = glm::length(size * glm::vec3(glm::length(glm::vec3(mi.xf[0])), glm::length(glm::vec3(mi.xf[1])),
                                                       glm::length(glm::vec3(mi.xf[2])))) * 0.5f;
    return glm::distance(c, eye) - reach <= maxDistance;
}

void destroyModels() {
    g_modelInstances.clear();
    g_models.clear();   // GpuMesh destructors release the GL buffers
    g_modelIndex.clear();
    for (auto& [key, tex] : g_modelTextures) if (tex) glDeleteTextures(1, &tex);
    g_modelTextures.clear();
    for (GLuint* t : {&g_texWhite, &g_texFlatNormal, &g_texOrmDefault, &g_texBlack}) {
        if (*t) glDeleteTextures(1, t);
        *t = 0;
    }
}

// ---- overlay ------------------------------------------------------------------

struct OverlayVertex {
    glm::vec2 pos;
    glm::vec4 col;
};

constexpr std::size_t kMaxOverlayRects = 16384;

GLuint g_ovVao = 0, g_ovVbo = 0;
std::vector<OverlayVertex> g_ovVerts;

bool createOverlay() {
    glGenVertexArrays(1, &g_ovVao);
    glGenBuffers(1, &g_ovVbo);
    glBindVertexArray(g_ovVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_ovVbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(kMaxOverlayRects * 6 * sizeof(OverlayVertex)),
                 nullptr, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(OverlayVertex),
                          reinterpret_cast<void*>(offsetof(OverlayVertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(OverlayVertex),
                          reinterpret_cast<void*>(offsetof(OverlayVertex, col)));
    glBindVertexArray(0);
    g_ovVerts.reserve(kMaxOverlayRects * 6);
    return true;
}

void destroyScene() {
    destroyLevel();
    destroyTargets();
    g_meshes.clear();  // GpuMesh destructors release GL objects
    g_props.clear();
    destroyModels();
    if (g_dynEbo) glDeleteBuffers(1, &g_dynEbo);
    if (g_dynVbo) glDeleteBuffers(1, &g_dynVbo);
    if (g_dynVao) glDeleteVertexArrays(1, &g_dynVao);
    if (g_ovVbo)  glDeleteBuffers(1, &g_ovVbo);
    if (g_ovVao)  glDeleteVertexArrays(1, &g_ovVao);
    if (g_shadowFbo) glDeleteFramebuffers(1, &g_shadowFbo);
    if (g_shadowTex) glDeleteTextures(1, &g_shadowTex);
    if (g_emptyVao)  glDeleteVertexArrays(1, &g_emptyVao);
    g_dynEbo = g_dynVbo = g_dynVao = g_ovVbo = g_ovVao = 0;
    g_shadowFbo = g_shadowTex = g_emptyVao = 0;
    g_scene.release(); g_meshShader.release(); g_shadow.release();
    g_sky.release(); g_post.release(); g_overlay.release(); g_menuBg.release();
    g_materialTextures.release();
    if (g_menuBgTex) glDeleteTextures(1, &g_menuBgTex);
    g_menuBgTex = 0;
    if (g_briefTex) glDeleteTextures(1, &g_briefTex);
    g_briefTex = 0;
    g_briefPath.clear();
}

// ---- GLFW callbacks -----------------------------------------------------------

void onGlfwError(int code, const char* desc) {
    log::error("GLFW {}: {}", code, desc);
}

void onFramebufferResize(GLFWwindow*, int w, int h) {
    if (w <= 0 || h <= 0) return;
    glViewport(0, 0, w, h);
    g_aspect = static_cast<float>(w) / static_cast<float>(h);
    g_fbW = w;
    g_fbH = h;
    if (g_msaaFbo) syncTargets();   // the scene's size follows the window (times the render scale)
}

// ---- frame helpers ------------------------------------------------------------

void drawLevel() {
    if (!g_vao) return;
    glBindVertexArray(g_vao);
    glDrawElements(GL_TRIANGLES, g_indexCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

void shadowPass(const glm::mat4& lightVP, const BoxBatch& batch, const glm::vec3& eye, float shadowReach) {
    glBindFramebuffer(GL_FRAMEBUFFER, g_shadowFbo);
    glViewport(0, 0, g_shadowSize, g_shadowSize);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.0f);

    g_shadow.use();
    g_shadow.set("uLightViewProj", lightVP);
    g_shadow.set("uModel", glm::mat4(1.0f));
    drawLevel();
    drawBoxRange(batch.casters);

    for (const Prop& p : g_props) {
        g_shadow.set("uModel", p.model);
        g_meshes[static_cast<std::size_t>(p.mesh)].draw();
    }
    for (const ModelInstance& mi : g_modelInstances) {
        if (!modelNear(mi, eye, shadowReach)) continue;
        g_shadow.set("uModel", mi.xf);
        for (const ModelPart& part : g_models[static_cast<std::size_t>(mi.model)].parts) part.mesh.draw();
    }
    g_shadow.set("uModel", glm::mat4(1.0f));

    glDisable(GL_POLYGON_OFFSET_FILL);
}

void setLighting(const gfx::Shader& sh, const glm::vec3& eye, const SunShadow& sun, const Environment& env,
                 std::span<const PointLight> lights, float time, const ClearedGates& gates) {
    sh.set("uEye", eye);
    sh.set("uTime", time);
    sh.set("uSnow", env.snow);
    sh.set("uAlbedoArr", kUnitAlbedo);
    sh.set("uNormalArr", kUnitNormal);
    sh.set("uMaskArr", kUnitMask);
    sh.set("uSunDir", kSunDir);
    sh.set("uSunColor", kSunColor);
    sh.set("uHaze", env.haze);
    {   // Finished mission gates (0 by default: nothing is tinted, and the shader's loop does not run).
        const int n = std::clamp(gates.count, 0, kMaxClearedGates);
        sh.set("uClearedCount", n);
        if (n > 0) {
            sh.setArray("uClearedMin", std::span<const glm::vec3>(gates.min, static_cast<std::size_t>(n)));
            sh.setArray("uClearedMax", std::span<const glm::vec3>(gates.max, static_cast<std::size_t>(n)));
        }
    }
    sh.set("uSkyHorizon", glm::vec3(env.fog.r, env.fog.g, env.fog.b));
    sh.set("uSkyZenith", glm::vec3(env.zenith().r, env.zenith().g, env.zenith().b));
    sh.set("uLightViewProj", sun.viewProj);
    sh.set("uShadowMap", 5);
    sh.set("uShadowTexel", sun.texel);
    sh.set("uShadowBias", sun.bias);

    glm::vec4 posR[kMaxLights]{};
    glm::vec3 col[kMaxLights]{};
    const int n = static_cast<int>(std::min<std::size_t>(lights.size(), kMaxLights));
    for (int i = 0; i < n; ++i) {
        posR[i] = glm::vec4(lights[static_cast<std::size_t>(i)].position,
                            lights[static_cast<std::size_t>(i)].radius);
        col[i]  = lights[static_cast<std::size_t>(i)].color;
    }
    sh.set("uLightCount", n);
    sh.setArray("uLightPosR", std::span<const glm::vec4>(posR, kMaxLights));
    sh.setArray("uLightCol", std::span<const glm::vec3>(col, kMaxLights));
}

} // namespace

GLFWwindow* window() { return g_window; }

void setInitialVideo(const VideoSettings& v) { g_initialVideo = clamped(v); }

namespace {

// Where the primary monitor is and what it offers.
void queryMonitor() {
    g_caps.modes.clear();
    g_caps.monitorW = g_caps.monitorH = 0;
    GLFWmonitor* mon = glfwGetPrimaryMonitor();
    if (!mon) return;
    if (const GLFWvidmode* cur = glfwGetVideoMode(mon)) { g_caps.monitorW = cur->width; g_caps.monitorH = cur->height; }
    int count = 0;
    if (const GLFWvidmode* modes = glfwGetVideoModes(mon, &count))
        for (int i = 0; i < count; ++i) g_caps.modes.push_back({modes[i].width, modes[i].height, modes[i].refreshRate});
}

// Puts the existing window in the mode `v` asks for. Falls back to a plain window where there is no monitor.
void applyWindowMode(const VideoSettings& v) {
    GLFWmonitor* mon = glfwGetPrimaryMonitor();
    const GLFWvidmode* cur = mon ? glfwGetVideoMode(mon) : nullptr;
    int mx = 0, my = 0;
    if (mon) glfwGetMonitorPos(mon, &mx, &my);

    if (v.displayMode == DisplayMode::Fullscreen && mon && cur) {
        const int hz = bestRefreshRate(g_caps.modes, v.width, v.height);
        glfwSetWindowMonitor(g_window, mon, 0, 0, v.width, v.height, hz > 0 ? hz : GLFW_DONT_CARE);
    } else if (v.displayMode == DisplayMode::Borderless && mon && cur) {
        glfwSetWindowMonitor(g_window, nullptr, mx, my, cur->width, cur->height, GLFW_DONT_CARE);
        glfwSetWindowAttrib(g_window, GLFW_DECORATED, GLFW_FALSE);
        glfwSetWindowAttrib(g_window, GLFW_RESIZABLE, GLFW_FALSE);
        glfwSetWindowPos(g_window, mx, my);
        glfwSetWindowSize(g_window, cur->width, cur->height);
    } else {
        int wx = mx + 80, wy = my + 80;
        if (mon) {
            int ax = 0, ay = 0, aw = 0, ah = 0;
            glfwGetMonitorWorkarea(mon, &ax, &ay, &aw, &ah);
            wx = ax + std::max(0, (aw - v.width) / 2);
            wy = ay + std::max(0, (ah - v.height) / 2);
        }
        glfwSetWindowMonitor(g_window, nullptr, wx, wy, v.width, v.height, GLFW_DONT_CARE);
        glfwSetWindowAttrib(g_window, GLFW_DECORATED, GLFW_TRUE);
        glfwSetWindowAttrib(g_window, GLFW_RESIZABLE, GLFW_FALSE);
    }
    int fw = 0, fh = 0;
    glfwGetFramebufferSize(g_window, &fw, &fh);
    onFramebufferResize(g_window, fw, fh);   // the callback may not have run yet; this is idempotent
}

} // namespace

bool init() {
    glfwSetErrorCallback(onGlfwError);
    if (glfwInit() != GLFW_TRUE) {
        log::error("Failed to initialise GLFW");
        return false;
    }
    g_glfwReady = true;
    queryMonitor();
    g_video = g_initialVideo;

    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, kGlMajor);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, kGlMinor);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#ifndef NDEBUG
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    // The window itself is not multisampled: the scene renders into an MSAA
    // HDR target and the post pass writes the resolved result.

    // The window the settings ask for: exclusive fullscreen, a borderless window over the whole monitor, or a
    // decorated window of the chosen size.
    GLFWmonitor* mon = glfwGetPrimaryMonitor();
    int w = g_video.width, h = g_video.height, px = 0, py = 0;
    bool placed = false;
    GLFWmonitor* fullscreenOn = nullptr;
    glfwWindowHint(GLFW_DECORATED, GLFW_TRUE);
    if (mon && g_caps.monitorW > 0) {
        int mx = 0, my = 0;
        glfwGetMonitorPos(mon, &mx, &my);
        if (g_video.displayMode == DisplayMode::Fullscreen) {
            fullscreenOn = mon;
            if (const int hz = bestRefreshRate(g_caps.modes, w, h); hz > 0) glfwWindowHint(GLFW_REFRESH_RATE, hz);
        } else if (g_video.displayMode == DisplayMode::Borderless) {
            glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
            w = g_caps.monitorW; h = g_caps.monitorH; px = mx; py = my; placed = true;
        } else {
            int ax = 0, ay = 0, aw = 0, ah = 0;
            glfwGetMonitorWorkarea(mon, &ax, &ay, &aw, &ah);
            px = ax + std::max(0, (aw - w) / 2); py = ay + std::max(0, (ah - h) / 2); placed = true;
        }
    } else if (g_video.displayMode == DisplayMode::Borderless) {
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);   // no monitor to size to: an undecorated window of the chosen size
    }

    g_window = glfwCreateWindow(w, h, kTitle, fullscreenOn, nullptr);
    if (!g_window) {
        log::error("Failed to create window (OpenGL {}.{} core required)", kGlMajor, kGlMinor);
        return false;
    }
    if (placed) glfwSetWindowPos(g_window, px, py);

    glfwMakeContextCurrent(g_window);
    if (!gladLoadGL(glfwGetProcAddress)) {
        log::error("Failed to load OpenGL function pointers");
        return false;
    }

    GLint major = 0, minor = 0, profile = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
    if (major < kGlMajor || (major == kGlMajor && minor < kGlMinor) ||
        !(profile & GL_CONTEXT_CORE_PROFILE_BIT)) {
        log::error("Need OpenGL {}.{} core, got {}.{}", kGlMajor, kGlMinor, major, minor);
        return false;
    }
    log::info("GL {} | {}",
              reinterpret_cast<const char*>(glGetString(GL_VERSION)),
              reinterpret_cast<const char*>(glGetString(GL_RENDERER)));

    GLint maxSamples = 0, maxTex = 0;
    GLfloat maxAniso = 0.0f;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAniso);
    g_caps.maxSamples = maxSamples;
    g_caps.maxTextureSize = maxTex;
    g_caps.maxAnisotropy = maxAniso;
    log::info("Limits: {}x MSAA, {} px textures, {}x anisotropy | monitor {}x{}, {} video modes", maxSamples, maxTex,
              maxAniso, g_caps.monitorW, g_caps.monitorH, g_caps.modes.size());

    glfwSwapInterval(g_video.vsync ? 1 : 0);
    glfwSetFramebufferSizeCallback(g_window, onFramebufferResize);

    int fbw = 0, fbh = 0;
    glfwGetFramebufferSize(g_window, &fbw, &fbh);
    g_fbW = fbw > 0 ? fbw : kWidth;
    g_fbH = fbh > 0 ? fbh : kHeight;
    glViewport(0, 0, g_fbW, g_fbH);
    g_aspect = static_cast<float>(g_fbW) / static_cast<float>(g_fbH);

    const Size rs = renderSize(g_fbW, g_fbH, g_video.renderScale);
    g_renW    = rs.w;
    g_renH    = rs.h;
    g_samples = clampMsaa(g_video.msaa, g_caps.maxSamples);

    glGenVertexArrays(1, &g_emptyVao);
    const bool ok = loadShaders() && createTargets() &&
                    createShadowMap(shadowMapSize(g_video.shadows, g_caps.maxTextureSize)) &&
                    createDynamic() && createOverlay() && g_materialTextures.create();
    if (ok) {
        g_aniso = clampAnisotropy(g_video.anisotropy, g_caps.maxAnisotropy);
        g_materialTextures.setAnisotropy(g_aniso >= 2 ? static_cast<float>(g_aniso) : 1.0f);
    }
    return ok;
}

void shutdown() {
    if (g_window) {
        destroyScene(); // needs the context alive
        glfwDestroyWindow(g_window);
        g_window = nullptr;
    }
    if (g_glfwReady) {
        glfwTerminate();
        g_glfwReady = false;
    }
}

void  pollEvents()   { glfwPollEvents(); }
bool  shouldClose()  { return glfwWindowShouldClose(g_window) == GLFW_TRUE; }
void  requestClose() { glfwSetWindowShouldClose(g_window, GLFW_TRUE); }
bool  focused()      { return g_window && glfwGetWindowAttrib(g_window, GLFW_FOCUSED) == GLFW_TRUE; }
float aspect()       { return g_aspect; }
const Capabilities& capabilities() { return g_caps; }

void applyVideo(const VideoSettings& request) {
    const VideoSettings v = clamped(request);
    const VideoSettings old = g_video;
    g_video = v;
    if (!g_window) return;

    if (displayChanged(old, v)) applyWindowMode(v);
    if (v.vsync != old.vsync || displayChanged(old, v)) glfwSwapInterval(v.vsync ? 1 : 0);

    if (!syncTargets()) log::error("Could not build the render targets at {}x{}", g_renW, g_renH);

    const int shadow = shadowMapSize(v.shadows, g_caps.maxTextureSize);
    if (shadow != g_shadowSize && !createShadowMap(shadow)) log::error("Could not build a {} px shadow map", shadow);

    const int aniso = clampAnisotropy(v.anisotropy, g_caps.maxAnisotropy);
    if (aniso != g_aniso) {
        g_aniso = aniso;
        g_materialTextures.setAnisotropy(aniso >= 2 ? static_cast<float>(aniso) : 1.0f);
        for (const auto& [key, tex] : g_modelTextures)
            if (tex) glTextureParameterf(tex, GL_TEXTURE_MAX_ANISOTROPY, aniso >= 2 ? static_cast<float>(aniso) : 1.0f);
    }
}

VideoInUse videoInUse() {
    VideoInUse u;
    u.msaa = g_samples;
    u.shadowMapSize = g_shadowSize;
    u.anisotropy = g_aniso < 0 ? 0 : g_aniso;
    u.renderSize = {g_renW, g_renH};
    u.windowSize = {g_fbW, g_fbH};
    return u;
}

Environment effectiveEnvironment(const Environment& level) { return applyViewDistance(level, g_video.viewDistance); }

void reloadShaders() {
    bool ok = true;
    ok &= g_scene.reload();
    ok &= g_meshShader.reload();
    ok &= g_shadow.reload();
    ok &= g_sky.reload();
    ok &= g_post.reload();
    ok &= g_overlay.reload();
    ok &= g_menuBg.reload();
    if (ok) log::info("Shaders reloaded");
    else    log::warn("Shader reload had errors; failed programs kept their old version");
}

bool uploadWorld(const World& world) {
    destroyLevel();

    // Corner i of a block: x/y/z selector bits. Top corners (y+) take the
    // block's sloped height, so ramps are boxes with a tilted top.
    constexpr bool xp[8] = {0, 1, 1, 0, 0, 1, 1, 0};
    constexpr bool yp[8] = {0, 0, 1, 1, 0, 0, 1, 1};
    constexpr bool zp[8] = {0, 0, 0, 0, 1, 1, 1, 1};
    constexpr int  faces[6][4] = {
        {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 4, 7, 3},
        {1, 5, 6, 2}, {3, 2, 6, 7}, {0, 1, 5, 4},
    };

    std::vector<SceneVertex> verts;
    std::vector<GLuint>      idx;
    verts.reserve(world.blocks().size() * 24);
    idx.reserve(world.blocks().size() * 36);

    for (const Block& b : world.blocks()) {
        if (!b.visible) continue;
        glm::vec3 corner[8];
        glm::vec3 centre(0.0f);
        for (int i = 0; i < 8; ++i) {
            const float x   = xp[i] ? b.max.x : b.min.x;
            const float z   = zp[i] ? b.max.y : b.min.y;
            const bool  hi  = b.axis == 0 ? xp[i] : zp[i];
            const float top = hi ? b.h1 : b.h0;
            corner[i] = {x, yp[i] ? top : b.base, z};
            centre += corner[i] * 0.125f;
        }

        const float m = materialId(b.material);
        for (const auto& f : faces) {
            // Newell's method: robust for the planar, possibly skewed quads.
            glm::vec3 n(0.0f), fc(0.0f);
            for (int k = 0; k < 4; ++k) {
                const glm::vec3& a = corner[f[k]];
                const glm::vec3& c = corner[f[(k + 1) % 4]];
                n.x += (a.y - c.y) * (a.z + c.z);
                n.y += (a.z - c.z) * (a.x + c.x);
                n.z += (a.x - c.x) * (a.y + c.y);
                fc += a * 0.25f;
            }
            const float len = glm::length(n);
            n = len > 1e-6f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
            if (glm::dot(n, fc - centre) < 0.0f) n = -n;

            const GLuint base = static_cast<GLuint>(verts.size());
            for (int k = 0; k < 4; ++k) verts.push_back({corner[f[k]], n, b.color, m, glm::vec4(corner[f[k]], 0.0f)});
            for (GLuint k : {0u, 1u, 2u, 2u, 3u, 0u}) idx.push_back(base + k);
        }
    }

    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    glGenBuffers(1, &g_ebo);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(SceneVertex)),
                 verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(GLuint)),
                 idx.data(), GL_STATIC_DRAW);
    setSceneVertexFormat();
    glBindVertexArray(0);

    g_indexCount = static_cast<GLsizei>(idx.size());
    return true;
}

int loadMesh(const char* relativePath) {
    auto data = gfx::loadMeshCached(relativePath);
    if (!data) {
        log::error("loadMesh('{}'): {}", relativePath, data.error());
        return -1;
    }
    gfx::GpuMesh mesh;
    if (!mesh.upload(*data)) {
        log::error("loadMesh('{}'): empty mesh", relativePath);
        return -1;
    }
    log::info("Mesh {} ({} verts, {} tris)", relativePath, data->vertices.size(),
              data->indices.size() / 3);
    g_meshes.push_back(std::move(mesh));
    return static_cast<int>(g_meshes.size()) - 1;
}

void addProp(int meshId, const glm::mat4& model, const glm::vec3& color, Material material) {
    if (meshId < 0 || static_cast<std::size_t>(meshId) >= g_meshes.size()) return;
    g_props.push_back({meshId, model, color, material});
}

void clearProps() { g_props.clear(); }

int loadModel(const char* name) {
    const std::string id = name ? name : "";
    if (id.empty() || id.size() > 64 ||
        !std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; })) {
        log::error("loadModel: '{}' is not a model name (lower-case letters, digits and _)", id);
        return -1;
    }
    if (const auto it = g_modelIndex.find(id); it != g_modelIndex.end()) return it->second;
    g_modelIndex[id] = -1;   // a failure is remembered, so a level with 40 of a missing model logs once

    const std::string dir = std::string(CARNAGE_ASSET_DIR) + "/models/" + id;
    auto data = gfx::loadGltf(dir + "/" + id + ".gltf");
    if (!data) {
        log::error("loadModel('{}'): {}", id, data.error());
        return -1;
    }
    ensureModelFallbacks();
    Model model;
    model.size = data->boundsMax - data->boundsMin;
    for (const gfx::GltfPart& gp : data->parts) {
        ModelPart part;
        if (!part.mesh.upload(gp.mesh)) continue;
        const auto tex = [&](const std::string& uri, bool srgb, GLuint fallback) {
            if (uri.empty()) return fallback;
            const GLuint t = modelTexture(dir + "/" + uri, srgb);
            if (!t) log::warn("model '{}': cannot read texture {}", id, uri);
            return t ? t : fallback;
        };
        part.albedo   = tex(gp.baseColor, true, g_texWhite);
        part.normal   = tex(gp.normal, false, g_texFlatNormal);
        part.orm      = tex(gp.orm, false, g_texOrmDefault);
        part.glow     = tex(gp.emissive, true, g_texWhite);
        part.color    = glm::vec3(gp.baseFactor);
        part.rough    = gp.roughnessFactor;
        part.metal    = gp.metallicFactor;
        part.emissive = gp.emissive.empty() ? glm::vec3(0.0f) : gp.emissiveFactor;
        model.parts.push_back(std::move(part));
    }
    if (model.parts.empty()) {
        log::error("loadModel('{}'): nothing to draw", id);
        return -1;
    }
    log::info("Model {} ({} parts, {} tris, {:.2f} x {:.2f} x {:.2f} m{})", id, model.parts.size(), data->triangles(),
              model.size.x, model.size.y, model.size.z, data->skippedBlend ? ", glass left out" : "");
    g_models.push_back(std::move(model));
    g_modelIndex[id] = static_cast<int>(g_models.size()) - 1;
    return g_modelIndex[id];
}

glm::vec3 modelSize(int modelId) {
    if (modelId < 0 || static_cast<std::size_t>(modelId) >= g_models.size()) return glm::vec3(0.0f);
    return g_models[static_cast<std::size_t>(modelId)].size;
}

void addModel(int modelId, const glm::mat4& xf, float snow) {
    if (modelId < 0 || static_cast<std::size_t>(modelId) >= g_models.size()) return;
    g_modelInstances.push_back({modelId, xf, std::clamp(std::isfinite(snow) ? snow : 1.0f, 0.0f, 1.0f)});
}

void clearModels() { g_modelInstances.clear(); }

void renderScene(const SceneParams& p, std::span<const DrawBox> boxes,
                 std::span<const DrawBox> viewmodel) {
    const glm::mat4 invView = glm::inverse(p.view);
    const glm::vec3 eye     = glm::vec3(invView[3]);
    const glm::vec3 forward = -glm::vec3(invView[2]);
    const glm::mat4 viewProj = p.projection * p.view;
    const Environment env    = effectiveEnvironment(p.env);   // sanitised, and shortened by the view-distance setting
    // With shadows off the map is a 1x1 "always lit" texture; the bias and texel size still use a normal size.
    const SunShadow   sun    = computeSunShadow(eye, forward, kSunDir, env.shadowRadius, g_shadowSize > 0 ? g_shadowSize : kShadowMapSize);
    const glm::mat4   lightVP = sun.viewProj;

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);

    // 1. Sun shadow map (static level, props, non-emissive boxes). It uses the ordinary depth
    //    convention: its own orthographic matrix maps depth to -1..1 and the shader compares
    //    against 0..1 values with "less or equal".
    glClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    glDepthFunc(GL_LESS);
    glClearDepth(1.0);
    const BoxBatch batch = uploadBoxes(boxes);
    if (g_shadowSize > 0) shadowPass(lightVP, batch, eye, env.shadowRadius * 1.6f + 10.0f);

    // 2. HDR scene, with a reversed depth buffer: the camera projection (Camera::projection,
    //    perspectiveReverseZ) stores 1 at the near plane and 0 at the far plane, so the buffer is
    //    cleared to 0 and a fragment wins when its depth is GREATER. A 32-bit float depth buffer has
    //    most of its precision near 0, which is now the far end, where the open island needs it.
    glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    glDepthFunc(GL_GREATER);
    glClearDepth(0.0);
    glBindFramebuffer(GL_FRAMEBUFFER, g_msaaFbo);
    glViewport(0, 0, g_renW, g_renH);   // the scene is drawn at the render scale; the post pass brings it to the window
    glClear(GL_DEPTH_BUFFER_BIT);
    glBindTextureUnit(5, g_shadowTex);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    g_sky.use();
    g_sky.set("uInvViewProj", glm::inverse(viewProj));
    g_sky.set("uEye", eye);
    g_sky.set("uSunDir", kSunDir);
    g_sky.set("uSkyHorizon", glm::vec3(env.fog.r, env.fog.g, env.fog.b));
    g_sky.set("uSkyZenith", glm::vec3(env.zenith().r, env.zenith().g, env.zenith().b));
    glBindVertexArray(g_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);

    g_materialTextures.bind(kUnitAlbedo, kUnitNormal, kUnitMask);

    g_scene.use();
    setLighting(g_scene, eye, sun, env, p.lights, p.time, p.clearedGates);
    g_scene.set("uViewProj", viewProj);
    g_scene.set("uModel", glm::mat4(1.0f));
    drawLevel();
    drawBoxRange(batch.total);

    if (!g_props.empty()) {
        g_meshShader.use();
        setLighting(g_meshShader, eye, sun, env, p.lights, p.time, p.clearedGates);
        g_meshShader.set("uViewProj", viewProj);
        g_meshShader.set("uModelTex", 0);   // plain props use the material shader (the same program draws models below)
        for (const Prop& pr : g_props) {
            g_meshShader.set("uModel", pr.model);
            g_meshShader.set("uNormalMat", glm::mat3(glm::transpose(glm::inverse(pr.model))));
            g_meshShader.set("uColor", pr.color);
            g_meshShader.set("uMaterial", static_cast<int>(pr.material));
            g_meshes[static_cast<std::size_t>(pr.mesh)].draw();
        }
    }

    // Loaded models: the same program with the model branch on, each part with its own maps.
    if (!g_modelInstances.empty()) {
        g_meshShader.use();
        setLighting(g_meshShader, eye, sun, env, p.lights, p.time, p.clearedGates);
        g_meshShader.set("uViewProj", viewProj);
        g_meshShader.set("uModelTex", 1);
        g_meshShader.set("uModelAlbedo", kUnitModelAlbedo);
        g_meshShader.set("uModelNormal", kUnitModelNormal);
        g_meshShader.set("uModelOrm", kUnitModelOrm);
        g_meshShader.set("uModelGlow", kUnitModelGlow);
        g_meshShader.set("uMaterial", static_cast<int>(Material::MetalRusted));
        const float drawDistance = std::min(kModelDrawDistance, env.farPlane);
        for (const ModelInstance& mi : g_modelInstances) {
            if (!modelNear(mi, eye, drawDistance)) continue;
            g_meshShader.set("uModel", mi.xf);
            g_meshShader.set("uNormalMat", glm::mat3(glm::transpose(glm::inverse(mi.xf))));
            g_meshShader.set("uModelSnow", mi.snow);
            for (const ModelPart& part : g_models[static_cast<std::size_t>(mi.model)].parts) {
                g_meshShader.set("uColor", part.color);
                g_meshShader.set("uModelRough", part.rough);
                g_meshShader.set("uModelMetal", part.metal);
                g_meshShader.set("uModelEmissive", part.emissive);
                glBindTextureUnit(kUnitModelAlbedo, part.albedo);
                glBindTextureUnit(kUnitModelNormal, part.normal);
                glBindTextureUnit(kUnitModelOrm, part.orm);
                glBindTextureUnit(kUnitModelGlow, part.glow);
                part.mesh.draw();
            }
        }
        g_meshShader.set("uModelTex", 0);
    }

    // 3. Viewmodel: own projection, depth cleared so it never clips into
    //    walls, still lit in world space so it picks up the scene's light.
    if (!viewmodel.empty()) {
        const BoxBatch vm = uploadBoxes(viewmodel);
        glClear(GL_DEPTH_BUFFER_BIT);
        g_scene.use();
        g_scene.set("uViewProj", p.viewmodelProjection * p.view);
        g_scene.set("uModel", invView);
        g_scene.set("uSnow", 0.0f);  // no snow settles on the weapons in your hands
        drawBoxRange(vm.total);
        g_scene.set("uModel", glm::mat4(1.0f));
    }

    // 4. Resolve MSAA, then tonemap into the window's framebuffer.
    glBlitNamedFramebuffer(g_msaaFbo, g_resolveFbo, 0, 0, g_renW, g_renH, 0, 0, g_renW, g_renH,
                           GL_COLOR_BUFFER_BIT, GL_NEAREST);

    // Back to the ordinary depth convention for everything that follows (post, overlay, menus).
    glClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
    glDepthFunc(GL_LESS);
    glClearDepth(1.0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g_fbW, g_fbH);
    glDisable(GL_DEPTH_TEST);
    g_post.use();
    g_post.set("uHdr", 0);
    g_post.set("uTime", p.time);
    g_post.set("uAberration", (0.002f + 0.03f * p.shake) * g_video.aberration);
    g_post.set("uExposure", kExposure * g_video.brightness);
    g_post.set("uFlash", std::min(p.flash, p.flashCap));
    g_post.set("uSpeedLines", g_video.speedLines ? std::clamp(p.fx.speedLines, 0.0f, 1.0f) : 0.0f);
    g_post.set("uStrobe", p.speedLinesRoll ? 1.0f : 0.0f);
    g_post.set("uGrain", g_video.grain);
    g_post.set("uVignette", g_video.vignette);
    g_post.set("uCrimson", std::clamp(p.fx.crimson, 0.0f, 1.0f));
    glBindTextureUnit(0, g_resolveColor);
    glBindVertexArray(g_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

void drawOverlay(std::span<const OverlayRect> rects) {
    const std::size_t count = std::min(rects.size(), kMaxOverlayRects);
    if (count == 0) return;

    g_ovVerts.clear();
    for (std::size_t i = 0; i < count; ++i) {
        const OverlayRect& r = rects[i];
        const OverlayVertex a{{r.min.x, r.min.y}, r.color};
        const OverlayVertex b{{r.max.x, r.min.y}, r.color};
        const OverlayVertex c{{r.max.x, r.max.y}, r.color};
        const OverlayVertex d{{r.min.x, r.max.y}, r.color};
        g_ovVerts.insert(g_ovVerts.end(), {a, b, c, c, d, a});
    }

    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    g_overlay.use();
    glBindVertexArray(g_ovVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_ovVbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    static_cast<GLsizeiptr>(g_ovVerts.size() * sizeof(OverlayVertex)),
                    g_ovVerts.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(g_ovVerts.size()));
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

void drawMenuBackground(float timeSeconds) {
    if (!g_menuBgTried) loadMenuBackground();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g_fbW, g_fbH);
    glDisable(GL_DEPTH_TEST);
    g_menuBg.use();
    g_menuBg.set("uTex", 0);
    g_menuBg.set("uHasTex", g_menuBgTex ? 1 : 0);
    g_menuBg.set("uTime", timeSeconds);
    g_menuBg.set("uAspect", g_aspect);
    g_menuBg.set("uImgAspect", g_menuBgAspect);
    if (g_menuBgTex) glBindTextureUnit(0, g_menuBgTex);
    glBindVertexArray(g_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

bool setBriefingImage(const char* relativePath) {
    const std::string rel = relativePath ? relativePath : "";
    if (rel == g_briefPath) return g_briefTex != 0;  // already showing (or already known missing)
    if (g_briefTex) glDeleteTextures(1, &g_briefTex);
    g_briefTex = 0;
    g_briefPath = rel;
    if (rel.empty()) return false;
    g_briefTex = loadTextureFile(std::string(CARNAGE_ASSET_DIR) + "/" + rel, g_briefAspect);
    if (!g_briefTex) log::warn("Briefing image '{}' could not be loaded; using a plain background", rel);
    return g_briefTex != 0;
}

void clearBriefingImage() {
    if (g_briefTex) glDeleteTextures(1, &g_briefTex);
    g_briefTex = 0;
    g_briefPath.clear();
}

void drawBriefingBackdrop(float timeSeconds) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, g_fbW, g_fbH);
    if (!g_briefTex) {
        // No image: a plain near-black background.
        glClearColor(0.02f, 0.02f, 0.025f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    glDisable(GL_DEPTH_TEST);
    g_menuBg.use();
    g_menuBg.set("uTex", 0);
    g_menuBg.set("uHasTex", 1);
    g_menuBg.set("uTime", timeSeconds);
    g_menuBg.set("uAspect", g_aspect);
    g_menuBg.set("uImgAspect", g_briefAspect);
    glBindTextureUnit(0, g_briefTex);
    glBindVertexArray(g_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

void endFrame() { glfwSwapBuffers(g_window); }

} // namespace carnage::renderer
