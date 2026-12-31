#include "gfx/gl_renderer.h"
#include "core/log.h"
#include "gfx/gltf_loader.h"
#include "gfx/ktx_loader.h"
#include "gfx/shaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#if __has_include("stb_image.h")
#include "stb_image.h"
#define MYENGINE_HAS_STB_IMAGE 1
#else
#define MYENGINE_HAS_STB_IMAGE 0
#endif

namespace myengine {

namespace {

void SetOrtho(float out[16], float left, float right, float bottom, float top, float znear, float zfar) {
    std::memset(out, 0, sizeof(float) * 16);
    out[0]  = 2.0f / (right - left);
    out[5]  = 2.0f / (top - bottom);
    out[10] = -2.0f / (zfar - znear);
    out[12] = -(right + left) / (right - left);
    out[13] = -(top + bottom) / (top - bottom);
    out[14] = -(zfar + znear) / (zfar - znear);
    out[15] = 1.0f;
}

void SetIdentity(float out[16]) {
    std::memset(out, 0, sizeof(float) * 16);
    out[0] = out[5] = out[10] = out[15] = 1.0f;
}

void MulMat4(float out[16], const float a[16], const float b[16]) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
}

void SetLookAt(float out[16], float ex, float ey, float ez, float tx, float ty, float tz, float ux, float uy, float uz) {
    float fx = tx - ex, fy = ty - ey, fz = tz - ez;
    float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (flen < 1e-6f) { fz = -1.0f; flen = 1.0f; }
    fx /= flen; fy /= flen; fz /= flen;
    if (std::fabs(fx * ux + fy * uy + fz * uz) > 0.99f) { ux = 0.0f; uy = 0.0f; uz = 1.0f; }
    float sx = fy * uz - fz * uy;
    float sy = fz * ux - fx * uz;
    float sz = fx * uy - fy * ux;
    float slen = std::sqrt(sx * sx + sy * sy + sz * sz);
    if (slen < 1e-6f) { sx = 1.0f; sy = 0.0f; sz = 0.0f; slen = 1.0f; }
    sx /= slen; sy /= slen; sz /= slen;
    const float rx = sy * fz - sz * fy;
    const float ry = sz * fx - sx * fz;
    const float rz = sx * fy - sy * fx;
    out[0] = sx;  out[4] = sy;  out[8]  = sz;  out[12] = -(sx * ex + sy * ey + sz * ez);
    out[1] = rx;  out[5] = ry;  out[9]  = rz;  out[13] = -(rx * ex + ry * ey + rz * ez);
    out[2] = -fx; out[6] = -fy; out[10] = -fz; out[14] = (fx * ex + fy * ey + fz * ez);
    out[3] = 0.0f; out[7] = 0.0f; out[11] = 0.0f; out[15] = 1.0f;
}

bool InvertMat4(const float m[16], float invOut[16]) {
    float inv[16];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-8f) {
        SetIdentity(invOut);
        return false;
    }
    const float invDet = 1.0f / det;
    for (int i = 0; i < 16; ++i) invOut[i] = inv[i] * invDet;
    return true;
}

void QuatSlerp(const float a[4], const float b[4], float t, float out[4]) {
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    float dot = a[0]*bx + a[1]*by + a[2]*bz + a[3]*bw;
    if (dot < 0.0f) {
        dot = -dot;
        bx = -bx; by = -by; bz = -bz; bw = -bw;
    }
    float s0, s1;
    if (dot > 0.9995f) {
        s0 = 1.0f - t;
        s1 = t;
    } else {
        const float omega = std::acos(std::clamp(dot, -1.0f, 1.0f));
        const float sinOmega = std::sin(omega);
        s0 = std::sin((1.0f - t) * omega) / sinOmega;
        s1 = std::sin(t * omega) / sinOmega;
    }
    out[0] = s0 * a[0] + s1 * bx;
    out[1] = s0 * a[1] + s1 * by;
    out[2] = s0 * a[2] + s1 * bz;
    out[3] = s0 * a[3] + s1 * bw;
    const float len = std::sqrt(out[0]*out[0] + out[1]*out[1] + out[2]*out[2] + out[3]*out[3]);
    if (len > 1e-6f) {
        out[0] /= len; out[1] /= len; out[2] /= len; out[3] /= len;
    } else {
        out[0] = 0.0f; out[1] = 0.0f; out[2] = 0.0f; out[3] = 1.0f;
    }
}

void ComposeTRS(const float t[3], const float q[4], const float s[3], float out[16]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    out[0]  = (1.0f - 2.0f * (yy + zz)) * s[0];
    out[1]  = (2.0f * (xy + wz)) * s[0];
    out[2]  = (2.0f * (xz - wy)) * s[0];
    out[3]  = 0.0f;
    out[4]  = (2.0f * (xy - wz)) * s[1];
    out[5]  = (1.0f - 2.0f * (xx + zz)) * s[1];
    out[6]  = (2.0f * (yz + wx)) * s[1];
    out[7]  = 0.0f;
    out[8]  = (2.0f * (xz + wy)) * s[2];
    out[9]  = (2.0f * (yz - wx)) * s[2];
    out[10] = (1.0f - 2.0f * (xx + yy)) * s[2];
    out[11] = 0.0f;
    out[12] = t[0];
    out[13] = t[1];
    out[14] = t[2];
    out[15] = 1.0f;
}

GLuint CompileStage(GLenum type, const char* src, std::string* out_err) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(s, GL_INFO_LOG_LENGTH, &len);
        std::string msg(static_cast<size_t>(std::max(1, len)), '\0');
        glGetShaderInfoLog(s, len, nullptr, msg.data());
        if (out_err) *out_err = msg;
        LOGE("Shader compile error: %s", msg.c_str());
        glDeleteShader(s);
        return 0;
    }
    return s;
}

}  // namespace

GlRenderer::~GlRenderer() {
    Shutdown();
}

static std::string TrimGlLog(std::string s) {
    while (!s.empty() && (s.back() == '\0' || s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    return s;
}

bool GlRenderer::Init(uint32_t surface_w, uint32_t surface_h, uint32_t internal_w, uint32_t internal_h,
                      std::string* out_error) {
    Shutdown();
    surface_w_ = std::max(1u, surface_w);
    surface_h_ = std::max(1u, surface_h);
    ComputeAdaptiveBaseSize(internal_w, internal_h);
    internal_w_ = base_internal_w_;
    internal_h_ = base_internal_h_;
    render_scale_ = 1.0f;
    auto_render_scale_ = false;
    target_render_fps_ = 60.0f;
    scale_eval_accum_ = 0.0f;

    const char* gv = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* gr = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* gver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    gl_vendor_ = gv ? gv : "Unknown";
    gl_renderer_ = gr ? gr : "Unknown";
    gl_version_ = gver ? gver : "OpenGL ES 3.0";

    GLint max_vert_uniforms = 0;
    glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &max_vert_uniforms);
    LOGI("GL info: %s | %s | %s | GL_MAX_VERTEX_UNIFORM_VECTORS=%d",
         gl_vendor_.c_str(), gl_renderer_.c_str(), gl_version_.c_str(), max_vert_uniforms);

    auto compile_named = [&](const char* name, const char* vert, const char* frag, GLuint* out_prog, bool required) -> bool {
        std::string err;
        GLuint prog = CompileProgram(vert, frag, &err);
        if (!prog) {
            err = TrimGlLog(std::move(err));
            const std::string detail = std::string("Shader '") + name + "' failed: " + (err.empty() ? "unknown error" : err);
            LOGE("%s", detail.c_str());
            if (required) {
                if (out_error) *out_error = detail;
                return false;
            }
            *out_prog = 0;
            return true;
        }
        *out_prog = prog;
        return true;
    };

    if (!compile_named("sprite", shaders::kSpriteVert, shaders::kSpriteFrag, &sprite_prog_, true) ||
        !compile_named("instanced", shaders::kInstancedVert, shaders::kInstancedFrag, &instanced_prog_, true) ||
        !compile_named("skinned", shaders::kSkinnedVert, shaders::kInstancedFrag, &skinned_prog_, false) ||
        !compile_named("shadow", shaders::kShadowVert, shaders::kShadowFrag, &shadow_prog_, true) ||
        !compile_named("shadow_skinned", shaders::kShadowSkinnedVert, shaders::kShadowFrag, &shadow_skinned_prog_, false) ||
        !compile_named("screen", shaders::kScreenVert, shaders::kScreenFrag, &screen_prog_, true) ||
        !compile_named("sky", shaders::kSkyVert, shaders::kSkyFrag, &sky_prog_, true) ||
        !compile_named("billboard", shaders::kBillboardVert, shaders::kBillboardFrag, &billboard_prog_, true)) {
        return false;
    }

    InitDefaultResources();
    InitBuiltinFallbackFont();
    InitSpriteBatcher();

    // Pass 1: Main FBO (internal resolution)
    std::string fbo_err;
    if (!CreateFrameTarget(main_fbo_, internal_w_, internal_h_, true, &fbo_err)) {
        char buf[192];
        std::snprintf(buf, sizeof(buf), "Main FBO %ux%u incomplete: %s",
                      internal_w_, internal_h_, fbo_err.empty() ? "unknown" : fbo_err.c_str());
        LOGE("%s", buf);
        if (out_error) *out_error = buf;
        return false;
    }

    // Pass 2: Light FBO (1/4 resolution for additive glow — saves huge PowerVR fillrate)
    const uint32_t lw = std::max(64u, internal_w_ / 4u);
    const uint32_t lh = std::max(36u, internal_h_ / 4u);
    fbo_err.clear();
    if (!CreateFrameTarget(light_fbo_, lw, lh, false, &fbo_err)) {
        char buf[192];
        std::snprintf(buf, sizeof(buf), "Light FBO %ux%u incomplete: %s",
                      lw, lh, fbo_err.empty() ? "unknown" : fbo_err.c_str());
        LOGE("%s", buf);
        if (out_error) *out_error = buf;
        return false;
    }

    SetOrtho(view_proj_2d_, 0.0f, static_cast<float>(internal_w_), static_cast<float>(internal_h_), 0.0f, -1.0f, 1.0f);
    SetIdentity(view_proj_3d_);
    UpdateLightViewProj();
    has_view_proj_3d_ = false;
    frustum_culling_enabled_ = false;
    shadows_enabled_ = false;

    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    astc_supported_ = SupportsAstcLdr();

    initialized_ = true;
    LOGI("GlRenderer initialized (%s | %s): surface=%ux%u, mainFBO=%ux%u, lightFBO=%ux%u, ASTC=%d, skinned=%d",
         gl_renderer_.c_str(), gl_version_.c_str(),
         surface_w_, surface_h_, internal_w_, internal_h_, lw, lh,
         astc_supported_ ? 1 : 0, skinned_prog_ ? 1 : 0);
    return true;
}

void GlRenderer::Shutdown() {
    for (auto& [_, tex] : textures_) glDeleteTextures(1, &tex);
    textures_.clear();
    texture_vram_kb_.clear();
    total_tex_vram_kb_ = 0;

    for (auto& [_, m] : meshes_) {
        if (m.instance_vbo) glDeleteBuffers(1, &m.instance_vbo);
        if (m.ebo) glDeleteBuffers(1, &m.ebo);
        if (m.vbo) glDeleteBuffers(1, &m.vbo);
        if (m.vao) glDeleteVertexArrays(1, &m.vao);
    }
    meshes_.clear();
    mesh_vram_kb_.clear();
    total_mesh_vram_kb_ = 0;

    for (auto& [_, am] : animated_models_) {
        for (const auto& gp : am.gpu_parts) {
            if (gp.ebo) glDeleteBuffers(1, &gp.ebo);
            if (gp.vbo) glDeleteBuffers(1, &gp.vbo);
            if (gp.vao) glDeleteVertexArrays(1, &gp.vao);
        }
    }
    animated_models_.clear();
    emitters_.clear();
    point_lights_.clear();

    for (auto& [_, p] : shaders_) glDeleteProgram(p);
    shaders_.clear();
    shader_textures_.clear();

    for (auto& [_, f] : user_fbos_) DestroyFrameTarget(f);
    user_fbos_.clear();
    fonts_.clear();

    DestroyFrameTarget(main_fbo_);
    DestroyFrameTarget(light_fbo_);
    DestroyShadowTarget();

    if (sprite_ebo_) glDeleteBuffers(1, &sprite_ebo_);
    if (sprite_vbo_) glDeleteBuffers(1, &sprite_vbo_);
    if (sprite_vao_) glDeleteVertexArrays(1, &sprite_vao_);
    if (billboard_vbo_) glDeleteBuffers(1, &billboard_vbo_);
    if (billboard_vao_) glDeleteVertexArrays(1, &billboard_vao_);
    if (screen_vao_) glDeleteVertexArrays(1, &screen_vao_);
    if (sprite_prog_) glDeleteProgram(sprite_prog_);
    if (instanced_prog_) glDeleteProgram(instanced_prog_);
    if (skinned_prog_) glDeleteProgram(skinned_prog_);
    if (shadow_prog_) glDeleteProgram(shadow_prog_);
    if (shadow_skinned_prog_) glDeleteProgram(shadow_skinned_prog_);
    if (screen_prog_) glDeleteProgram(screen_prog_);
    if (sky_prog_) glDeleteProgram(sky_prog_);
    if (billboard_prog_) glDeleteProgram(billboard_prog_);
    if (white_tex_) glDeleteTextures(1, &white_tex_);

    sprite_ebo_ = sprite_vbo_ = sprite_vao_ = screen_vao_ = billboard_vao_ = billboard_vbo_ = 0;
    sprite_prog_ = instanced_prog_ = skinned_prog_ = shadow_prog_ = shadow_skinned_prog_ = screen_prog_ = sky_prog_ = billboard_prog_ = 0;
    white_tex_ = lut_tex_ = 0;
    sprite_verts_.clear();
    cull_scratch_lod0_.clear();
    cull_scratch_lod1_.clear();
    shadow_casters_.clear();
    shadows_enabled_ = false;
    shadow_dirty_ = true;
    shadow_frame_counter_ = 0;
    last_shadow_triangles_ = 0;
    sun_disc_enabled_ = false;
    initialized_ = false;
}

void GlRenderer::InitDefaultResources() {
    glGenVertexArrays(1, &screen_vao_);

    const uint8_t white_px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_tex_);
    glBindTexture(GL_TEXTURE_2D, white_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white_px);
    glBindTexture(GL_TEXTURE_2D, 0);

    // Centered unit quad for camera-facing 3D billboards
    const float quad_verts[24] = {
        -0.5f, -0.5f, 0.0f, 1.0f,
         0.5f, -0.5f, 1.0f, 1.0f,
         0.5f,  0.5f, 1.0f, 0.0f,
         0.5f,  0.5f, 1.0f, 0.0f,
        -0.5f,  0.5f, 0.0f, 0.0f,
        -0.5f, -0.5f, 0.0f, 1.0f,
    };
    glGenVertexArrays(1, &billboard_vao_);
    glBindVertexArray(billboard_vao_);
    glGenBuffers(1, &billboard_vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, billboard_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad_verts), quad_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);
}

