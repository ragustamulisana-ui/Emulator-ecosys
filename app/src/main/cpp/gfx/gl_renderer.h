#pragma once

#include "gfx/font_atlas.h"
#include <GLES3/gl3.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace myengine {

struct SpriteVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

struct GpuMesh {
    GLuint   vao = 0;
    GLuint   vbo = 0;
    GLuint   ebo = 0;
    uint32_t index_count = 0;
    bool     is_instanced = false;
    GLuint   instance_vbo = 0;
    uint32_t max_instances = 0;
    uint32_t active_instances = 0;
    bool     double_sided = false;
    float    alpha_cutout = 0.0f;
    float    bounds_min[3]{0.0f, 0.0f, 0.0f};
    float    bounds_max[3]{0.0f, 0.0f, 0.0f};
    // Per-instance stride: 16 floats (mat4 model) + 4 floats (RGBA tint) = 20 floats = 80 bytes
    static constexpr uint32_t kInstanceFloats = 20;
};

struct LoadedModelPart {
    uint32_t mesh_id = 0;
    uint32_t tex_id = 0;
    std::string name;
    bool double_sided = false;
    float alpha_cutout = 0.0f;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

struct ShadowCasterCmd {
    uint32_t mesh_id = 0;
    uint32_t tex_id = 0;
    uint32_t count = 1;
    bool is_single = false;
    float model_mat4[16]{};
};

struct FrameTarget {
    GLuint   fbo = 0;
    GLuint   color_tex = 0;
    GLuint   depth_stencil_rbo = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct RenderStats {
    uint32_t draw_calls = 0;
    uint32_t sprites_drawn = 0;
    uint32_t instances_drawn = 0;
    uint32_t main_width = 0;
    uint32_t main_height = 0;
    uint32_t light_width = 0;
    uint32_t light_height = 0;
};

class GlRenderer {
public:
    GlRenderer() = default;
    ~GlRenderer();

    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    bool Init(uint32_t surface_w, uint32_t surface_h, uint32_t internal_w, uint32_t internal_h);
    void Shutdown();

    void ResizeSurface(uint32_t surface_w, uint32_t surface_h);
    void SetInternalResolution(uint32_t internal_w, uint32_t internal_h);
    void SetPostProcess(bool enable_bloom, bool enable_cas, float cas_sharpness, float glow_strength = 0.85f);

    // --- 4-Pass Frame Lifecycle (Shadow + Main + Light + Screen) ---
    bool EnableShadows(bool enabled, uint32_t map_size = 512, float extent = 28.0f);
    void SetShadowFocus(float x, float y, float z, float extent = -1.0f);
    bool ShadowsEnabled() const { return shadows_enabled_ && shadow_fbo_ != 0; }
    void BeginShadowPass();
    void ReplayShadowCasters();
    void EndShadowPass();

    // Pass 1: Main FBO (internal resolution)
    void BeginMainPass(float r, float g, float b, float a);
    void EndMainPass();   // Calls glInvalidateFramebuffer() on depth/stencil before unbind (PowerVR TBDR!)

    // Pass 2: Light FBO (1/4 internal resolution, additive glow)
    void BeginLightPass();
    void EndLightPass();

    // Pass 3: Screen Pass (upscale + CAS sharpening + optional Color LUT)
    void ExecuteScreenPass();

    // --- Sprite Batcher (1 draw call per texture switch) ---
    void SetViewProj2D(const float mat4[16]);
    void SetViewProj3D(const float mat4[16]);
    void SetFrustumCulling(bool enabled) { frustum_culling_enabled_ = enabled; }
    void DrawSprite(uint32_t tex_id, float x, float y, float w, float h,
                    float u0, float v0, float u1, float v1,
                    float r, float g, float b, float a);
    void FlushSprites();

    // --- Resources ---
    uint32_t LoadTextureFromMemory(const uint8_t* bytes, size_t size, bool is_ktx, bool linear_filter, std::string* out_err);
    void     DestroyTexture(uint32_t tex_id);
    bool     SetColorLutTexture(uint32_t tex_id);

    uint32_t LoadMeshFromGltf(const uint8_t* bytes, size_t size, std::string* out_err);
    uint32_t CreateInstancedMesh(const uint8_t* gltf_bytes, size_t gltf_size, uint32_t max_instances, std::string* out_err);
    bool     LoadModelPartsFromGltf(const uint8_t* gltf_bytes, size_t gltf_size, uint32_t max_instances,
                                    std::vector<LoadedModelPart>& out_parts, std::string* out_err);
    bool     UpdateInstanceBuffer(uint32_t mesh_id, const float* instance_data, uint32_t float_count, uint32_t instance_count);
    void     SetMeshMaterial(uint32_t mesh_id, bool double_sided, float alpha_cutout);
    void     DrawInstanced(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id = 0, uint32_t override_count = 0, bool record_shadow = true);
    void     DrawMeshSingle(uint32_t mesh_id, const float model_mat4[16], uint32_t tex_id, uint32_t shader_id,
                            float r, float g, float b, float a);
    void     DrawBillboard(uint32_t tex_id, float wx, float wy, float wz, float w, float h,
                           float r, float g, float b, float a);
    void     DestroyMesh(uint32_t mesh_id);

