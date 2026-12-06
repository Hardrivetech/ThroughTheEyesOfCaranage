#include "gfx/Gltf.hpp"
#include "gfx/Json.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

using namespace carnage;
using Catch::Approx;
namespace fs = std::filesystem;

// ---- JSON -----------------------------------------------------------------------------------------

TEST_CASE("JSON: values, nesting and lookups", "[json]") {
    const auto v = json::parse(R"({"a": 1.5, "b": [true, false, null, "x"], "c": {"d": -2e2}, "a": 9})");
    REQUIRE(v.has_value());
    CHECK(v->isObject());
    CHECK(v->numberOr("a", 0) == Approx(9.0));                // the last of a repeated key
    CHECK(v->get("b")->size() == 4);
    CHECK(v->get("b")->at(0)->boolean);
    CHECK(v->get("b")->at(3)->string == "x");
    CHECK(v->get("c")->numberOr("d", 0) == Approx(-200.0));
    CHECK(v->get("zzz") == nullptr);
    CHECK(v->get("b")->at(9) == nullptr);
    CHECK(v->numberOr("zzz", 7) == 7);
    CHECK(v->stringOr("a", "dflt") == "dflt");                // present but not a string
}

TEST_CASE("JSON: strings, escapes and unicode", "[json]") {
    const auto v = json::parse(R"(["a\nb\t\"q\"\\", "\u00e9", "\ud83d\ude00", "\/"])");
    REQUIRE(v.has_value());
    CHECK(v->at(0)->string == "a\nb\t\"q\"\\");
    CHECK(v->at(1)->string == "\xC3\xA9");
    CHECK(v->at(2)->string == "\xF0\x9F\x98\x80");
    CHECK(v->at(3)->string == "/");
}

TEST_CASE("JSON: bad input is an error, never a crash", "[json]") {
    for (const char* bad : {"", " ", "{", "[1,", "{\"a\"}", "{\"a\":}", "[1 2]", "tru", "nul", "\"abc", "\"\\x\"", "\"\\u12\"",
                            "\"\\ud800\"", "{1:2}", "[1,]x", "1 2", "-", "--1", "1e999", "[\"a\nb\"]", "{\"a\":1,}", "\x01"}) {
        INFO("input: " << bad);
        CHECK_FALSE(json::parse(bad).has_value());
    }
    CHECK_FALSE(json::parse(std::string(200, '[')).has_value());                                  // too deep
    CHECK(json::parse(std::string(40, '[') + std::string(40, ']')).has_value());
}

TEST_CASE("JSON: every truncation of a document is handled", "[json]") {
    const std::string doc = R"({"asset":{"version":"2.0"},"nodes":[{"mesh":0,"translation":[1,2,3]}],"s":"a\u00e9\n"})";
    int ok = 0;
    for (std::size_t n = 0; n <= doc.size(); ++n) ok += json::parse(std::string_view(doc).substr(0, n)).has_value();
    CHECK(ok == 1);   // only the complete document parses
}

// ---- glTF -----------------------------------------------------------------------------------------

namespace {

std::string f32s(std::initializer_list<float> v) {
    std::string s(v.size() * 4, '\0');
    std::size_t i = 0;
    for (const float f : v) { std::memcpy(&s[i], &f, 4); i += 4; }
    return s;
}
std::string u16s(std::initializer_list<std::uint16_t> v) {
    std::string s(v.size() * 2, '\0');
    std::size_t i = 0;
    for (const auto x : v) { std::memcpy(&s[i], &x, 2); i += 2; }
    return s;
}

// A unit quad in the XY plane (z = 0), two triangles, with normals +Z and UVs 0..1: 4 vertices, 6 indices.
//   buffer layout: positions (48 bytes), normals (48), uvs (32), indices (12)
std::string quadBuffer() {
    return f32s({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}) + f32s({0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}) +
           f32s({0, 0, 1, 0, 1, 1, 0, 1}) + u16s({0, 1, 2, 0, 2, 3});
}

std::string quadGltf(const std::string& nodes, const std::string& extra = "", const std::string& material = ",\"material\":0") {
    return R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)" + nodes +
           R"(,"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3)" + material + R"(}]}],)"
           R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":1},"baseColorFactor":[0.5,0.25,1,1],"metallicFactor":0.0},)"
           R"("normalTexture":{"index":2},"emissiveFactor":[1,0.5,0],"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":4}}}],)"
           R"("textures":[{"source":0},{"source":1},{"source":2}],"images":[{"uri":"textures/c.jpg"},{"uri":"textures/o.jpg"},{"uri":"textures/n.jpg"}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},)"
           R"({"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},{"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"}],)"
           R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},)"
           R"({"buffer":0,"byteOffset":96,"byteLength":32},{"buffer":0,"byteOffset":128,"byteLength":12}],)"
           R"("buffers":[{"uri":"q.bin","byteLength":140}])" + extra + "}";
}

