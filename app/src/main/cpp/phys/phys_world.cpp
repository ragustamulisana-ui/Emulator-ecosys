#include "phys/phys_world.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace myengine {

namespace {

inline float Clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

bool RayVsAabb(float ox, float oy, float oz,
               float dx, float dy, float dz,
               const float mn[3], const float mx[3],
               float max_dist, float& out_t, float out_n[3]) {
    float tmin = 0.0f;
    float tmax = max_dist;
    int hit_axis = -1;
    float hit_sign = 0.0f;

    const float orig[3] = {ox, oy, oz};
    const float dir[3] = {dx, dy, dz};

    for (int i = 0; i < 3; ++i) {
        if (std::fabs(dir[i]) < 1e-6f) {
            if (orig[i] < mn[i] || orig[i] > mx[i]) return false;
        } else {
            const float inv = 1.0f / dir[i];
            float t1 = (mn[i] - orig[i]) * inv;
            float t2 = (mx[i] - orig[i]) * inv;
            float s1 = -1.0f;
            if (t1 > t2) {
                std::swap(t1, t2);
                s1 = 1.0f;
            }
            if (t1 > tmin) {
                tmin = t1;
                hit_axis = i;
                hit_sign = (dir[i] > 0.0f) ? -1.0f : 1.0f;
                if (s1 > 0.0f) hit_sign = (dir[i] < 0.0f) ? 1.0f : -1.0f;
            }
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }

    if (tmin < 0.0f || tmin > max_dist) return false;
    out_t = tmin;
    out_n[0] = out_n[1] = out_n[2] = 0.0f;
    if (hit_axis >= 0) {
        out_n[hit_axis] = hit_sign;
    } else {
        out_n[1] = 1.0f;
    }
    return true;
}

bool RayVsSphere(float ox, float oy, float oz,
                 float dx, float dy, float dz,
                 const float c[3], float r,
                 float max_dist, float& out_t, float out_n[3]) {
    const float mx = ox - c[0];
    const float my = oy - c[1];
    const float mz = oz - c[2];
    const float b = mx * dx + my * dy + mz * dz;
    const float c_term = mx * mx + my * my + mz * mz - r * r;
    if (c_term > 0.0f && b > 0.0f) return false;
    const float discr = b * b - c_term;
    if (discr < 0.0f) return false;
    float t = -b - std::sqrt(discr);
    if (t < 0.0f) t = 0.0f;
    if (t > max_dist) return false;
    out_t = t;
    const float hx = ox + dx * t - c[0];
    const float hy = oy + dy * t - c[1];
    const float hz = oz + dz * t - c[2];
    const float len = std::sqrt(hx * hx + hy * hy + hz * hz);
    if (len > 1e-5f) {
        out_n[0] = hx / len; out_n[1] = hy / len; out_n[2] = hz / len;
    } else {
        out_n[0] = 0.0f; out_n[1] = 1.0f; out_n[2] = 0.0f;
    }
    return true;
}

}  // namespace

void PhysWorld::Clear() {
    colliders_.clear();
    next_id_ = 1;
}

uint32_t PhysWorld::AddAabb(float min_x, float min_y, float min_z,
                            float max_x, float max_y, float max_z,
                            const std::string& tag, uint32_t layer) {
    PhysCollider col;
    col.id = next_id_++;
    col.type = ColliderType::Aabb;
    col.layer = layer;
    col.tag = tag;
    col.min_v[0] = std::min(min_x, max_x);
    col.min_v[1] = std::min(min_y, max_y);
    col.min_v[2] = std::min(min_z, max_z);
    col.max_v[0] = std::max(min_x, max_x);
    col.max_v[1] = std::max(min_y, max_y);
    col.max_v[2] = std::max(min_z, max_z);
    col.center[0] = 0.5f * (col.min_v[0] + col.max_v[0]);
    col.center[1] = 0.5f * (col.min_v[1] + col.max_v[1]);
    col.center[2] = 0.5f * (col.min_v[2] + col.max_v[2]);
    colliders_.push_back(std::move(col));
    return colliders_.back().id;
}

uint32_t PhysWorld::AddSphere(float cx, float cy, float cz, float radius,
                              const std::string& tag, uint32_t layer) {
    PhysCollider col;
    col.id = next_id_++;
    col.type = ColliderType::Sphere;
    col.layer = layer;
    col.tag = tag;
    col.center[0] = cx;
    col.center[1] = cy;
    col.center[2] = cz;
    col.radius = std::max(0.01f, radius);
    colliders_.push_back(std::move(col));
    return colliders_.back().id;
}

uint32_t PhysWorld::AddCapsule(float cx, float cy, float cz, float radius, float height,
                               const std::string& tag, uint32_t layer) {
    PhysCollider col;
    col.id = next_id_++;
    col.type = ColliderType::Capsule;
    col.layer = layer;
    col.tag = tag;
    col.center[0] = cx;
    col.center[1] = cy;
    col.center[2] = cz;
    col.radius = std::max(0.01f, radius);
    col.half_height = std::max(col.radius, height * 0.5f);
    colliders_.push_back(std::move(col));
    return colliders_.back().id;
}

uint32_t PhysWorld::AddPlane(float nx, float ny, float nz, float d,
                             const std::string& tag, uint32_t layer) {
    PhysCollider col;
    col.id = next_id_++;
    col.type = ColliderType::Plane;
    col.layer = layer;
    col.tag = tag;
    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len > 1e-5f) {
        col.normal[0] = nx / len;
        col.normal[1] = ny / len;
        col.normal[2] = nz / len;
    } else {
        col.normal[0] = 0.0f;
        col.normal[1] = 1.0f;
        col.normal[2] = 0.0f;
    }
    col.plane_d = d;
    colliders_.push_back(std::move(col));
    return colliders_.back().id;
}

