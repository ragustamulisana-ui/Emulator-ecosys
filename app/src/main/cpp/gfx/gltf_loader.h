#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace myengine {

struct MeshVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
};

struct CpuMeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t>   indices;
    float bounds_min[3]{0, 0, 0};
    float bounds_max[3]{0, 0, 0};
};

struct GltfPrimitivePart {
    std::string name;
    CpuMeshData mesh;
    bool double_sided = false;
    float alpha_cutout = 0.0f;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<uint8_t> embedded_image;
};

// --- Skeletal / Animated glTF Types ---
struct SkinnedVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    float j0 = 0.0f, j1 = 0.0f, j2 = 0.0f, j3 = 0.0f;
    float w0 = 1.0f, w1 = 0.0f, w2 = 0.0f, w3 = 0.0f;
};

struct GltfSkinnedPart {
    std::string name;
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
    int32_t attached_node = -1;
    bool double_sided = false;
    float alpha_cutout = 0.0f;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    std::vector<uint8_t> embedded_image;
};

struct GltfSkeletonNode {
    int32_t parent = -1;
    float t[3]{0.0f, 0.0f, 0.0f};
    float r[4]{0.0f, 0.0f, 0.0f, 1.0f};
    float s[3]{1.0f, 1.0f, 1.0f};
    bool has_matrix = false;
    float matrix[16]{};
};

enum class GltfAnimPath : uint8_t {
    Translation = 0,
    Rotation = 1,
    Scale = 2,
};

struct GltfAnimChannel {
    int32_t target_node = -1;
    GltfAnimPath path = GltfAnimPath::Translation;
    bool step = false;
    std::vector<float> times;
    std::vector<float> values; // 3 floats per key (T/S) or 4 floats per key (R)
};

struct GltfAnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<GltfAnimChannel> channels;
};

struct GltfAnimatedModel {
    static constexpr uint32_t kMaxBones = 64;
    std::vector<GltfSkeletonNode> nodes;
    std::vector<int32_t> joint_nodes;
    std::vector<float> inv_bind_matrices; // 16 floats * joint_nodes.size()
    std::vector<GltfAnimationClip> animations;
    std::vector<GltfSkinnedPart> parts;
};

// Loads the merged mesh primitives from an in-memory .glb / .gltf buffer using cgltf.h.
bool LoadGltfFromMemory(
    const uint8_t* bytes,
    size_t size,
    CpuMeshData& out_mesh,
    std::string* out_error = nullptr
);

// Loads each primitive separately along with material flags and embedded baseColor textures.
bool LoadGltfPartsFromMemory(
    const uint8_t* bytes,
    size_t size,
    std::vector<GltfPrimitivePart>& out_parts,
    std::string* out_error = nullptr
);

// Loads skeletal hierarchy, joints, animation clips, and skinned primitives from .glb/.gltf.
bool LoadAnimatedGltfFromMemory(
    const uint8_t* bytes,
    size_t size,
    GltfAnimatedModel& out_model,
    std::string* out_error = nullptr
);

}  // namespace myengine