void GlRenderer::InitBuiltinFallbackFont() {
    // Compact 5x7 ASCII bitmap font (32..126) baked into font_id = 0 so gfx.draw_text(0, ...)
    // always renders readable HUD text even if a ROM has not loaded a .ttf font.
    static const uint8_t kFont5x7[95][5] = {
        {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
        {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
        {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
        {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
        {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
        {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
        {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
        {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
        {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
        {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
        {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
        {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
        {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
        {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
        {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
        {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
        {0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},{0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},
        {0x38,0x44,0x44,0x48,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
        {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
        {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
        {0x7C,0x14,0x14,0x14,0x08},{0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
        {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
        {0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
        {0x00,0x00,0x7F,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x08,0x04,0x08,0x10,0x08}
    };

    const int cols = 16, rows = 6, cell = 8;
    const int aw = cols * cell, ah = rows * cell; // 128 x 48
    std::vector<uint8_t> rgba(static_cast<size_t>(aw * ah * 4), 0);

    BitmapFont font{};
    font.pixel_height = 14.0f;
    font.ascent = 14.0f;
    font.line_height = 18.0f;
    font.first_char = 32;
    font.char_count = 95;
    font.glyphs.resize(95);

    for (int idx = 0; idx < 95; ++idx) {
        const int gx = (idx % cols) * cell;
        const int gy = (idx / cols) * cell;
        for (int cx = 0; cx < 5; ++cx) {
            const uint8_t bits = kFont5x7[idx][cx];
            for (int cy = 0; cy < 7; ++cy) {
                if ((bits >> cy) & 1) {
                    const size_t px = static_cast<size_t>((gy + cy) * aw + (gx + cx));
                    rgba[px * 4 + 0] = 255;
                    rgba[px * 4 + 1] = 255;
                    rgba[px * 4 + 2] = 255;
                    rgba[px * 4 + 3] = 255;
                }
            }
        }
        BakedGlyph g{};
        g.u0 = static_cast<float>(gx) / static_cast<float>(aw);
        g.v0 = static_cast<float>(gy) / static_cast<float>(ah);
        g.u1 = static_cast<float>(gx + 5) / static_cast<float>(aw);
        g.v1 = static_cast<float>(gy + 7) / static_cast<float>(ah);
        g.x0 = 0.0f;
        g.y0 = -14.0f;
        g.x1 = 10.0f;
        g.y1 = 0.0f;
        g.x_advance = 12.0f;
        g.valid = true;
        font.glyphs[static_cast<size_t>(idx)] = g;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, aw, ah, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    const uint32_t tex_handle = next_handle_++;
    textures_[tex_handle] = tex;
    font.tex_handle = tex_handle;
    fonts_[0] = std::move(font);
}

void GlRenderer::InitSpriteBatcher() {
    sprite_verts_.reserve(kMaxBatchQuads * 4);

    glGenVertexArrays(1, &sprite_vao_);
    glBindVertexArray(sprite_vao_);

    glGenBuffers(1, &sprite_vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, sprite_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(kMaxBatchQuads * 4 * sizeof(SpriteVertex)), nullptr, GL_DYNAMIC_DRAW);

    std::vector<uint16_t> indices(kMaxBatchQuads * 6);
    for (uint32_t i = 0; i < kMaxBatchQuads; ++i) {
        const uint16_t v = static_cast<uint16_t>(i * 4);
        indices[i * 6 + 0] = v + 0;
        indices[i * 6 + 1] = v + 1;
        indices[i * 6 + 2] = v + 2;
        indices[i * 6 + 3] = v + 2;
        indices[i * 6 + 4] = v + 3;
        indices[i * 6 + 5] = v + 0;
    }

    glGenBuffers(1, &sprite_ebo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sprite_ebo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint16_t)), indices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(sizeof(float) * 2));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(SpriteVertex), reinterpret_cast<void*>(sizeof(float) * 4));

    glBindVertexArray(0);
}

bool GlRenderer::CreateFrameTarget(FrameTarget& target, uint32_t w, uint32_t h, bool with_depth_stencil,
                                   std::string* out_error) {
    DestroyFrameTarget(target);
    target.width = w;
    target.height = h;

    glGenFramebuffers(1, &target.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);

    glGenTextures(1, &target.color_tex);
    glBindTexture(GL_TEXTURE_2D, target.color_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_tex, 0);

    GLenum status = GL_FRAMEBUFFER_COMPLETE;
    if (with_depth_stencil) {
        struct DepthCandidate {
            GLenum format;
            GLenum attachment;
            const char* name;
        };
        const DepthCandidate candidates[] = {
            {GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL_ATTACHMENT, "DEPTH24_STENCIL8"},
            {GL_DEPTH_COMPONENT24, GL_DEPTH_ATTACHMENT, "DEPTH_COMPONENT24"},
            {GL_DEPTH_COMPONENT16, GL_DEPTH_ATTACHMENT, "DEPTH_COMPONENT16"},
        };
        glGenRenderbuffers(1, &target.depth_stencil_rbo);
        glBindRenderbuffer(GL_RENDERBUFFER, target.depth_stencil_rbo);
        bool depth_ok = false;
        for (const auto& c : candidates) {
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
            glRenderbufferStorage(GL_RENDERBUFFER, c.format, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, c.attachment, GL_RENDERBUFFER, target.depth_stencil_rbo);
            status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (status == GL_FRAMEBUFFER_COMPLETE) {
                LOGI("FBO %ux%u using %s", w, h, c.name);
                depth_ok = true;
                break;
            }
            LOGE("FBO %ux%u attempt %s failed: status=0x%x", w, h, c.name, static_cast<unsigned>(status));
        }
        if (!depth_ok && out_error) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "status=0x%x (depth formats rejected)", static_cast<unsigned>(status));
            *out_error = buf;
        }
    } else {
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (status != GL_FRAMEBUFFER_COMPLETE && out_error) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "status=0x%x", static_cast<unsigned>(status));
            *out_error = buf;
        }
    }

    const bool ok = (status == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        LOGE("CreateFrameTarget %ux%u (depth=%d) failed: status=0x%x",
             w, h, with_depth_stencil ? 1 : 0, static_cast<unsigned>(status));
        DestroyFrameTarget(target);
    }
    return ok;
}

void GlRenderer::DestroyFrameTarget(FrameTarget& target) {
    if (target.depth_stencil_rbo) glDeleteRenderbuffers(1, &target.depth_stencil_rbo);
    if (target.color_tex) glDeleteTextures(1, &target.color_tex);
    if (target.fbo) glDeleteFramebuffers(1, &target.fbo);
    target = FrameTarget{};
}

bool GlRenderer::CreateShadowTarget(uint32_t size) {
    DestroyShadowTarget();
    shadow_map_size_ = std::clamp(size, 128u, 2048u);

    glGenFramebuffers(1, &shadow_fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo_);

    glGenTextures(1, &shadow_depth_tex_);
    glBindTexture(GL_TEXTURE_2D, shadow_depth_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24,
                 static_cast<GLsizei>(shadow_map_size_), static_cast<GLsizei>(shadow_map_size_),
                 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadow_depth_tex_, 0);
    const GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    glReadBuffer(GL_NONE);

    const bool ok = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        LOGE("Shadow FBO creation failed (%ux%u)", shadow_map_size_, shadow_map_size_);
        DestroyShadowTarget();
    }
    return ok;
}

void GlRenderer::DestroyShadowTarget() {
    if (shadow_depth_tex_) glDeleteTextures(1, &shadow_depth_tex_);
    if (shadow_fbo_) glDeleteFramebuffers(1, &shadow_fbo_);
    shadow_depth_tex_ = 0;
    shadow_fbo_ = 0;
}

void GlRenderer::UpdateLightViewProj() {
    const float ext = std::max(4.0f, shadow_extent_);
    const float dist = ext * 1.8f;
    float light_view[16]{};
    float light_proj[16]{};
    SetLookAt(light_view,
              shadow_focus_[0] + light_dir_[0] * dist,
              shadow_focus_[1] + light_dir_[1] * dist,
              shadow_focus_[2] + light_dir_[2] * dist,
              shadow_focus_[0], shadow_focus_[1], shadow_focus_[2],
              0.0f, 1.0f, 0.0f);
    SetOrtho(light_proj, -ext, ext, -ext, ext, 0.5f, dist * 2.5f);
    MulMat4(light_view_proj_, light_proj, light_view);
}

bool GlRenderer::EnableShadows(bool enabled, uint32_t map_size, float extent) {
    if (!enabled) {
        shadows_enabled_ = false;
        shadow_casters_.clear();
        last_shadow_triangles_ = 0;
        return true;
    }
    shadow_extent_ = std::max(4.0f, extent);
    UpdateLightViewProj();
    if (!shadow_fbo_ || shadow_map_size_ != std::clamp(map_size, 128u, 2048u)) {
        if (!CreateShadowTarget(map_size)) {
            shadows_enabled_ = false;
            return false;
        }
    }
    shadows_enabled_ = true;
    shadow_dirty_ = true;
    return true;
}

bool GlRenderer::SetShadowParams(bool enabled, uint32_t map_size, float extent, float bias, float strength, uint32_t update_every_n_frames) {
    shadow_bias_ = std::clamp(bias, 0.0001f, 0.05f);
    shadow_strength_ = std::clamp(strength, 0.0f, 0.95f);
    shadow_update_interval_ = std::clamp(update_every_n_frames, 1u, 16u);
    return EnableShadows(enabled, map_size, extent);
}

void GlRenderer::SetShadowFocus(float x, float y, float z, float extent) {
    shadow_focus_[0] = x;
    shadow_focus_[1] = y;
    shadow_focus_[2] = z;
    if (extent > 0.0f) shadow_extent_ = std::max(4.0f, extent);
    UpdateLightViewProj();
}

bool GlRenderer::ShouldRenderShadowPass() const {
    if (!ShadowsEnabled()) return false;
    if (shadow_dirty_ || shadow_update_interval_ <= 1) return true;
    return (shadow_frame_counter_ % shadow_update_interval_) == 0;
}

void GlRenderer::BeginShadowPass() {
    if (!shadows_enabled_ || !shadow_fbo_) return;
    in_shadow_pass_ = true;
    shadow_dirty_ = false;
    last_shadow_triangles_ = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, shadow_fbo_);
    glViewport(0, 0, static_cast<GLsizei>(shadow_map_size_), static_cast<GLsizei>(shadow_map_size_));
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
}

void GlRenderer::ReplayShadowCasters() {
    if (!in_shadow_pass_ || shadow_casters_.empty()) return;
    for (const auto& cmd : shadow_casters_) {
        if (cmd.is_skinned) {
            DrawAnimatedModel(cmd.mesh_id, cmd.model_mat4, cmd.tex_id, 0, 1.0f, 1.0f, 1.0f, 1.0f);
        } else if (cmd.is_single) {
            DrawMeshSingle(cmd.mesh_id, cmd.model_mat4, cmd.tex_id, 0, 1.0f, 1.0f, 1.0f, 1.0f);
        } else {
            DrawInstanced(cmd.mesh_id, cmd.tex_id, 0, cmd.count);
        }
    }
}

void GlRenderer::EndShadowPass() {
    if (!in_shadow_pass_) return;
    in_shadow_pass_ = false;
    glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

uint32_t GlRenderer::ComputeFboVramKb() const {
    uint64_t bytes = 0;
    if (main_fbo_.fbo) {
        bytes += static_cast<uint64_t>(main_fbo_.width) * main_fbo_.height * (main_fbo_.depth_stencil_rbo ? 8ULL : 4ULL);
    }
    if (light_fbo_.fbo) {
        bytes += static_cast<uint64_t>(light_fbo_.width) * light_fbo_.height * 4ULL;
    }
    if (shadow_fbo_ && shadow_depth_tex_) {
        bytes += static_cast<uint64_t>(shadow_map_size_) * shadow_map_size_ * 4ULL;
    }
    for (const auto& [_, uf] : user_fbos_) {
        bytes += static_cast<uint64_t>(uf.width) * uf.height * (uf.depth_stencil_rbo ? 8ULL : 4ULL);
    }
    return static_cast<uint32_t>((bytes + 1023ULL) / 1024ULL);
}

void GlRenderer::ExtractFrustumPlanes(const float m[16]) {
    auto setPlane = [&](int idx, float a, float b, float c, float d) {
        const float len = std::sqrt(a * a + b * b + c * c);
        if (len > 1e-6f) {
            frustum_planes_[idx][0] = a / len;
            frustum_planes_[idx][1] = b / len;
            frustum_planes_[idx][2] = c / len;
            frustum_planes_[idx][3] = d / len;
        } else {
            frustum_planes_[idx][0] = 0; frustum_planes_[idx][1] = 0;
            frustum_planes_[idx][2] = 0; frustum_planes_[idx][3] = 1;
        }
    };
    // Column-major viewProj rows: r0=(m0,m4,m8,m12), r1=(m1,m5,m9,m13), r2=(m2,m6,m10,m14), r3=(m3,m7,m11,m15)
    setPlane(0, m[3] + m[0], m[7] + m[4], m[11] + m[8],  m[15] + m[12]); // Left
    setPlane(1, m[3] - m[0], m[7] - m[4], m[11] - m[8],  m[15] - m[12]); // Right
    setPlane(2, m[3] + m[1], m[7] + m[5], m[11] + m[9],  m[15] + m[13]); // Bottom
    setPlane(3, m[3] - m[1], m[7] - m[5], m[11] - m[9],  m[15] - m[13]); // Top
    setPlane(4, m[3] + m[2], m[7] + m[6], m[11] + m[10], m[15] + m[14]); // Near
    setPlane(5, m[3] - m[2], m[7] - m[6], m[11] - m[10], m[15] - m[14]); // Far
}

bool GlRenderer::IsSphereInFrustum(float cx, float cy, float cz, float radius) const {
    for (int i = 0; i < 6; ++i) {
        const float dist = frustum_planes_[i][0] * cx +
                           frustum_planes_[i][1] * cy +
                           frustum_planes_[i][2] * cz +
                           frustum_planes_[i][3];
        if (dist < -radius) return false;
    }
    return true;
}

void GlRenderer::InvalidateDepthStencil(GLenum /*target_fbo*/) {
    // Critical PowerVR GE8320 TBDR optimization: prevents storing transient depth/stencil back to DRAM
    const GLenum attachments[2] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, attachments);
}

GLuint GlRenderer::CompileProgram(const char* vert, const char* frag, std::string* out_err) {
    GLuint vs = CompileStage(GL_VERTEX_SHADER, vert, out_err);
    if (!vs) return 0;
    GLuint fs = CompileStage(GL_FRAGMENT_SHADER, frag, out_err);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string msg(static_cast<size_t>(std::max(1, len)), '\0');
        glGetProgramInfoLog(prog, len, nullptr, msg.data());
        if (out_err) *out_err = msg;
        LOGE("Program link error: %s", msg.c_str());
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void GlRenderer::ComputeAdaptiveBaseSize(uint32_t req_w, uint32_t req_h) {
    req_internal_w_ = std::max(160u, req_w);
    req_internal_h_ = std::max(90u, req_h);
    if (!adaptive_aspect_ || surface_w_ == 0 || surface_h_ == 0) {
        base_internal_w_ = req_internal_w_;
        base_internal_h_ = req_internal_h_;
        return;
    }
    const float req_aspect = static_cast<float>(req_internal_w_) / static_cast<float>(req_internal_h_);
    const float surf_aspect = static_cast<float>(surface_w_) / static_cast<float>(surface_h_);
    if (surf_aspect >= req_aspect) {
        base_internal_h_ = req_internal_h_;
        uint32_t aw = static_cast<uint32_t>(std::lround(static_cast<float>(req_internal_h_) * surf_aspect));
        aw = std::clamp(aw, 160u, 1600u);
        aw &= ~1u;
        base_internal_w_ = std::max(160u, aw);
    } else {
        base_internal_w_ = req_internal_w_;
        uint32_t ah = static_cast<uint32_t>(std::lround(static_cast<float>(req_internal_w_) / surf_aspect));
        ah = std::clamp(ah, 90u, 1200u);
        ah &= ~1u;
        base_internal_h_ = std::max(90u, ah);
    }
}

void GlRenderer::ResizeSurface(uint32_t surface_w, uint32_t surface_h) {
    surface_w_ = std::max(1u, surface_w);
    surface_h_ = std::max(1u, surface_h);
    if (adaptive_aspect_ && initialized_) {
        ComputeAdaptiveBaseSize(req_internal_w_, req_internal_h_);
        ApplyScaledInternalResolution(render_scale_);
    }
}

void GlRenderer::SetInternalResolution(uint32_t internal_w, uint32_t internal_h) {
    ComputeAdaptiveBaseSize(internal_w, internal_h);
    ApplyScaledInternalResolution(render_scale_);
}

void GlRenderer::ApplyScaledInternalResolution(float scale) {
    render_scale_ = std::clamp(scale, 0.4f, 1.0f);
    uint32_t nw = std::max(160u, static_cast<uint32_t>(std::lround(static_cast<float>(base_internal_w_) * render_scale_)));
    uint32_t nh = std::max(90u, static_cast<uint32_t>(std::lround(static_cast<float>(base_internal_h_) * render_scale_)));
    nw &= ~1u;
    nh &= ~1u;
    if (nw < 160u) nw = 160u;
    if (nh < 90u) nh = 90u;

    if (initialized_ && nw == internal_w_ && nh == internal_h_) {
        return;
    }
    internal_w_ = nw;
    internal_h_ = nh;
    if (!initialized_) return;
    CreateFrameTarget(main_fbo_, internal_w_, internal_h_, true);
    CreateFrameTarget(light_fbo_, std::max(64u, internal_w_ / 4u), std::max(36u, internal_h_ / 4u), false);
    SetOrtho(view_proj_2d_, 0.0f, static_cast<float>(internal_w_), static_cast<float>(internal_h_), 0.0f, -1.0f, 1.0f);
}

void GlRenderer::SetRenderScale(float scale, bool auto_adaptive, float target_fps) {
    auto_render_scale_ = auto_adaptive;
    target_render_fps_ = std::clamp(target_fps, 24.0f, 120.0f);
    scale_eval_accum_ = 0.0f;
    ApplyScaledInternalResolution(scale);
}

void GlRenderer::SetQualityPreset(const std::string& preset) {
    if (preset == "low") {
        enable_bloom_ = false;
        enable_cas_ = true;
        cas_sharpness_ = 0.35f;
        glow_strength_ = 0.0f;
        SetRenderScale(0.75f, true, 30.0f);
        if (shadows_enabled_) {
            SetShadowParams(true, 256u, shadow_extent_, shadow_bias_, shadow_strength_, 2u);
        }
    } else if (preset == "high") {
        enable_bloom_ = true;
        enable_cas_ = true;
        cas_sharpness_ = 0.55f;
        glow_strength_ = 0.85f;
        SetRenderScale(1.0f, false, 60.0f);
        if (shadows_enabled_) {
            SetShadowParams(true, 1024u, shadow_extent_, shadow_bias_, shadow_strength_, 1u);
        }
    } else {
        // "balanced" (PowerVR GE8320 sweet spot)
        enable_bloom_ = true;
        enable_cas_ = true;
        cas_sharpness_ = 0.45f;
        glow_strength_ = 0.45f;
        SetRenderScale(0.85f, true, 55.0f);
        if (shadows_enabled_) {
            SetShadowParams(true, 512u, shadow_extent_, shadow_bias_, shadow_strength_, 2u);
        }
    }
}

void GlRenderer::UpdateDynamicScale(float current_fps, float dt) {
    if (!auto_render_scale_ || !initialized_ || current_fps <= 1.0f) return;
    scale_eval_accum_ += dt;
    if (scale_eval_accum_ < 1.5f) return;
    scale_eval_accum_ = 0.0f;

    if (current_fps < target_render_fps_ - 6.0f && render_scale_ > 0.65f) {
        ApplyScaledInternalResolution(std::max(0.65f, render_scale_ - 0.10f));
    } else if (current_fps >= target_render_fps_ - 1.5f && render_scale_ < 1.0f) {
        ApplyScaledInternalResolution(std::min(1.0f, render_scale_ + 0.05f));
    }
}

void GlRenderer::SetPostProcess(bool enable_bloom, bool enable_cas, float cas_sharpness, float glow_strength) {
    enable_bloom_ = enable_bloom;
    enable_cas_ = enable_cas;
    cas_sharpness_ = std::clamp(cas_sharpness, 0.0f, 1.0f);
    glow_strength_ = std::clamp(glow_strength, 0.0f, 2.0f);
}

void GlRenderer::SetPostFx(bool enable_bloom, float bloom_threshold, float bloom_intensity,
                           float cas_sharpness, float vignette, float exposure, float saturation,
                           int32_t lut_tex_id) {
    enable_bloom_ = enable_bloom;
    bloom_threshold_ = std::clamp(bloom_threshold, 0.0f, 2.0f);
    glow_strength_ = std::clamp(bloom_intensity, 0.0f, 2.0f);
    cas_sharpness_ = std::clamp(cas_sharpness, 0.0f, 1.0f);
    enable_cas_ = (cas_sharpness_ > 0.001f);
    vignette_ = std::clamp(vignette, 0.0f, 1.5f);
    exposure_ = std::clamp(exposure, 0.1f, 4.0f);
    saturation_ = std::clamp(saturation, 0.0f, 2.5f);
    if (lut_tex_id >= 0) {
        SetColorLutTexture(static_cast<uint32_t>(lut_tex_id));
    }
}

void GlRenderer::SetPointLights(const std::vector<PointLight>& lights) {
    point_lights_.clear();
    const size_t n = std::min<size_t>(lights.size(), 8);
    point_lights_.assign(lights.begin(), lights.begin() + static_cast<ptrdiff_t>(n));
}

void GlRenderer::SetSunDisc(float dx, float dy, float dz, float size_deg, float r, float g, float b, float halo_intensity) {
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len > 1e-5f) {
        sun_disc_dir_[0] = dx / len;
        sun_disc_dir_[1] = dy / len;
        sun_disc_dir_[2] = dz / len;
    }
    const float half_rad = std::clamp(size_deg, 0.2f, 35.0f) * 0.5f * 0.0174532925f;
    sun_disc_cos_ = std::cos(half_rad);
    sun_disc_color_[0] = r;
    sun_disc_color_[1] = g;
    sun_disc_color_[2] = b;
    sun_disc_halo_ = std::clamp(halo_intensity, 0.0f, 4.0f);
    sun_disc_enabled_ = true;
    if (!sky_enabled_) sky_enabled_ = true;
}

void GlRenderer::DrawSkyPass() {
    if ((!sky_enabled_ && !sun_disc_enabled_) || !sky_prog_) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);

    float inv_vp[16]{};
    if (!has_view_proj_3d_ || !InvertMat4(view_proj_3d_, inv_vp)) {
        SetIdentity(inv_vp);
    }

    glUseProgram(sky_prog_);
    glUniformMatrix4fv(glGetUniformLocation(sky_prog_, "uInvViewProj"), 1, GL_FALSE, inv_vp);
    glUniform3f(glGetUniformLocation(sky_prog_, "uCameraPos"), camera_pos_[0], camera_pos_[1], camera_pos_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyTop"), sky_top_[0], sky_top_[1], sky_top_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyHorizon"), sky_horizon_[0], sky_horizon_[1], sky_horizon_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyBottom"), sky_bottom_[0], sky_bottom_[1], sky_bottom_[2]);
    glUniform1i(glGetUniformLocation(sky_prog_, "uSunDiscEnabled"), (sun_disc_enabled_ && has_view_proj_3d_) ? 1 : 0);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSunDiscDir"), sun_disc_dir_[0], sun_disc_dir_[1], sun_disc_dir_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSunDiscColor"), sun_disc_color_[0], sun_disc_color_[1], sun_disc_color_[2]);
    glUniform2f(glGetUniformLocation(sky_prog_, "uSunDiscParams"), sun_disc_cos_, sun_disc_halo_);

    glBindVertexArray(screen_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    ++stats_.draw_calls;
}

void GlRenderer::BeginMainPass(float r, float g, float b, float a) {
    in_light_pass_ = false;
    in_shadow_pass_ = false;
    ++shadow_frame_counter_;
    shadow_casters_.clear();
    stats_ = RenderStats{};
    stats_.shadow_triangles = shadows_enabled_ ? last_shadow_triangles_ : 0;
    stats_.tex_vram_kb = total_tex_vram_kb_;
    stats_.mesh_vram_kb = total_mesh_vram_kb_;
    stats_.fbo_vram_kb = ComputeFboVramKb();
    stats_.main_width = main_fbo_.width;
    stats_.main_height = main_fbo_.height;
    stats_.light_width = light_fbo_.width;
    stats_.light_height = light_fbo_.height;

    glBindFramebuffer(GL_FRAMEBUFFER, main_fbo_.fbo);
    glViewport(0, 0, static_cast<GLsizei>(main_fbo_.width), static_cast<GLsizei>(main_fbo_.height));
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    DrawSkyPass();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void GlRenderer::EndMainPass() {
    FlushSprites();
    DrawParticles();
    // Discard depth/stencil tile buffer before unbinding Main FBO
    InvalidateDepthStencil(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GlRenderer::BeginLightPass() {
    in_light_pass_ = true;
    glBindFramebuffer(GL_FRAMEBUFFER, light_fbo_.fbo);
    glViewport(0, 0, static_cast<GLsizei>(light_fbo_.width), static_cast<GLsizei>(light_fbo_.height));
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);  // Additive glow pass
}

void GlRenderer::EndLightPass() {
    FlushSprites();
    in_light_pass_ = false;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GlRenderer::ExecuteScreenPass() {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, static_cast<GLsizei>(surface_w_), static_cast<GLsizei>(surface_h_));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    const float target_aspect = static_cast<float>(main_fbo_.width) / static_cast<float>(main_fbo_.height);
    const float screen_aspect = static_cast<float>(surface_w_) / static_cast<float>(surface_h_);
    int vp_x = 0, vp_y = 0;
    int vp_w = static_cast<int>(surface_w_);
    int vp_h = static_cast<int>(surface_h_);
    if (std::fabs(screen_aspect - target_aspect) > 0.04f) {
        if (screen_aspect > target_aspect) {
            vp_w = static_cast<int>(static_cast<float>(surface_h_) * target_aspect);
            vp_x = (static_cast<int>(surface_w_) - vp_w) / 2;
        } else {
            vp_h = static_cast<int>(static_cast<float>(surface_w_) / target_aspect);
            vp_y = (static_cast<int>(surface_h_) - vp_h) / 2;
        }
    }
    glViewport(vp_x, vp_y, vp_w, vp_h);

    glUseProgram(screen_prog_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, main_fbo_.color_tex);
    glUniform1i(glGetUniformLocation(screen_prog_, "uMainTex"), 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, light_fbo_.color_tex);
    glUniform1i(glGetUniformLocation(screen_prog_, "uLightTex"), 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, lut_tex_ ? lut_tex_ : white_tex_);
    glUniform1i(glGetUniformLocation(screen_prog_, "uLutTex"), 2);

    glUniform2f(glGetUniformLocation(screen_prog_, "uTexelSize"),
                1.0f / static_cast<float>(main_fbo_.width),
                1.0f / static_cast<float>(main_fbo_.height));
    glUniform1f(glGetUniformLocation(screen_prog_, "uCasSharpness"), enable_cas_ ? cas_sharpness_ : 0.0f);
    glUniform1f(glGetUniformLocation(screen_prog_, "uGlowStrength"), enable_bloom_ ? glow_strength_ : 0.0f);
    glUniform1f(glGetUniformLocation(screen_prog_, "uBloomThreshold"), bloom_threshold_);
    glUniform1f(glGetUniformLocation(screen_prog_, "uVignette"), vignette_);
    glUniform1f(glGetUniformLocation(screen_prog_, "uExposure"), exposure_);
    glUniform1f(glGetUniformLocation(screen_prog_, "uSaturation"), saturation_);
    glUniform1i(glGetUniformLocation(screen_prog_, "uUseLut"), lut_tex_ != 0 ? 1 : 0);

    glBindVertexArray(screen_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    ++stats_.draw_calls;
}

void GlRenderer::SetViewProj2D(const float mat4[16]) {
    FlushSprites();
    std::memcpy(view_proj_2d_, mat4, sizeof(float) * 16);
}

void GlRenderer::SetViewProj3D(const float mat4[16]) {
    std::memcpy(view_proj_3d_, mat4, sizeof(float) * 16);
    has_view_proj_3d_ = true;
    ExtractFrustumPlanes(view_proj_3d_);
}

void GlRenderer::SetCameraPos(float x, float y, float z) {
    camera_pos_[0] = x;
    camera_pos_[1] = y;
    camera_pos_[2] = z;
}

void GlRenderer::SetSunColor(float r, float g, float b) {
    sun_color_[0] = r;
    sun_color_[1] = g;
    sun_color_[2] = b;
}

void GlRenderer::SetAmbientColor(float r, float g, float b) {
    ambient_color_[0] = r;
    ambient_color_[1] = g;
    ambient_color_[2] = b;
}

void GlRenderer::DrawSprite(uint32_t tex_id, float x, float y, float w, float h,
                            float u0, float v0, float u1, float v1,
                            float r, float g, float b, float a) {
    GLuint gl_tex = white_tex_;
    if (tex_id != 0) {
        auto it = textures_.find(tex_id);
        if (it != textures_.end()) gl_tex = it->second;
    }

    if (current_sprite_tex_ != 0 && current_sprite_tex_ != gl_tex) {
        FlushSprites();
    }
    if (sprite_verts_.size() / 4 >= kMaxBatchQuads) {
        FlushSprites();
    }
    current_sprite_tex_ = gl_tex;

    sprite_verts_.push_back(SpriteVertex{x,     y,     u0, v0, r, g, b, a});
    sprite_verts_.push_back(SpriteVertex{x + w, y,     u1, v0, r, g, b, a});
    sprite_verts_.push_back(SpriteVertex{x + w, y + h, u1, v1, r, g, b, a});
    sprite_verts_.push_back(SpriteVertex{x,     y + h, u0, v1, r, g, b, a});
    ++stats_.sprites_drawn;
}

void GlRenderer::FlushSprites() {
    if (sprite_verts_.empty()) return;

    // Guarantee clean 2D overlay state (3D passes leave DEPTH_TEST + CULL_FACE enabled,
    // which otherwise culls Y-flipped 2D ortho quads and discards HUD sprites/text!)
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    if (in_light_pass_) {
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    const uint32_t quad_count = static_cast<uint32_t>(sprite_verts_.size() / 4);
    glUseProgram(sprite_prog_);
    glUniformMatrix4fv(glGetUniformLocation(sprite_prog_, "uViewProj"), 1, GL_FALSE, view_proj_2d_);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, current_sprite_tex_ ? current_sprite_tex_ : white_tex_);
    glUniform1i(glGetUniformLocation(sprite_prog_, "uTex"), 0);

    glBindVertexArray(sprite_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, sprite_vbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    static_cast<GLsizeiptr>(sprite_verts_.size() * sizeof(SpriteVertex)),
                    sprite_verts_.data());
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(quad_count * 6), GL_UNSIGNED_SHORT, nullptr);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);

    sprite_verts_.clear();
    ++stats_.draw_calls;
    stats_.triangles_drawn += quad_count * 2;
}

uint32_t GlRenderer::LoadTextureFromMemory(const uint8_t* bytes, size_t size, bool is_ktx, bool linear_filter, std::string* out_err) {
    const bool has_ktx_magic = (bytes && size >= 4 &&
                                bytes[0] == 0xAB && bytes[1] == 0x4B && bytes[2] == 0x54 && bytes[3] == 0x58);
    if (is_ktx || has_ktx_magic) {
        KtxTextureData ktx;
        if (!ParseKtx1(bytes, size, ktx, out_err)) return 0;
        GLuint tex = UploadKtxTexture(ktx, linear_filter);
        if (!tex) return 0;
        size_t total_bytes = 0;
        for (const auto& mip : ktx.mips) total_bytes += mip.data_size;
        const uint32_t kb = static_cast<uint32_t>(std::max<size_t>(1, (total_bytes + 1023) / 1024));
        const uint32_t handle = next_handle_++;
        textures_[handle] = tex;
        texture_vram_kb_[handle] = kb;
        total_tex_vram_kb_ += kb;
        return handle;
    }

#if MYENGINE_HAS_STB_IMAGE
    int w = 0, h = 0, comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(bytes, static_cast<int>(size), &w, &h, &comp, 4);
    if (!pixels) {
        if (out_err) *out_err = "stb_image decode failed";
        return 0;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear_filter ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear_filter ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (linear_filter) glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    uint64_t raw_bytes = static_cast<uint64_t>(std::max(1, w)) * static_cast<uint64_t>(std::max(1, h)) * 4ULL;
    if (linear_filter) raw_bytes = (raw_bytes * 4ULL) / 3ULL;
    const uint32_t kb = static_cast<uint32_t>(std::max<uint64_t>(1ULL, (raw_bytes + 1023ULL) / 1024ULL));

    const uint32_t handle = next_handle_++;
    textures_[handle] = tex;
    texture_vram_kb_[handle] = kb;
    total_tex_vram_kb_ += kb;
    return handle;
#else
    if (out_err) *out_err = "stb_image.h not installed in third_party/stb/";
    return 0;
#endif
}

void GlRenderer::DestroyTexture(uint32_t tex_id) {
    auto it = textures_.find(tex_id);
    if (it != textures_.end()) {
        if (lut_tex_ == it->second) lut_tex_ = 0;
        glDeleteTextures(1, &it->second);
        textures_.erase(it);
    }
    auto vit = texture_vram_kb_.find(tex_id);
    if (vit != texture_vram_kb_.end()) {
        total_tex_vram_kb_ = (total_tex_vram_kb_ >= vit->second) ? (total_tex_vram_kb_ - vit->second) : 0;
        texture_vram_kb_.erase(vit);
    }
}

bool GlRenderer::SetColorLutTexture(uint32_t tex_id) {
    if (tex_id == 0) {
        lut_tex_ = 0;
        return true;
    }
    auto it = textures_.find(tex_id);
    if (it == textures_.end()) return false;
    lut_tex_ = it->second;
    glBindTexture(GL_TEXTURE_2D, lut_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

uint32_t GlRenderer::LoadMeshFromGltf(const uint8_t* bytes, size_t size, std::string* out_err) {
    return CreateInstancedMesh(bytes, size, 1, out_err);
}

uint32_t GlRenderer::UploadCpuMesh(const CpuMeshData& cpu, uint32_t max_instances, bool double_sided, float alpha_cutout) {
    max_instances = std::max(1u, max_instances);

    GpuMesh mesh{};
    mesh.index_count = static_cast<uint32_t>(cpu.indices.size());
    mesh.is_instanced = (max_instances > 1);
    mesh.max_instances = max_instances;
    mesh.active_instances = 1;
    mesh.double_sided = double_sided;
    mesh.alpha_cutout = alpha_cutout;
    std::memcpy(mesh.bounds_min, cpu.bounds_min, sizeof(mesh.bounds_min));
    std::memcpy(mesh.bounds_max, cpu.bounds_max, sizeof(mesh.bounds_max));

    glGenVertexArrays(1, &mesh.vao);
    glBindVertexArray(mesh.vao);

    glGenBuffers(1, &mesh.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(cpu.vertices.size() * sizeof(MeshVertex)),
                 cpu.vertices.data(), GL_STATIC_DRAW);

    glGenBuffers(1, &mesh.ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(cpu.indices.size() * sizeof(uint32_t)),
                 cpu.indices.data(), GL_STATIC_DRAW);

    // Per-vertex attributes (pos, normal, uv, COLOR_0)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(offsetof(MeshVertex, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(offsetof(MeshVertex, nx)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(offsetof(MeshVertex, u)));
    glEnableVertexAttribArray(8);
    glVertexAttribPointer(8, 4, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(offsetof(MeshVertex, r)));

    // Per-instance buffer: mat4 model (loc 3..6) + vec4 tint (loc 7) with glVertexAttribDivisor = 1
    const size_t stride = GpuMesh::kInstanceFloats * sizeof(float);
    glGenBuffers(1, &mesh.instance_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.instance_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(max_instances * stride), nullptr, GL_DYNAMIC_DRAW);

    for (GLuint col = 0; col < 4; ++col) {
        const GLuint loc = 3 + col;
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride),
                              reinterpret_cast<void*>(static_cast<uintptr_t>(col * 4 * sizeof(float))));
        glVertexAttribDivisor(loc, 1);
    }
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride),
                          reinterpret_cast<void*>(static_cast<uintptr_t>(16 * sizeof(float))));
    glVertexAttribDivisor(7, 1);

    glBindVertexArray(0);

    // Seed identity instance for single-mesh draws
    float default_inst[20] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
        1, 1, 1, 1
    };
    glBindBuffer(GL_ARRAY_BUFFER, mesh.instance_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(default_inst), default_inst);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    const uint64_t mesh_bytes =
        static_cast<uint64_t>(cpu.vertices.size()) * sizeof(MeshVertex) +
        static_cast<uint64_t>(cpu.indices.size()) * sizeof(uint32_t) +
        static_cast<uint64_t>(max_instances) * stride;
    const uint32_t kb = static_cast<uint32_t>(std::max<uint64_t>(1ULL, (mesh_bytes + 1023ULL) / 1024ULL));

    const uint32_t handle = next_handle_++;
    meshes_[handle] = mesh;
    mesh_vram_kb_[handle] = kb;
    total_mesh_vram_kb_ += kb;
    return handle;
}

uint32_t GlRenderer::CreateInstancedMesh(const uint8_t* gltf_bytes, size_t gltf_size, uint32_t max_instances, std::string* out_err) {
    CpuMeshData cpu;
    if (!LoadGltfFromMemory(gltf_bytes, gltf_size, cpu, out_err)) {
        return 0;
    }
    return UploadCpuMesh(cpu, max_instances, false, 0.0f);
}

bool GlRenderer::LoadModelPartsFromGltf(const uint8_t* gltf_bytes, size_t gltf_size, uint32_t max_instances,
                                        std::vector<LoadedModelPart>& out_parts, std::string* out_err) {
    out_parts.clear();
    std::vector<GltfPrimitivePart> cpu_parts;
    if (!LoadGltfPartsFromMemory(gltf_bytes, gltf_size, cpu_parts, out_err)) {
        return false;
    }
    out_parts.reserve(cpu_parts.size());
    for (const auto& p : cpu_parts) {
        LoadedModelPart part;
        part.name = p.name;
        part.double_sided = p.double_sided;
        part.alpha_cutout = p.alpha_cutout;
        std::memcpy(part.base_color, p.base_color, sizeof(part.base_color));
        part.mesh_id = UploadCpuMesh(p.mesh, max_instances, p.double_sided, p.alpha_cutout);
        if (!p.embedded_image.empty()) {
            std::string tex_err;
            part.tex_id = LoadTextureFromMemory(p.embedded_image.data(), p.embedded_image.size(), false, true, &tex_err);
        }
        out_parts.push_back(std::move(part));
    }
    return !out_parts.empty();
}

bool GlRenderer::UpdateInstanceBuffer(uint32_t mesh_id, const float* instance_data, uint32_t float_count, uint32_t instance_count) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end() || !instance_data) return false;
    GpuMesh& m = it->second;

    const uint32_t clamped = std::min(instance_count, m.max_instances);
    const uint32_t max_floats = clamped * GpuMesh::kInstanceFloats;
    const uint32_t upload_floats = std::min(max_floats, float_count);
    const uint32_t upload_bytes = static_cast<uint32_t>(upload_floats * sizeof(float));

    if (m.is_instanced) {
        m.cpu_instances.resize(upload_floats);
        if (upload_floats > 0) {
            std::memcpy(m.cpu_instances.data(), instance_data, upload_bytes);
        }
        m.cpu_instance_count = upload_floats / GpuMesh::kInstanceFloats;
    }

    glBindBuffer(GL_ARRAY_BUFFER, m.instance_vbo);
    // Orphan buffer on full updates to avoid GPU stall on PowerVR GE8320
    if (clamped == m.max_instances) {
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m.max_instances * GpuMesh::kInstanceFloats * sizeof(float)),
                     nullptr, GL_DYNAMIC_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(upload_bytes), instance_data);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    m.active_instances = clamped;
    return true;
}

void GlRenderer::SetMeshMaterial(uint32_t mesh_id, bool double_sided, float alpha_cutout) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    it->second.double_sided = double_sided;
    it->second.alpha_cutout = alpha_cutout;
}

void GlRenderer::SetMeshMaterialState(uint32_t mesh_id, bool double_sided, float alpha_cutout,
                                      uint8_t blend_mode, bool cast_shadow, bool receive_shadow,
                                      bool depth_write, float uv_scroll_x, float uv_scroll_y,
                                      float em_r, float em_g, float em_b) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    GpuMesh& m = it->second;
    m.double_sided = double_sided;
    m.alpha_cutout = alpha_cutout;
    m.blend_mode = blend_mode;
    m.cast_shadow = cast_shadow;
    m.receive_shadow = receive_shadow;
    m.depth_write = depth_write;
    m.uv_scroll[0] = uv_scroll_x;
    m.uv_scroll[1] = uv_scroll_y;
    m.emissive[0] = em_r;
    m.emissive[1] = em_g;
    m.emissive[2] = em_b;
}

void GlRenderer::SetInstanceCullRadius(uint32_t mesh_id, float radius, float max_dist) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    it->second.cull_radius = std::max(0.0f, radius);
    it->second.cull_max_dist = std::max(0.0f, max_dist);
}

void GlRenderer::SetLodChain(uint32_t lod0_id, uint32_t lod1_id, float switch_dist, float max_dist) {
    auto it = meshes_.find(lod0_id);
    if (it == meshes_.end()) return;
    it->second.lod1_mesh_id = lod1_id;
    it->second.lod_switch_dist = std::max(0.0f, switch_dist);
    it->second.lod_max_dist = std::max(0.0f, max_dist);
}

bool GlRenderer::ScreenToRay(float nx, float ny, const float* custom_vp, float out_origin[3], float out_dir[3]) const {
    const float* vp = custom_vp ? custom_vp : view_proj_3d_;
    float inv_vp[16]{};
    if ((!custom_vp && !has_view_proj_3d_) || !InvertMat4(vp, inv_vp)) {
        out_origin[0] = camera_pos_[0];
        out_origin[1] = camera_pos_[1];
        out_origin[2] = camera_pos_[2];
        out_dir[0] = 0.0f; out_dir[1] = 0.0f; out_dir[2] = -1.0f;
        return false;
    }

    const float ndc_x = nx * 2.0f - 1.0f;
    const float ndc_y = 1.0f - ny * 2.0f;

    auto unproject = [&](float z_ndc, float out[3]) -> bool {
        const float vx = inv_vp[0] * ndc_x + inv_vp[4] * ndc_y + inv_vp[8] * z_ndc + inv_vp[12];
        const float vy = inv_vp[1] * ndc_x + inv_vp[5] * ndc_y + inv_vp[9] * z_ndc + inv_vp[13];
        const float vz = inv_vp[2] * ndc_x + inv_vp[6] * ndc_y + inv_vp[10] * z_ndc + inv_vp[14];
        const float vw = inv_vp[3] * ndc_x + inv_vp[7] * ndc_y + inv_vp[11] * z_ndc + inv_vp[15];
        if (std::fabs(vw) < 1e-7f) return false;
        const float inv_w = 1.0f / vw;
        out[0] = vx * inv_w;
        out[1] = vy * inv_w;
        out[2] = vz * inv_w;
        return true;
    };

    float p_near[3]{}, p_far[3]{};
    if (!unproject(-1.0f, p_near) || !unproject(1.0f, p_far)) {
        return false;
    }
    out_origin[0] = p_near[0];
    out_origin[1] = p_near[1];
    out_origin[2] = p_near[2];

    float dx = p_far[0] - p_near[0];
    float dy = p_far[1] - p_near[1];
    float dz = p_far[2] - p_near[2];
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 1e-6f) {
        out_dir[0] = 0.0f; out_dir[1] = 0.0f; out_dir[2] = -1.0f;
        return false;
    }
    out_dir[0] = dx / len;
    out_dir[1] = dy / len;
    out_dir[2] = dz / len;
    return true;
}

void GlRenderer::BindCommonLightingUniforms(GLuint prog, uint32_t shader_id, bool receive_shadow,
                                            float alpha_cutout, float uv_sx, float uv_sy, const float emissive[3]) {
    GLint vp_loc = glGetUniformLocation(prog, "uViewProj");
    if (vp_loc >= 0) glUniformMatrix4fv(vp_loc, 1, GL_FALSE, view_proj_3d_);
    GLint cp_loc = glGetUniformLocation(prog, "uCameraPos");
    if (cp_loc >= 0) glUniform3f(cp_loc, camera_pos_[0], camera_pos_[1], camera_pos_[2]);
    GLint ld_loc = glGetUniformLocation(prog, "uLightDir");
    if (ld_loc >= 0) glUniform3f(ld_loc, light_dir_[0], light_dir_[1], light_dir_[2]);
    GLint sc_loc = glGetUniformLocation(prog, "uSunColor");
    if (sc_loc >= 0) glUniform3f(sc_loc, sun_color_[0], sun_color_[1], sun_color_[2]);
    GLint amb_loc = glGetUniformLocation(prog, "uAmbientColor");
    if (amb_loc >= 0) glUniform3f(amb_loc, ambient_color_[0], ambient_color_[1], ambient_color_[2]);
    GLint fc_loc = glGetUniformLocation(prog, "uFogColor");
    if (fc_loc >= 0) glUniform3f(fc_loc, fog_color_[0], fog_color_[1], fog_color_[2]);
    GLint fr_loc = glGetUniformLocation(prog, "uFogRange");
    if (fr_loc >= 0) glUniform2f(fr_loc, fog_range_[0], fog_range_[1]);
    GLint ac_loc = glGetUniformLocation(prog, "uAlphaCutout");
    if (ac_loc >= 0) glUniform1f(ac_loc, alpha_cutout);
    GLint uv_loc = glGetUniformLocation(prog, "uUvScroll");
    if (uv_loc >= 0) glUniform2f(uv_loc, uv_sx * elapsed_time_, uv_sy * elapsed_time_);
    GLint em_loc = glGetUniformLocation(prog, "uEmissiveColor");
    if (em_loc >= 0) glUniform3f(em_loc, emissive[0], emissive[1], emissive[2]);
    GLint tm_loc = glGetUniformLocation(prog, "uTime");
    if (tm_loc >= 0) glUniform1f(tm_loc, elapsed_time_);
    GLint res_loc = glGetUniformLocation(prog, "uResolution");
    if (res_loc >= 0) glUniform2f(res_loc, static_cast<float>(internal_w_), static_cast<float>(internal_h_));

    const bool use_shadow = (!in_light_pass_ && shadows_enabled_ && shadow_depth_tex_ != 0);
    GLint se_loc = glGetUniformLocation(prog, "uShadowsEnabled");
    if (se_loc >= 0) glUniform1i(se_loc, use_shadow ? 1 : 0);
    GLint rs_loc = glGetUniformLocation(prog, "uReceiveShadow");
    if (rs_loc >= 0) glUniform1i(rs_loc, (use_shadow && receive_shadow) ? 1 : 0);
    const float inv_shadow = 1.0f / static_cast<float>(shadow_map_size_ > 0 ? shadow_map_size_ : 512u);
    GLint sp_loc = glGetUniformLocation(prog, "uShadowParams");
    if (sp_loc >= 0) glUniform3f(sp_loc, shadow_bias_, shadow_strength_, inv_shadow);
    if (use_shadow) {
        GLint lvp_loc = glGetUniformLocation(prog, "uLightViewProj");
        if (lvp_loc >= 0) glUniformMatrix4fv(lvp_loc, 1, GL_FALSE, light_view_proj_);
        GLint st_loc = glGetUniformLocation(prog, "uShadowTexel");
        if (st_loc >= 0) glUniform2f(st_loc, inv_shadow, inv_shadow);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, shadow_depth_tex_);
        GLint sm_loc = glGetUniformLocation(prog, "uShadowMap");
        if (sm_loc >= 0) glUniform1i(sm_loc, 1);
    }

    const int pl_count = static_cast<int>(std::min<size_t>(point_lights_.size(), 8));
    GLint plc_loc = glGetUniformLocation(prog, "uPointLightCount");
    if (plc_loc >= 0) glUniform1i(plc_loc, pl_count);
    if (pl_count > 0) {
        float pl_pos[32]{};
        float pl_col[32]{};
        for (int i = 0; i < pl_count; ++i) {
            const auto& pl = point_lights_[static_cast<size_t>(i)];
            pl_pos[i * 4 + 0] = pl.x;
            pl_pos[i * 4 + 1] = pl.y;
            pl_pos[i * 4 + 2] = pl.z;
            pl_pos[i * 4 + 3] = pl.radius;
            pl_col[i * 4 + 0] = pl.r;
            pl_col[i * 4 + 1] = pl.g;
            pl_col[i * 4 + 2] = pl.b;
            pl_col[i * 4 + 3] = pl.intensity;
        }
        GLint plp_loc = glGetUniformLocation(prog, "uPointLightPos");
        if (plp_loc >= 0) glUniform4fv(plp_loc, pl_count, pl_pos);
        GLint plk_loc = glGetUniformLocation(prog, "uPointLightColor");
        if (plk_loc >= 0) glUniform4fv(plk_loc, pl_count, pl_col);
    }

    if (shader_id != 0) {
        auto bt_it = shader_textures_.find(shader_id);
        if (bt_it != shader_textures_.end()) {
            for (const auto& bt : bt_it->second) {
                GLuint btex = white_tex_;
                if (bt.tex_id != 0) {
                    auto tit = textures_.find(bt.tex_id);
                    if (tit != textures_.end()) btex = tit->second;
                }
                const uint32_t unit = std::clamp(bt.slot, 2u, 7u);
                glActiveTexture(GL_TEXTURE0 + unit);
                glBindTexture(GL_TEXTURE_2D, btex);
                GLint loc = glGetUniformLocation(prog, bt.name.c_str());
                if (loc >= 0) glUniform1i(loc, static_cast<GLint>(unit));
            }
        }
    }
}

void GlRenderer::DrawInstanced(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t override_count, bool record_shadow) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    GpuMesh& m = it->second;

    const uint32_t requested_count = override_count > 0 ? std::min(override_count, m.max_instances) : m.active_instances;
    if (requested_count == 0) return;

    const bool use_cpp_cull_lod =
        !in_shadow_pass_ && !in_light_pass_ && m.is_instanced &&
        !m.cpu_instances.empty() && m.cpu_instance_count > 0 &&
        (m.cull_radius > 0.0f || m.cull_max_dist > 0.0f || m.lod1_mesh_id != 0);

    if (!use_cpp_cull_lod) {
        DrawInstancedInternal(mesh_id, m, requested_count, tex_id, shader_id, record_shadow);
        return;
    }

    const uint32_t total = std::min(requested_count, m.cpu_instance_count);
    const float max_dist = (m.lod_max_dist > 0.0f) ? m.lod_max_dist : m.cull_max_dist;
    const float max_dist2 = max_dist * max_dist;
    const float switch_dist2 = m.lod_switch_dist * m.lod_switch_dist;
    const bool has_lod1 = (m.lod1_mesh_id != 0 && m.lod_switch_dist > 0.0f && meshes_.find(m.lod1_mesh_id) != meshes_.end());

    cull_scratch_lod0_.clear();
    cull_scratch_lod1_.clear();

    for (uint32_t i = 0; i < total; ++i) {
        const float* src = &m.cpu_instances[i * GpuMesh::kInstanceFloats];
        const float px = src[12];
        const float py = src[13];
        const float pz = src[14];
        const float dx = px - camera_pos_[0];
        const float dy = py - camera_pos_[1];
        const float dz = pz - camera_pos_[2];
        const float dist2 = dx * dx + dy * dy + dz * dz;

        if (max_dist > 0.0f && dist2 > max_dist2) {
            continue;
        }
        if (m.cull_radius > 0.0f && has_view_proj_3d_) {
            const float sx2 = src[0] * src[0] + src[1] * src[1] + src[2] * src[2];
            const float sy2 = src[4] * src[4] + src[5] * src[5] + src[6] * src[6];
            const float sz2 = src[8] * src[8] + src[9] * src[9] + src[10] * src[10];
            const float max_scale = std::sqrt(std::max({sx2, sy2, sz2, 1.0f}));
            if (!IsSphereInFrustum(px, py, pz, m.cull_radius * max_scale)) {
                continue;
            }
        }
        if (has_lod1 && dist2 > switch_dist2) {
            cull_scratch_lod1_.insert(cull_scratch_lod1_.end(), src, src + GpuMesh::kInstanceFloats);
        } else {
            cull_scratch_lod0_.insert(cull_scratch_lod0_.end(), src, src + GpuMesh::kInstanceFloats);
        }
    }

    const uint32_t vis0 = static_cast<uint32_t>(cull_scratch_lod0_.size() / GpuMesh::kInstanceFloats);
    if (vis0 > 0) {
        const uint32_t upload0 = std::min(vis0, m.max_instances);
        glBindBuffer(GL_ARRAY_BUFFER, m.instance_vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        static_cast<GLsizeiptr>(upload0 * GpuMesh::kInstanceFloats * sizeof(float)),
                        cull_scratch_lod0_.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        DrawInstancedInternal(mesh_id, m, upload0, tex_id, shader_id, record_shadow);
    }

    const uint32_t vis1 = static_cast<uint32_t>(cull_scratch_lod1_.size() / GpuMesh::kInstanceFloats);
    if (has_lod1 && vis1 > 0) {
        auto lit = meshes_.find(m.lod1_mesh_id);
        if (lit != meshes_.end()) {
            GpuMesh& lod1 = lit->second;
            const uint32_t upload1 = std::min(vis1, lod1.max_instances);
            glBindBuffer(GL_ARRAY_BUFFER, lod1.instance_vbo);
            glBufferSubData(GL_ARRAY_BUFFER, 0,
                            static_cast<GLsizeiptr>(upload1 * GpuMesh::kInstanceFloats * sizeof(float)),
                            cull_scratch_lod1_.data());
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            DrawInstancedInternal(m.lod1_mesh_id, lod1, upload1, tex_id, shader_id, false);
        }
    }
}

void GlRenderer::DrawInstancedInternal(uint32_t mesh_id, const GpuMesh& m, uint32_t count,
                                       uint32_t tex_id, uint32_t shader_id, bool record_shadow) {
    if (count == 0) return;

    FlushSprites();

    if (in_shadow_pass_) {
        if (!shadow_prog_ || !m.cast_shadow) return;
        if (m.double_sided) glDisable(GL_CULL_FACE);
        else { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }

        glUseProgram(shadow_prog_);
        glUniformMatrix4fv(glGetUniformLocation(shadow_prog_, "uLightViewProj"), 1, GL_FALSE, light_view_proj_);
        glUniform1f(glGetUniformLocation(shadow_prog_, "uAlphaCutout"), m.alpha_cutout);
        GLuint gl_tex = white_tex_;
        if (tex_id != 0) {
            auto tit = textures_.find(tex_id);
            if (tit != textures_.end()) gl_tex = tit->second;
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, gl_tex);
        glUniform1i(glGetUniformLocation(shadow_prog_, "uTex"), 0);

        glBindVertexArray(m.vao);
        glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(m.index_count), GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(count));
        glBindVertexArray(0);
        ++stats_.draw_calls;
        last_shadow_triangles_ += (m.index_count / 3) * count;
        return;
    }

    if (record_shadow && m.cast_shadow && !in_light_pass_ && shadows_enabled_ && shadow_casters_.size() < 512) {
        ShadowCasterCmd cmd{};
        cmd.mesh_id = mesh_id;
        cmd.tex_id = tex_id;
        cmd.count = count;
        cmd.is_single = false;
        shadow_casters_.push_back(cmd);
    }

    if (in_light_pass_) {
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(m.depth_write ? GL_TRUE : GL_FALSE);
        if (m.blend_mode == 2) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        } else {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
    }
    if (m.double_sided) glDisable(GL_CULL_FACE);
    else { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }

    GLuint prog = instanced_prog_;
    if (shader_id != 0) {
        auto sit = shaders_.find(shader_id);
        if (sit != shaders_.end()) prog = sit->second;
    }

    GLuint gl_tex = white_tex_;
    if (tex_id != 0) {
        auto tit = textures_.find(tex_id);
        if (tit != textures_.end()) gl_tex = tit->second;
    }

    glUseProgram(prog);
    BindCommonLightingUniforms(prog, shader_id, m.receive_shadow, m.alpha_cutout,
                               m.uv_scroll[0], m.uv_scroll[1], m.emissive);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gl_tex);
    GLint tx_loc = glGetUniformLocation(prog, "uTex");
    if (tx_loc >= 0) glUniform1i(tx_loc, 0);

    glBindVertexArray(m.vao);
    glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(m.index_count), GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(count));
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);

    ++stats_.draw_calls;
    stats_.instances_drawn += count;
    stats_.triangles_drawn += (m.index_count / 3) * count;
}

