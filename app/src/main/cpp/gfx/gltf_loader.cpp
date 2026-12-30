#include "gfx/gltf_loader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if __has_include("cgltf.h")
#include "cgltf.h"
#define MYENGINE_HAS_CGLTF 1
#else
#define MYENGINE_HAS_CGLTF 0
#endif

namespace myengine {

#if MYENGINE_HAS_CGLTF
namespace {

inline void TransformPoint(const cgltf_float m[16], const float p[3], float out[3]) {
    out[0] = m[0] * p[0] + m[4] * p[1] + m[8]  * p[2] + m[12];
    out[1] = m[1] * p[0] + m[5] * p[1] + m[9]  * p[2] + m[13];
    out[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

inline void TransformDir(const cgltf_float m[16], const float n[3], float out[3]) {
    const float x = m[0] * n[0] + m[4] * n[1] + m[8]  * n[2];
    const float y = m[1] * n[0] + m[5] * n[1] + m[9]  * n[2];
    const float z = m[2] * n[0] + m[6] * n[1] + m[10] * n[2];
    const float len = std::sqrt(x * x + y * y + z * z);
    if (len > 1e-5f) {
        out[0] = x / len; out[1] = y / len; out[2] = z / len;
    } else {
        out[0] = 0.0f; out[1] = 1.0f; out[2] = 0.0f;
    }
}

void AppendPrimitive(
    const cgltf_primitive& prim,
    const cgltf_float* world_mat,
    CpuMeshData& out_mesh
) {
    const cgltf_accessor* pos_acc = nullptr;
    const cgltf_accessor* norm_acc = nullptr;
    const cgltf_accessor* uv_acc = nullptr;
    const cgltf_accessor* col_acc = nullptr;

    for (cgltf_size i = 0; i < prim.attributes_count; ++i) {
        const auto& attr = prim.attributes[i];
        if (attr.type == cgltf_attribute_type_position) pos_acc = attr.data;
        else if (attr.type == cgltf_attribute_type_normal) norm_acc = attr.data;
        else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uv_acc = attr.data;
        else if (attr.type == cgltf_attribute_type_color && attr.index == 0) col_acc = attr.data;
    }
    if (!pos_acc || pos_acc->count == 0) return;

    const uint32_t base_vertex = static_cast<uint32_t>(out_mesh.vertices.size());
    out_mesh.vertices.reserve(out_mesh.vertices.size() + pos_acc->count);

    for (cgltf_size v = 0; v < pos_acc->count; ++v) {
        MeshVertex mv{};
        float p_raw[3]{0, 0, 0};
        cgltf_accessor_read_float(pos_acc, v, p_raw, 3);
        float p[3]{p_raw[0], p_raw[1], p_raw[2]};
        if (world_mat) TransformPoint(world_mat, p_raw, p);
        mv.px = p[0]; mv.py = p[1]; mv.pz = p[2];

        for (int c = 0; c < 3; ++c) {
            out_mesh.bounds_min[c] = std::min(out_mesh.bounds_min[c], p[c]);
            out_mesh.bounds_max[c] = std::max(out_mesh.bounds_max[c], p[c]);
        }

        if (norm_acc) {
            float n_raw[3]{0, 1, 0};
            cgltf_accessor_read_float(norm_acc, v, n_raw, 3);
            float n[3]{n_raw[0], n_raw[1], n_raw[2]};
            if (world_mat) TransformDir(world_mat, n_raw, n);
            mv.nx = n[0]; mv.ny = n[1]; mv.nz = n[2];
        } else {
            mv.ny = 1.0f;
        }

        if (uv_acc) {
            float t[2]{0, 0};
            cgltf_accessor_read_float(uv_acc, v, t, 2);
            mv.u = t[0]; mv.v = t[1];
        }

        if (col_acc) {
            float c[4]{1.0f, 1.0f, 1.0f, 1.0f};
            const cgltf_size comps = (col_acc->type == cgltf_type_vec3) ? 3 : 4;
            cgltf_accessor_read_float(col_acc, v, c, comps);
            mv.r = c[0]; mv.g = c[1]; mv.b = c[2]; mv.a = c[3];
        }
        out_mesh.vertices.push_back(mv);
    }

    if (prim.indices) {
        out_mesh.indices.reserve(out_mesh.indices.size() + prim.indices->count);
        for (cgltf_size i = 0; i < prim.indices->count; ++i) {
            out_mesh.indices.push_back(base_vertex + static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i)));
        }
    } else {
        out_mesh.indices.reserve(out_mesh.indices.size() + pos_acc->count);
        for (cgltf_size i = 0; i < pos_acc->count; ++i) {
            out_mesh.indices.push_back(base_vertex + static_cast<uint32_t>(i));
        }
    }
}

}  // namespace
#endif

bool LoadGltfFromMemory(
    const uint8_t* bytes,
    size_t size,
    CpuMeshData& out_mesh,
    std::string* out_error
) {
#if MYENGINE_HAS_CGLTF
    if (!bytes || size == 0) {
        if (out_error) *out_error = "GLB buffer is empty";
        return false;
    }

    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result res = cgltf_parse(&options, bytes, size, &data);
    if (res != cgltf_result_success || !data) {
        if (out_error) *out_error = "cgltf_parse failed";
        return false;
    }

    res = cgltf_load_buffers(&options, data, nullptr);
    if (res != cgltf_result_success) {
        cgltf_free(data);
        if (out_error) *out_error = "cgltf_load_buffers failed (embedded GLB expected)";
        return false;
    }

    out_mesh = CpuMeshData{};
    for (int c = 0; c < 3; ++c) {
        out_mesh.bounds_min[c] = std::numeric_limits<float>::max();
        out_mesh.bounds_max[c] = std::numeric_limits<float>::lowest();
    }

    bool appended_any = false;
    // Prefer scene nodes so multi-part 3D models keep exact world hierarchy transforms
    if (data->nodes_count > 0) {
        for (cgltf_size n = 0; n < data->nodes_count; ++n) {
            const cgltf_node* node = &data->nodes[n];
            if (!node->mesh) continue;
            cgltf_float world[16]{};
            cgltf_node_transform_world(node, world);
            for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
                AppendPrimitive(node->mesh->primitives[p], world, out_mesh);
                appended_any = true;
            }
        }
    }