const gfx::GltfReader quadReader = [](std::string_view uri) -> std::optional<std::string> {
    if (uri == "q.bin") return quadBuffer();
    return std::nullopt;
};

} // namespace

TEST_CASE("glTF: a quad loads with its material, textures and factors", "[gltf]") {
    const auto m = gfx::parseGltf(quadGltf(R"("nodes":[{"mesh":0}])"), quadReader);
    REQUIRE(m.has_value());
    REQUIRE(m->parts.size() == 1);
    const gfx::GltfPart& p = m->parts[0];
    CHECK(p.mesh.vertices.size() == 4);
    CHECK(p.mesh.indices.size() == 6);
    CHECK(p.baseColor == "textures/c.jpg");
    CHECK(p.orm == "textures/o.jpg");
    CHECK(p.normal == "textures/n.jpg");
    CHECK(p.baseFactor.g == Approx(0.25f));
    CHECK(p.metallicFactor == Approx(0.0f));
    CHECK(p.emissiveFactor.r == Approx(4.0f));       // 1 x emissive strength 4
    CHECK(p.emissiveFactor.g == Approx(2.0f));
    CHECK(p.mesh.vertices[2].pos.x == Approx(0.5f));      // re-origined: the quad's bottom centre is (0,0,0)
    CHECK(p.mesh.vertices[2].pos.y == Approx(1.0f));
    CHECK(p.mesh.vertices[2].uv.x == Approx(1.0f));
    CHECK(p.mesh.vertices[2].normal.z == Approx(1.0f));
    CHECK(m->boundsMin == glm::vec3(-0.5f, 0.0f, 0.0f));
    CHECK(m->boundsMax == glm::vec3(0.5f, 1.0f, 0.0f));
    CHECK(m->triangles() == 2);
}

TEST_CASE("glTF: node transforms (parent and child) are baked into the vertices", "[gltf]") {
    // The quad's node is a child of a node that moves it up 10 and scales it 2x; it also turns 90 degrees about Y.
    const std::string nodes =
        R"("nodes":[{"children":[1],"translation":[0,10,0],"scale":[2,2,2]},{"mesh":0,"rotation":[0,0.70710678,0,0.70710678]}])";
    const auto m = gfx::parseGltf(quadGltf(nodes), quadReader);
    REQUIRE(m.has_value());
    const auto& v = m->parts[0].mesh.vertices;
    // vertex (1,0,0): rotate 90 deg about +Y -> (0,0,-1); scale 2 -> (0,0,-2); move up -> (0,10,-2).
    // The model is then re-origined (bottom centre to 0,0,0): the box spans y 10..12 and z -2..0, so that is -10 and +1.
    CHECK(v[1].pos.x == Approx(0.0f).margin(1e-5f));
    CHECK(v[1].pos.y == Approx(0.0f).margin(1e-5f));
    CHECK(v[1].pos.z == Approx(-1.0f));
    CHECK(m->boundsMax.y == Approx(2.0f));                 // the 2x scale: the quad is 2 m tall
    // the +Z normal turns to +X, and stays unit length under the 2x scale
    CHECK(v[0].normal.x == Approx(1.0f));
    CHECK(glm::length(v[0].normal) == Approx(1.0f));
}

TEST_CASE("glTF: a mirrored node keeps the triangles facing outwards", "[gltf]") {
    const auto flat = gfx::parseGltf(quadGltf(R"("nodes":[{"mesh":0}])"), quadReader);
    const auto mirror = gfx::parseGltf(quadGltf(R"("nodes":[{"mesh":0,"scale":[-1,1,1]}])"), quadReader);
    REQUIRE(flat.has_value());
    REQUIRE(mirror.has_value());
    const auto faceZ = [](const gfx::MeshData& md) {
        const auto& a = md.vertices[md.indices[0]].pos;
        const auto& b = md.vertices[md.indices[1]].pos;
        const auto& c = md.vertices[md.indices[2]].pos;
        return glm::cross(b - a, c - a).z;
    };
    CHECK(faceZ(flat->parts[0].mesh) > 0.0f);
    CHECK(faceZ(mirror->parts[0].mesh) > 0.0f);   // the winding was swapped to compensate for the mirror
}