void GlRenderer::DrawMeshSingle(uint32_t mesh_id, const float model_mat4[16], uint32_t tex_id,
                                uint32_t shader_id, float r, float g, float b, float a) {
    if (!model_mat4) return;
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    const GpuMesh& m = it->second;

    if (!in_shadow_pass_ && frustum_culling_enabled_ && has_view_proj_3d_) {
        const float lcx = 0.5f * (m.bounds_min[0] + m.bounds_max[0]);
        const float lcy = 0.5f * (m.bounds_min[1] + m.bounds_max[1]);
        const float lcz = 0.5f * (m.bounds_min[2] + m.bounds_max[2]);
        const float hx = 0.5f * (m.bounds_max[0] - m.bounds_min[0]);
        const float hy = 0.5f * (m.bounds_max[1] - m.bounds_min[1]);
        const float hz = 0.5f * (m.bounds_max[2] - m.bounds_min[2]);
        const float r_local = std::sqrt(hx * hx + hy * hy + hz * hz);
        if (r_local > 0.0f) {
            const float wcx = model_mat4[0] * lcx + model_mat4[4] * lcy + model_mat4[8]  * lcz + model_mat4[12];
            const float wcy = model_mat4[1] * lcx + model_mat4[5] * lcy + model_mat4[9]  * lcz + model_mat4[13];
            const float wcz = model_mat4[2] * lcx + model_mat4[6] * lcy + model_mat4[10] * lcz + model_mat4[14];
            const float sx = std::sqrt(model_mat4[0] * model_mat4[0] + model_mat4[1] * model_mat4[1] + model_mat4[2] * model_mat4[2]);
            const float sy = std::sqrt(model_mat4[4] * model_mat4[4] + model_mat4[5] * model_mat4[5] + model_mat4[6] * model_mat4[6]);
            const float sz = std::sqrt(model_mat4[8] * model_mat4[8] + model_mat4[9] * model_mat4[9] + model_mat4[10] * model_mat4[10]);
            const float r_world = r_local * std::max({sx, sy, sz, 1.0f});
            if (!IsSphereInFrustum(wcx, wcy, wcz, r_world)) {
                return;
            }
        }
    }

    if (m.cast_shadow && !in_shadow_pass_ && !in_light_pass_ && shadows_enabled_ && shadow_casters_.size() < 512) {
        ShadowCasterCmd cmd{};
        cmd.mesh_id = mesh_id;
        cmd.tex_id = tex_id;
        cmd.count = 1;
        cmd.is_single = true;
        std::memcpy(cmd.model_mat4, model_mat4, sizeof(float) * 16);
        shadow_casters_.push_back(cmd);
    }

    float inst[20];
    std::memcpy(inst, model_mat4, sizeof(float) * 16);
    inst[16] = r; inst[17] = g; inst[18] = b; inst[19] = a;
    if (UpdateInstanceBuffer(mesh_id, inst, 20, 1)) {
        DrawInstanced(mesh_id, tex_id, shader_id, 1, false);
    }
}

