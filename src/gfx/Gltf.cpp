#include "gfx/Gltf.hpp"

#include "gfx/Json.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

namespace carnage::gfx {

namespace {

using json::Value;

constexpr std::size_t kMaxVertices = 4'000'000;
constexpr std::size_t kMaxNodes    = 100'000;
constexpr int         kMaxDepth    = 48;

struct Buffer {
    std::string bytes;
};

struct View {
    int         buffer = -1;
    std::size_t offset = 0, length = 0, stride = 0;
};

struct Accessor {
    int         view = -1;
    std::size_t offset = 0, count = 0;
    int         component = 0;   // glTF componentType
    int         width = 0;       // 1, 2, 3, 4 (SCALAR, VEC2, VEC3, VEC4)
    bool        normalized = false;
    bool        sparse = false;
};

std::size_t componentSize(int ct) {
    switch (ct) {
        case 5120: case 5121: return 1;
        case 5122: case 5123: return 2;
        case 5125: case 5126: return 4;
        default: return 0;
    }
}

int typeWidth(std::string_view t) {
    if (t == "SCALAR") return 1;
    if (t == "VEC2") return 2;
    if (t == "VEC3") return 3;
    if (t == "VEC4") return 4;
    return 0;
}

// Decodes a base64 data URI payload.
std::optional<std::string> base64(std::string_view in) {
    static const auto table = [] {
        std::array<int, 256> t{};
        t.fill(-1);
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) t[static_cast<unsigned char>(a[i])] = i;
        return t;
    }();
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (const char c : in) {
        if (c == '=') break;
        const int v = table[static_cast<unsigned char>(c)];
        if (v < 0) return std::nullopt;
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; out += static_cast<char>((acc >> bits) & 0xFF); }
    }
    return out;
}

// A file reference inside a glTF must stay inside the model's folder.
bool safeUri(std::string_view u) {
    if (u.empty() || u.front() == '/' || u.front() == '\\' || u.find("..") != std::string_view::npos ||
        u.find(':') != std::string_view::npos)
        return false;
    return true;
}

class Loader {
public:
    Loader(const Value& root, const GltfReader& reader) : root_(root), reader_(reader) {}

    std::expected<GltfModel, std::string> run() {
        const Value* asset = root_.get("asset");
        if (!asset || !asset->isObject()) return fail("missing 'asset'");
        if (asset->stringOr("version").rfind("2", 0) != 0) return fail("not a glTF 2.x file");
        if (const Value* req = root_.get("extensionsRequired"); req && req->isArray()) {
            for (const Value& e : req->items)
                if (e.isString() && e.string != "KHR_materials_emissive_strength" &&
                    e.string != "KHR_materials_specular" && e.string != "KHR_materials_ior" &&
                    e.string != "KHR_texture_transform" && e.string != "KHR_materials_transmission" &&
                    e.string != "KHR_materials_clearcoat")
                    return fail("requires the unsupported extension " + e.string);
        }
        if (auto e = loadBuffers(); !e.empty()) return fail(e);
        if (auto e = loadViews(); !e.empty()) return fail(e);
        if (auto e = loadAccessors(); !e.empty()) return fail(e);

        const Value* nodes = root_.get("nodes");
        const Value* scenes = root_.get("scenes");
        if (!nodes || !nodes->isArray() || nodes->size() > kMaxNodes) return fail("no nodes");

        std::vector<int> roots;
        if (scenes && scenes->isArray() && scenes->size() > 0) {
            const std::size_t si = static_cast<std::size_t>(root_.numberOr("scene", 0));
            const Value* sc = scenes->at(si < scenes->size() ? si : 0);
            if (sc)
                if (const Value* n = sc->get("nodes"); n && n->isArray())
                    for (const Value& v : n->items)
                        if (v.isNumber()) roots.push_back(static_cast<int>(v.number));
        }
        if (roots.empty()) {   // no scene: every node that is nobody's child
            std::vector<bool> child(nodes->size(), false);
            for (const Value& n : nodes->items)
                if (const Value* c = n.get("children"); c && c->isArray())
                    for (const Value& v : c->items)
                        if (v.isNumber() && v.number >= 0 && static_cast<std::size_t>(v.number) < child.size())
                            child[static_cast<std::size_t>(v.number)] = true;
            for (std::size_t i = 0; i < child.size(); ++i)
                if (!child[i]) roots.push_back(static_cast<int>(i));
        }
        for (const int r : roots)
            if (auto e = visit(r, glm::mat4(1.0f), 0); !e.empty()) return fail(e);

        // Drop parts that ended up empty, then measure.
        std::erase_if(model_.parts, [](const GltfPart& p) { return p.mesh.indices.empty(); });
        if (model_.parts.empty()) return fail("the model has no triangles");
        // Re-origin: the bottom centre of the whole model's bounding box becomes (0,0,0), so a level places any
        // model by saying where its base stands, whatever the artist's pivot was.
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (const GltfPart& p : model_.parts)
            for (const Vertex& v : p.mesh.vertices) { lo = glm::min(lo, v.pos); hi = glm::max(hi, v.pos); }
        const glm::vec3 shift(-(lo.x + hi.x) * 0.5f, -lo.y, -(lo.z + hi.z) * 0.5f);
        for (GltfPart& p : model_.parts) {
            glm::vec3 plo(1e30f), phi(-1e30f);
            for (Vertex& v : p.mesh.vertices) {
                v.pos += shift;
                plo = glm::min(plo, v.pos);
                phi = glm::max(phi, v.pos);
            }
            p.mesh.boundsMin = plo;
            p.mesh.boundsMax = phi;
        }
        model_.boundsMin = lo + shift;
        model_.boundsMax = hi + shift;
        return std::move(model_);
    }

private:
    std::unexpected<std::string> fail(std::string m) { return std::unexpected(std::move(m)); }