TEST_CASE("glTF: missing normals are generated, matrices work, alpha-blended glass is left out", "[gltf]") {
    std::string g = quadGltf(R"("nodes":[{"mesh":0,"matrix":[1,0,0,0, 0,1,0,0, 0,0,1,0, 5,0,0,1]}])");
    const auto at = g.find(R"("NORMAL":1,)");
    REQUIRE(at != std::string::npos);
    g.erase(at, std::string(R"("NORMAL":1,)").size());
    const auto m = gfx::parseGltf(g, quadReader);
    REQUIRE(m.has_value());
    CHECK(m->parts[0].mesh.vertices[0].pos.x == Approx(-0.5f));   // moved to x=5 by the matrix, then re-origined
    CHECK(m->parts[0].mesh.vertices[0].normal.z == Approx(1.0f));   // made from the triangles

    std::string glass = quadGltf(R"("nodes":[{"mesh":0}])");
    glass.replace(glass.find(R"("materials":[{)"), 14, R"("materials":[{"alphaMode":"BLEND",)");
    const auto gm = gfx::parseGltf(glass, quadReader);
    CHECK_FALSE(gm.has_value());   // the only primitive was glass: nothing left to draw
}

TEST_CASE("glTF: malformed files are errors, never crashes", "[gltf]") {
    const std::string good = quadGltf(R"("nodes":[{"mesh":0}])");
    const auto fails = [&](std::string g) { return !gfx::parseGltf(g, quadReader).has_value(); };
    const auto fails2 = [&](std::string g, const gfx::GltfReader& r) { return !gfx::parseGltf(g, r).has_value(); };
    const auto replace = [&](std::string s, const std::string& a, const std::string& b) {
        const auto at = s.find(a);
        REQUIRE(at != std::string::npos);
        return s.replace(at, a.size(), b);
    };
    CHECK_FALSE(fails(good));
    CHECK(fails(replace(good, R"("version":"2.0")", R"("version":"1.0")")));
    CHECK(fails(replace(good, R"("count":4,"type":"VEC3"},{"bufferView":1)", R"("count":400,"type":"VEC3"},{"bufferView":1)")));   // past the view
    CHECK(fails(replace(good, R"("count":6,"type":"SCALAR")", R"("count":600,"type":"SCALAR")")));
    CHECK(fails(replace(good, R"("byteLength":140)", R"("byteLength":9999)")));                       // buffer shorter than it claims
    CHECK(fails(replace(good, R"("uri":"q.bin")", R"("uri":"../q.bin")")));                           // escapes the folder
    CHECK(fails(replace(good, R"("uri":"q.bin")", R"("uri":"/etc/passwd")")));
    CHECK(fails(replace(good, R"("uri":"q.bin")", R"("uri":"missing.bin")")));
    CHECK(fails(replace(good, R"("componentType":5123)", R"("componentType":5126)")));               // float indices
    CHECK(fails(replace(good, R"("nodes":[{"mesh":0}])", R"("nodes":[{"mesh":7}])")));
    CHECK(fails(replace(good, R"("scenes":[{"nodes":[0]}])", R"("scenes":[{"nodes":[5]}])")));
    CHECK(fails(replace(good, R"("nodes":[{"mesh":0}])", R"("nodes":[{"mesh":0,"children":[0]}])")));   // a node that is its own child
    CHECK(fails(replace(good, R"("POSITION":0)", R"("POSITION":99)")));
    CHECK(fails("{}"));
    CHECK(fails("[]"));
    CHECK(fails(""));
    // The path checks must hold even for a reader that would happily serve anything (a real disk would).
    const gfx::GltfReader anything = [](std::string_view) -> std::optional<std::string> { return quadBuffer(); };
    for (const char* uri : {"/etc/passwd", "\\\\server\\share\\q.bin", "../q.bin", "a/../../q.bin", "C:q.bin", "file:///etc/passwd"}) {
        INFO("buffer uri " << uri);
        CHECK(fails2(replace(good, R"("uri":"q.bin")", std::string(R"("uri":")") + uri + "\""), anything));
    }
    // an image uri that tries to leave the folder is dropped, not followed
    const auto m = gfx::parseGltf(replace(good, R"("uri":"textures/c.jpg")", R"("uri":"../../secret.jpg")"), quadReader);
    REQUIRE(m.has_value());
    CHECK(m->parts[0].baseColor.empty());
    CHECK(m->parts[0].normal == "textures/n.jpg");
}