void GlRenderer::DrawBillboard(uint32_t tex_id, float wx, float wy, float wz, float w, float h,
                               float r, float g, float b, float a) {
    if (!billboard_prog_ || !billboard_vao_) return;
    FlushSprites();

    // Extract camera Right and Up basis directly from rows 0 & 1 of column-major view_proj_3d_
    auto norm3 = [](float& x, float& y, float& z, float fx, float fy, float fz) {
        const float len = std::sqrt(x * x + y * y + z * z);
        if (len > 1e-5f) { x /= len; y /= len; z /= len; }
        else { x = fx; y = fy; z = fz; }
    };
    float rx = view_proj_3d_[0], ry = view_proj_3d_[4], rz = view_proj_3d_[8];
    float ux = view_proj_3d_[1], uy = view_proj_3d_[5], uz = view_proj_3d_[9];
    norm3(rx, ry, rz, 1.0f, 0.0f, 0.0f);
    norm3(ux, uy, uz, 0.0f, 1.0f, 0.0f);

    GLuint gl_tex = white_tex_;
    if (tex_id != 0) {
        auto it = textures_.find(tex_id);
        if (it != textures_.end()) gl_tex = it->second;
    }

    glDisable(GL_CULL_FACE);
    if (in_light_pass_) {
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    glUseProgram(billboard_prog_);
    glUniformMatrix4fv(glGetUniformLocation(billboard_prog_, "uViewProj"), 1, GL_FALSE, view_proj_3d_);
    glUniform3f(glGetUniformLocation(billboard_prog_, "uCenter"), wx, wy, wz);
    glUniform3f(glGetUniformLocation(billboard_prog_, "uCamRight"), rx, ry, rz);
    glUniform3f(glGetUniformLocation(billboard_prog_, "uCamUp"), ux, uy, uz);
    glUniform2f(glGetUniformLocation(billboard_prog_, "uSize"), w, h);
    glUniform4f(glGetUniformLocation(billboard_prog_, "uColor"), r, g, b, a);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gl_tex);
    glUniform1i(glGetUniformLocation(billboard_prog_, "uTex"), 0);

    glBindVertexArray(billboard_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);

    ++stats_.draw_calls;
    stats_.triangles_drawn += 2;
}

