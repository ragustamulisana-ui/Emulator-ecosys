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

}  // namespace myengine
