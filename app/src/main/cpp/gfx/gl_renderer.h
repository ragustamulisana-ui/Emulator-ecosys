#pragma once

#include "gfx/font_atlas.h"
#include "gfx/gltf_loader.h"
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
    uint8_t  blend_mode = 0;    // 0 = opaque, 1 = alpha, 2 = additive
    bool     cast_shadow = true;
    bool     receive_shadow = true;
    bool     depth_write = true;
    float    uv_scroll[2]{0.0f, 0.0f};
    float    emissive[3]{0.0f, 0.0f, 0.0f};
    float    bounds_min[3]{0.0f, 0.0f, 0.0f};
    float    bounds_max[3]{0.0f, 0.0f, 0.0f};
    float    cull_radius = 0.0f;
    float    cull_max_dist = 0.0f;
    uint32_t lod1_mesh_id = 0;
    float    lod_switch_dist = 0.0f;
    float    lod_max_dist = 0.0f;
    uint32_t cpu_instance_count = 0;
    std::vector<float> cpu_instances;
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

struct PointLight {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float r = 1.0f, g = 0.9f, b = 0.7f;
    float radius = 8.0f;
    float intensity = 1.0f;
};

struct ParticleEmitterConfig {
    uint32_t tex_id = 0;
    uint32_t max_particles = 128;
    float emit_rate = 0.0f;
    float life_min = 0.5f;
    float life_max = 1.3f;
    float size_start = 0.35f;
    float size_end = 0.05f;
    float speed_min = 0.5f;
    float speed_max = 1.8f;
    float spread = 0.65f;
    float gravity = -1.2f;
    float dir[3]{0.0f, 1.0f, 0.0f};
    float color_start[4]{1.0f, 1.0f, 1.0f, 0.9f};
    float color_end[4]{1.0f, 1.0f, 1.0f, 0.0f};
    bool additive = false;
    bool active = true;
    float pos[3]{0.0f, 0.0f, 0.0f};
};

struct ParticleItem {
    bool alive = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f;
    float age = 0.0f;
    float life = 1.0f;
};

struct ParticleEmitterState {
    ParticleEmitterConfig cfg{};
    std::vector<ParticleItem> pool;
    float emit_accum = 0.0f;
};

struct GpuSkinnedPart {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    uint32_t index_count = 0;
    uint32_t tex_id = 0;
    int32_t attached_node = -1;
    bool double_sided = false;
    float alpha_cutout = 0.0f;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

struct AnimatedModelInstance {
    GltfAnimatedModel def;
    std::vector<GpuSkinnedPart> gpu_parts;
    std::vector<float> bone_matrices; // kMaxBones * 16 floats
    int cur_anim = -1;
    float cur_time = 0.0f;
    bool cur_loop = true;
    int prev_anim = -1;
    float prev_time = 0.0f;
    float blend_elapsed = 0.0f;
    float blend_duration = 0.0f;
    float speed = 1.0f;
    uint32_t vram_kb = 0;
};

struct ShadowCasterCmd {
    uint32_t mesh_id = 0;
    uint32_t tex_id = 0;
    uint32_t count = 1;
    bool is_single = false;
    bool is_skinned = false;
    float model_mat4[16]{};
};

struct FrameTarget {
    GLuint   fbo = 0;
    GLuint   color_tex = 0;
    GLuint   depth_stencil_rbo = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct BoundShaderTexture {
    std::string name;
    uint32_t slot = 2;
    uint32_t tex_id = 0;
};

struct RenderStats {
    uint32_t draw_calls = 0;
    uint32_t sprites_drawn = 0;
    uint32_t instances_drawn = 0;
    uint32_t triangles_drawn = 0;
    uint32_t shadow_triangles = 0;
    uint32_t tex_vram_kb = 0;
    uint32_t mesh_vram_kb = 0;
    uint32_t fbo_vram_kb = 0;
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

    bool Init(uint32_t surface_w, uint32_t surface_h, uint32_t internal_w, uint32_t internal_h,
              std::string* out_error = nullptr);
    void Shutdown();