uint32_t GlRenderer::LoadFontFromMemory(const uint8_t* ttf_bytes, size_t ttf_size, float pixel_height, std::string* out_err) {
    std::vector<uint8_t> rgba;
    int aw = 0, ah = 0;
    BitmapFont font;
    if (!BakeTrueTypeFont(ttf_bytes, ttf_size, pixel_height, rgba, aw, ah, font, out_err)) {
        return 0;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, aw, ah, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    const uint32_t kb = static_cast<uint32_t>(std::max<int>(1, (aw * ah * 4 + 1023) / 1024));
    const uint32_t tex_handle = next_handle_++;
    textures_[tex_handle] = tex;
    texture_vram_kb_[tex_handle] = kb;
    total_tex_vram_kb_ += kb;
    font.tex_handle = tex_handle;

    const uint32_t font_handle = next_handle_++;
    fonts_[font_handle] = std::move(font);
    return font_handle;
}

void GlRenderer::DestroyFont(uint32_t font_id) {
    if (font_id == 0) return; // Preserve built-in fallback bitmap font
    auto it = fonts_.find(font_id);
    if (it == fonts_.end()) return;
    if (it->second.tex_handle != 0) {
        DestroyTexture(it->second.tex_handle);
    }
    fonts_.erase(it);
}

void GlRenderer::DrawText(uint32_t font_id, const std::string& text, float x, float y, float scale,
                          float r, float g, float b, float a) {
    if (text.empty()) return;
    auto it = fonts_.find(font_id);
    if (it == fonts_.end()) it = fonts_.find(0);
    if (it == fonts_.end()) return;
    const BitmapFont& font = it->second;
    const float safe_scale = std::max(0.1f, scale);

    float pen_x = x;
    float baseline_y = y + font.ascent * safe_scale;
    for (unsigned char ch : text) {
        if (ch == '\n') {
            pen_x = x;
            baseline_y += font.line_height * safe_scale;
            continue;
        }
        const int idx = static_cast<int>(ch) - font.first_char;
        if (idx < 0 || idx >= font.char_count) continue;
        const BakedGlyph& glyph = font.glyphs[static_cast<size_t>(idx)];
        if (!glyph.valid) continue;

        const float gx = pen_x + glyph.x0 * safe_scale;
        const float gy = baseline_y + glyph.y0 * safe_scale;
        const float gw = (glyph.x1 - glyph.x0) * safe_scale;
        const float gh = (glyph.y1 - glyph.y0) * safe_scale;
        if (gw > 0.0f && gh > 0.0f) {
            DrawSprite(font.tex_handle, gx, gy, gw, gh, glyph.u0, glyph.v0, glyph.u1, glyph.v1, r, g, b, a);
        }
        pen_x += glyph.x_advance * safe_scale;
    }
}

float GlRenderer::MeasureTextWidth(uint32_t font_id, const std::string& text, float scale) const {
    auto it = fonts_.find(font_id);
    if (it == fonts_.end()) it = fonts_.find(0);
    if (it == fonts_.end()) return 0.0f;
    const BitmapFont& font = it->second;
    const float safe_scale = std::max(0.1f, scale);
    float max_w = 0.0f, cur_w = 0.0f;
    for (unsigned char ch : text) {
        if (ch == '\n') {
            max_w = std::max(max_w, cur_w);
            cur_w = 0.0f;
            continue;
        }
        const int idx = static_cast<int>(ch) - font.first_char;
        if (idx >= 0 && idx < font.char_count) {
            cur_w += font.glyphs[static_cast<size_t>(idx)].x_advance * safe_scale;
        }
    }
    return std::max(max_w, cur_w);
}

void GlRenderer::ClearUnusedResources() {
    shadow_casters_.clear();
    shadow_casters_.shrink_to_fit();
    cull_scratch_lod0_.clear();
    cull_scratch_lod0_.shrink_to_fit();
    cull_scratch_lod1_.clear();
    cull_scratch_lod1_.shrink_to_fit();
    glFlush();
}

void GlRenderer::SetFog(float r, float g, float b, float start_dist, float end_dist) {
    fog_color_[0] = r;
    fog_color_[1] = g;
    fog_color_[2] = b;
    fog_range_[0] = start_dist;
    fog_range_[1] = end_dist;
}

void GlRenderer::SetLightDir(float x, float y, float z) {
    const float len = std::sqrt(x * x + y * y + z * z);
    if (len > 1e-5f) {
        light_dir_[0] = x / len;
        light_dir_[1] = y / len;
        light_dir_[2] = z / len;
        UpdateLightViewProj();
    }
}

void GlRenderer::SetSkyGradient(float tr, float tg, float tb, float hr, float hg, float hb, float br, float bg, float bb) {
    sky_enabled_ = true;
    sky_top_[0] = tr; sky_top_[1] = tg; sky_top_[2] = tb;
    sky_horizon_[0] = hr; sky_horizon_[1] = hg; sky_horizon_[2] = hb;
    sky_bottom_[0] = br; sky_bottom_[1] = bg; sky_bottom_[2] = bb;
}

void GlRenderer::ClearSkyGradient() {
    sky_enabled_ = false;
}

void GlRenderer::DestroyMesh(uint32_t mesh_id) {
    auto it = meshes_.find(mesh_id);
    if (it != meshes_.end()) {
        const GpuMesh& m = it->second;
        if (m.instance_vbo) glDeleteBuffers(1, &m.instance_vbo);
        if (m.ebo) glDeleteBuffers(1, &m.ebo);
        if (m.vbo) glDeleteBuffers(1, &m.vbo);
        if (m.vao) glDeleteVertexArrays(1, &m.vao);
        meshes_.erase(it);
    }
    auto vit = mesh_vram_kb_.find(mesh_id);
    if (vit != mesh_vram_kb_.end()) {
        total_mesh_vram_kb_ = (total_mesh_vram_kb_ >= vit->second) ? (total_mesh_vram_kb_ - vit->second) : 0;
        mesh_vram_kb_.erase(vit);
    }
}

uint32_t GlRenderer::CreateShader(const char* vert_src, const char* frag_src, std::string* out_err) {
    GLuint prog = CompileProgram(vert_src, frag_src, out_err);
    if (!prog) return 0;
    const uint32_t handle = next_handle_++;
    shaders_[handle] = prog;
    return handle;
}

void GlRenderer::DestroyShader(uint32_t shader_id) {
    auto it = shaders_.find(shader_id);
    if (it != shaders_.end()) {
        glDeleteProgram(it->second);
        shaders_.erase(it);
    }
    shader_textures_.erase(shader_id);
}

void GlRenderer::UseShader(uint32_t shader_id) {
    auto it = shaders_.find(shader_id);
    glUseProgram(it != shaders_.end() ? it->second : 0);
}

void GlRenderer::SetUniform1f(uint32_t shader_id, const char* name, float v) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniform1f(glGetUniformLocation(it->second, name), v);
}

