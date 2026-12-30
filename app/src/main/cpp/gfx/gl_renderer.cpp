#include "gfx/gl_renderer.h"
#include "core/log.h"
#include "gfx/gltf_loader.h"
#include "gfx/ktx_loader.h"
#include "gfx/shaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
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

bool GlRenderer::Init(uint32_t surface_w, uint32_t surface_h, uint32_t internal_w, uint32_t internal_h) {
    Shutdown();
    surface_w_ = std::max(1u, surface_w);
    surface_h_ = std::max(1u, surface_h);
    internal_w_ = std::max(160u, internal_w);
    internal_h_ = std::max(90u, internal_h);

    std::string err;
    sprite_prog_ = CompileProgram(shaders::kSpriteVert, shaders::kSpriteFrag, &err);
    instanced_prog_ = CompileProgram(shaders::kInstancedVert, shaders::kInstancedFrag, &err);
    screen_prog_ = CompileProgram(shaders::kScreenVert, shaders::kScreenFrag, &err);
    sky_prog_ = CompileProgram(shaders::kSkyVert, shaders::kSkyFrag, &err);
    billboard_prog_ = CompileProgram(shaders::kBillboardVert, shaders::kBillboardFrag, &err);
    if (!sprite_prog_ || !instanced_prog_ || !screen_prog_ || !sky_prog_ || !billboard_prog_) {
        LOGE("Failed to compile built-in GLES 3.0 shaders: %s", err.c_str());
        return false;
    }

    InitDefaultResources();
    InitBuiltinFallbackFont();
    InitSpriteBatcher();

    // Pass 1: Main FBO (internal resolution)
    if (!CreateFrameTarget(main_fbo_, internal_w_, internal_h_, true)) {
        LOGE("Failed to create Main FBO (%ux%u)", internal_w_, internal_h_);
        return false;
    }

    // Pass 2: Light FBO (1/4 resolution for additive glow — saves huge PowerVR fillrate)
    const uint32_t lw = std::max(64u, internal_w_ / 4u);
    const uint32_t lh = std::max(36u, internal_h_ / 4u);
    if (!CreateFrameTarget(light_fbo_, lw, lh, false)) {
        LOGE("Failed to create Light FBO (%ux%u)", lw, lh);
        return false;
    }

    SetOrtho(view_proj_2d_, 0.0f, static_cast<float>(internal_w_), static_cast<float>(internal_h_), 0.0f, -1.0f, 1.0f);
    SetIdentity(view_proj_3d_);

    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    initialized_ = true;
    LOGI("GlRenderer initialized: surface=%ux%u, mainFBO=%ux%u, lightFBO=%ux%u",
         surface_w_, surface_h_, internal_w_, internal_h_, lw, lh);
    return true;
}

