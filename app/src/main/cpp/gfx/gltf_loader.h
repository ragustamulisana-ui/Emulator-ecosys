#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace myengine {

struct MeshVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct CpuMeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t>   indices;
    float bounds_min[3]{0, 0, 0};
    float bounds_max[3]{0, 0, 0};
};

// Loads the first mesh primitive from an in-memory .glb / .gltf buffer using cgltf.h.
bool LoadGltfFromMemory(
    const uint8_t* bytes,
    size_t size,
    CpuMeshData& out_mesh,
    std::string* out_error = nullptr
);

}  // namespace myengine