void GlRenderer::SetUniform2f(uint32_t shader_id, const char* name, float x, float y) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniform2f(glGetUniformLocation(it->second, name), x, y);
}

void GlRenderer::SetUniform3f(uint32_t shader_id, const char* name, float x, float y, float z) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniform3f(glGetUniformLocation(it->second, name), x, y, z);
}

void GlRenderer::SetUniform4f(uint32_t shader_id, const char* name, float x, float y, float z, float w) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniform4f(glGetUniformLocation(it->second, name), x, y, z, w);
}

void GlRenderer::SetUniform1i(uint32_t shader_id, const char* name, int v) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniform1i(glGetUniformLocation(it->second, name), v);
}

void GlRenderer::SetUniformMat4(uint32_t shader_id, const char* name, const float mat4[16]) {
    auto it = shaders_.find(shader_id);
    if (it == shaders_.end()) return;
    glUseProgram(it->second);
    glUniformMatrix4fv(glGetUniformLocation(it->second, name), 1, GL_FALSE, mat4);
}

void GlRenderer::SetUniformTexture(uint32_t shader_id, const char* name, uint32_t slot, uint32_t tex_id) {
    if (!name || shaders_.find(shader_id) == shaders_.end()) return;
    auto& list = shader_textures_[shader_id];
    const uint32_t clamped_slot = std::clamp(slot, 2u, 7u);
    for (auto& item : list) {
        if (item.name == name) {
            item.slot = clamped_slot;
            item.tex_id = tex_id;
            return;
        }
    }
    list.push_back(BoundShaderTexture{name, clamped_slot, tex_id});
}