    std::string loadBuffers() {
        const Value* bs = root_.get("buffers");
        if (!bs || !bs->isArray()) return "no buffers";
        for (const Value& b : bs->items) {
            const std::string uri = b.stringOr("uri");
            std::optional<std::string> bytes;
            if (uri.rfind("data:", 0) == 0) {
                const auto comma = uri.find(',');
                if (comma == std::string::npos || uri.find(";base64") == std::string::npos) return "unsupported buffer data URI";
                bytes = base64(std::string_view(uri).substr(comma + 1));
            } else if (safeUri(uri)) {
                bytes = reader_(uri);
            } else {
                return "bad buffer uri '" + uri + "'";
            }
            if (!bytes) return "cannot read buffer '" + uri + "'";
            const auto want = static_cast<std::size_t>(b.numberOr("byteLength", 0));
            if (bytes->size() < want) return "buffer '" + uri + "' is shorter than its byteLength";
            buffers_.push_back({std::move(*bytes)});
        }
        return {};
    }

    std::string loadViews() {
        const Value* vs = root_.get("bufferViews");
        if (!vs) return {};
        if (!vs->isArray()) return "bad bufferViews";
        for (const Value& v : vs->items) {
            View o;
            o.buffer = static_cast<int>(v.numberOr("buffer", -1));
            o.offset = static_cast<std::size_t>(std::max(0.0, v.numberOr("byteOffset", 0)));
            o.length = static_cast<std::size_t>(std::max(0.0, v.numberOr("byteLength", 0)));
            o.stride = static_cast<std::size_t>(std::max(0.0, v.numberOr("byteStride", 0)));
            if (o.buffer < 0 || static_cast<std::size_t>(o.buffer) >= buffers_.size()) return "a bufferView names a missing buffer";
            const std::size_t have = buffers_[static_cast<std::size_t>(o.buffer)].bytes.size();
            if (o.offset > have || o.length > have - o.offset) return "a bufferView runs past its buffer";
            views_.push_back(o);
        }
        return {};
    }

