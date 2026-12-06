#pragma once
// glTF 2.0 (.gltf with external .bin buffers) -> static meshes with PBR material descriptions.
// No GL, no windows: the renderer turns the result into GPU meshes and textures. Supported: node hierarchies
// (matrix or translation/rotation/scale), multiple meshes and primitives, FLOAT positions and normals, FLOAT or
// normalised TEXCOORD_0, u8/u16/u32 indices, byteStride, baseColor / normal / metallicRoughness (the packed
// AO-roughness-metal map Poly Haven ships) / emissive textures and the matching factors, KHR_materials_emissive_strength.
// Not supported (reported as errors or skipped, never crashes): sparse accessors, skinning and animation,
// morph targets, cameras, lights, KHR_draco_mesh_compression and other compressed buffers, embedded images,
// alpha-blended primitives (glass: they are left out of the model, see GltfModel::skippedBlend).
#include "gfx/Mesh.hpp"

#include <glm/glm.hpp>

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace carnage::gfx {

// Everything drawn with one material: all the model's primitives that use it, in model space (node
// transforms already applied).
struct GltfPart {
    MeshData    mesh;
    // Image URIs relative to the .gltf file; empty = the material has none.
    std::string baseColor, normal, orm, emissive;
    glm::vec4   baseFactor{1.0f};
    float       metallicFactor  = 1.0f;
    float       roughnessFactor = 1.0f;
    glm::vec3   emissiveFactor{0.0f};   // already multiplied by KHR_materials_emissive_strength
    bool        doubleSided = false;
};

struct GltfModel {
    std::vector<GltfPart> parts;
    glm::vec3             boundsMin{0.0f}, boundsMax{0.0f};   // of all parts together
    int                   skippedBlend = 0;                  // alpha-blended primitives left out
    std::size_t           triangles() const {
        std::size_t n = 0;
        for (const GltfPart& p : parts) n += p.mesh.indices.size() / 3;
        return n;
    }
};

// Returns the bytes of a file named by a URI in the glTF (a .bin), or nothing if it cannot be read.
using GltfReader = std::function<std::optional<std::string>(std::string_view uri)>;

std::expected<GltfModel, std::string> parseGltf(std::string_view json, const GltfReader& readBuffer);
std::expected<GltfModel, std::string> loadGltf(const std::filesystem::path& file);

} // namespace carnage::gfx