// =========================================================================
// Skeletal / Animated glTF Models
// =========================================================================
uint32_t GlRenderer::LoadAnimatedModelFromMemory(const uint8_t* bytes, size_t size, std::string* out_err) {
    GltfAnimatedModel def;
    if (!LoadAnimatedGltfFromMemory(bytes, size, def, out_err)) {
        return 0;
    }

    AnimatedModelInstance inst;
    inst.def = std::move(def);
    inst.bone_matrices.resize(GltfAnimatedModel::kMaxBones * 16, 0.0f);
    for (uint32_t b = 0; b < GltfAnimatedModel::kMaxBones; ++b) {
        SetIdentity(&inst.bone_matrices[b * 16]);
    }
    if (!inst.def.animations.empty()) {
        inst.cur_anim = 0;
    }

    uint64_t total_bytes = 0;
    for (const auto& part : inst.def.parts) {
        GpuSkinnedPart gp;
        gp.index_count = static_cast<uint32_t>(part.indices.size());
        gp.attached_node = part.attached_node;
        gp.double_sided = part.double_sided;
        gp.alpha_cutout = part.alpha_cutout;
        for (int c = 0; c < 4; ++c) gp.base_color[c] = part.base_color[c];

        if (!part.embedded_image.empty()) {
            std::string tex_err;
            gp.tex_id = LoadTextureFromMemory(part.embedded_image.data(), part.embedded_image.size(), false, true, &tex_err);
        }

        glGenVertexArrays(1, &gp.vao);
        glBindVertexArray(gp.vao);

        glGenBuffers(1, &gp.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, gp.vbo);
        const auto vbytes = static_cast<GLsizeiptr>(part.vertices.size() * sizeof(SkinnedVertex));
        glBufferData(GL_ARRAY_BUFFER, vbytes, part.vertices.data(), GL_STATIC_DRAW);

        glGenBuffers(1, &gp.ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gp.ebo);
        const auto ibytes = static_cast<GLsizeiptr>(part.indices.size() * sizeof(uint32_t));
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, ibytes, part.indices.data(), GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, px)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, nx)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, u)));
        glEnableVertexAttribArray(8);
        glVertexAttribPointer(8, 4, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, r)));
        glEnableVertexAttribArray(9);
        glVertexAttribPointer(9, 4, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, j0)));
        glEnableVertexAttribArray(10);
        glVertexAttribPointer(10, 4, GL_FLOAT, GL_FALSE, sizeof(SkinnedVertex), reinterpret_cast<void*>(offsetof(SkinnedVertex, w0)));

        glBindVertexArray(0);
        total_bytes += static_cast<uint64_t>(vbytes + ibytes);
        inst.gpu_parts.push_back(gp);
    }

    inst.vram_kb = static_cast<uint32_t>(std::max<uint64_t>(1ULL, (total_bytes + 1023ULL) / 1024ULL));
    total_mesh_vram_kb_ += inst.vram_kb;
    EvaluateAnimatedPose(inst);

    const uint32_t id = next_handle_++;
    animated_models_[id] = std::move(inst);
    return id;
}

void GlRenderer::PlayAnim(uint32_t model_id, const std::string& anim_name, bool loop, float blend_sec) {
    auto it = animated_models_.find(model_id);
    if (it == animated_models_.end()) return;
    AnimatedModelInstance& inst = it->second;
    int found = -1;
    for (size_t i = 0; i < inst.def.animations.size(); ++i) {
        if (inst.def.animations[i].name == anim_name) {
            found = static_cast<int>(i);
            break;
        }
    }
    if (found < 0) return;
    if (found != inst.cur_anim && blend_sec > 0.001f && inst.cur_anim >= 0) {
        inst.prev_anim = inst.cur_anim;
        inst.prev_time = inst.cur_time;
        inst.blend_elapsed = 0.0f;
        inst.blend_duration = blend_sec;
    } else if (found != inst.cur_anim) {
        inst.prev_anim = -1;
        inst.blend_duration = 0.0f;
    }
    if (found != inst.cur_anim) {
        inst.cur_time = 0.0f;
    }
    inst.cur_anim = found;
    inst.cur_loop = loop;
}

void GlRenderer::SetAnimSpeed(uint32_t model_id, float speed) {
    auto it = animated_models_.find(model_id);
    if (it != animated_models_.end()) {
        it->second.speed = std::clamp(speed, -8.0f, 8.0f);
    }
}

std::vector<std::string> GlRenderer::GetAnimNames(uint32_t model_id) const {
    std::vector<std::string> out;
    auto it = animated_models_.find(model_id);
    if (it == animated_models_.end()) return out;
    for (const auto& clip : it->second.def.animations) {
        out.push_back(clip.name);
    }
    return out;
}

void GlRenderer::EvaluateAnimatedPose(AnimatedModelInstance& inst) {
    const size_t n_nodes = inst.def.nodes.size();
    if (n_nodes == 0) return;

    struct NodeTRS {
        float t[3];
        float r[4];
        float s[3];
        bool has_mat = false;
        float mat[16];
    };
    std::vector<NodeTRS> pose(n_nodes);
    for (size_t i = 0; i < n_nodes; ++i) {
        const auto& src = inst.def.nodes[i];
        std::memcpy(pose[i].t, src.t, sizeof(float) * 3);
        std::memcpy(pose[i].r, src.r, sizeof(float) * 4);
        std::memcpy(pose[i].s, src.s, sizeof(float) * 3);
        pose[i].has_mat = src.has_matrix;
        std::memcpy(pose[i].mat, src.matrix, sizeof(float) * 16);
    }

    auto sample_clip = [&](int clip_idx, float time_sec, float blend_alpha) {
        if (clip_idx < 0 || static_cast<size_t>(clip_idx) >= inst.def.animations.size()) return;
        const GltfAnimationClip& clip = inst.def.animations[static_cast<size_t>(clip_idx)];
        for (const auto& ch : clip.channels) {
            if (ch.target_node < 0 || static_cast<size_t>(ch.target_node) >= n_nodes || ch.times.empty()) continue;
            NodeTRS& dst = pose[static_cast<size_t>(ch.target_node)];
            dst.has_mat = false;
            const size_t kcount = ch.times.size();
            size_t k0 = 0, k1 = 0;
            float frac = 0.0f;
            if (kcount == 1 || time_sec <= ch.times.front()) {
                k0 = k1 = 0;
            } else if (time_sec >= ch.times.back()) {
                k0 = k1 = kcount - 1;
            } else {
                auto upper = std::upper_bound(ch.times.begin(), ch.times.end(), time_sec);
                k1 = static_cast<size_t>(upper - ch.times.begin());
                k0 = k1 > 0 ? k1 - 1 : 0;
                const float span = ch.times[k1] - ch.times[k0];
                frac = (!ch.step && span > 1e-6f) ? std::clamp((time_sec - ch.times[k0]) / span, 0.0f, 1.0f) : 0.0f;
            }
            if (ch.path == GltfAnimPath::Rotation) {
                float q[4];
                QuatSlerp(&ch.values[k0 * 4], &ch.values[k1 * 4], frac, q);
                if (blend_alpha >= 0.999f) std::memcpy(dst.r, q, sizeof(float) * 4);
                else QuatSlerp(dst.r, q, blend_alpha, dst.r);
            } else {
                float v[3];
                for (int c = 0; c < 3; ++c) {
                    v[c] = ch.values[k0 * 3 + c] * (1.0f - frac) + ch.values[k1 * 3 + c] * frac;
                }
                float* target = (ch.path == GltfAnimPath::Translation) ? dst.t : dst.s;
                for (int c = 0; c < 3; ++c) {
                    target[c] = target[c] * (1.0f - blend_alpha) + v[c] * blend_alpha;
                }
            }
        }
    };

    if (inst.prev_anim >= 0 && inst.blend_duration > 0.001f && inst.blend_elapsed < inst.blend_duration) {
        const float alpha = std::clamp(inst.blend_elapsed / inst.blend_duration, 0.0f, 1.0f);
        sample_clip(inst.prev_anim, inst.prev_time, 1.0f);
        sample_clip(inst.cur_anim, inst.cur_time, alpha);
    } else if (inst.cur_anim >= 0) {
        sample_clip(inst.cur_anim, inst.cur_time, 1.0f);
    }

    std::vector<float> local_mats(n_nodes * 16, 0.0f);
    std::vector<float> world_mats(n_nodes * 16, 0.0f);
    std::vector<uint8_t> state(n_nodes, 0); // 0=unvisited, 1=visiting, 2=done

    for (size_t i = 0; i < n_nodes; ++i) {
        if (pose[i].has_mat) {
            std::memcpy(&local_mats[i * 16], pose[i].mat, sizeof(float) * 16);
        } else {
            ComposeTRS(pose[i].t, pose[i].r, pose[i].s, &local_mats[i * 16]);
        }
    }

    auto resolve_world = [&](auto& self_fn, size_t idx) -> const float* {
        if (state[idx] == 2) return &world_mats[idx * 16];
        if (state[idx] == 1) {
            SetIdentity(&world_mats[idx * 16]);
            return &world_mats[idx * 16];
        }
        state[idx] = 1;
        const int32_t parent = inst.def.nodes[idx].parent;
        if (parent >= 0 && static_cast<size_t>(parent) < n_nodes) {
            const float* pm = self_fn(self_fn, static_cast<size_t>(parent));
            MulMat4(&world_mats[idx * 16], pm, &local_mats[idx * 16]);
        } else {
            std::memcpy(&world_mats[idx * 16], &local_mats[idx * 16], sizeof(float) * 16);
        }
        state[idx] = 2;
        return &world_mats[idx * 16];
    };

    for (size_t i = 0; i < n_nodes; ++i) {
        resolve_world(resolve_world, i);
    }

    const size_t jcount = std::min<size_t>(inst.def.joint_nodes.size(), GltfAnimatedModel::kMaxBones);
    for (size_t j = 0; j < jcount; ++j) {
        const int32_t nidx = inst.def.joint_nodes[j];
        if (nidx >= 0 && static_cast<size_t>(nidx) < n_nodes) {
            MulMat4(&inst.bone_matrices[j * 16], &world_mats[static_cast<size_t>(nidx) * 16], &inst.def.inv_bind_matrices[j * 16]);
        } else {
            SetIdentity(&inst.bone_matrices[j * 16]);
        }
    }
    if (jcount == 0) {
        // Unskinned rigid node animation fallback: store node world transforms in bone slots up to kMaxBones
        const size_t copy_n = std::min<size_t>(n_nodes, GltfAnimatedModel::kMaxBones);
        for (size_t i = 0; i < copy_n; ++i) {
            std::memcpy(&inst.bone_matrices[i * 16], &world_mats[i * 16], sizeof(float) * 16);
        }
    }
}

void GlRenderer::UpdateAnimations(float dt) {
    if (dt <= 0.0f) return;
    for (auto& [_, inst] : animated_models_) {
        if (inst.cur_anim < 0 || static_cast<size_t>(inst.cur_anim) >= inst.def.animations.size()) continue;
        const float adv = dt * inst.speed;
        const float dur = inst.def.animations[static_cast<size_t>(inst.cur_anim)].duration;
        if (dur > 1e-4f) {
            inst.cur_time += adv;
            if (inst.cur_loop) {
                inst.cur_time = std::fmod(inst.cur_time, dur);
                if (inst.cur_time < 0.0f) inst.cur_time += dur;
            } else {
                inst.cur_time = std::clamp(inst.cur_time, 0.0f, dur);
            }
        }
        if (inst.prev_anim >= 0 && inst.blend_duration > 0.001f) {
            inst.blend_elapsed += dt;
            const float pdur = inst.def.animations[static_cast<size_t>(inst.prev_anim)].duration;
            if (pdur > 1e-4f) {
                inst.prev_time = std::fmod(inst.prev_time + adv, pdur);
                if (inst.prev_time < 0.0f) inst.prev_time += pdur;
            }
            if (inst.blend_elapsed >= inst.blend_duration) {
                inst.prev_anim = -1;
                inst.blend_duration = 0.0f;
            }
        }
        EvaluateAnimatedPose(inst);
    }
}