    void ResizeSurface(uint32_t surface_w, uint32_t surface_h);
    void SetInternalResolution(uint32_t internal_w, uint32_t internal_h);
    void SetRenderScale(float scale, bool auto_adaptive = false, float target_fps = 60.0f);
    void SetQualityPreset(const std::string& preset);
    void UpdateDynamicScale(float current_fps, float dt);
    void SetPostProcess(bool enable_bloom, bool enable_cas, float cas_sharpness, float glow_strength = 0.85f);
    void SetPostFx(bool enable_bloom, float bloom_threshold, float bloom_intensity,
                   float cas_sharpness, float vignette, float exposure, float saturation,
                   int32_t lut_tex_id = -1);
    void SetFrameTime(float elapsed_sec) { elapsed_time_ = elapsed_sec; }

    // --- 4-Pass Frame Lifecycle (Shadow + Main + Light + Screen) ---
    bool EnableShadows(bool enabled, uint32_t map_size = 512, float extent = 28.0f);
    bool SetShadowParams(bool enabled, uint32_t map_size, float extent, float bias, float strength, uint32_t update_every_n_frames);
    void SetShadowFocus(float x, float y, float z, float extent = -1.0f);
    bool ShadowsEnabled() const { return shadows_enabled_ && shadow_fbo_ != 0; }
    bool ShouldRenderShadowPass() const;
    void BeginShadowPass();
    void ReplayShadowCasters();
    void EndShadowPass();

    // Pass 1: Main FBO (internal resolution)
    void BeginMainPass(float r, float g, float b, float a);
    void EndMainPass();   // Draws particles + calls glInvalidateFramebuffer() before unbind

    // Pass 2: Light FBO (1/4 internal resolution, additive glow)
    void BeginLightPass();
    void EndLightPass();

    // Pass 3: Screen Pass (upscale + CAS sharpening + Post-FX + optional Color LUT)
    void ExecuteScreenPass();

    // --- Camera, Lighting & Atmosphere ---
    void SetViewProj2D(const float mat4[16]);
    void SetViewProj3D(const float mat4[16]);
    void SetCameraPos(float x, float y, float z);
    void SetSunColor(float r, float g, float b);
    void SetAmbientColor(float r, float g, float b);
    void SetPointLights(const std::vector<PointLight>& lights);
    void SetSunDisc(float dx, float dy, float dz, float size_deg, float r, float g, float b, float halo_intensity);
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
    void     SetMeshMaterialState(uint32_t mesh_id, bool double_sided, float alpha_cutout,
                                  uint8_t blend_mode, bool cast_shadow, bool receive_shadow,
                                  bool depth_write, float uv_scroll_x, float uv_scroll_y,
                                  float em_r, float em_g, float em_b);
    void     SetInstanceCullRadius(uint32_t mesh_id, float radius, float max_dist = 0.0f);
    void     SetLodChain(uint32_t lod0_id, uint32_t lod1_id, float switch_dist, float max_dist = 0.0f);
    bool     ScreenToRay(float nx, float ny, const float* custom_vp, float out_origin[3], float out_dir[3]) const;
    void     DrawInstanced(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id = 0, uint32_t override_count = 0, bool record_shadow = true);
    void     DrawMeshSingle(uint32_t mesh_id, const float model_mat4[16], uint32_t tex_id, uint32_t shader_id,
                            float r, float g, float b, float a);
    void     DrawBillboard(uint32_t tex_id, float wx, float wy, float wz, float w, float h,
                           float r, float g, float b, float a);
    void     DestroyMesh(uint32_t mesh_id);

    // --- Skeletal / Animated glTF Models ---
    uint32_t LoadAnimatedModelFromMemory(const uint8_t* bytes, size_t size, std::string* out_err);
    void     PlayAnim(uint32_t model_id, const std::string& anim_name, bool loop = true, float blend_sec = 0.2f);
    void     SetAnimSpeed(uint32_t model_id, float speed);
    std::vector<std::string> GetAnimNames(uint32_t model_id) const;
    void     UpdateAnimations(float dt);
    void     DrawAnimatedModel(uint32_t model_id, const float model_mat4[16], uint32_t tex_override = 0,
                               uint32_t shader_id = 0, float r = 1.0f, float g = 1.0f, float b = 1.0f, float a = 1.0f);
    void     DestroyAnimatedModel(uint32_t model_id);