bool PhysWorld::RemoveCollider(uint32_t id) {
    for (size_t i = 0; i < colliders_.size(); ++i) {
        if (colliders_[i].id == id) {
            colliders_[i] = std::move(colliders_.back());
            colliders_.pop_back();
            return true;
        }
    }
    return false;
}

bool PhysWorld::ResolveCapsuleStep(float& px, float& py, float& pz,
                                     float radius, float height, uint32_t layer_mask,
                                     bool& out_ground, bool& out_wall, std::string& out_tag) const {
    bool collided = false;
    const float safe_r = std::max(0.05f, radius);
    const float safe_h = std::max(safe_r * 2.0f, height);

    // Sample lower, mid, and upper spheres along vertical player capsule [py, py + safe_h]
    const float seg_y0 = py + safe_r;
    const float seg_y1 = py + safe_h - safe_r;

    for (const auto& c : colliders_) {
        if ((c.layer & layer_mask) == 0) continue;

        if (c.type == ColliderType::Plane) {
            // Compute penetration of lowest sphere center (px, seg_y0, pz) against plane
            const float dist = c.normal[0] * px + c.normal[1] * seg_y0 + c.normal[2] * pz - c.plane_d;
            if (dist < safe_r) {
                const float push = safe_r - dist;
                px += c.normal[0] * push;
                py += c.normal[1] * push;
                pz += c.normal[2] * push;
                collided = true;
                if (c.normal[1] >= 0.55f) out_ground = true;
                else out_wall = true;
                if (out_tag.empty()) out_tag = c.tag;
            } else if (c.normal[1] >= 0.55f && dist <= safe_r + 0.03f) {
                out_ground = true;
                if (out_tag.empty()) out_tag = c.tag;
            }
            continue;
        }

        if (c.type == ColliderType::Aabb) {
            // Closest point on capsule axis [seg_y0, seg_y1] to AABB Y span
            float sample_y = Clampf(0.5f * (c.min_v[1] + c.max_v[1]), seg_y0, seg_y1);
            // Also check bottom cap if near top of AABB
            if (py <= c.max_v[1] + 0.02f && py >= c.max_v[1] - safe_r * 1.2f) {
                sample_y = seg_y0;
            }

            const float qx = Clampf(px, c.min_v[0], c.max_v[0]);
            const float qy = Clampf(sample_y, c.min_v[1], c.max_v[1]);
            const float qz = Clampf(pz, c.min_v[2], c.max_v[2]);

            float vx = px - qx;
            float vy = sample_y - qy;
            float vz = pz - qz;
            const float d2 = vx * vx + vy * vy + vz * vz;

            if (d2 < safe_r * safe_r) {
                if (d2 > 1e-7f) {
                    const float d = std::sqrt(d2);
                    const float push = safe_r - d;
                    const float nx = vx / d;
                    const float ny = vy / d;
                    const float nz = vz / d;
                    px += nx * push;
                    py += ny * push;
                    pz += nz * push;
                    if (ny >= 0.55f) out_ground = true;
                    else if (ny > -0.55f) out_wall = true;
                } else {
                    // Deep overlap: push out along shallowest AABB axis
                    const float dx0 = std::fabs((px + safe_r) - c.min_v[0]);
                    const float dx1 = std::fabs(c.max_v[0] - (px - safe_r));
                    const float dy0 = std::fabs((py + safe_h) - c.min_v[1]);
                    const float dy1 = std::fabs(c.max_v[1] - py);
                    const float dz0 = std::fabs((pz + safe_r) - c.min_v[2]);
                    const float dz1 = std::fabs(c.max_v[2] - (pz - safe_r));
                    const float min_pen = std::min({dx0, dx1, dy0, dy1, dz0, dz1});
                    if (min_pen == dy1) { py = c.max_v[1]; out_ground = true; }
                    else if (min_pen == dy0) { py = c.min_v[1] - safe_h; }
                    else if (min_pen == dx0) { px = c.min_v[0] - safe_r; out_wall = true; }
                    else if (min_pen == dx1) { px = c.max_v[0] + safe_r; out_wall = true; }
                    else if (min_pen == dz0) { pz = c.min_v[2] - safe_r; out_wall = true; }
                    else { pz = c.max_v[2] + safe_r; out_wall = true; }
                }
                collided = true;
                if (out_tag.empty()) out_tag = c.tag;
            } else if (px >= c.min_v[0] - safe_r && px <= c.max_v[0] + safe_r &&
                       pz >= c.min_v[2] - safe_r && pz <= c.max_v[2] + safe_r &&
                       py >= c.max_v[1] - 0.03f && py <= c.max_v[1] + 0.03f) {
                out_ground = true;
                if (out_tag.empty()) out_tag = c.tag;
            }
            continue;
        }

        if (c.type == ColliderType::Sphere) {
            const float cy = Clampf(c.center[1], seg_y0, seg_y1);
            const float vx = px - c.center[0];
            const float vy = cy - c.center[1];
            const float vz = pz - c.center[2];
            const float sum_r = safe_r + c.radius;
            const float d2 = vx * vx + vy * vy + vz * vz;
            if (d2 < sum_r * sum_r) {
                const float d = std::sqrt(d2);
                const float nx = (d > 1e-5f) ? vx / d : 0.0f;
                const float ny = (d > 1e-5f) ? vy / d : 1.0f;
                const float nz = (d > 1e-5f) ? vz / d : 0.0f;
                const float push = sum_r - d;
                px += nx * push;
                py += ny * push;
                pz += nz * push;
                collided = true;
                if (ny >= 0.55f) out_ground = true;
                else out_wall = true;
                if (out_tag.empty()) out_tag = c.tag;
            }
            continue;
        }

        if (c.type == ColliderType::Capsule) {
            const float c_y0 = c.center[1] - (c.half_height - c.radius);
            const float c_y1 = c.center[1] + (c.half_height - c.radius);
            const float py_clamped = Clampf(0.5f * (c_y0 + c_y1), seg_y0, seg_y1);
            const float cy_clamped = Clampf(py_clamped, c_y0, c_y1);
            const float vx = px - c.center[0];
            const float vy = py_clamped - cy_clamped;
            const float vz = pz - c.center[2];
            const float sum_r = safe_r + c.radius;
            const float d2 = vx * vx + vy * vy + vz * vz;
            if (d2 < sum_r * sum_r) {
                const float d = std::sqrt(d2);
                const float nx = (d > 1e-5f) ? vx / d : 1.0f;
                const float ny = (d > 1e-5f) ? vy / d : 0.0f;
                const float nz = (d > 1e-5f) ? vz / d : 0.0f;
                const float push = sum_r - d;
                px += nx * push;
                py += ny * push;
                pz += nz * push;
                collided = true;
                if (ny >= 0.55f) out_ground = true;
                else out_wall = true;
                if (out_tag.empty()) out_tag = c.tag;
            }
        }
    }

    return collided;
}