    if (!appended_any && data->meshes_count > 0) {
        for (cgltf_size m = 0; m < data->meshes_count; ++m) {
            for (cgltf_size p = 0; p < data->meshes[m].primitives_count; ++p) {
                AppendPrimitive(data->meshes[m].primitives[p], nullptr, out_mesh);
                appended_any = true;
            }
        }
    }

    cgltf_free(data);
    if (!appended_any || out_mesh.vertices.empty()) {
        if (out_error) *out_error = "GLB contains no valid mesh primitives";
        return false;
    }
    return true;
#else
    if (out_error) *out_error = "cgltf.h not installed in third_party/cgltf/";
    return false;
#endif
}

bool LoadGltfPartsFromMemory(
    const uint8_t* bytes,
    size_t size,
    std::vector<GltfPrimitivePart>& out_parts,
    std::string* out_error
) {
#if MYENGINE_HAS_CGLTF
    if (!bytes || size == 0) {
        if (out_error) *out_error = "GLB buffer is empty";
        return false;
    }

    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result res = cgltf_parse(&options, bytes, size, &data);
    if (res != cgltf_result_success || !data) {
        if (out_error) *out_error = "cgltf_parse failed";
        return false;
    }

    res = cgltf_load_buffers(&options, data, nullptr);
    if (res != cgltf_result_success) {
        cgltf_free(data);
        if (out_error) *out_error = "cgltf_load_buffers failed (embedded GLB expected)";
        return false;
    }

    out_parts.clear();
    auto push_prim = [&](const std::string& label, const cgltf_primitive& prim, const cgltf_float* world_mat) {
        GltfPrimitivePart part;
        part.name = label;
        for (int c = 0; c < 3; ++c) {
            part.mesh.bounds_min[c] = std::numeric_limits<float>::max();
            part.mesh.bounds_max[c] = std::numeric_limits<float>::lowest();
        }
        AppendPrimitive(prim, world_mat, part.mesh);
        if (part.mesh.vertices.empty()) return;

        if (prim.material) {
            const cgltf_material* mat = prim.material;
            part.double_sided = (mat->double_sided != 0);
            if (mat->alpha_mode == cgltf_alpha_mode_mask) {
                part.alpha_cutout = (mat->alpha_cutoff > 0.0f) ? mat->alpha_cutoff : 0.35f;
            }
            if (mat->has_pbr_metallic_roughness) {
                for (int c = 0; c < 4; ++c) {
                    part.base_color[c] = mat->pbr_metallic_roughness.base_color_factor[c];
                }
                const cgltf_texture* tex = mat->pbr_metallic_roughness.base_color_texture.texture;
                if (tex && tex->image && tex->image->buffer_view && tex->image->buffer_view->buffer &&
                    tex->image->buffer_view->buffer->data && tex->image->buffer_view->size > 0) {
                    const auto* bv = tex->image->buffer_view;
                    const auto* src = static_cast<const uint8_t*>(bv->buffer->data) + bv->offset;
                    part.embedded_image.assign(src, src + bv->size);
                }
            }
        }
        out_parts.push_back(std::move(part));
    };

    if (data->nodes_count > 0) {
        for (cgltf_size n = 0; n < data->nodes_count; ++n) {
            const cgltf_node* node = &data->nodes[n];
            if (!node->mesh) continue;
            cgltf_float world[16]{};
            cgltf_node_transform_world(node, world);
            std::string base_name = node->name ? node->name : (node->mesh->name ? node->mesh->name : ("part_" + std::to_string(n)));
            for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
                push_prim(base_name, node->mesh->primitives[p], world);
            }
        }
    }

    if (out_parts.empty() && data->meshes_count > 0) {
        for (cgltf_size m = 0; m < data->meshes_count; ++m) {
            std::string base_name = data->meshes[m].name ? data->meshes[m].name : ("mesh_" + std::to_string(m));
            for (cgltf_size p = 0; p < data->meshes[m].primitives_count; ++p) {
                push_prim(base_name, data->meshes[m].primitives[p], nullptr);
            }
        }
    }

    cgltf_free(data);
    if (out_parts.empty()) {
        if (out_error) *out_error = "GLB contains no valid mesh primitives";
        return false;
    }
    return true;
#else
    if (out_error) *out_error = "cgltf.h not installed in third_party/cgltf/";
    return false;
#endif
}

}  // namespace myengine