void GlRenderer::DrawAnimatedModel(uint32_t model_id, const float model_mat4[16], uint32_t tex_override,
                                   uint32_t shader_id, float r, float g, float b, float a) {
    if (!model_mat4) return;
    auto it = animated_models_.find(model_id);
    if (it == animated_models_.end()) return;
    const AnimatedModelInstance& inst = it->second;
    FlushSprites();

    if (in_shadow_pass_) {
        if (!shadow_skinned_prog_) return;
        glUseProgram(shadow_skinned_prog_);
        glUniformMatrix4fv(glGetUniformLocation(shadow_skinned_prog_, "uLightViewProj"), 1, GL_FALSE, light_view_proj_);
        glUniformMatrix4fv(glGetUniformLocation(shadow_skinned_prog_, "uModel"), 1, GL_FALSE, model_mat4);
        const GLint bones_loc = glGetUniformLocation(shadow_skinned_prog_, "uBones");
        if (bones_loc >= 0) {
            glUniformMatrix4fv(bones_loc, static_cast<GLsizei>(GltfAnimatedModel::kMaxBones), GL_FALSE, inst.bone_matrices.data());
        }
        for (const auto& gp : inst.gpu_parts) {
            if (gp.double_sided) glDisable(GL_CULL_FACE);
            else { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }
            glUniform1f(glGetUniformLocation(shadow_skinned_prog_, "uAlphaCutout"), gp.alpha_cutout);
            const uint32_t use_tex_id = (tex_override != 0) ? tex_override : gp.tex_id;
            GLuint gl_tex = white_tex_;
            if (use_tex_id != 0) {
                auto tit = textures_.find(use_tex_id);
                if (tit != textures_.end()) gl_tex = tit->second;
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, gl_tex);
            glUniform1i(glGetUniformLocation(shadow_skinned_prog_, "uTex"), 0);
            glBindVertexArray(gp.vao);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(gp.index_count), GL_UNSIGNED_INT, nullptr);
            glBindVertexArray(0);
            ++stats_.draw_calls;
            last_shadow_triangles_ += gp.index_count / 3;
        }
        return;
    }

    if (!in_light_pass_ && shadows_enabled_ && shadow_casters_.size() < 512) {
        ShadowCasterCmd cmd{};
        cmd.mesh_id = model_id;
        cmd.tex_id = tex_override;
        cmd.count = 1;
        cmd.is_skinned = true;
        std::memcpy(cmd.model_mat4, model_mat4, sizeof(float) * 16);
        shadow_casters_.push_back(cmd);
    }

    if (in_light_pass_) {
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    GLuint prog = skinned_prog_;
    if (shader_id != 0) {
        auto sit = shaders_.find(shader_id);
        if (sit != shaders_.end()) prog = sit->second;
    }
    if (!prog) return;
    glUseProgram(prog);
    const float zero_emissive[3]{0.0f, 0.0f, 0.0f};
    GLint mdl_loc = glGetUniformLocation(prog, "uModel");
    if (mdl_loc >= 0) glUniformMatrix4fv(mdl_loc, 1, GL_FALSE, model_mat4);

    float identity_bone[16];
    SetIdentity(identity_bone);
    GLint bones_loc = glGetUniformLocation(prog, "uBones");
    const bool has_skin = !inst.def.joint_nodes.empty();

    for (const auto& gp : inst.gpu_parts) {
        if (gp.double_sided) glDisable(GL_CULL_FACE);
        else { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); }

        BindCommonLightingUniforms(prog, shader_id, true, gp.alpha_cutout, 0.0f, 0.0f, zero_emissive);
        if (bones_loc >= 0) {
            if (has_skin) {
                glUniformMatrix4fv(bones_loc, static_cast<GLsizei>(GltfAnimatedModel::kMaxBones), GL_FALSE, inst.bone_matrices.data());
            } else if (gp.attached_node >= 0 && static_cast<uint32_t>(gp.attached_node) < GltfAnimatedModel::kMaxBones) {
                glUniformMatrix4fv(bones_loc, 1, GL_FALSE, &inst.bone_matrices[static_cast<size_t>(gp.attached_node) * 16]);
            } else {
                glUniformMatrix4fv(bones_loc, 1, GL_FALSE, identity_bone);
            }
        }
        GLint col_loc = glGetUniformLocation(prog, "uColor");
        if (col_loc >= 0) {
            glUniform4f(col_loc, r * gp.base_color[0], g * gp.base_color[1], b * gp.base_color[2], a * gp.base_color[3]);
        }

        const uint32_t use_tex_id = (tex_override != 0) ? tex_override : gp.tex_id;
        GLuint gl_tex = white_tex_;
        if (use_tex_id != 0) {
            auto tit = textures_.find(use_tex_id);
            if (tit != textures_.end()) gl_tex = tit->second;
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, gl_tex);
        GLint tx_loc = glGetUniformLocation(prog, "uTex");
        if (tx_loc >= 0) glUniform1i(tx_loc, 0);

        glBindVertexArray(gp.vao);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(gp.index_count), GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
        ++stats_.draw_calls;
        ++stats_.instances_drawn;
        stats_.triangles_drawn += gp.index_count / 3;
    }
}

void GlRenderer::DestroyAnimatedModel(uint32_t model_id) {
    auto it = animated_models_.find(model_id);
    if (it == animated_models_.end()) return;
    for (const auto& gp : it->second.gpu_parts) {
        if (gp.ebo) glDeleteBuffers(1, &gp.ebo);
        if (gp.vbo) glDeleteBuffers(1, &gp.vbo);
        if (gp.vao) glDeleteVertexArrays(1, &gp.vao);
    }
    total_mesh_vram_kb_ = (total_mesh_vram_kb_ >= it->second.vram_kb) ? (total_mesh_vram_kb_ - it->second.vram_kb) : 0;
    animated_models_.erase(it);
}

// =========================================================================
// Native C++ 3D Particle System (fx.*)
// =========================================================================
uint32_t GlRenderer::CreateParticleEmitter(const ParticleEmitterConfig& cfg) {
    ParticleEmitterState st;
    st.cfg = cfg;
    st.cfg.max_particles = std::clamp(cfg.max_particles, 8u, 512u);
    st.pool.resize(st.cfg.max_particles);
    const uint32_t id = next_handle_++;
    emitters_[id] = std::move(st);
    return id;
}

void GlRenderer::BurstParticles(uint32_t emitter_id, float x, float y, float z, uint32_t count) {
    auto it = emitters_.find(emitter_id);
    if (it == emitters_.end()) return;
    ParticleEmitterState& st = it->second;
    auto next_rand = [&]() -> float {
        rng_state_ = rng_state_ * 1664525u + 1013904223u;
        return static_cast<float>((rng_state_ >> 8) & 0xFFFFu) / 65535.0f;
    };
    uint32_t spawned = 0;
    for (auto& p : st.pool) {
        if (spawned >= count) break;
        if (p.alive) continue;
        p.alive = true;
        p.x = x; p.y = y; p.z = z;
        p.age = 0.0f;
        p.life = st.cfg.life_min + (st.cfg.life_max - st.cfg.life_min) * next_rand();
        p.life = std::max(0.05f, p.life);
        const float spd = st.cfg.speed_min + (st.cfg.speed_max - st.cfg.speed_min) * next_rand();
        float dx = st.cfg.dir[0] + (next_rand() * 2.0f - 1.0f) * st.cfg.spread;
        float dy = st.cfg.dir[1] + (next_rand() * 2.0f - 1.0f) * st.cfg.spread;
        float dz = st.cfg.dir[2] + (next_rand() * 2.0f - 1.0f) * st.cfg.spread;
        const float dlen = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dlen > 1e-5f) { dx /= dlen; dy /= dlen; dz /= dlen; }
        p.vx = dx * spd; p.vy = dy * spd; p.vz = dz * spd;
        ++spawned;
    }
}

void GlRenderer::SetParticleEmitterPos(uint32_t emitter_id, float x, float y, float z) {
    auto it = emitters_.find(emitter_id);
    if (it == emitters_.end()) return;
    it->second.cfg.pos[0] = x;
    it->second.cfg.pos[1] = y;
    it->second.cfg.pos[2] = z;
}

void GlRenderer::SetParticleEmitterActive(uint32_t emitter_id, bool active) {
    auto it = emitters_.find(emitter_id);
    if (it != emitters_.end()) it->second.cfg.active = active;
}

void GlRenderer::DestroyParticleEmitter(uint32_t emitter_id) {
    emitters_.erase(emitter_id);
}

void GlRenderer::UpdateParticles(float dt) {
    if (dt <= 0.0f || emitters_.empty()) return;
    for (auto& [id, st] : emitters_) {
        if (st.cfg.active && st.cfg.emit_rate > 0.0f) {
            st.emit_accum += dt * st.cfg.emit_rate;
            const uint32_t spawn_n = static_cast<uint32_t>(st.emit_accum);
            if (spawn_n > 0) {
                st.emit_accum -= static_cast<float>(spawn_n);
                BurstParticles(id, st.cfg.pos[0], st.cfg.pos[1], st.cfg.pos[2], spawn_n);
            }
        }
        for (auto& p : st.pool) {
            if (!p.alive) continue;
            p.age += dt;
            if (p.age >= p.life) {
                p.alive = false;
                continue;
            }
            p.vy += st.cfg.gravity * dt;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
            p.z += p.vz * dt;
        }
    }
}

void GlRenderer::DrawParticles() {
    if (emitters_.empty() || !billboard_prog_ || !billboard_vao_ || !has_view_proj_3d_) return;
    auto norm3 = [](float& x, float& y, float& z, float fx, float fy, float fz) {
        const float len = std::sqrt(x * x + y * y + z * z);
        if (len > 1e-5f) { x /= len; y /= len; z /= len; }
        else { x = fx; y = fy; z = fz; }
    };
    float rx = view_proj_3d_[0], ry = view_proj_3d_[4], rz = view_proj_3d_[8];
    float ux = view_proj_3d_[1], uy = view_proj_3d_[5], uz = view_proj_3d_[9];
    norm3(rx, ry, rz, 1.0f, 0.0f, 0.0f);
    norm3(ux, uy, uz, 0.0f, 1.0f, 0.0f);

    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);

    glUseProgram(billboard_prog_);
    glUniformMatrix4fv(glGetUniformLocation(billboard_prog_, "uViewProj"), 1, GL_FALSE, view_proj_3d_);
    glUniform3f(glGetUniformLocation(billboard_prog_, "uCamRight"), rx, ry, rz);
    glUniform3f(glGetUniformLocation(billboard_prog_, "uCamUp"), ux, uy, uz);
    const GLint c_loc = glGetUniformLocation(billboard_prog_, "uCenter");
    const GLint s_loc = glGetUniformLocation(billboard_prog_, "uSize");
    const GLint k_loc = glGetUniformLocation(billboard_prog_, "uColor");

    glBindVertexArray(billboard_vao_);
    for (const auto& [_, st] : emitters_) {
        GLuint gl_tex = white_tex_;
        if (st.cfg.tex_id != 0) {
            auto tit = textures_.find(st.cfg.tex_id);
            if (tit != textures_.end()) gl_tex = tit->second;
        }
        glBlendFunc(GL_SRC_ALPHA, st.cfg.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, gl_tex);
        glUniform1i(glGetUniformLocation(billboard_prog_, "uTex"), 0);

        for (const auto& p : st.pool) {
            if (!p.alive) continue;
            const float t = std::clamp(p.age / p.life, 0.0f, 1.0f);
            const float sz = st.cfg.size_start + (st.cfg.size_end - st.cfg.size_start) * t;
            const float cr = st.cfg.color_start[0] + (st.cfg.color_end[0] - st.cfg.color_start[0]) * t;
            const float cg = st.cfg.color_start[1] + (st.cfg.color_end[1] - st.cfg.color_start[1]) * t;
            const float cb = st.cfg.color_start[2] + (st.cfg.color_end[2] - st.cfg.color_start[2]) * t;
            const float ca = st.cfg.color_start[3] + (st.cfg.color_end[3] - st.cfg.color_start[3]) * t;
            glUniform3f(c_loc, p.x, p.y, p.z);
            glUniform2f(s_loc, sz, sz);
            glUniform4f(k_loc, cr, cg, cb, ca);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            ++stats_.draw_calls;
            stats_.triangles_drawn += 2;
        }
    }
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

uint32_t GlRenderer::CreateUserFbo(uint32_t width, uint32_t height, bool with_depth) {
    FrameTarget ft;
    if (!CreateFrameTarget(ft, width, height, with_depth)) return 0;
    const uint32_t handle = next_handle_++;
    user_fbos_[handle] = ft;
    return handle;
}

void GlRenderer::BindUserFbo(uint32_t fbo_handle) {
    if (fbo_handle == 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, main_fbo_.fbo);
        glViewport(0, 0, static_cast<GLsizei>(main_fbo_.width), static_cast<GLsizei>(main_fbo_.height));
        return;
    }
    auto it = user_fbos_.find(fbo_handle);
    if (it == user_fbos_.end()) return;
    glBindFramebuffer(GL_FRAMEBUFFER, it->second.fbo);
    glViewport(0, 0, static_cast<GLsizei>(it->second.width), static_cast<GLsizei>(it->second.height));
}

void GlRenderer::DestroyUserFbo(uint32_t fbo_handle) {
    auto it = user_fbos_.find(fbo_handle);
    if (it == user_fbos_.end()) return;
    DestroyFrameTarget(it->second);
    user_fbos_.erase(it);
}

}  // namespace myengine