TEST_CASE("glTF: an interleaved (strided) buffer is read correctly", "[gltf]") {
    // Positions and UVs share one view: 20 bytes per vertex (3 floats + 2 floats).
    std::string buf;
    const float v[4][5] = {{0, 0, 0, 0, 0}, {1, 0, 0, 1, 0}, {1, 1, 0, 1, 1}, {0, 1, 0, 0, 1}};
    for (const auto& row : v) buf += f32s({row[0], row[1], row[2], row[3], row[4]});
    buf += u16s({0, 1, 2, 0, 2, 3});
    const std::string g =
        R"({"asset":{"version":"2.0"},"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2}]}],)"
        R"("accessors":[{"bufferView":0,"byteOffset":0,"componentType":5126,"count":4,"type":"VEC3"},)"
        R"({"bufferView":0,"byteOffset":12,"componentType":5126,"count":4,"type":"VEC2"},)"
        R"({"bufferView":1,"componentType":5123,"count":6,"type":"SCALAR"}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":80,"byteStride":20},{"buffer":0,"byteOffset":80,"byteLength":12}],"buffers":[{"uri":"s.bin","byteLength":92}]})";
    const auto m = gfx::parseGltf(g, [&](std::string_view) -> std::optional<std::string> { return buf; });
    REQUIRE(m.has_value());
    const auto& mv = m->parts[0].mesh.vertices;
    CHECK(mv[2].pos == glm::vec3(0.5f, 1, 0));
    CHECK(mv[2].uv == glm::vec2(1, 1));
    CHECK(mv[3].uv == glm::vec2(0, 1));
}

TEST_CASE("glTF: every truncation and corruption of a model is handled", "[gltf]") {
    const std::string good = quadGltf(R"("nodes":[{"mesh":0}])");
    for (std::size_t n = 0; n < good.size(); n += 7) (void)gfx::parseGltf(std::string_view(good).substr(0, n), quadReader);
    std::uint32_t seed = 12345;
    for (int i = 0; i < 3000; ++i) {
        std::string g = good;
        for (int k = 0; k < 3; ++k) {
            seed = seed * 1664525u + 1013904223u;
            g[seed % g.size()] = static_cast<char>(32 + (seed >> 24) % 90);
        }
        (void)gfx::parseGltf(g, quadReader);   // any outcome is fine as long as it returns
    }
    // a corrupted binary buffer is also fine
    const gfx::GltfReader junk = [](std::string_view) -> std::optional<std::string> {
        std::string s(140, '\xFF');
        return s;
    };
    (void)gfx::parseGltf(good, junk);
    SUCCEED();
}

// ---- the shipped models -----------------------------------------------------------------------------

TEST_CASE("Every shipped model loads, is a sensible size and has the textures it names", "[gltf][assets]") {
    const fs::path dir = fs::path(CARNAGE_ASSET_DIR) / "models";
    REQUIRE(fs::is_directory(dir));
    int models = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (!e.is_directory()) continue;
        const std::string name = e.path().filename().string();
        INFO(name);
        const fs::path file = e.path() / (name + ".gltf");
        REQUIRE(fs::exists(file));
        const auto m = gfx::loadGltf(file);
        REQUIRE(m.has_value());
        ++models;

        CHECK(m->triangles() >= 100);
        CHECK(m->triangles() <= 300000);
        const glm::vec3 size = m->boundsMax - m->boundsMin;
        CHECK(size.x > 0.02f);  CHECK(size.y > 0.02f);  CHECK(size.z > 0.02f);
        CHECK(size.x < 20.0f);  CHECK(size.y < 20.0f);  CHECK(size.z < 20.0f);   // metres, not centimetres or millimetres
        CHECK(m->boundsMin.y == Approx(0.0f).margin(1e-4f));                      // every model stands on its origin ...
        CHECK((m->boundsMin.x + m->boundsMax.x) * 0.5f == Approx(0.0f).margin(1e-4f));   // ... centred on it
        CHECK((m->boundsMin.z + m->boundsMax.z) * 0.5f == Approx(0.0f).margin(1e-4f));

        for (const gfx::GltfPart& p : m->parts) {
            CHECK_FALSE(p.baseColor.empty());
            for (const std::string& t : {p.baseColor, p.normal, p.orm, p.emissive})
                if (!t.empty()) CHECK(fs::exists(e.path() / t));
            for (const gfx::Vertex& v : p.mesh.vertices) {
                REQUIRE(std::isfinite(v.pos.x + v.pos.y + v.pos.z));
                REQUIRE(std::abs(glm::length(v.normal) - 1.0f) < 1e-3f);
                REQUIRE(v.uv.x > -64.0f);  REQUIRE(v.uv.x < 64.0f);
            }
        }
    }
    CHECK(models >= 20);
}

TEST_CASE("The credits file names every shipped model", "[gltf][assets]") {
    const fs::path dir = fs::path(CARNAGE_ASSET_DIR) / "models";
    std::ifstream f(dir / "CREDITS.txt");
    REQUIRE(f);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(text.find("CC0") != std::string::npos);
    for (const auto& e : fs::directory_iterator(dir))
        if (e.is_directory()) {
            INFO(e.path().filename().string());
            CHECK(text.find(e.path().filename().string()) != std::string::npos);
        }
}