    std::string loadAccessors() {
        const Value* as = root_.get("accessors");
        if (!as) return {};
        if (!as->isArray()) return "bad accessors";
        for (const Value& a : as->items) {
            Accessor o;
            o.view       = static_cast<int>(a.numberOr("bufferView", -1));
            o.offset     = static_cast<std::size_t>(std::max(0.0, a.numberOr("byteOffset", 0)));
            o.count      = static_cast<std::size_t>(std::max(0.0, a.numberOr("count", 0)));
            o.component  = static_cast<int>(a.numberOr("componentType", 0));
            o.width      = typeWidth(a.stringOr("type"));
            if (const Value* n = a.get("normalized")) o.normalized = n->boolean;
            o.sparse     = a.get("sparse") != nullptr;
            accessors_.push_back(o);
        }
        return {};
    }

    // The bytes of element `i` of accessor `ai`, as `width` consecutive numbers converted to float.
    // Returns false (and an error) if the accessor is malformed or out of range.
    bool readAccessorFloats(int ai, int expectWidth, std::vector<float>& out, std::string& err) const {
        if (ai < 0 || static_cast<std::size_t>(ai) >= accessors_.size()) { err = "missing accessor"; return false; }
        const Accessor& a = accessors_[static_cast<std::size_t>(ai)];
        if (a.sparse) { err = "sparse accessors are not supported"; return false; }
        if (a.width != expectWidth || componentSize(a.component) == 0) { err = "accessor has the wrong type"; return false; }
        if (a.view < 0 || static_cast<std::size_t>(a.view) >= views_.size()) { err = "accessor without a bufferView"; return false; }
        if (a.count > kMaxVertices) { err = "accessor too large"; return false; }
        const View& v = views_[static_cast<std::size_t>(a.view)];
        const std::size_t cs = componentSize(a.component), elem = cs * static_cast<std::size_t>(a.width);
        const std::size_t stride = v.stride ? v.stride : elem;
        if (stride < elem) { err = "byteStride is smaller than an element"; return false; }
        if (a.count > 0) {
            const std::size_t last = a.offset + (a.count - 1) * stride + elem;
            if (last > v.length) { err = "accessor runs past its bufferView"; return false; }
        }
        const char* base = buffers_[static_cast<std::size_t>(v.buffer)].bytes.data() + v.offset + a.offset;
        out.resize(a.count * static_cast<std::size_t>(a.width));
        for (std::size_t i = 0; i < a.count; ++i) {
            const char* p = base + i * stride;
            for (int c = 0; c < a.width; ++c, p += cs) {
                float f = 0.0f;
                switch (a.component) {
                    case 5126: std::memcpy(&f, p, 4); break;
                    case 5120: { std::int8_t x; std::memcpy(&x, p, 1); f = a.normalized ? std::max(x / 127.0f, -1.0f) : x; break; }
                    case 5121: { std::uint8_t x; std::memcpy(&x, p, 1); f = a.normalized ? x / 255.0f : x; break; }
                    case 5122: { std::int16_t x; std::memcpy(&x, p, 2); f = a.normalized ? std::max(x / 32767.0f, -1.0f) : x; break; }
                    case 5123: { std::uint16_t x; std::memcpy(&x, p, 2); f = a.normalized ? x / 65535.0f : x; break; }
                    default: { std::uint32_t x; std::memcpy(&x, p, 4); f = static_cast<float>(x); break; }
                }
                if (!std::isfinite(f)) f = 0.0f;
                out[i * static_cast<std::size_t>(a.width) + static_cast<std::size_t>(c)] = f;
            }
        }
        return true;
    }

    bool readIndices(int ai, std::vector<std::uint32_t>& out, std::string& err) const {
        if (ai < 0 || static_cast<std::size_t>(ai) >= accessors_.size()) { err = "missing index accessor"; return false; }
        const Accessor& a = accessors_[static_cast<std::size_t>(ai)];
        if (a.sparse || a.width != 1 || (a.component != 5121 && a.component != 5123 && a.component != 5125)) {
            err = "indices must be unsigned byte, short or int scalars";
            return false;
        }
        if (a.view < 0 || static_cast<std::size_t>(a.view) >= views_.size()) { err = "index accessor without a bufferView"; return false; }
        if (a.count > kMaxVertices * 3) { err = "too many indices"; return false; }
        const View& v = views_[static_cast<std::size_t>(a.view)];
        const std::size_t cs = componentSize(a.component);
        const std::size_t stride = v.stride ? v.stride : cs;
        if (stride < cs) { err = "bad index stride"; return false; }
        if (a.count > 0 && a.offset + (a.count - 1) * stride + cs > v.length) { err = "indices run past their bufferView"; return false; }
        const char* base = buffers_[static_cast<std::size_t>(v.buffer)].bytes.data() + v.offset + a.offset;
        out.resize(a.count);
        for (std::size_t i = 0; i < a.count; ++i) {
            const char* p = base + i * stride;
            if (cs == 1) { std::uint8_t x; std::memcpy(&x, p, 1); out[i] = x; }
            else if (cs == 2) { std::uint16_t x; std::memcpy(&x, p, 2); out[i] = x; }
            else { std::uint32_t x; std::memcpy(&x, p, 4); out[i] = x; }
        }
        return true;
    }