    // --- Built-in Font Atlas & HUD Text Rendering (uses Sprite Batcher!) ---
    uint32_t LoadFontFromMemory(const uint8_t* ttf_bytes, size_t ttf_size, float pixel_height, std::string* out_err);
    void     DrawText(uint32_t font_id, const std::string& text, float x, float y, float scale,
                      float r, float g, float b, float a);
    float    MeasureTextWidth(uint32_t font_id, const std::string& text, float scale) const;
    void     SetFog(float r, float g, float b, float start_dist, float end_dist);
    void     SetLightDir(float x, float y, float z);
    void     SetSkyGradient(float tr, float tg, float tb, float hr, float hg, float hb, float br, float bg, float bb);
    void     ClearSkyGradient();

    // --- Custom ROM Shaders & Uniform Setters ---
    uint32_t CreateShader(const char* vert_src, const char* frag_src, std::string* out_err);
    void     UseShader(uint32_t shader_id);
    void     SetUniform1f(uint32_t shader_id, const char* name, float v);
    void     SetUniform2f(uint32_t shader_id, const char* name, float x, float y);
    void     SetUniform3f(uint32_t shader_id, const char* name, float x, float y, float z);
    void     SetUniform4f(uint32_t shader_id, const char* name, float x, float y, float z, float w);
    void     SetUniform1i(uint32_t shader_id, const char* name, int v);
    void     SetUniformMat4(uint32_t shader_id, const char* name, const float mat4[16]);

    // --- User FBO creation from Lua ---
    uint32_t CreateUserFbo(uint32_t width, uint32_t height, bool with_depth);
    void     BindUserFbo(uint32_t fbo_handle);
    void     DestroyUserFbo(uint32_t fbo_handle);

    const RenderStats& Stats() const { return stats_; }
    uint32_t WhiteTexture() const { return white_tex_; }
    uint32_t InternalWidth() const { return internal_w_; }
    uint32_t InternalHeight() const { return internal_h_; }

private:
    bool CreateFrameTarget(FrameTarget& target, uint32_t w, uint32_t h, bool with_depth_stencil);
    void DestroyFrameTarget(FrameTarget& target);
    bool CreateShadowTarget(uint32_t size);
    void DestroyShadowTarget();
    void UpdateLightViewProj();
    void ExtractFrustumPlanes(const float vp[16]);
    bool IsSphereInFrustum(float cx, float cy, float cz, float radius) const;
    uint32_t UploadCpuMesh(const struct CpuMeshData& cpu, uint32_t max_instances, bool double_sided, float alpha_cutout);
    void InvalidateDepthStencil(GLenum target_fbo);
    GLuint CompileProgram(const char* vert, const char* frag, std::string* out_err);
    void InitSpriteBatcher();
    void InitDefaultResources();
    void InitBuiltinFallbackFont();
    void DrawSkyPass();

    uint32_t surface_w_ = 1280;
    uint32_t surface_h_ = 720;
    uint32_t internal_w_ = 960;
    uint32_t internal_h_ = 540;

    bool  enable_bloom_ = true;
    bool  enable_cas_ = true;
    float cas_sharpness_ = 0.5f;
    float glow_strength_ = 0.85f;
    bool  in_light_pass_ = false;
    bool  in_shadow_pass_ = false;

    FrameTarget main_fbo_;
    FrameTarget light_fbo_;  // 1/4 internal resolution

    bool     shadows_enabled_ = false;
    GLuint   shadow_fbo_ = 0;
    GLuint   shadow_depth_tex_ = 0;
    uint32_t shadow_map_size_ = 512;
    float    shadow_focus_[3]{0.0f, 0.0f, 0.0f};
    float    shadow_extent_ = 28.0f;
    float    light_view_proj_[16]{};
    std::vector<ShadowCasterCmd> shadow_casters_;

    bool  frustum_culling_enabled_ = false;
    bool  has_view_proj_3d_ = false;
    float frustum_planes_[6][4]{};

    GLuint white_tex_ = 0;
    GLuint lut_tex_ = 0;
    GLuint screen_vao_ = 0;
    GLuint billboard_vao_ = 0;
    GLuint billboard_vbo_ = 0;

    GLuint sprite_prog_ = 0;
    GLuint instanced_prog_ = 0;
    GLuint shadow_prog_ = 0;
    GLuint screen_prog_ = 0;
    GLuint sky_prog_ = 0;
    GLuint billboard_prog_ = 0;

    // Sprite Batcher buffers (up to 2048 quads per flush)
    static constexpr uint32_t kMaxBatchQuads = 2048;
    GLuint sprite_vao_ = 0;
    GLuint sprite_vbo_ = 0;
    GLuint sprite_ebo_ = 0;
    GLuint current_sprite_tex_ = 0;
    std::vector<SpriteVertex> sprite_verts_;

    float view_proj_2d_[16]{};
    float view_proj_3d_[16]{};
    float light_dir_[3]{0.35f, 0.85f, 0.42f};
    float fog_color_[3]{0.05f, 0.08f, 0.12f};
    float fog_range_[2]{0.0f, 0.0f};  // disabled when end <= start
    bool  sky_enabled_ = false;
    float sky_top_[3]{0.16f, 0.45f, 0.82f};
    float sky_horizon_[3]{0.62f, 0.82f, 0.96f};
    float sky_bottom_[3]{0.20f, 0.28f, 0.22f};

    uint32_t next_handle_ = 1;
    std::unordered_map<uint32_t, GLuint> textures_;
    std::unordered_map<uint32_t, GpuMesh> meshes_;
    std::unordered_map<uint32_t, GLuint> shaders_;
    std::unordered_map<uint32_t, FrameTarget> user_fbos_;
    std::unordered_map<uint32_t, BitmapFont> fonts_;

    RenderStats stats_{};
    bool initialized_ = false;
};

}  // namespace myengine