MoveAndSlideResult PhysWorld::MoveAndSlide(float x, float y, float z,
                                           float dx, float dy, float dz,
                                           float radius, float height, float step_height,
                                           uint32_t layer_mask) const {
    MoveAndSlideResult res{};
    float px = x;
    float py = y;
    float pz = z;

    const float move_len = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float max_step = std::max(0.05f, radius * 0.45f);
    const int substeps = std::clamp(static_cast<int>(std::ceil(move_len / max_step)), 1, 8);
    const float sx = dx / static_cast<float>(substeps);
    const float sy = dy / static_cast<float>(substeps);
    const float sz = dz / static_cast<float>(substeps);

    for (int step = 0; step < substeps; ++step) {
        // Horizontal move
        px += sx;
        pz += sz;
        bool step_ground = false;
        bool step_wall = false;
        std::string step_tag;
        ResolveCapsuleStep(px, py, pz, radius, height, layer_mask, step_ground, step_wall, step_tag);

        // Optional step-up when hitting a low wall/ledge
        if (step_wall && step_height > 0.02f) {
            float try_x = x + sx * static_cast<float>(step + 1);
            float try_y = py + step_height;
            float try_z = z + sz * static_cast<float>(step + 1);
            bool try_g = false, try_w = false;
            std::string try_tag;
            ResolveCapsuleStep(try_x, try_y, try_z, radius, height, layer_mask, try_g, try_w, try_tag);
            const float horiz_orig = (px - x) * (px - x) + (pz - z) * (pz - z);
            const float horiz_try = (try_x - x) * (try_x - x) + (try_z - z) * (try_z - z);
            if (!try_w && horiz_try > horiz_orig + 1e-4f) {
                // Settle back down onto step surface
                float settle_y = try_y - step_height;
                bool sg = false, sw = false;
                std::string stag;
                ResolveCapsuleStep(try_x, settle_y, try_z, radius, height, layer_mask, sg, sw, stag);
                if (!sw && settle_y <= try_y + 0.01f) {
                    px = try_x;
                    py = settle_y;
                    pz = try_z;
                    step_wall = false;
                    step_ground = step_ground || sg;
                    if (!stag.empty()) step_tag = stag;
                }
            }
        }

        // Vertical move
        py += sy;
        ResolveCapsuleStep(px, py, pz, radius, height, layer_mask, step_ground, step_wall, step_tag);

        res.hit_ground = res.hit_ground || step_ground;
        res.hit_wall = res.hit_wall || step_wall;
        if (res.hit_tag.empty() && !step_tag.empty()) res.hit_tag = step_tag;
    }

    res.nx = px;
    res.ny = py;
    res.nz = pz;
    return res;
}