    std::string textureUri(const Value* texInfo) const {
        if (!texInfo || !texInfo->isObject()) return {};
        const int ti = static_cast<int>(texInfo->numberOr("index", -1));
        const Value* textures = root_.get("textures");
        const Value* images   = root_.get("images");
        if (ti < 0 || !textures || !images) return {};
        const Value* t = textures->at(static_cast<std::size_t>(ti));
        if (!t) return {};
        const int si = static_cast<int>(t->numberOr("source", -1));
        if (si < 0) return {};
        const Value* im = images->at(static_cast<std::size_t>(si));
        if (!im) return {};
        const std::string uri = im->stringOr("uri");
        return safeUri(uri) ? uri : std::string{};
    }

    // The part that holds geometry of material `mi` (created on first use).
    GltfPart* partFor(int mi, bool& blended) {
        blended = false;
        const auto found = partOfMaterial_.find(mi);
        if (found != partOfMaterial_.end()) {
            if (found->second < 0) { blended = true; return nullptr; }   // a skipped (glass) material, seen before
            return &model_.parts[static_cast<std::size_t>(found->second)];
        }

        GltfPart part;
        const Value* mats = root_.get("materials");
        const Value* m = mats && mi >= 0 ? mats->at(static_cast<std::size_t>(mi)) : nullptr;
        if (m) {
            if (m->stringOr("alphaMode") == "BLEND") {
                partOfMaterial_[mi] = -1;
                blended = true;
                return nullptr;
            }
            part.doubleSided = m->get("doubleSided") && m->get("doubleSided")->boolean;
            if (const Value* pbr = m->get("pbrMetallicRoughness")) {
                part.baseColor = textureUri(pbr->get("baseColorTexture"));
                part.orm       = textureUri(pbr->get("metallicRoughnessTexture"));
                if (const Value* bf = pbr->get("baseColorFactor"); bf && bf->size() == 4)
                    for (std::size_t i = 0; i < 4; ++i) part.baseFactor[static_cast<int>(i)] = static_cast<float>(bf->at(i)->number);
                part.metallicFactor  = static_cast<float>(pbr->numberOr("metallicFactor", 1.0));
                part.roughnessFactor = static_cast<float>(pbr->numberOr("roughnessFactor", 1.0));
            } else {
                part.metallicFactor = 0.0f;   // glTF default material: fully metallic, which is never what is meant
            }
            part.normal   = textureUri(m->get("normalTexture"));
            part.emissive = textureUri(m->get("emissiveTexture"));
            if (const Value* ef = m->get("emissiveFactor"); ef && ef->size() == 3)
                for (std::size_t i = 0; i < 3; ++i) part.emissiveFactor[static_cast<int>(i)] = static_cast<float>(ef->at(i)->number);
            float strength = 1.0f;
            if (const Value* ext = m->get("extensions"))
                if (const Value* es = ext->get("KHR_materials_emissive_strength"))
                    strength = static_cast<float>(es->numberOr("emissiveStrength", 1.0));
            part.emissiveFactor *= strength;
        }
        model_.parts.push_back(std::move(part));
        partOfMaterial_[mi] = static_cast<int>(model_.parts.size()) - 1;
        return &model_.parts.back();
    }