    // --- Native 3D Particle System (fx.*) ---
    uint32_t CreateParticleEmitter(const ParticleEmitterConfig& cfg);
    void     BurstParticles(uint32_t emitter_id, float x, float y, float z, uint32_t count);
    void     SetParticleEmitterPos(uint32_t emitter_id, float x, float y, float z);
    void     SetParticleEmitterActive(uint32_t emitter_id, bool active);
    void     DestroyParticleEmitter(uint32_t emitter_id);
    void     UpdateParticles(float dt);
    void     DrawParticles();

    // --- Built-in Font Atlas & HUD Text Rendering (uses Sprite Batcher!) ---
    uint32_t LoadFontFromMemory(const uint8_t* ttf_bytes, size_t ttf_size, float pixel_height, std::string* out_err);
    void     DestroyFont(uint32_t font_id);
    void     DrawText(uint32_t font_id, const std::string& text, float x, float y, float scale,
                      float r, float g, float b, float a);
    float    MeasureTextWidth(uint32_t font_id, const std::string& text, float scale) const;
    void     ClearUnusedResources();
    void     SetFog(float r, float g, float b, float start_dist, float end_dist);
    void     SetLightDir(float x, float y, float z);
    void     SetSkyGradient(float tr, float tg, float tb, float hr, float hg, float hb, float br, float bg, float bb);
    void     ClearSkyGradient();

    // --- Custom ROM Shaders & Uniform Setters ---
    uint32_t CreateShader(const char* vert_src, const char* frag_src, std::string* out_err);
    void     DestroyShader(uint32_t shader_id);
    void     UseShader(uint32_t shader_id);
    void     SetUniform1f(uint32_t shader_id, const char* name, float v);
    void     SetUniform2f(uint32_t shader_id, const char* name, float x, float y);
    void     SetUniform3f(uint32_t shader_id, const char* name, float x, float y, float z);
    void     SetUniform4f(uint32_t shader_id, const char* name, float x, float y, float z, float w);
    void     SetUniform1i(uint32_t shader_id, const char* name, int v);
    void     SetUniformMat4(uint32_t shader_id, const char* name, const float mat4[16]);
    void     SetUniformTexture(uint32_t shader_id, const char* name, uint32_t slot, uint32_t tex_id);

    // --- User FBO creation from Lua ---
    uint32_t CreateUserFbo(uint32_t width, uint32_t height, bool with_depth);
    void     BindUserFbo(uint32_t fbo_handle);
    void     DestroyUserFbo(uint32_t fbo_handle);

    const RenderStats& Stats() const { return stats_; }
    uint32_t WhiteTexture() const { return white_tex_; }
    uint32_t InternalWidth() const { return internal_w_; }
    uint32_t InternalHeight() const { return internal_h_; }
    uint32_t SurfaceWidth() const { return surface_w_; }
    uint32_t SurfaceHeight() const { return surface_h_; }
    const std::string& GlVendor() const { return gl_vendor_; }
    const std::string& GlRendererName() const { return gl_renderer_; }
    const std::string& GlVersion() const { return gl_version_; }
    bool SupportsAstc() const { return astc_supported_; }

private:
    bool CreateFrameTarget(FrameTarget& target, uint32_t w, uint32_t h, bool with_depth_stencil,
                           std::string* out_error = nullptr);
    void DestroyFrameTarget(FrameTarget& target);
    bool CreateShadowTarget(uint32_t size);
    void DestroyShadowTarget();
    void UpdateLightViewProj();
    uint32_t ComputeFboVramKb() const;
    void ExtractFrustumPlanes(const float vp[16]);
    bool IsSphereInFrustum(float cx, float cy, float cz, float radius) const;
    uint32_t UploadCpuMesh(const CpuMeshData& cpu, uint32_t max_instances, bool double_sided, float alpha_cutout);
    void BindCommonLightingUniforms(GLuint prog, uint32_t shader_id, bool receive_shadow,
                                    float alpha_cutout, float uv_sx, float uv_sy, const float emissive[3]);
    void EvaluateAnimatedPose(AnimatedModelInstance& inst);
    void InvalidateDepthStencil(GLenum target_fbo);
    GLuint CompileProgram(const char* vert, const char* frag, std::string* out_err);
    void InitSpriteBatcher();
    void InitDefaultResources();
    void InitBuiltinFallbackFont();
    void DrawSkyPass();