PhysRaycastResult PhysWorld::Raycast(float ox, float oy, float oz,
                                     float dx, float dy, float dz,
                                     float max_dist, uint32_t layer_mask) const {
    PhysRaycastResult best;
    const float dlen = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dlen < 1e-6f || max_dist <= 0.0f) return best;
    const float ndx = dx / dlen;
    const float ndy = dy / dlen;
    const float ndz = dz / dlen;

    float best_t = max_dist;
    for (const auto& c : colliders_) {
        if ((c.layer & layer_mask) == 0) continue;

        float t = 0.0f;
        float n[3]{0.0f, 1.0f, 0.0f};
        bool hit = false;

        switch (c.type) {
            case ColliderType::Aabb:
                hit = RayVsAabb(ox, oy, oz, ndx, ndy, ndz, c.min_v, c.max_v, best_t, t, n);
                break;
            case ColliderType::Sphere:
                hit = RayVsSphere(ox, oy, oz, ndx, ndy, ndz, c.center, c.radius, best_t, t, n);
                break;
            case ColliderType::Capsule: {
                const float mn[3]{c.center[0] - c.radius, c.center[1] - c.half_height, c.center[2] - c.radius};
                const float mx[3]{c.center[0] + c.radius, c.center[1] + c.half_height, c.center[2] + c.radius};
                hit = RayVsAabb(ox, oy, oz, ndx, ndy, ndz, mn, mx, best_t, t, n);
                break;
            }
            case ColliderType::Plane: {
                const float denom = c.normal[0] * ndx + c.normal[1] * ndy + c.normal[2] * ndz;
                if (std::fabs(denom) > 1e-6f) {
                    const float num = c.plane_d - (c.normal[0] * ox + c.normal[1] * oy + c.normal[2] * oz);
                    const float pt = num / denom;
                    if (pt >= 0.0f && pt <= best_t) {
                        hit = true;
                        t = pt;
                        const float sign = (denom < 0.0f) ? 1.0f : -1.0f;
                        n[0] = c.normal[0] * sign;
                        n[1] = c.normal[1] * sign;
                        n[2] = c.normal[2] * sign;
                    }
                }
                break;
            }
        }

        if (hit && t <= best_t) {
            best_t = t;
            best.hit = true;
            best.dist = t;
            best.hx = ox + ndx * t;
            best.hy = oy + ndy * t;
            best.hz = oz + ndz * t;
            best.nx = n[0];
            best.ny = n[1];
            best.nz = n[2];
            best.tag = c.tag;
        }
    }

    return best;
}

}  // namespace myengine