    std::string addPrimitive(const Value& prim, const glm::mat4& world) {
        const int mode = static_cast<int>(prim.numberOr("mode", 4));
        if (mode != 4) return {};   // lines, points and strips are not drawn
        const Value* attrs = prim.get("attributes");
        if (!attrs || !attrs->isObject()) return "a primitive has no attributes";
        const Value* pos = attrs->get("POSITION");
        if (!pos || !pos->isNumber()) return "a primitive has no POSITION";

        bool blended = false;
        GltfPart* part = partFor(static_cast<int>(prim.numberOr("material", -1)), blended);
        if (blended) { ++model_.skippedBlend; return {}; }

        std::string err;
        std::vector<float> p, n, uv;
        if (!readAccessorFloats(static_cast<int>(pos->number), 3, p, err)) return err;
        const std::size_t count = p.size() / 3;
        bool haveN = false, haveUv = false;
        if (const Value* a = attrs->get("NORMAL"); a && a->isNumber()) {
            if (!readAccessorFloats(static_cast<int>(a->number), 3, n, err)) return err;
            haveN = n.size() == p.size();
        }
        if (const Value* a = attrs->get("TEXCOORD_0"); a && a->isNumber()) {
            if (!readAccessorFloats(static_cast<int>(a->number), 2, uv, err)) return err;
            haveUv = uv.size() / 2 == count;
        }
        std::vector<std::uint32_t> idx;
        if (const Value* a = prim.get("indices"); a && a->isNumber()) {
            if (!readIndices(static_cast<int>(a->number), idx, err)) return err;
        } else {
            idx.resize(count);
            for (std::size_t i = 0; i < count; ++i) idx[i] = static_cast<std::uint32_t>(i);
        }
        idx.resize(idx.size() / 3 * 3);
        for (const std::uint32_t i : idx)
            if (i >= count) return "an index points past the vertices";

        MeshData& mesh = part->mesh;
        if (mesh.vertices.size() + count > kMaxVertices) return "the model has too many vertices";
        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        const glm::mat3 nm = glm::transpose(glm::inverse(glm::mat3(world)));
        const bool flip = glm::determinant(glm::mat3(world)) < 0.0f;
        for (std::size_t i = 0; i < count; ++i) {
            Vertex v;
            v.pos = glm::vec3(world * glm::vec4(p[3 * i], p[3 * i + 1], p[3 * i + 2], 1.0f));
            v.normal = haveN ? glm::vec3(n[3 * i], n[3 * i + 1], n[3 * i + 2]) : glm::vec3(0.0f);
            v.uv = haveUv ? glm::vec2(uv[2 * i], uv[2 * i + 1]) : glm::vec2(0.0f);
            mesh.vertices.push_back(v);
        }
        for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
            mesh.indices.push_back(base + idx[t]);
            mesh.indices.push_back(base + idx[flip ? t + 2 : t + 1]);
            mesh.indices.push_back(base + idx[flip ? t + 1 : t + 2]);
        }
        // Normals: the file's (turned by the node's normal matrix), or smooth ones made from the triangles.
        if (haveN) {
            for (std::size_t i = 0; i < count; ++i) {
                glm::vec3& nv = mesh.vertices[base + i].normal;
                nv = nm * nv;
                const float l = glm::length(nv);
                nv = l > 1e-8f ? nv / l : glm::vec3(0.0f, 1.0f, 0.0f);
            }
        } else {
            for (std::size_t t = 0; t + 2 < idx.size(); t += 3) {
                Vertex& a = mesh.vertices[base + idx[t]];
                Vertex& b = mesh.vertices[base + idx[t + 1]];
                Vertex& c = mesh.vertices[base + idx[t + 2]];
                const glm::vec3 fn = glm::cross(b.pos - a.pos, c.pos - a.pos) * (flip ? -1.0f : 1.0f);
                a.normal += fn; b.normal += fn; c.normal += fn;
            }
            for (std::size_t i = 0; i < count; ++i) {
                glm::vec3& nv = mesh.vertices[base + i].normal;
                const float l = glm::length(nv);
                nv = l > 1e-12f ? nv / l : glm::vec3(0.0f, 1.0f, 0.0f);
            }
        }
        return {};
    }

    static glm::mat4 nodeMatrix(const Value& n) {
        if (const Value* m = n.get("matrix"); m && m->size() == 16) {
            glm::mat4 r(1.0f);
            for (int i = 0; i < 16; ++i) r[i / 4][i % 4] = static_cast<float>(m->at(static_cast<std::size_t>(i))->number);
            return r;
        }
        glm::vec3 t(0.0f), s(1.0f);
        glm::quat q(1.0f, 0.0f, 0.0f, 0.0f);
        if (const Value* v = n.get("translation"); v && v->size() == 3)
            t = {v->at(0)->number, v->at(1)->number, v->at(2)->number};
        if (const Value* v = n.get("scale"); v && v->size() == 3)
            s = {v->at(0)->number, v->at(1)->number, v->at(2)->number};
        if (const Value* v = n.get("rotation"); v && v->size() == 4) {
            q = glm::quat(static_cast<float>(v->at(3)->number), static_cast<float>(v->at(0)->number),
                          static_cast<float>(v->at(1)->number), static_cast<float>(v->at(2)->number));
            const float l = glm::length(q);
            q = l > 1e-8f ? q / l : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        return glm::translate(glm::mat4(1.0f), t) * glm::mat4_cast(q) * glm::scale(glm::mat4(1.0f), s);
    }

    std::string visit(int ni, const glm::mat4& parent, int depth) {
        const Value* nodes = root_.get("nodes");
        if (depth > kMaxDepth) return "the node tree is too deep (or loops)";
        if (ni < 0 || static_cast<std::size_t>(ni) >= nodes->size()) return "a node index is out of range";
        const Value& n = nodes->items[static_cast<std::size_t>(ni)];
        if (++visited_ > kMaxNodes * 4) return "too many node visits (the node tree loops)";
        const glm::mat4 world = parent * nodeMatrix(n);
        if (const Value* mi = n.get("mesh"); mi && mi->isNumber()) {
            const Value* meshes = root_.get("meshes");
            const Value* mesh = meshes ? meshes->at(static_cast<std::size_t>(std::max(0.0, mi->number))) : nullptr;
            if (!mesh) return "a node names a missing mesh";
            if (const Value* prims = mesh->get("primitives"); prims && prims->isArray())
                for (const Value& p : prims->items)
                    if (auto e = addPrimitive(p, world); !e.empty()) return e;
        }
        if (const Value* ch = n.get("children"); ch && ch->isArray())
            for (const Value& c : ch->items)
                if (c.isNumber())
                    if (auto e = visit(static_cast<int>(c.number), world, depth + 1); !e.empty()) return e;
        return {};
    }

    const Value&          root_;
    const GltfReader&     reader_;
    std::vector<Buffer>   buffers_;
    std::vector<View>     views_;
    std::vector<Accessor> accessors_;
    GltfModel             model_;
    std::map<int, int>    partOfMaterial_;   // glTF material index (-1 = none) -> part index, or -1 for a skipped material
    std::size_t           visited_ = 0;
};

} // namespace

std::expected<GltfModel, std::string> parseGltf(std::string_view text, const GltfReader& readBuffer) {
    auto doc = json::parse(text);
    if (!doc) return std::unexpected("glTF: bad JSON: " + doc.error());
    if (!doc->isObject()) return std::unexpected("glTF: the file is not a JSON object");
    auto m = Loader(*doc, readBuffer).run();
    if (!m) return std::unexpected("glTF: " + m.error());
    return m;
}

std::expected<GltfModel, std::string> loadGltf(const std::filesystem::path& file) {
    namespace fs = std::filesystem;
    std::ifstream f(file, std::ios::binary);
    if (!f) return std::unexpected("cannot open " + file.string());
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();

    const fs::path dir = file.parent_path();
    const GltfReader reader = [&](std::string_view uri) -> std::optional<std::string> {
        std::ifstream b(dir / std::string(uri), std::ios::binary);
        if (!b) return std::nullopt;
        std::ostringstream bs;
        bs << b.rdbuf();
        return bs.str();
    };
    auto m = parseGltf(text, reader);
    if (!m) return std::unexpected(file.filename().string() + ": " + m.error());
    return m;
}

} // namespace carnage::gfx
