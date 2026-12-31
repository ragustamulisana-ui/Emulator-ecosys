#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace myengine {

enum class ColliderType : uint8_t {
    Aabb = 0,
    Sphere = 1,
    Capsule = 2,
    Plane = 3,
};

struct PhysCollider {
    uint32_t id = 0;
    ColliderType type = ColliderType::Aabb;
    uint32_t layer = 1;
    std::string tag;

    // AABB: min[3], max[3]
    // Sphere: center[3], radius
    // Capsule: center[3], radius, half_height
    // Plane: normal[3], offset_d (dot(n, p) = offset_d)
    float min_v[3]{0.0f, 0.0f, 0.0f};
    float max_v[3]{0.0f, 0.0f, 0.0f};
    float center[3]{0.0f, 0.0f, 0.0f};
    float radius = 0.5f;
    float half_height = 0.5f;
    float normal[3]{0.0f, 1.0f, 0.0f};
    float plane_d = 0.0f;
};

struct MoveAndSlideResult {
    float nx = 0.0f;
    float ny = 0.0f;
    float nz = 0.0f;
    bool hit_ground = false;
    bool hit_wall = false;
    std::string hit_tag;
};

struct PhysRaycastResult {
    bool hit = false;
    float dist = 0.0f;
    float hx = 0.0f;
    float hy = 0.0f;
    float hz = 0.0f;
    float nx = 0.0f;
    float ny = 1.0f;
    float nz = 0.0f;
    std::string tag;
};

class PhysWorld {
public:
    PhysWorld() = default;

    void Clear();
    uint32_t AddAabb(float min_x, float min_y, float min_z,
                     float max_x, float max_y, float max_z,
                     const std::string& tag, uint32_t layer = 1);
    uint32_t AddSphere(float cx, float cy, float cz, float radius,
                       const std::string& tag, uint32_t layer = 1);
    uint32_t AddCapsule(float cx, float cy, float cz, float radius, float height,
                        const std::string& tag, uint32_t layer = 1);
    uint32_t AddPlane(float nx, float ny, float nz, float d,
                      const std::string& tag, uint32_t layer = 1);
    bool RemoveCollider(uint32_t id);

    // Capsule character controller anchored at feet (x, y, z)
    MoveAndSlideResult MoveAndSlide(float x, float y, float z,
                                    float dx, float dy, float dz,
                                    float radius, float height, float step_height,
                                    uint32_t layer_mask = 0xFFFFFFFFu) const;

    PhysRaycastResult Raycast(float ox, float oy, float oz,
                              float dx, float dy, float dz,
                              float max_dist, uint32_t layer_mask = 0xFFFFFFFFu) const;

    size_t ColliderCount() const { return colliders_.size(); }

private:
    bool ResolveCapsuleStep(float& px, float& py, float& pz,
                            float radius, float height, uint32_t layer_mask,
                            bool& out_ground, bool& out_wall, std::string& out_tag) const;

    std::vector<PhysCollider> colliders_;
    uint32_t next_id_ = 1;
};

}  // namespace myengine