void GlRenderer::Shutdown() {
    for (auto& [_, tex] : textures_) glDeleteTextures(1, &tex);
    textures_.clear();

    for (auto& [_, m] : meshes_) {
        if (m.instance_vbo) glDeleteBuffers(1, &m.instance_vbo);
        if (m.ebo) glDeleteBuffers(1, &m.ebo);
        if (m.vbo) glDeleteBuffers(1, &m.vbo);
        if (m.vao) glDeleteVertexArrays(1, &m.vao);
    }
    meshes_.clear();

    for (auto& [_, p] : shaders_) glDeleteProgram(p);
    shaders_.clear();

    for (auto& [_, f] : user_fbos_) DestroyFrameTarget(f);
    user_fbos_.clear();
    fonts_.clear();

    DestroyFrameTarget(main_fbo_);
    DestroyFrameTarget(light_fbo_);

    if (sprite_ebo_) glDeleteBuffers(1, &sprite_ebo_);
    if (sprite_vbo_) glDeleteBuffers(1, &sprite_vbo_);
    if (sprite_vao_) glDeleteVertexArrays(1, &sprite_vao_);
    if (billboard_vbo_) glDeleteBuffers(1, &billboard_vbo_);
    if (billboard_vao_) glDeleteVertexArrays(1, &billboard_vao_);
    if (screen_vao_) glDeleteVertexArrays(1, &screen_vao_);
    if (sprite_prog_) glDeleteProgram(sprite_prog_);
    if (instanced_prog_) glDeleteProgram(instanced_prog_);
    if (screen_prog_) glDeleteProgram(screen_prog_);
    if (sky_prog_) glDeleteProgram(sky_prog_);
    if (billboard_prog_) glDeleteProgram(billboard_prog_);
    if (white_tex_) glDeleteTextures(1, &white_tex_);

    sprite_ebo_ = sprite_vbo_ = sprite_vao_ = screen_vao_ = billboard_vao_ = billboard_vbo_ = 0;
    sprite_prog_ = instanced_prog_ = screen_prog_ = sky_prog_ = billboard_prog_ = 0;
    white_tex_ = lut_tex_ = 0;
    sprite_verts_.clear();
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

bool GlRenderer::CreateFrameTarget(FrameTarget& target, uint32_t w, uint32_t h, bool with_depth_stencil) {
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

    if (with_depth_stencil) {
        glGenRenderbuffers(1, &target.depth_stencil_rbo);
        glBindRenderbuffer(GL_RENDERBUFFER, target.depth_stencil_rbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, target.depth_stencil_rbo);
    }

    const bool ok = (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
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

void GlRenderer::ResizeSurface(uint32_t surface_w, uint32_t surface_h) {
    surface_w_ = std::max(1u, surface_w);
    surface_h_ = std::max(1u, surface_h);
}

void GlRenderer::SetInternalResolution(uint32_t internal_w, uint32_t internal_h) {
    internal_w_ = std::max(160u, internal_w);
    internal_h_ = std::max(90u, internal_h);
    if (!initialized_) return;
    CreateFrameTarget(main_fbo_, internal_w_, internal_h_, true);
    CreateFrameTarget(light_fbo_, std::max(64u, internal_w_ / 4u), std::max(36u, internal_h_ / 4u), false);
    SetOrtho(view_proj_2d_, 0.0f, static_cast<float>(internal_w_), static_cast<float>(internal_h_), 0.0f, -1.0f, 1.0f);
}

void GlRenderer::SetPostProcess(bool enable_bloom, bool enable_cas, float cas_sharpness, float glow_strength) {
    enable_bloom_ = enable_bloom;
    enable_cas_ = enable_cas;
    cas_sharpness_ = std::clamp(cas_sharpness, 0.0f, 1.0f);
    glow_strength_ = std::clamp(glow_strength, 0.0f, 2.0f);
}

void GlRenderer::DrawSkyPass() {
    if (!sky_enabled_ || !sky_prog_) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);

    glUseProgram(sky_prog_);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyTop"), sky_top_[0], sky_top_[1], sky_top_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyHorizon"), sky_horizon_[0], sky_horizon_[1], sky_horizon_[2]);
    glUniform3f(glGetUniformLocation(sky_prog_, "uSkyBottom"), sky_bottom_[0], sky_bottom_[1], sky_bottom_[2]);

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
    stats_ = RenderStats{};
    stats_.main_width = main_fbo_.width;
    stats_.main_height = main_fbo_.height;
    stats_.light_width = light_fbo_.width;
    stats_.light_height = light_fbo_.height;

    glBindFramebuffer(GL_FRAMEBUFFER, main_fbo_.fbo);
    glViewport(0, 0, static_cast<GLsizei>(main_fbo_.width), static_cast<GLsizei>(main_fbo_.height));
    glDisable(GL_SCISSOR_TEST);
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

    // Aspect-ratio-preserving viewport (letterbox/pillarbox) so 16:9 ROMs never stretch
    // on 20:9 phones, foldables, or 4:3 tablets.
    const float target_aspect = static_cast<float>(main_fbo_.width) / static_cast<float>(main_fbo_.height);
    const float screen_aspect = static_cast<float>(surface_w_) / static_cast<float>(surface_h_);
    int vp_x = 0, vp_y = 0;
    int vp_w = static_cast<int>(surface_w_);
    int vp_h = static_cast<int>(surface_h_);
    if (screen_aspect > target_aspect) {
        vp_w = static_cast<int>(static_cast<float>(surface_h_) * target_aspect);
        vp_x = (static_cast<int>(surface_w_) - vp_w) / 2;
    } else if (screen_aspect < target_aspect) {
        vp_h = static_cast<int>(static_cast<float>(surface_w_) / target_aspect);
        vp_y = (static_cast<int>(surface_h_) - vp_h) / 2;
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
}

uint32_t GlRenderer::LoadTextureFromMemory(const uint8_t* bytes, size_t size, bool is_ktx, bool linear_filter, std::string* out_err) {
    const bool has_ktx_magic = (bytes && size >= 4 &&
                                bytes[0] == 0xAB && bytes[1] == 0x4B && bytes[2] == 0x54 && bytes[3] == 0x58);
    if (is_ktx || has_ktx_magic) {
        KtxTextureData ktx;
        if (!ParseKtx1(bytes, size, ktx, out_err)) return 0;
        GLuint tex = UploadKtxTexture(ktx, linear_filter);
        if (!tex) return 0;
        const uint32_t handle = next_handle_++;
        textures_[handle] = tex;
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

    const uint32_t handle = next_handle_++;
    textures_[handle] = tex;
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

uint32_t GlRenderer::CreateInstancedMesh(const uint8_t* gltf_bytes, size_t gltf_size, uint32_t max_instances, std::string* out_err) {
    CpuMeshData cpu;
    if (!LoadGltfFromMemory(gltf_bytes, gltf_size, cpu, out_err)) {
        return 0;
    }
    max_instances = std::max(1u, max_instances);

    GpuMesh mesh{};
    mesh.index_count = static_cast<uint32_t>(cpu.indices.size());
    mesh.is_instanced = (max_instances > 1);
    mesh.max_instances = max_instances;
    mesh.active_instances = 1;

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

    const uint32_t handle = next_handle_++;
    meshes_[handle] = mesh;
    return handle;
}

bool GlRenderer::UpdateInstanceBuffer(uint32_t mesh_id, const float* instance_data, uint32_t float_count, uint32_t instance_count) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end() || !instance_data) return false;
    GpuMesh& m = it->second;

    const uint32_t clamped = std::min(instance_count, m.max_instances);
    const uint32_t max_bytes = static_cast<uint32_t>(clamped * GpuMesh::kInstanceFloats * sizeof(float));
    const uint32_t upload_bytes = std::min(max_bytes, static_cast<uint32_t>(float_count * sizeof(float)));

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

void GlRenderer::DrawInstanced(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t override_count) {
    auto it = meshes_.find(mesh_id);
    if (it == meshes_.end()) return;
    const GpuMesh& m = it->second;

    const uint32_t count = override_count > 0 ? std::min(override_count, m.max_instances) : m.active_instances;
    if (count == 0) return;

    FlushSprites();
    if (in_light_pass_) {
        glDisable(GL_DEPTH_TEST);
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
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
    GLint vp_loc = glGetUniformLocation(prog, "uViewProj");
    if (vp_loc >= 0) glUniformMatrix4fv(vp_loc, 1, GL_FALSE, view_proj_3d_);
    GLint ld_loc = glGetUniformLocation(prog, "uLightDir");
    if (ld_loc >= 0) glUniform3f(ld_loc, light_dir_[0], light_dir_[1], light_dir_[2]);
    GLint fc_loc = glGetUniformLocation(prog, "uFogColor");
    if (fc_loc >= 0) glUniform3f(fc_loc, fog_color_[0], fog_color_[1], fog_color_[2]);
    GLint fr_loc = glGetUniformLocation(prog, "uFogRange");
    if (fr_loc >= 0) glUniform2f(fr_loc, fog_range_[0], fog_range_[1]);
    GLint ac_loc = glGetUniformLocation(prog, "uAlphaCutout");
    if (ac_loc >= 0) glUniform1f(ac_loc, m.alpha_cutout);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, gl_tex);
    GLint tx_loc = glGetUniformLocation(prog, "uTex");
    if (tx_loc >= 0) glUniform1i(tx_loc, 0);

    glBindVertexArray(m.vao);
    glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(m.index_count), GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(count));
    glBindVertexArray(0);

    ++stats_.draw_calls;
    stats_.instances_drawn += count;
}

void GlRenderer::DrawMeshSingle(uint32_t mesh_id, const float model_mat4[16], uint32_t tex_id,
                                uint32_t shader_id, float r, float g, float b, float a) {
    if (!model_mat4) return;
    float inst[20];
    std::memcpy(inst, model_mat4, sizeof(float) * 16);
    inst[16] = r; inst[17] = g; inst[18] = b; inst[19] = a;
    if (UpdateInstanceBuffer(mesh_id, inst, 20, 1)) {
        DrawInstanced(mesh_id, tex_id, shader_id, 1);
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

    const uint32_t tex_handle = next_handle_++;
    textures_[tex_handle] = tex;
    font.tex_handle = tex_handle;

    const uint32_t font_handle = next_handle_++;
    fonts_[font_handle] = std::move(font);
    return font_handle;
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
    if (it == meshes_.end()) return;
    const GpuMesh& m = it->second;
    if (m.instance_vbo) glDeleteBuffers(1, &m.instance_vbo);
    if (m.ebo) glDeleteBuffers(1, &m.ebo);
    if (m.vbo) glDeleteBuffers(1, &m.vbo);
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    meshes_.erase(it);
}

uint32_t GlRenderer::CreateShader(const char* vert_src, const char* frag_src, std::string* out_err) {
    GLuint prog = CompileProgram(vert_src, frag_src, out_err);
    if (!prog) return 0;
    const uint32_t handle = next_handle_++;
    shaders_[handle] = prog;
    return handle;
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