    void ComputeAdaptiveBaseSize(uint32_t req_w, uint32_t req_h);
    void ApplyScaledInternalResolution(float scale);
    void DrawInstancedInternal(uint32_t mesh_id, const GpuMesh& m, uint32_t count,
                               uint32_t tex_id, uint32_t shader_id, bool record_shadow);

    uint32_t surface_w_ = 1280;
    uint32_t surface_h_ = 720;
    uint32_t req_internal_w_ = 960;
    uint32_t req_internal_h_ = 540;
    bool     adaptive_aspect_ = true;
    uint32_t base_internal_w_ = 960;
    uint32_t base_internal_h_ = 540;
    uint32_t internal_w_ = 960;
    uint32_t internal_h_ = 540;
    float    render_scale_ = 1.0f;
    bool     auto_render_scale_ = false;
    float    target_render_fps_ = 60.0f;
    float    scale_eval_accum_ = 0.0f;
    std::vector<float> cull_scratch_lod0_;
    std::vector<float> cull_scratch_lod1_;

    bool  enable_bloom_ = true;
    bool  enable_cas_ = true;
    float cas_sharpness_ = 0.5f;
    float glow_strength_ = 0.85f;
    float bloom_threshold_ = 0.0f;
    float vignette_ = 0.0f;
    float exposure_ = 1.0f;
    float saturation_ = 1.0f;
    float elapsed_time_ = 0.0f;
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
    float    shadow_bias_ = 0.0025f;
    float    shadow_strength_ = 0.72f;
    uint32_t shadow_update_interval_ = 1;
    uint32_t shadow_frame_counter_ = 0;
    bool     shadow_dirty_ = true;
    uint32_t last_shadow_triangles_ = 0;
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
    GLuint skinned_prog_ = 0;
    GLuint shadow_prog_ = 0;
    GLuint shadow_skinned_prog_ = 0;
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
    float camera_pos_[3]{0.0f, 0.0f, 0.0f};
    float light_dir_[3]{0.35f, 0.85f, 0.42f};
    float sun_color_[3]{1.0f, 1.0f, 1.0f};
    float ambient_color_[3]{0.30f, 0.30f, 0.30f};
    float fog_color_[3]{0.05f, 0.08f, 0.12f};
    float fog_range_[2]{0.0f, 0.0f};  // disabled when end <= start

    std::vector<PointLight> point_lights_;

    bool  sky_enabled_ = false;
    float sky_top_[3]{0.16f, 0.45f, 0.82f};
    float sky_horizon_[3]{0.62f, 0.82f, 0.96f};
    float sky_bottom_[3]{0.20f, 0.28f, 0.22f};
    bool  sun_disc_enabled_ = false;
    float sun_disc_dir_[3]{0.35f, 0.65f, 0.42f};
    float sun_disc_cos_ = 0.9985f;
    float sun_disc_color_[3]{1.0f, 0.92f, 0.72f};
    float sun_disc_halo_ = 0.35f;

    std::string gl_vendor_;
    std::string gl_renderer_;
    std::string gl_version_;
    bool astc_supported_ = false;

    uint32_t next_handle_ = 1;
    uint32_t rng_state_ = 0x12345678u;
    std::unordered_map<uint32_t, GLuint> textures_;
    std::unordered_map<uint32_t, uint32_t> texture_vram_kb_;
    uint32_t total_tex_vram_kb_ = 0;
    std::unordered_map<uint32_t, GpuMesh> meshes_;
    std::unordered_map<uint32_t, uint32_t> mesh_vram_kb_;
    uint32_t total_mesh_vram_kb_ = 0;
    std::unordered_map<uint32_t, AnimatedModelInstance> animated_models_;
    std::unordered_map<uint32_t, ParticleEmitterState> emitters_;
    std::unordered_map<uint32_t, GLuint> shaders_;
    std::unordered_map<uint32_t, std::vector<BoundShaderTexture>> shader_textures_;
    std::unordered_map<uint32_t, FrameTarget> user_fbos_;
    std::unordered_map<uint32_t, BitmapFont> fonts_;

    RenderStats stats_{};
    bool initialized_ = false;
};

}  // namespace myengine
