#include "script/luajit_bridge.h"
#include "audio/audio_engine.h"
#include "core/log.h"
#include "core/myrom_vfs.h"
#include "gfx/gl_renderer.h"
#include "phys/phys_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "luajit.h"
#include "lualib.h"
}

namespace myengine {

namespace {

// Active singleton pointer for LuaJIT C FFI fast-path calls (strictly called on render thread)
GlRenderer* g_ffi_renderer = nullptr;
constexpr const char* kBridgeRegistryKey = "MYENGINE_BRIDGE_PTR";

LuaJitBridge* GetBridge(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kBridgeRegistryKey);
    auto* ptr = static_cast<LuaJitBridge*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return ptr;
}

int TracebackHandler(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    if (!msg) msg = "(non-string Lua error)";
    luaL_traceback(L, L, msg, 1);
    return 1;
}

// --- Custom module searcher reading require("foo.bar") straight from MYROM1 VFS / Dev Mode ---
int VfsLuaSearcher(lua_State* L) {
    auto* self = GetBridge(L);
    const char* mod_name = luaL_checkstring(L, 1);
    if (!self) return 0;

    std::string path = mod_name;
    for (char& c : path) if (c == '.') c = '/';
    path += ".lua";

    // Read via global registry helper stored during Init
    lua_getfield(L, LUA_REGISTRYINDEX, "MYENGINE_VFS_PTR");
    auto* vfs = static_cast<MyRomVfs*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    if (!vfs || !vfs->Exists(path)) {
        lua_pushfstring(L, "\n\tno file '%s' in MYROM1 VFS", path.c_str());
        return 1;
    }
    std::string src, err;
    if (!vfs->ReadText(path, src, &err)) {
        lua_pushfstring(L, "\n\tfailed reading '%s': %s", path.c_str(), err.c_str());
        return 1;
    }
    if (luaL_loadbuffer(L, src.data(), src.size(), ("@" + path).c_str()) != 0) {
        return lua_error(L);
    }
    return 1;
}

// Helper pointers stored in registry for lightweight static Lua C functions
template <typename T>
T* GetRegPtr(lua_State* L, const char* key) {
    lua_getfield(L, LUA_REGISTRYINDEX, key);
    auto* p = static_cast<T*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return p;
}

// ======================== gfx.* ========================
int l_gfx_load_texture(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* path = luaL_checkstring(L, 1);
    const bool linear = lua_isnone(L, 2) ? true : lua_toboolean(L, 2);

    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs->ReadAsset(path, bytes, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_texture] ") + path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    const std::string p(path);
    const bool is_ktx = (p.size() >= 4 && p.compare(p.size() - 4, 4, ".ktx") == 0);
    uint32_t tex = r->LoadTextureFromMemory(bytes.data(), bytes.size(), is_ktx, linear, &err);
    if (!tex) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_texture] ") + path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(tex));
    return 1;
}

int l_gfx_destroy_texture(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->DestroyTexture(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_gfx_draw_sprite(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t tex = static_cast<uint32_t>(luaL_optinteger(L, 1, 0));
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float w = static_cast<float>(luaL_checknumber(L, 4));
    const float h = static_cast<float>(luaL_checknumber(L, 5));
    const float cr = static_cast<float>(luaL_optnumber(L, 6, 1.0));
    const float cg = static_cast<float>(luaL_optnumber(L, 7, 1.0));
    const float cb = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    const float ca = static_cast<float>(luaL_optnumber(L, 9, 1.0));
    r->DrawSprite(tex, x, y, w, h, 0, 0, 1, 1, cr, cg, cb, ca);
    return 0;
}

int l_gfx_create_instanced_mesh(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* glb_path = luaL_checkstring(L, 1);
    const uint32_t max_instances = static_cast<uint32_t>(luaL_optinteger(L, 2, 1024));

    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs->ReadAsset(glb_path, bytes, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.create_instanced_mesh] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    uint32_t mesh_id = r->CreateInstancedMesh(bytes.data(), bytes.size(), max_instances, &err);
    if (!mesh_id) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.create_instanced_mesh] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(mesh_id));
    return 1;
}

int l_gfx_destroy_mesh(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->DestroyMesh(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_gfx_set_mesh_material(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const bool double_sided = lua_toboolean(L, 2) != 0;
    const float alpha_cutout = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    r->SetMeshMaterial(mesh_id, double_sided, alpha_cutout);
    return 0;
}

// Accepts either a LuaJIT FFI lightuserdata/cdata float pointer OR a Lua table of floats
int l_gfx_update_instance_buffer(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const uint32_t instance_count = static_cast<uint32_t>(luaL_checkinteger(L, 3));

    if (lua_islightuserdata(L, 2) || lua_isuserdata(L, 2)) {
        const auto* ptr = static_cast<const float*>(lua_topointer(L, 2));
        const uint32_t float_count = static_cast<uint32_t>(luaL_optinteger(L, 4, instance_count * GpuMesh::kInstanceFloats));
        lua_pushboolean(L, r->UpdateInstanceBuffer(mesh_id, ptr, float_count, instance_count));
        return 1;
    }

    luaL_checktype(L, 2, LUA_TTABLE);
    const int n = static_cast<int>(lua_objlen(L, 2));
    std::vector<float> buf(static_cast<size_t>(n));
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 2, i);
        buf[i - 1] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    lua_pushboolean(L, r->UpdateInstanceBuffer(mesh_id, buf.data(), static_cast<uint32_t>(n), instance_count));
    return 1;
}

int l_gfx_draw_instanced(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const uint32_t tex_id = static_cast<uint32_t>(luaL_optinteger(L, 2, 0));
    const uint32_t shader_id = static_cast<uint32_t>(luaL_optinteger(L, 3, 0));
    const uint32_t count = static_cast<uint32_t>(luaL_optinteger(L, 4, 0));
    r->DrawInstanced(mesh_id, tex_id, shader_id, count);
    return 0;
}

int l_gfx_draw_billboard(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t tex_id = static_cast<uint32_t>(luaL_optinteger(L, 1, 0));
    const float wx = static_cast<float>(luaL_checknumber(L, 2));
    const float wy = static_cast<float>(luaL_checknumber(L, 3));
    const float wz = static_cast<float>(luaL_checknumber(L, 4));
    const float w = static_cast<float>(luaL_checknumber(L, 5));
    const float h = static_cast<float>(luaL_checknumber(L, 6));
    const float cr = static_cast<float>(luaL_optnumber(L, 7, 1.0));
    const float cg = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    const float cb = static_cast<float>(luaL_optnumber(L, 9, 1.0));
    const float ca = static_cast<float>(luaL_optnumber(L, 10, 1.0));
    r->DrawBillboard(tex_id, wx, wy, wz, w, h, cr, cg, cb, ca);
    return 0;
}

int l_gfx_create_shader(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* vs = luaL_checkstring(L, 1);
    const char* fs = luaL_checkstring(L, 2);
    std::string err;
    uint32_t id = r->CreateShader(vs, fs, &err);
    if (!id) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.create_shader] ") + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_gfx_set_uniform_1f(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform1f(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2), static_cast<float>(luaL_checknumber(L, 3)));
    return 0;
}

int l_gfx_set_uniform_2f(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform2f(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2),
                    static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)));
    return 0;
}

int l_gfx_set_uniform_3f(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform3f(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2),
                    static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                    static_cast<float>(luaL_checknumber(L, 5)));
    return 0;
}

int l_gfx_set_uniform_4f(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform4f(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2),
                    static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                    static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
    return 0;
}

int l_gfx_set_uniform_1i(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform1i(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2),
                    static_cast<int>(luaL_checkinteger(L, 3)));
    return 0;
}

int l_gfx_set_uniform_mat4(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t shader_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const char* name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    float mat[16]{};
    for (int i = 1; i <= 16; ++i) {
        lua_rawgeti(L, 3, i);
        mat[i - 1] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    r->SetUniformMat4(shader_id, name, mat);
    return 0;
}

int l_gfx_set_uniform_texture(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t shader_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const char* name = luaL_checkstring(L, 2);
    const uint32_t slot = static_cast<uint32_t>(luaL_checkinteger(L, 3));
    const uint32_t tex_id = static_cast<uint32_t>(luaL_checkinteger(L, 4));
    r->SetUniformTexture(shader_id, name, slot, tex_id);
    return 0;
}

int l_gfx_create_fbo(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    uint32_t fbo = r->CreateUserFbo(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                                    static_cast<uint32_t>(luaL_checkinteger(L, 2)),
                                    lua_isnone(L, 3) ? true : lua_toboolean(L, 3));
    lua_pushinteger(L, static_cast<lua_Integer>(fbo));
    return 1;
}

int l_gfx_bind_fbo(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->BindUserFbo(static_cast<uint32_t>(luaL_optinteger(L, 1, 0)));
    return 0;
}

int l_gfx_destroy_fbo(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->DestroyUserFbo(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_gfx_destroy_font(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->DestroyFont(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_gfx_clear_unused_resources(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->ClearUnusedResources();
    return 0;
}

int l_gfx_set_lut(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    lua_pushboolean(L, r->SetColorLutTexture(static_cast<uint32_t>(luaL_optinteger(L, 1, 0))));
    return 1;
}

static void Mat4MulColMajor(float out[16], const float a[16], const float b[16]) {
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

static void Mat4LookAt(float out[16],
                       float ex, float ey, float ez,
                       float tx, float ty, float tz,
                       float ux, float uy, float uz) {
    float fx = tx - ex, fy = ty - ey, fz = tz - ez;
    float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (flen < 1e-6f) { fz = -1.0f; flen = 1.0f; }
    fx /= flen; fy /= flen; fz /= flen;

    // Fallback up vector if view direction is nearly parallel to world up
    const float dot_fu = std::fabs(fx * ux + fy * uy + fz * uz);
    if (dot_fu > 0.999f) { ux = 0.0f; uy = 0.0f; uz = 1.0f; }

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

static void Mat4Perspective(float out[16], float fov_deg, float aspect, float znear, float zfar) {
    std::memset(out, 0, sizeof(float) * 16);
    const float clamped_fov = (fov_deg < 1.0f) ? 1.0f : (fov_deg > 170.0f ? 170.0f : fov_deg);
    const float f = 1.0f / std::tan(clamped_fov * 0.5f * 3.14159265358979323846f / 180.0f);
    const float safe_aspect = (aspect > 0.01f) ? aspect : (16.0f / 9.0f);
    const float zn = (znear > 0.001f) ? znear : 0.1f;
    const float zf = (zfar > zn + 0.01f) ? zfar : (zn + 100.0f);
    out[0]  = f / safe_aspect;
    out[5]  = f;
    out[10] = (zf + zn) / (zn - zf);
    out[11] = -1.0f;
    out[14] = (2.0f * zf * zn) / (zn - zf);
}

static bool ReadLuaMat4(lua_State* L, int idx, float out[16]) {
    if (!lua_istable(L, idx)) return false;
    for (int i = 1; i <= 16; ++i) {
        lua_rawgeti(L, idx, i);
        out[i - 1] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    return true;
}

// Accepts:
//   1) gfx.set_view_proj_3d(vp_mat4)                          — 1 table of 16 floats (column-major)
//   2) gfx.set_view_proj_3d(view_mat4, proj_mat4)             — 2 tables, multiplies proj * view
//   3) gfx.set_view_proj_3d(cx, cy, cz, tx, ty, tz, fov_deg [, near, far, aspect]) — lookAt + perspective
int l_gfx_set_view_proj_3d(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const int argc = lua_gettop(L);

    if (argc >= 1 && lua_istable(L, 1)) {
        if (argc >= 2 && lua_istable(L, 2)) {
            float view[16]{}, proj[16]{}, vp[16]{};
            ReadLuaMat4(L, 1, view);
            ReadLuaMat4(L, 2, proj);
            Mat4MulColMajor(vp, proj, view);
            r->SetViewProj3D(vp);
        } else {
            float vp[16]{};
            ReadLuaMat4(L, 1, vp);
            r->SetViewProj3D(vp);
        }
        return 0;
    }

    if (argc >= 7 && lua_isnumber(L, 1)) {
        const float cx = static_cast<float>(luaL_checknumber(L, 1));
        const float cy = static_cast<float>(luaL_checknumber(L, 2));
        const float cz = static_cast<float>(luaL_checknumber(L, 3));
        const float tx = static_cast<float>(luaL_checknumber(L, 4));
        const float ty = static_cast<float>(luaL_checknumber(L, 5));
        const float tz = static_cast<float>(luaL_checknumber(L, 6));
        const float fov = static_cast<float>(luaL_checknumber(L, 7));
        const float znear = static_cast<float>(luaL_optnumber(L, 8, 0.1));
        const float zfar = static_cast<float>(luaL_optnumber(L, 9, 250.0));
        const float default_aspect = static_cast<float>(r->InternalWidth()) /
                                     static_cast<float>(r->InternalHeight() > 0 ? r->InternalHeight() : 1);
        const float aspect = static_cast<float>(luaL_optnumber(L, 10, default_aspect));
        float view[16]{}, proj[16]{}, vp[16]{};
        Mat4LookAt(view, cx, cy, cz, tx, ty, tz, 0.0f, 1.0f, 0.0f);
        Mat4Perspective(proj, fov, aspect, znear, zfar);
        Mat4MulColMajor(vp, proj, view);
        r->SetCameraPos(cx, cy, cz);
        r->SetViewProj3D(vp);
        return 0;
    }

    return luaL_error(L, "set_view_proj_3d expects (vp_mat4), (view_mat4, proj_mat4), or (cx, cy, cz, tx, ty, tz, fov_deg [, near, far, aspect])");
}

// ======================== audio.* ========================
int l_audio_play_bgm(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* path = luaL_checkstring(L, 1);
    const bool loop = lua_isnone(L, 2) ? true : lua_toboolean(L, 2);
    const float vol = static_cast<float>(luaL_optnumber(L, 3, 0.8));
    lua_pushboolean(L, a->PlayBgm(path, loop, vol));
    return 1;
}

int l_audio_crossfade_bgm(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* path = luaL_checkstring(L, 1);
    const float duration_sec = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    const bool loop = lua_isnone(L, 3) ? true : (lua_toboolean(L, 3) != 0);
    const float vol = static_cast<float>(luaL_optnumber(L, 4, 0.8));
    lua_pushboolean(L, a->CrossfadeBgm(path, duration_sec, loop, vol));
    return 1;
}

int l_audio_stop_bgm(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->StopBgm();
    return 0;
}

int l_audio_pause_bgm(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->PauseBgm(true);
    return 0;
}

int l_audio_resume_bgm(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->PauseBgm(false);
    return 0;
}

int l_audio_set_bgm_volume(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->SetBgmVolume(static_cast<float>(luaL_checknumber(L, 1)));
    return 0;
}

int l_audio_load_sfx(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    lua_pushinteger(L, static_cast<lua_Integer>(a->LoadSfx(luaL_checkstring(L, 1))));
    return 1;
}

int l_audio_play_sfx(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const uint32_t voice_id = a->PlaySfx(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                                         static_cast<float>(luaL_optnumber(L, 2, 1.0)));
    lua_pushinteger(L, static_cast<lua_Integer>(voice_id));
    return 1;
}

int l_audio_play_sfx_3d(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const uint32_t sfx_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    const float vol = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    const float min_d = static_cast<float>(luaL_optnumber(L, 6, 2.0));
    const float max_d = static_cast<float>(luaL_optnumber(L, 7, 32.0));
    const uint32_t voice_id = a->PlaySfx3D(sfx_id, x, y, z, vol, min_d, max_d);
    lua_pushinteger(L, static_cast<lua_Integer>(voice_id));
    return 1;
}

int l_audio_set_listener(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const float cx = static_cast<float>(luaL_checknumber(L, 1));
    const float cy = static_cast<float>(luaL_checknumber(L, 2));
    const float cz = static_cast<float>(luaL_checknumber(L, 3));
    const float fx = static_cast<float>(luaL_checknumber(L, 4));
    const float fy = static_cast<float>(luaL_checknumber(L, 5));
    const float fz = static_cast<float>(luaL_checknumber(L, 6));
    const float ux = static_cast<float>(luaL_optnumber(L, 7, 0.0));
    const float uy = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    const float uz = static_cast<float>(luaL_optnumber(L, 9, 0.0));
    a->SetListener(cx, cy, cz, fx, fy, fz, ux, uy, uz);
    return 0;
}

int l_audio_set_channel_volume(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* ch = luaL_checkstring(L, 1);
    const float vol = static_cast<float>(luaL_checknumber(L, 2));
    a->SetChannelVolume(ch ? ch : "sfx", vol);
    return 0;
}

int l_audio_get_channel_volume(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* ch = luaL_checkstring(L, 1);
    lua_pushnumber(L, a->GetChannelVolume(ch ? ch : "sfx"));
    return 1;
}

int l_audio_play_ambience(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* path = luaL_checkstring(L, 1);
    const bool loop = lua_isnone(L, 2) ? true : (lua_toboolean(L, 2) != 0);
    const float vol = static_cast<float>(luaL_optnumber(L, 3, 0.6));
    lua_pushboolean(L, a->PlayAmbience(path, loop, vol));
    return 1;
}

int l_audio_crossfade_ambience(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    const char* path = luaL_checkstring(L, 1);
    const float dur = static_cast<float>(luaL_optnumber(L, 2, 1.0));
    const bool loop = lua_isnone(L, 3) ? true : (lua_toboolean(L, 3) != 0);
    const float vol = static_cast<float>(luaL_optnumber(L, 4, 0.6));
    lua_pushboolean(L, a->CrossfadeAmbience(path, dur, loop, vol));
    return 1;
}

int l_audio_stop_ambience(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->StopAmbience();
    return 0;
}

int l_audio_set_sfx_pitch(lua_State* L) {
    auto* a = GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR");
    a->SetSfxPitch(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                   static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_audio_stop_all(lua_State* L) {
    GetRegPtr<AudioEngine>(L, "MYENGINE_AUDIO_PTR")->StopAll();
    return 0;
}

// ======================== vfs.* ========================
int l_vfs_exists(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    const char* path = luaL_checkstring(L, 1);
    lua_pushboolean(L, vfs && vfs->Exists(path));
    return 1;
}

int l_vfs_read_text(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    const char* path = luaL_checkstring(L, 1);
    std::string text, err;
    if (!vfs || !vfs->ReadText(path, text, &err)) {
        lua_pushnil(L);
        lua_pushstring(L, err.empty() ? "vfs read_text failed" : err.c_str());
        return 2;
    }
    lua_pushlstring(L, text.data(), text.size());
    return 1;
}

int l_vfs_read_bytes(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    const char* path = luaL_checkstring(L, 1);
    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs || !vfs->ReadAsset(path, bytes, &err)) {
        lua_pushnil(L);
        lua_pushstring(L, err.empty() ? "vfs read_bytes failed" : err.c_str());
        return 2;
    }
    lua_pushlstring(L, reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return 1;
}

int l_vfs_list_dir(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    const char* prefix = luaL_optstring(L, 1, "");
    if (!vfs) {
        lua_newtable(L);
        return 1;
    }
    const auto list = vfs->ListDir(prefix ? prefix : "");
    lua_createtable(L, static_cast<int>(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        lua_pushlstring(L, list[i].data(), list[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int l_vfs_get_file_size(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    const char* path = luaL_checkstring(L, 1);
    uint64_t sz = 0;
    if (!vfs || !vfs->GetFileSize(path, sz)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(sz));
    return 1;
}

// ======================== gfx font / single mesh / fog / light / sky ========================
int l_gfx_load_font(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* path = luaL_checkstring(L, 1);
    const float px = static_cast<float>(luaL_optnumber(L, 2, 24.0));

    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs->ReadAsset(path, bytes, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_font] ") + path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    const uint32_t id = r->LoadFontFromMemory(bytes.data(), bytes.size(), px, &err);
    if (!id) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_font] ") + path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_gfx_draw_text(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t font_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const char* text = luaL_checkstring(L, 2);
    const float x = static_cast<float>(luaL_checknumber(L, 3));
    const float y = static_cast<float>(luaL_checknumber(L, 4));
    const float scale = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    const float cr = static_cast<float>(luaL_optnumber(L, 6, 1.0));
    const float cg = static_cast<float>(luaL_optnumber(L, 7, 1.0));
    const float cb = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    const float ca = static_cast<float>(luaL_optnumber(L, 9, 1.0));
    r->DrawText(font_id, text, x, y, scale, cr, cg, cb, ca);
    return 0;
}

int l_gfx_measure_text(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t font_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const char* text = luaL_checkstring(L, 2);
    const float scale = static_cast<float>(luaL_optnumber(L, 3, 1.0));
    lua_pushnumber(L, r->MeasureTextWidth(font_id, text, scale));
    return 1;
}

int l_gfx_draw_mesh(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    luaL_checktype(L, 2, LUA_TTABLE);
    float m[16]{};
    for (int i = 1; i <= 16; ++i) {
        lua_rawgeti(L, 2, i);
        m[i - 1] = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    const uint32_t tex_id = static_cast<uint32_t>(luaL_optinteger(L, 3, 0));
    const uint32_t shader_id = static_cast<uint32_t>(luaL_optinteger(L, 4, 0));
    const float cr = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    const float cg = static_cast<float>(luaL_optnumber(L, 6, 1.0));
    const float cb = static_cast<float>(luaL_optnumber(L, 7, 1.0));
    const float ca = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    r->DrawMeshSingle(mesh_id, m, tex_id, shader_id, cr, cg, cb, ca);
    return 0;
}

int l_gfx_set_fog(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetFog(static_cast<float>(luaL_checknumber(L, 1)),
              static_cast<float>(luaL_checknumber(L, 2)),
              static_cast<float>(luaL_checknumber(L, 3)),
              static_cast<float>(luaL_checknumber(L, 4)),
              static_cast<float>(luaL_checknumber(L, 5)));
    return 0;
}

int l_gfx_set_light_dir(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetLightDir(static_cast<float>(luaL_checknumber(L, 1)),
                   static_cast<float>(luaL_checknumber(L, 2)),
                   static_cast<float>(luaL_checknumber(L, 3)));
    return 0;
}

int l_gfx_set_sky_gradient(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const float tr = static_cast<float>(luaL_checknumber(L, 1));
    const float tg = static_cast<float>(luaL_checknumber(L, 2));
    const float tb = static_cast<float>(luaL_checknumber(L, 3));
    const float hr = static_cast<float>(luaL_checknumber(L, 4));
    const float hg = static_cast<float>(luaL_checknumber(L, 5));
    const float hb = static_cast<float>(luaL_checknumber(L, 6));
    const float br = static_cast<float>(luaL_optnumber(L, 7, hr * 0.45));
    const float bg = static_cast<float>(luaL_optnumber(L, 8, hg * 0.45));
    const float bb = static_cast<float>(luaL_optnumber(L, 9, hb * 0.45));
    r->SetSkyGradient(tr, tg, tb, hr, hg, hb, br, bg, bb);
    return 0;
}

int l_gfx_clear_sky_gradient(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->ClearSkyGradient();
    return 0;
}

int l_gfx_enable_shadows(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const bool enabled = lua_toboolean(L, 1) != 0;
    const uint32_t map_size = static_cast<uint32_t>(luaL_optinteger(L, 2, 512));
    const float extent = static_cast<float>(luaL_optnumber(L, 3, 28.0));
    lua_pushboolean(L, r->EnableShadows(enabled, map_size, extent));
    return 1;
}

int l_gfx_set_shadow_params(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    bool enabled = true;
    uint32_t size = 512;
    float extent = 28.0f;
    float bias = 0.0025f;
    float strength = 0.65f;
    uint32_t interval = 1;
    if (lua_istable(L, 1)) {
        lua_getfield(L, 1, "enabled");
        if (!lua_isnil(L, -1)) enabled = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);

        lua_getfield(L, 1, "size");
        if (lua_isnumber(L, -1)) size = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);

        lua_getfield(L, 1, "extent");
        if (lua_isnumber(L, -1)) extent = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);

        lua_getfield(L, 1, "bias");
        if (lua_isnumber(L, -1)) bias = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);

        lua_getfield(L, 1, "strength");
        if (lua_isnumber(L, -1)) strength = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);

        lua_getfield(L, 1, "update_every_n_frames");
        if (lua_isnumber(L, -1)) interval = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);
    } else {
        enabled = lua_isnone(L, 1) ? true : (lua_toboolean(L, 1) != 0);
        size = static_cast<uint32_t>(luaL_optinteger(L, 2, 512));
        extent = static_cast<float>(luaL_optnumber(L, 3, 28.0));
        bias = static_cast<float>(luaL_optnumber(L, 4, 0.0025));
        strength = static_cast<float>(luaL_optnumber(L, 5, 0.65));
        interval = static_cast<uint32_t>(luaL_optinteger(L, 6, 1));
    }
    lua_pushboolean(L, r->SetShadowParams(enabled, size, extent, bias, strength, interval));
    return 1;
}

int l_gfx_set_camera_pos(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->SetCameraPos(
        static_cast<float>(luaL_checknumber(L, 1)),
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)));
    return 0;
}

int l_gfx_set_sun_color(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->SetSunColor(
        static_cast<float>(luaL_checknumber(L, 1)),
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)));
    return 0;
}

int l_gfx_set_ambient_color(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->SetAmbientColor(
        static_cast<float>(luaL_checknumber(L, 1)),
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3)));
    return 0;
}

int l_gfx_set_shadow_focus(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const float x = static_cast<float>(luaL_checknumber(L, 1));
    const float y = static_cast<float>(luaL_checknumber(L, 2));
    const float z = static_cast<float>(luaL_checknumber(L, 3));
    const float extent = static_cast<float>(luaL_optnumber(L, 4, -1.0));
    r->SetShadowFocus(x, y, z, extent);
    return 0;
}

int l_gfx_set_frustum_culling(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetFrustumCulling(lua_toboolean(L, 1) != 0);
    return 0;
}

int l_gfx_load_model_parts(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* glb_path = luaL_checkstring(L, 1);
    const uint32_t max_instances = static_cast<uint32_t>(luaL_optinteger(L, 2, 1));

    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs->ReadAsset(glb_path, bytes, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_model_parts] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }

    std::vector<LoadedModelPart> parts;
    if (!r->LoadModelPartsFromGltf(bytes.data(), bytes.size(), max_instances, parts, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_model_parts] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }

    lua_createtable(L, static_cast<int>(parts.size()), 0);
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto& p = parts[i];
        lua_createtable(L, 0, 6);
        lua_pushinteger(L, static_cast<lua_Integer>(p.mesh_id));
        lua_setfield(L, -2, "mesh_id");
        lua_pushinteger(L, static_cast<lua_Integer>(p.tex_id));
        lua_setfield(L, -2, "tex_id");
        lua_pushlstring(L, p.name.data(), p.name.size());
        lua_setfield(L, -2, "name");
        lua_pushboolean(L, p.double_sided ? 1 : 0);
        lua_setfield(L, -2, "double_sided");
        lua_pushnumber(L, p.alpha_cutout);
        lua_setfield(L, -2, "alpha_cutout");

        lua_createtable(L, 4, 0);
        for (int c = 0; c < 4; ++c) {
            lua_pushnumber(L, p.base_color[c]);
            lua_rawseti(L, -2, c + 1);
        }
        lua_setfield(L, -2, "color");

        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// --- Tahap B gfx.* extensions: Point Lights, 3D Sun Disc, Post-FX, Material State, Animated glTF ---
static float ReadTableFloat(lua_State* L, int idx, const char* key, float def_val) {
    lua_getfield(L, idx, key);
    const float v = lua_isnumber(L, -1) ? static_cast<float>(lua_tonumber(L, -1)) : def_val;
    lua_pop(L, 1);
    return v;
}

static bool ReadTableBool(lua_State* L, int idx, const char* key, bool def_val) {
    lua_getfield(L, idx, key);
    const bool v = lua_isnil(L, -1) ? def_val : (lua_toboolean(L, -1) != 0);
    lua_pop(L, 1);
    return v;
}

static void ReadVecField(lua_State* L, int idx, const char* key, float out[], int count) {
    lua_getfield(L, idx, key);
    if (lua_istable(L, -1)) {
        for (int i = 0; i < count; ++i) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_isnumber(L, -1)) out[i] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        // Fallback named x/y/z/w or r/g/b/a
        const char* xyzw[4] = {"x", "y", "z", "w"};
        const char* rgba[4] = {"r", "g", "b", "a"};
        for (int i = 0; i < count; ++i) {
            lua_getfield(L, -1, xyzw[i]);
            if (lua_isnumber(L, -1)) out[i] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
            lua_getfield(L, -1, rgba[i]);
            if (lua_isnumber(L, -1)) out[i] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
}

int l_gfx_destroy_shader(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->DestroyShader(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_gfx_set_point_lights(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    std::vector<PointLight> lights;
    if (lua_istable(L, 1)) {
        const int len = static_cast<int>(lua_objlen(L, 1));
        const int n = std::min(len, 8);
        lights.reserve(static_cast<size_t>(n));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            if (lua_istable(L, -1)) {
                const int t = lua_gettop(L);
                PointLight pl;
                float pos[3]{0.0f, 0.0f, 0.0f};
                float col[3]{1.0f, 0.9f, 0.7f};
                ReadVecField(L, t, "pos", pos, 3);
                ReadVecField(L, t, "color", col, 3);
                pl.x = ReadTableFloat(L, t, "x", pos[0]);
                pl.y = ReadTableFloat(L, t, "y", pos[1]);
                pl.z = ReadTableFloat(L, t, "z", pos[2]);
                pl.r = ReadTableFloat(L, t, "r", col[0]);
                pl.g = ReadTableFloat(L, t, "g", col[1]);
                pl.b = ReadTableFloat(L, t, "b", col[2]);
                pl.radius = ReadTableFloat(L, t, "radius", 8.0f);
                pl.intensity = ReadTableFloat(L, t, "intensity", 1.0f);
                lights.push_back(pl);
            }
            lua_pop(L, 1);
        }
    }
    r->SetPointLights(lights);
    return 0;
}

int l_gfx_set_sun_disc(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    float dx = 0.35f, dy = 0.65f, dz = 0.42f;
    float size_deg = 2.5f, cr = 1.0f, cg = 0.92f, cb = 0.72f, halo = 0.35f;

    if (lua_isnoneornil(L, 1)) {
        r->SetSunDisc(dx, dy, dz, 0.0f, cr, cg, cb, 0.0f);
        return 0;
    }

    if (lua_istable(L, 1) && lua_gettop(L) == 1) {
        float dir[3]{dx, dy, dz};
        float col[3]{cr, cg, cb};
        ReadVecField(L, 1, "dir", dir, 3);
        ReadVecField(L, 1, "color", col, 3);
        dx = ReadTableFloat(L, 1, "dx", dir[0]);
        dy = ReadTableFloat(L, 1, "dy", dir[1]);
        dz = ReadTableFloat(L, 1, "dz", dir[2]);
        cr = ReadTableFloat(L, 1, "r", col[0]);
        cg = ReadTableFloat(L, 1, "g", col[1]);
        cb = ReadTableFloat(L, 1, "b", col[2]);
        size_deg = ReadTableFloat(L, 1, "size_deg", 2.5f);
        halo = ReadTableFloat(L, 1, "halo_intensity", 0.35f);
        if (!ReadTableBool(L, 1, "enabled", true)) size_deg = 0.0f;
    } else if (lua_istable(L, 1)) {
        lua_rawgeti(L, 1, 1); if (lua_isnumber(L, -1)) dx = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
        lua_rawgeti(L, 1, 2); if (lua_isnumber(L, -1)) dy = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
        lua_rawgeti(L, 1, 3); if (lua_isnumber(L, -1)) dz = static_cast<float>(lua_tonumber(L, -1)); lua_pop(L, 1);
        size_deg = static_cast<float>(luaL_optnumber(L, 2, 2.5));
        cr = static_cast<float>(luaL_optnumber(L, 3, 1.0));
        cg = static_cast<float>(luaL_optnumber(L, 4, 0.92));
        cb = static_cast<float>(luaL_optnumber(L, 5, 0.72));
        halo = static_cast<float>(luaL_optnumber(L, 6, 0.35));
    } else {
        dx = static_cast<float>(luaL_checknumber(L, 1));
        dy = static_cast<float>(luaL_checknumber(L, 2));
        dz = static_cast<float>(luaL_checknumber(L, 3));
        size_deg = static_cast<float>(luaL_optnumber(L, 4, 2.5));
        cr = static_cast<float>(luaL_optnumber(L, 5, 1.0));
        cg = static_cast<float>(luaL_optnumber(L, 6, 0.92));
        cb = static_cast<float>(luaL_optnumber(L, 7, 0.72));
        halo = static_cast<float>(luaL_optnumber(L, 8, 0.35));
    }
    r->SetSunDisc(dx, dy, dz, size_deg, cr, cg, cb, halo);
    return 0;
}

int l_gfx_set_post_fx(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    luaL_checktype(L, 1, LUA_TTABLE);

    const bool bloom = ReadTableBool(L, 1, "bloom", true);
    const float bloom_threshold = ReadTableFloat(L, 1, "bloom_threshold", 0.0f);
    const float bloom_intensity = ReadTableFloat(L, 1, "bloom_intensity", 0.85f);
    const float cas_sharpness = ReadTableFloat(L, 1, "cas_sharpness", 0.5f);
    const float vignette = ReadTableFloat(L, 1, "vignette", 0.0f);
    const float exposure = ReadTableFloat(L, 1, "exposure", 1.0f);
    const float saturation = ReadTableFloat(L, 1, "saturation", 1.0f);

    int32_t lut_tex_id = -1;
    lua_getfield(L, 1, "lut");
    if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
        lut_tex_id = 0;
    } else if (lua_isnumber(L, -1)) {
        lut_tex_id = static_cast<int32_t>(lua_tointeger(L, -1));
    } else if (lua_isstring(L, -1) && vfs) {
        const char* path = lua_tostring(L, -1);
        if (path && path[0]) {
            std::vector<uint8_t> bytes;
            std::string err;
            if (vfs->ReadAsset(path, bytes, &err)) {
                const uint32_t tex = r->LoadTextureFromMemory(bytes.data(), bytes.size(), false, true, &err);
                if (tex) lut_tex_id = static_cast<int32_t>(tex);
            }
        }
    }
    lua_pop(L, 1);

    r->SetPostFx(bloom, bloom_threshold, bloom_intensity, cas_sharpness, vignette, exposure, saturation, lut_tex_id);
    return 0;
}

int l_gfx_set_material_state(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    luaL_checktype(L, 2, LUA_TTABLE);

    const bool double_sided = ReadTableBool(L, 2, "double_sided", false);
    const float alpha_cutout = ReadTableFloat(L, 2, "alpha_cutout", 0.0f);
    const bool cast_shadow = ReadTableBool(L, 2, "cast_shadow", true);
    const bool receive_shadow = ReadTableBool(L, 2, "receive_shadow", true);
    const bool depth_write = ReadTableBool(L, 2, "depth_write", true);

    uint8_t blend_mode = 0;
    lua_getfield(L, 2, "blend_mode");
    if (lua_isstring(L, -1)) {
        const char* bm = lua_tostring(L, -1);
        if (bm && std::strcmp(bm, "alpha") == 0) blend_mode = 1;
        else if (bm && std::strcmp(bm, "additive") == 0) blend_mode = 2;
    } else if (lua_isnumber(L, -1)) {
        blend_mode = static_cast<uint8_t>(lua_tointeger(L, -1));
    }
    lua_pop(L, 1);

    float uv_scroll[2]{0.0f, 0.0f};
    ReadVecField(L, 2, "uv_scroll", uv_scroll, 2);
    uv_scroll[0] = ReadTableFloat(L, 2, "uv_scroll_x", uv_scroll[0]);
    uv_scroll[1] = ReadTableFloat(L, 2, "uv_scroll_y", uv_scroll[1]);

    float emissive[3]{0.0f, 0.0f, 0.0f};
    ReadVecField(L, 2, "emissive", emissive, 3);
    ReadVecField(L, 2, "emissive_color", emissive, 3);

    r->SetMeshMaterialState(mesh_id, double_sided, alpha_cutout, blend_mode,
                            cast_shadow, receive_shadow, depth_write,
                            uv_scroll[0], uv_scroll[1],
                            emissive[0], emissive[1], emissive[2]);
    return 0;
}

int l_gfx_load_animated_model(lua_State* L) {
    auto* vfs = GetRegPtr<MyRomVfs>(L, "MYENGINE_VFS_PTR");
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* glb_path = luaL_checkstring(L, 1);

    std::vector<uint8_t> bytes;
    std::string err;
    if (!vfs->ReadAsset(glb_path, bytes, &err)) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_animated_model] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    const uint32_t id = r->LoadAnimatedModelFromMemory(bytes.data(), bytes.size(), &err);
    if (!id) {
        if (auto* self = GetBridge(L)) self->EmitLog(std::string("[gfx.load_animated_model] ") + glb_path + ": " + err);
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_gfx_play_anim(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t model_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const char* anim_name = luaL_checkstring(L, 2);
    const bool loop = lua_isnone(L, 3) ? true : (lua_toboolean(L, 3) != 0);
    const float blend_sec = static_cast<float>(luaL_optnumber(L, 4, 0.2));
    r->PlayAnim(model_id, anim_name ? anim_name : "", loop, blend_sec);
    return 0;
}

int l_gfx_set_anim_speed(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetAnimSpeed(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                    static_cast<float>(luaL_checknumber(L, 2)));
    return 0;
}

int l_gfx_get_anim_names(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const auto names = r->GetAnimNames(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    lua_createtable(L, static_cast<int>(names.size()), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        lua_pushlstring(L, names[i].data(), names[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int l_gfx_draw_animated_model(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t model_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    float m[16]{};
    if (!ReadLuaMat4(L, 2, m)) {
        return luaL_error(L, "draw_animated_model expects mat4 table as argument 2");
    }
    const uint32_t tex_override = static_cast<uint32_t>(luaL_optinteger(L, 3, 0));
    const uint32_t shader_id = static_cast<uint32_t>(luaL_optinteger(L, 4, 0));
    const float cr = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    const float cg = static_cast<float>(luaL_optnumber(L, 6, 1.0));
    const float cb = static_cast<float>(luaL_optnumber(L, 7, 1.0));
    const float ca = static_cast<float>(luaL_optnumber(L, 8, 1.0));
    r->DrawAnimatedModel(model_id, m, tex_override, shader_id, cr, cg, cb, ca);
    return 0;
}

int l_gfx_destroy_animated_model(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->DestroyAnimatedModel(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

// --- Tahap C gfx.* extensions: Per-instance culling, LOD chain, screen_to_ray, render_scale, presets ---
int l_gfx_set_instance_cull_radius(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t mesh_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const float radius = static_cast<float>(luaL_checknumber(L, 2));
    const float max_dist = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    r->SetInstanceCullRadius(mesh_id, radius, max_dist);
    return 0;
}

int l_gfx_set_lod_chain(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t lod0_id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const uint32_t lod1_id = static_cast<uint32_t>(luaL_optinteger(L, 2, 0));
    const float switch_dist = static_cast<float>(luaL_checknumber(L, 3));
    const float max_dist = static_cast<float>(luaL_optnumber(L, 4, 0.0));
    r->SetLodChain(lod0_id, lod1_id, switch_dist, max_dist);
    return 0;
}

int l_gfx_screen_to_ray(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const float nx = static_cast<float>(luaL_checknumber(L, 1));
    const float ny = static_cast<float>(luaL_checknumber(L, 2));
    float custom_vp[16]{};
    const float* vp_ptr = nullptr;
    if (lua_istable(L, 3) && ReadLuaMat4(L, 3, custom_vp)) {
        vp_ptr = custom_vp;
    }
    float origin[3]{0.0f, 0.0f, 0.0f};
    float dir[3]{0.0f, 0.0f, -1.0f};
    r->ScreenToRay(nx, ny, vp_ptr, origin, dir);
    lua_pushnumber(L, origin[0]);
    lua_pushnumber(L, origin[1]);
    lua_pushnumber(L, origin[2]);
    lua_pushnumber(L, dir[0]);
    lua_pushnumber(L, dir[1]);
    lua_pushnumber(L, dir[2]);
    return 6;
}

int l_gfx_set_quality_preset(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* preset = luaL_checkstring(L, 1);
    r->SetQualityPreset(preset ? preset : "balanced");
    return 0;
}

int l_gfx_set_render_scale(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    float scale = 1.0f;
    bool auto_adaptive = false;
    float target_fps = 60.0f;
    if (lua_istable(L, 1)) {
        scale = ReadTableFloat(L, 1, "scale", 1.0f);
        auto_adaptive = ReadTableBool(L, 1, "auto", ReadTableBool(L, 1, "auto_adaptive", false));
        target_fps = ReadTableFloat(L, 1, "target_fps", 60.0f);
    } else {
        scale = static_cast<float>(luaL_checknumber(L, 1));
        auto_adaptive = !lua_isnone(L, 2) && (lua_toboolean(L, 2) != 0);
        target_fps = static_cast<float>(luaL_optnumber(L, 3, 60.0));
    }
    r->SetRenderScale(scale, auto_adaptive, target_fps);
    return 0;
}

// ======================== fx.* (Native C++ 3D Particle System) ========================
int l_fx_create_emitter(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    ParticleEmitterConfig cfg;
    if (lua_istable(L, 1)) {
        lua_getfield(L, 1, "tex_id");
        if (lua_isnumber(L, -1)) cfg.tex_id = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 1, "texture");
        if (lua_isnumber(L, -1)) cfg.tex_id = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 1, "max_particles");
        if (lua_isnumber(L, -1)) cfg.max_particles = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);

        cfg.emit_rate = ReadTableFloat(L, 1, "emit_rate", cfg.emit_rate);
        cfg.life_min = ReadTableFloat(L, 1, "life_min", cfg.life_min);
        cfg.life_max = ReadTableFloat(L, 1, "life_max", cfg.life_max);
        cfg.size_start = ReadTableFloat(L, 1, "size_start", cfg.size_start);
        cfg.size_end = ReadTableFloat(L, 1, "size_end", cfg.size_end);
        cfg.speed_min = ReadTableFloat(L, 1, "speed_min", cfg.speed_min);
        cfg.speed_max = ReadTableFloat(L, 1, "speed_max", cfg.speed_max);
        cfg.spread = ReadTableFloat(L, 1, "spread", cfg.spread);
        cfg.gravity = ReadTableFloat(L, 1, "gravity", cfg.gravity);
        cfg.additive = ReadTableBool(L, 1, "additive", cfg.additive);
        cfg.active = ReadTableBool(L, 1, "active", cfg.active);
        ReadVecField(L, 1, "dir", cfg.dir, 3);
        ReadVecField(L, 1, "pos", cfg.pos, 3);
        ReadVecField(L, 1, "color_start", cfg.color_start, 4);
        ReadVecField(L, 1, "color_end", cfg.color_end, 4);
    }
    const uint32_t id = r->CreateParticleEmitter(cfg);
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_fx_burst(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const uint32_t id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    const uint32_t count = static_cast<uint32_t>(luaL_optinteger(L, 5, 16));
    r->BurstParticles(id, x, y, z, count);
    return 0;
}

int l_fx_set_emitter_pos(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetParticleEmitterPos(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                             static_cast<float>(luaL_checknumber(L, 2)),
                             static_cast<float>(luaL_checknumber(L, 3)),
                             static_cast<float>(luaL_checknumber(L, 4)));
    return 0;
}

int l_fx_set_emitter_active(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetParticleEmitterActive(static_cast<uint32_t>(luaL_checkinteger(L, 1)),
                                lua_toboolean(L, 2) != 0);
    return 0;
}

int l_fx_destroy_emitter(lua_State* L) {
    GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR")->DestroyParticleEmitter(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    return 0;
}

int l_lua_print(lua_State* L) {
    auto* self = GetBridge(L);
    const int n = lua_gettop(L);
    std::string out;
    for (int i = 1; i <= n; ++i) {
        if (i > 1) out += '\t';
        lua_getglobal(L, "tostring");
        lua_pushvalue(L, i);
        lua_call(L, 1, 1);
        const char* s = lua_tostring(L, -1);
        out += s ? s : "nil";
        lua_pop(L, 1);
    }
    if (self) self->EmitLog("[Lua] " + out);
    else LOGI("[Lua] %s", out.c_str());
    return 0;
}

// ======================== phys.* (zero-overhead 2D/3D collision helpers) ========================
int l_phys_aabb_overlap(lua_State* L) {
    const float ax0 = static_cast<float>(luaL_checknumber(L, 1));
    const float ay0 = static_cast<float>(luaL_checknumber(L, 2));
    const float az0 = static_cast<float>(luaL_checknumber(L, 3));
    const float ax1 = static_cast<float>(luaL_checknumber(L, 4));
    const float ay1 = static_cast<float>(luaL_checknumber(L, 5));
    const float az1 = static_cast<float>(luaL_checknumber(L, 6));
    const float bx0 = static_cast<float>(luaL_checknumber(L, 7));
    const float by0 = static_cast<float>(luaL_checknumber(L, 8));
    const float bz0 = static_cast<float>(luaL_checknumber(L, 9));
    const float bx1 = static_cast<float>(luaL_checknumber(L, 10));
    const float by1 = static_cast<float>(luaL_checknumber(L, 11));
    const float bz1 = static_cast<float>(luaL_checknumber(L, 12));
    const bool hit = (ax0 <= bx1 && ax1 >= bx0) &&
                     (ay0 <= by1 && ay1 >= by0) &&
                     (az0 <= bz1 && az1 >= bz0);
    lua_pushboolean(L, hit);
    return 1;
}

int l_phys_sphere_overlap(lua_State* L) {
    const float dx = static_cast<float>(luaL_checknumber(L, 1) - luaL_checknumber(L, 5));
    const float dy = static_cast<float>(luaL_checknumber(L, 2) - luaL_checknumber(L, 6));
    const float dz = static_cast<float>(luaL_checknumber(L, 3) - luaL_checknumber(L, 7));
    const float r = static_cast<float>(luaL_checknumber(L, 4) + luaL_checknumber(L, 8));
    lua_pushboolean(L, (dx * dx + dy * dy + dz * dz) <= (r * r));
    return 1;
}

int l_phys_ray_aabb(lua_State* L) {
    const float ox = static_cast<float>(luaL_checknumber(L, 1));
    const float oy = static_cast<float>(luaL_checknumber(L, 2));
    const float oz = static_cast<float>(luaL_checknumber(L, 3));
    const float dx = static_cast<float>(luaL_checknumber(L, 4));
    const float dy = static_cast<float>(luaL_checknumber(L, 5));
    const float dz = static_cast<float>(luaL_checknumber(L, 6));
    const float minx = static_cast<float>(luaL_checknumber(L, 7));
    const float miny = static_cast<float>(luaL_checknumber(L, 8));
    const float minz = static_cast<float>(luaL_checknumber(L, 9));
    const float maxx = static_cast<float>(luaL_checknumber(L, 10));
    const float maxy = static_cast<float>(luaL_checknumber(L, 11));
    const float maxz = static_cast<float>(luaL_checknumber(L, 12));

    float tmin = -1e30f, tmax = 1e30f;
    auto slab = [&](float o, float d, float mn, float mx) -> bool {
        if (d > -1e-6f && d < 1e-6f) return (o >= mn && o <= mx);
        float inv = 1.0f / d;
        float t1 = (mn - o) * inv;
        float t2 = (mx - o) * inv;
        if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
        if (t1 > tmin) tmin = t1;
        if (t2 < tmax) tmax = t2;
        return tmin <= tmax;
    };
    const bool hit = slab(ox, dx, minx, maxx) && slab(oy, dy, miny, maxy) && slab(oz, dz, minz, maxz) && tmax >= 0.0f;
    lua_pushboolean(L, hit);
    if (hit) {
        lua_pushnumber(L, tmin >= 0.0f ? tmin : tmax);
        return 2;
    }
    return 1;
}

int l_phys_create_world(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    if (pw) pw->Clear();
    lua_pushboolean(L, pw != nullptr ? 1 : 0);
    return 1;
}

int l_phys_clear_world(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    if (pw) pw->Clear();
    return 0;
}

int l_phys_add_collider(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    if (!pw) {
        lua_pushinteger(L, 0);
        return 1;
    }
    const char* raw_type = luaL_checkstring(L, 1);
    std::string type_s = raw_type ? raw_type : "aabb";
    for (char& c : type_s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    luaL_checktype(L, 2, LUA_TTABLE);

    std::string tag;
    if (!lua_isnoneornil(L, 3) && lua_isstring(L, 3)) {
        tag = lua_tostring(L, 3);
    } else {
        lua_getfield(L, 2, "tag");
        if (lua_isstring(L, -1)) tag = lua_tostring(L, -1);
        lua_pop(L, 1);
    }

    uint32_t layer = 1u;
    if (!lua_isnoneornil(L, 4) && lua_isnumber(L, 4)) {
        layer = static_cast<uint32_t>(lua_tointeger(L, 4));
    } else {
        lua_getfield(L, 2, "layer");
        if (lua_isnumber(L, -1)) layer = static_cast<uint32_t>(lua_tointeger(L, -1));
        lua_pop(L, 1);
    }

    auto readArr = [&](int idx, float out[], int max_n) -> int {
        const int n = static_cast<int>(lua_objlen(L, idx));
        const int count = std::min(n, max_n);
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, idx, i);
            out[i - 1] = static_cast<float>(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        return count;
    };

    float arr[8]{};
    const int arr_n = readArr(2, arr, 8);
    uint32_t id = 0;

    if (type_s == "sphere") {
        float c[3]{arr[0], arr[1], arr[2]};
        ReadVecField(L, 2, "center", c, 3);
        ReadVecField(L, 2, "pos", c, 3);
        c[0] = ReadTableFloat(L, 2, "x", ReadTableFloat(L, 2, "cx", c[0]));
        c[1] = ReadTableFloat(L, 2, "y", ReadTableFloat(L, 2, "cy", c[1]));
        c[2] = ReadTableFloat(L, 2, "z", ReadTableFloat(L, 2, "cz", c[2]));
        const float r = ReadTableFloat(L, 2, "radius", arr_n >= 4 ? arr[3] : 0.5f);
        id = pw->AddSphere(c[0], c[1], c[2], r, tag, layer);
    } else if (type_s == "capsule") {
        float c[3]{arr[0], arr[1], arr[2]};
        ReadVecField(L, 2, "center", c, 3);
        ReadVecField(L, 2, "pos", c, 3);
        c[0] = ReadTableFloat(L, 2, "x", ReadTableFloat(L, 2, "cx", c[0]));
        c[1] = ReadTableFloat(L, 2, "y", ReadTableFloat(L, 2, "cy", c[1]));
        c[2] = ReadTableFloat(L, 2, "z", ReadTableFloat(L, 2, "cz", c[2]));
        const float r = ReadTableFloat(L, 2, "radius", arr_n >= 4 ? arr[3] : 0.4f);
        const float h = ReadTableFloat(L, 2, "height", arr_n >= 5 ? arr[4] : 1.6f);
        id = pw->AddCapsule(c[0], c[1], c[2], r, h, tag, layer);
    } else if (type_s == "plane") {
        float n[3]{arr_n >= 3 ? arr[0] : 0.0f, arr_n >= 3 ? arr[1] : 1.0f, arr_n >= 3 ? arr[2] : 0.0f};
        ReadVecField(L, 2, "normal", n, 3);
        n[0] = ReadTableFloat(L, 2, "nx", n[0]);
        n[1] = ReadTableFloat(L, 2, "ny", n[1]);
        n[2] = ReadTableFloat(L, 2, "nz", n[2]);
        const float d = ReadTableFloat(L, 2, "d", arr_n >= 4 ? arr[3] : 0.0f);
        id = pw->AddPlane(n[0], n[1], n[2], d, tag, layer);
    } else {
        // "aabb" or "box"
        float mn[3]{arr[0], arr[1], arr[2]};
        float mx[3]{arr[3], arr[4], arr[5]};
        ReadVecField(L, 2, "min", mn, 3);
        ReadVecField(L, 2, "max", mx, 3);
        mn[0] = ReadTableFloat(L, 2, "min_x", mn[0]);
        mn[1] = ReadTableFloat(L, 2, "min_y", mn[1]);
        mn[2] = ReadTableFloat(L, 2, "min_z", mn[2]);
        mx[0] = ReadTableFloat(L, 2, "max_x", mx[0]);
        mx[1] = ReadTableFloat(L, 2, "max_y", mx[1]);
        mx[2] = ReadTableFloat(L, 2, "max_z", mx[2]);
        // Optional center + size/half_extents form
        lua_getfield(L, 2, "size");
        const bool has_size = lua_istable(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "half_extents");
        const bool has_he = lua_istable(L, -1);
        lua_pop(L, 1);
        if (has_size || has_he) {
            float c[3]{0.0f, 0.0f, 0.0f};
            ReadVecField(L, 2, "center", c, 3);
            ReadVecField(L, 2, "pos", c, 3);
            float he[3]{0.5f, 0.5f, 0.5f};
            if (has_size) {
                ReadVecField(L, 2, "size", he, 3);
                he[0] *= 0.5f; he[1] *= 0.5f; he[2] *= 0.5f;
            } else {
                ReadVecField(L, 2, "half_extents", he, 3);
            }
            for (int k = 0; k < 3; ++k) {
                mn[k] = c[k] - he[k];
                mx[k] = c[k] + he[k];
            }
        }
        id = pw->AddAabb(mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], tag, layer);
    }

    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int l_phys_remove_collider(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    const uint32_t id = static_cast<uint32_t>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, (pw && pw->RemoveCollider(id)) ? 1 : 0);
    return 1;
}

int l_phys_move_and_slide(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    const float x = static_cast<float>(luaL_checknumber(L, 1));
    const float y = static_cast<float>(luaL_checknumber(L, 2));
    const float z = static_cast<float>(luaL_checknumber(L, 3));
    const float dx = static_cast<float>(luaL_checknumber(L, 4));
    const float dy = static_cast<float>(luaL_checknumber(L, 5));
    const float dz = static_cast<float>(luaL_checknumber(L, 6));
    const float radius = static_cast<float>(luaL_optnumber(L, 7, 0.35));
    const float height = static_cast<float>(luaL_optnumber(L, 8, 1.6));
    const float step_height = static_cast<float>(luaL_optnumber(L, 9, 0.35));
    const uint32_t layer_mask = static_cast<uint32_t>(luaL_optinteger(L, 10, 0xFFFFFFFFu));

    if (!pw) {
        lua_pushnumber(L, x + dx);
        lua_pushnumber(L, y + dy);
        lua_pushnumber(L, z + dz);
        lua_pushboolean(L, 0);
        lua_pushboolean(L, 0);
        lua_pushstring(L, "");
        return 6;
    }

    const MoveAndSlideResult res = pw->MoveAndSlide(x, y, z, dx, dy, dz, radius, height, step_height, layer_mask);
    lua_pushnumber(L, res.nx);
    lua_pushnumber(L, res.ny);
    lua_pushnumber(L, res.nz);
    lua_pushboolean(L, res.hit_ground ? 1 : 0);
    lua_pushboolean(L, res.hit_wall ? 1 : 0);
    lua_pushlstring(L, res.hit_tag.data(), res.hit_tag.size());
    return 6;
}

int l_phys_raycast(lua_State* L) {
    auto* pw = GetRegPtr<PhysWorld>(L, "MYENGINE_PHYS_PTR");
    const float ox = static_cast<float>(luaL_checknumber(L, 1));
    const float oy = static_cast<float>(luaL_checknumber(L, 2));
    const float oz = static_cast<float>(luaL_checknumber(L, 3));
    const float dx = static_cast<float>(luaL_checknumber(L, 4));
    const float dy = static_cast<float>(luaL_checknumber(L, 5));
    const float dz = static_cast<float>(luaL_checknumber(L, 6));
    const float max_dist = static_cast<float>(luaL_optnumber(L, 7, 250.0));
    const uint32_t layer_mask = static_cast<uint32_t>(luaL_optinteger(L, 8, 0xFFFFFFFFu));

    if (!pw) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const PhysRaycastResult res = pw->Raycast(ox, oy, oz, dx, dy, dz, max_dist, layer_mask);
    lua_pushboolean(L, res.hit ? 1 : 0);
    if (!res.hit) return 1;

    lua_pushnumber(L, res.dist);
    lua_pushnumber(L, res.hx);
    lua_pushnumber(L, res.hy);
    lua_pushnumber(L, res.hz);
    lua_pushnumber(L, res.nx);
    lua_pushnumber(L, res.ny);
    lua_pushnumber(L, res.nz);
    lua_pushlstring(L, res.tag.data(), res.tag.size());
    return 9;
}

// ======================== ui.* (Native Compose HUD / Toast / Prompt / Dialog) ========================
void AppendJsonString(std::string& out, const char* s, size_t len) {
    out.push_back('"');
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void AppendLuaValueAsJson(lua_State* L, int idx, std::string& out, int depth) {
    if (depth > 24) {
        out += "null";
        return;
    }
    const int abs_idx = (idx < 0) ? (lua_gettop(L) + idx + 1) : idx;
    switch (lua_type(L, abs_idx)) {
        case LUA_TBOOLEAN:
            out += lua_toboolean(L, abs_idx) ? "true" : "false";
            break;
        case LUA_TNUMBER: {
            const double v = lua_tonumber(L, abs_idx);
            if (!std::isfinite(v)) {
                out += "0";
            } else {
                char buf[48];
                if (std::floor(v) == v && std::fabs(v) < 1e12) {
                    std::snprintf(buf, sizeof(buf), "%.0f", v);
                } else {
                    std::snprintf(buf, sizeof(buf), "%.6g", v);
                }
                out += buf;
            }
            break;
        }
        case LUA_TSTRING: {
            size_t len = 0;
            const char* s = lua_tolstring(L, abs_idx, &len);
            AppendJsonString(out, s ? s : "", len);
            break;
        }
        case LUA_TTABLE: {
            // Detect dense 1..N array
            bool is_array = false;
            size_t arr_len = lua_objlen(L, abs_idx);
            if (arr_len > 0) {
                is_array = true;
                lua_pushnil(L);
                size_t count = 0;
                while (lua_next(L, abs_idx) != 0) {
                    ++count;
                    if (lua_type(L, -2) != LUA_TNUMBER) {
                        is_array = false;
                        lua_pop(L, 2);
                        break;
                    }
                    const double k = lua_tonumber(L, -2);
                    if (k < 1.0 || k > static_cast<double>(arr_len) || std::floor(k) != k) {
                        is_array = false;
                        lua_pop(L, 2);
                        break;
                    }
                    lua_pop(L, 1);
                }
                if (count != arr_len) is_array = false;
            }

            if (is_array) {
                out.push_back('[');
                for (size_t i = 1; i <= arr_len; ++i) {
                    if (i > 1) out.push_back(',');
                    lua_rawgeti(L, abs_idx, static_cast<int>(i));
                    AppendLuaValueAsJson(L, -1, out, depth + 1);
                    lua_pop(L, 1);
                }
                out.push_back(']');
            } else {
                out.push_back('{');
                bool first = true;
                lua_pushnil(L);
                while (lua_next(L, abs_idx) != 0) {
                    const int ktype = lua_type(L, -2);
                    if (ktype == LUA_TSTRING || ktype == LUA_TNUMBER) {
                        if (!first) out.push_back(',');
                        first = false;
                        if (ktype == LUA_TSTRING) {
                            size_t klen = 0;
                            const char* ks = lua_tolstring(L, -2, &klen);
                            AppendJsonString(out, ks ? ks : "", klen);
                        } else {
                            char kbuf[32];
                            std::snprintf(kbuf, sizeof(kbuf), "%.0f", lua_tonumber(L, -2));
                            AppendJsonString(out, kbuf, std::strlen(kbuf));
                        }
                        out.push_back(':');
                        AppendLuaValueAsJson(L, -1, out, depth + 1);
                    }
                    lua_pop(L, 1);
                }
                out.push_back('}');
            }
            break;
        }
        default:
            out += "null";
            break;
    }
}

int l_ui_set_hud(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self) return 0;
    if (lua_isnoneornil(L, 1)) {
        if (!self->last_hud_json_.empty()) {
            self->last_hud_json_.clear();
            if (self->Callbacks().on_ui_event) self->Callbacks().on_ui_event("hud_clear", "{}");
        }
        return 0;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string json;
    AppendLuaValueAsJson(L, 1, json, 0);
    if (json != self->last_hud_json_) {
        self->last_hud_json_ = json;
        if (self->Callbacks().on_ui_event) {
            self->Callbacks().on_ui_event("hud", json);
        }
    }
    return 0;
}

int l_ui_clear_hud(lua_State* L) {
    auto* self = GetBridge(L);
    if (self && !self->last_hud_json_.empty()) {
        self->last_hud_json_.clear();
        if (self->Callbacks().on_ui_event) {
            self->Callbacks().on_ui_event("hud_clear", "{}");
        }
    }
    return 0;
}

int l_ui_toast(lua_State* L) {
    auto* self = GetBridge(L);
    size_t len = 0;
    const char* msg = luaL_checklstring(L, 1, &len);
    const double dur = luaL_optnumber(L, 2, 2.5);
    std::string json = "{\"text\":";
    AppendJsonString(json, msg ? msg : "", len);
    char buf[48];
    std::snprintf(buf, sizeof(buf), ",\"duration\":%.2f}", dur > 0.2 ? dur : 2.5);
    json += buf;
    if (self && self->Callbacks().on_ui_event) {
        self->Callbacks().on_ui_event("toast", json);
    }
    return 0;
}

int l_ui_prompt(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self) return 0;
    if (lua_isnoneornil(L, 1)) {
        if (!self->last_prompt_json_.empty()) {
            self->last_prompt_json_.clear();
            if (self->Callbacks().on_ui_event) self->Callbacks().on_ui_event("prompt_clear", "{}");
        }
        return 0;
    }
    size_t len = 0;
    const char* text = luaL_checklstring(L, 1, &len);
    if (len == 0) {
        if (!self->last_prompt_json_.empty()) {
            self->last_prompt_json_.clear();
            if (self->Callbacks().on_ui_event) self->Callbacks().on_ui_event("prompt_clear", "{}");
        }
        return 0;
    }
    std::string json = "{\"text\":";
    AppendJsonString(json, text, len);
    json.push_back('}');
    if (json != self->last_prompt_json_) {
        self->last_prompt_json_ = json;
        if (self->Callbacks().on_ui_event) {
            self->Callbacks().on_ui_event("prompt", json);
        }
    }
    return 0;
}

int l_ui_clear_prompt(lua_State* L) {
    auto* self = GetBridge(L);
    if (self && !self->last_prompt_json_.empty()) {
        self->last_prompt_json_.clear();
        if (self->Callbacks().on_ui_event) {
            self->Callbacks().on_ui_event("prompt_clear", "{}");
        }
    }
    return 0;
}

int l_ui_show_dialog(lua_State* L) {
    auto* self = GetBridge(L);
    if (lua_isnoneornil(L, 1)) {
        if (self && self->Callbacks().on_ui_event) {
            self->Callbacks().on_ui_event("dialog_clear", "{}");
        }
        return 0;
    }
    std::string json;
    if (lua_istable(L, 1)) {
        AppendLuaValueAsJson(L, 1, json, 0);
    } else {
        size_t slen = 0, tlen = 0, plen = 0;
        const char* speaker = luaL_checklstring(L, 1, &slen);
        const char* text = luaL_optlstring(L, 2, "", &tlen);
        const char* portrait = luaL_optlstring(L, 3, "", &plen);
        json = "{\"speaker\":";
        AppendJsonString(json, speaker ? speaker : "", slen);
        json += ",\"text\":";
        AppendJsonString(json, text ? text : "", tlen);
        json += ",\"portrait\":";
        AppendJsonString(json, portrait ? portrait : "", plen);
        json.push_back('}');
    }
    if (self && self->Callbacks().on_ui_event) {
        self->Callbacks().on_ui_event("dialog", json);
    }
    return 0;
}

int l_ui_hide_dialog(lua_State* L) {
    auto* self = GetBridge(L);
    if (self && self->Callbacks().on_ui_event) {
        self->Callbacks().on_ui_event("dialog_clear", "{}");
    }
    return 0;
}

int l_ui_set_screen(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self || !self->Callbacks().on_ui_event) return 0;
    if (lua_isnoneornil(L, 1)) {
        self->Callbacks().on_ui_event("screen_clear", "{}");
        return 0;
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    std::string json;
    AppendLuaValueAsJson(L, 1, json, 0);
    self->Callbacks().on_ui_event("screen_set", json);
    return 0;
}

int l_ui_patch(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self || !self->Callbacks().on_ui_event) return 0;
    size_t id_len = 0;
    const char* id = luaL_checklstring(L, 1, &id_len);
    luaL_checktype(L, 2, LUA_TTABLE);
    std::string json = "{\"id\":";
    AppendJsonString(json, id ? id : "", id_len);
    json += ",\"props\":";
    AppendLuaValueAsJson(L, 2, json, 0);
    json.push_back('}');
    self->Callbacks().on_ui_event("screen_patch", json);
    return 0;
}

int l_ui_remove(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self || !self->Callbacks().on_ui_event) return 0;
    size_t id_len = 0;
    const char* id = luaL_checklstring(L, 1, &id_len);
    std::string json = "{\"id\":";
    AppendJsonString(json, id ? id : "", id_len);
    json.push_back('}');
    self->Callbacks().on_ui_event("screen_remove", json);
    return 0;
}

int l_ui_clear_all(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self) return 0;
    self->last_hud_json_.clear();
    self->last_prompt_json_.clear();
    if (self->Callbacks().on_ui_event) {
        self->Callbacks().on_ui_event("screen_clear", "{}");
        self->Callbacks().on_ui_event("reset", "{}");
    }
    return 0;
}

int l_ui_on_event(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self) return 0;
    if (self->ui_event_cb_ref_ != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, self->ui_event_cb_ref_);
        self->ui_event_cb_ref_ = LUA_NOREF;
    }
    if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TFUNCTION);
        lua_pushvalue(L, 1);
        self->ui_event_cb_ref_ = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    return 0;
}

// ======================== engine.* (Capability Discovery) ========================
constexpr const char* kEngineVersion = "1.8.0";
constexpr int kEngineApiLevel = 8;

void PushCapabilitiesTable(lua_State* L, GlRenderer* r) {
    lua_createtable(L, 0, 28);
    auto setCap = [&](const char* name, bool val) {
        lua_pushboolean(L, val ? 1 : 0);
        lua_setfield(L, -2, name);
    };
    setCap("multitouch_isolated", true);
    setCap("gestures_basic", true);
    setCap("controls_runtime", true);
    setCap("ui_hud_flex", true);
    setCap("ui_declarative", true);
    setCap("shader_shadows", true);
    setCap("shader_full_uniforms", true);
    setCap("shadow_params", true);
    setCap("skinned_glb", true);
    setCap("point_lights", true);
    setCap("sun_disc_3d", true);
    setCap("gpu_particles", true);
    setCap("audio_3d", true);
    setCap("post_fx", true);
    setCap("ktx_etc2", true);
    setCap("astc_ktx", r ? r->SupportsAstc() : false);
    setCap("profiler_memory", true);
    setCap("hot_reload", true);
    // Tahap C (v8)
    setCap("instance_culling", true);
    setCap("lod_chain", true);
    setCap("phys_world", true);
    setCap("screen_to_ray", true);
    setCap("dynamic_render_scale", true);
    setCap("quality_presets", true);
    setCap("vfs_listing", true);
    setCap("multi_slot_save", true);
}

int l_engine_get_version(lua_State* L) {
    lua_pushstring(L, kEngineVersion);
    return 1;
}

int l_engine_get_api_level(lua_State* L) {
    lua_pushinteger(L, kEngineApiLevel);
    return 1;
}

int l_engine_has(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    const char* cap = luaL_checkstring(L, 1);
    PushCapabilitiesTable(L, r);
    lua_getfield(L, -1, cap);
    const bool ok = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int l_engine_get_capabilities(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    PushCapabilitiesTable(L, r);
    return 1;
}

// ======================== controls.* (Runtime Virtual Controls) ========================
int l_controls_set_layout(lua_State* L) {
    auto* self = GetBridge(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    if (self && self->Callbacks().on_controls_layout) {
        std::string inner;
        AppendLuaValueAsJson(L, 1, inner, 0);
        if (inner.size() >= 2 && inner.front() == '{') {
            std::string patched = "{\"_patch\":true," + inner.substr(1);
            self->Callbacks().on_controls_layout(patched);
        }
    }
    return 0;
}

int l_controls_set_visible(lua_State* L) {
    auto* self = GetBridge(L);
    size_t len = 0;
    const char* id = luaL_checklstring(L, 1, &len);
    const bool vis = lua_toboolean(L, 2) != 0;
    if (self && self->Callbacks().on_controls_layout) {
        std::string json = "{\"_patch\":true,\"set_visible\":{\"id\":";
        AppendJsonString(json, id ? id : "", len);
        json += vis ? ",\"visible\":true}}" : ",\"visible\":false}}";
        self->Callbacks().on_controls_layout(json);
    }
    return 0;
}

int l_controls_set_label(lua_State* L) {
    auto* self = GetBridge(L);
    size_t id_len = 0, lbl_len = 0;
    const char* id = luaL_checklstring(L, 1, &id_len);
    const char* lbl = luaL_checklstring(L, 2, &lbl_len);
    if (self && self->Callbacks().on_controls_layout) {
        std::string json = "{\"_patch\":true,\"set_label\":{\"id\":";
        AppendJsonString(json, id ? id : "", id_len);
        json += ",\"label\":";
        AppendJsonString(json, lbl ? lbl : "", lbl_len);
        json += "}}";
        self->Callbacks().on_controls_layout(json);
    }
    return 0;
}

int l_controls_set_opacity(lua_State* L) {
    auto* self = GetBridge(L);
    const double op = luaL_checknumber(L, 1);
    if (self && self->Callbacks().on_controls_layout) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "{\"_patch\":true,\"opacity\":%.3f}", op);
        self->Callbacks().on_controls_layout(buf);
    }
    return 0;
}

int l_controls_add_button(lua_State* L) {
    auto* self = GetBridge(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    if (self && self->Callbacks().on_controls_layout) {
        std::string cfg;
        AppendLuaValueAsJson(L, 1, cfg, 0);
        self->Callbacks().on_controls_layout("{\"_patch\":true,\"add_button\":" + cfg + "}");
    }
    return 0;
}

int l_controls_remove_button(lua_State* L) {
    auto* self = GetBridge(L);
    size_t len = 0;
    const char* id = luaL_checklstring(L, 1, &len);
    if (self && self->Callbacks().on_controls_layout) {
        std::string json = "{\"_patch\":true,\"remove_button\":";
        AppendJsonString(json, id ? id : "", len);
        json.push_back('}');
        self->Callbacks().on_controls_layout(json);
    }
    return 0;
}

int l_controls_set_touch_area(lua_State* L) {
    auto* self = GetBridge(L);
    float x = 0.0f, y = 0.0f, w = 1.0f, h = 1.0f;
    if (lua_istable(L, 1)) {
        lua_getfield(L, 1, "x");
        if (lua_isnumber(L, -1)) x = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 1, "y");
        if (lua_isnumber(L, -1)) y = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 1, "w");
        if (lua_isnumber(L, -1)) w = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 1, "h");
        if (lua_isnumber(L, -1)) h = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    } else if (lua_isnumber(L, 1)) {
        x = static_cast<float>(luaL_optnumber(L, 1, 0.0));
        y = static_cast<float>(luaL_optnumber(L, 2, 0.0));
        w = static_cast<float>(luaL_optnumber(L, 3, 1.0));
        h = static_cast<float>(luaL_optnumber(L, 4, 1.0));
    }
    if (self && self->Callbacks().on_touch_area) {
        self->Callbacks().on_touch_area(x, y, w, h);
    }
    return 0;
}

int l_controls_set_sensitivity(lua_State* L) {
    auto* self = GetBridge(L);
    if (!self) return 0;
    self->cam_sens_yaw_ = static_cast<float>(luaL_optnumber(L, 1, self->cam_sens_yaw_));
    self->cam_sens_pitch_ = static_cast<float>(luaL_optnumber(L, 2, self->cam_sens_pitch_));
    self->cam_sens_pinch_ = static_cast<float>(luaL_optnumber(L, 3, self->cam_sens_pinch_));
    if (!lua_isnone(L, 4)) self->cam_invert_y_ = lua_toboolean(L, 4) != 0;
    return 0;
}

int l_controls_get_sensitivity(lua_State* L) {
    auto* self = GetBridge(L);
    lua_pushnumber(L, self ? self->cam_sens_yaw_ : 1.0f);
    lua_pushnumber(L, self ? self->cam_sens_pitch_ : 1.0f);
    lua_pushnumber(L, self ? self->cam_sens_pinch_ : 1.0f);
    lua_pushboolean(L, (self && self->cam_invert_y_) ? 1 : 0);
    return 4;
}

}  // namespace

// Exported C FFI symbols
extern "C" {

int myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t instance_count) {
    if (!g_ffi_renderer || !data) return 0;
    return g_ffi_renderer->UpdateInstanceBuffer(mesh_id, data, float_count, instance_count) ? 1 : 0;
}

void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count) {
    if (!g_ffi_renderer) return;
    g_ffi_renderer->DrawInstanced(mesh_id, tex_id, shader_id, count);
}

}  // extern "C"

LuaJitBridge::~LuaJitBridge() {
    Shutdown();
}

bool LuaJitBridge::Init(MyRomVfs* vfs, GlRenderer* renderer, AudioEngine* audio, PhysWorld* phys,
                        const std::string& rom_id, const HostCallbacks& callbacks) {
    Shutdown();
    vfs_ = vfs;
    renderer_ = renderer;
    audio_ = audio;
    phys_ = phys;
    rom_id_ = rom_id;
    callbacks_ = callbacks;
    g_ffi_renderer = renderer;

    L_ = luaL_newstate();
    if (!L_) {
        ReportError("Failed to allocate LuaJIT 2.1 state");
        return false;
    }
    luaL_openlibs(L_);

    // Store raw subsystem pointers in Lua registry
    lua_pushlightuserdata(L_, this);
    lua_setfield(L_, LUA_REGISTRYINDEX, kBridgeRegistryKey);
    lua_pushlightuserdata(L_, vfs_);
    lua_setfield(L_, LUA_REGISTRYINDEX, "MYENGINE_VFS_PTR");
    lua_pushlightuserdata(L_, renderer_);
    lua_setfield(L_, LUA_REGISTRYINDEX, "MYENGINE_RENDERER_PTR");
    lua_pushlightuserdata(L_, audio_);
    lua_setfield(L_, LUA_REGISTRYINDEX, "MYENGINE_AUDIO_PTR");
    lua_pushlightuserdata(L_, phys_);
    lua_setfield(L_, LUA_REGISTRYINDEX, "MYENGINE_PHYS_PTR");

    // Prepend MYROM1 VFS searcher to package.loaders so require("game.hero") streams from .myrom
    lua_getglobal(L_, "package");
    lua_getfield(L_, -1, "loaders");
    if (lua_istable(L_, -1)) {
        const int len = static_cast<int>(lua_objlen(L_, -1));
        for (int i = len; i >= 1; --i) {
            lua_rawgeti(L_, -1, i);
            lua_rawseti(L_, -2, i + 1);
        }
        lua_pushcfunction(L_, VfsLuaSearcher);
        lua_rawseti(L_, -2, 1);
    }
    lua_pop(L_, 2);

    RegisterModules();
    LOGI("LuaJIT 2.1 + FFI bridge initialized for rom_id='%s'", rom_id_.c_str());
    return true;
}

void LuaJitBridge::Shutdown() {
    if (L_) {
        if (ui_event_cb_ref_ != LUA_NOREF) {
            luaL_unref(L_, LUA_REGISTRYINDEX, ui_event_cb_ref_);
            ui_event_cb_ref_ = LUA_NOREF;
        }
        lua_close(L_);
        L_ = nullptr;
    }
    ui_event_cb_ref_ = LUA_NOREF;
    net_callback_refs_.clear();
    last_hud_json_.clear();
    last_prompt_json_.clear();
    if (g_ffi_renderer == renderer_) g_ffi_renderer = nullptr;
}

void LuaJitBridge::RegisterModules() {
    // 0. engine (Capability Discovery)
    static const luaL_Reg kEngineLib[] = {
        {"get_version", l_engine_get_version},
        {"get_api_level", l_engine_get_api_level},
        {"has", l_engine_has},
        {"get_capabilities", l_engine_get_capabilities},
        {nullptr, nullptr}
    };
    luaL_register(L_, "engine", kEngineLib);
    lua_pop(L_, 1);

    // 1. gfx
    static const luaL_Reg kGfxLib[] = {
        {"load_texture", l_gfx_load_texture},
        {"destroy_texture", l_gfx_destroy_texture},
        {"load_font", l_gfx_load_font},
        {"destroy_font", l_gfx_destroy_font},
        {"draw_sprite", l_gfx_draw_sprite},
        {"draw_text", l_gfx_draw_text},
        {"measure_text", l_gfx_measure_text},
        {"create_instanced_mesh", l_gfx_create_instanced_mesh},
        {"destroy_mesh", l_gfx_destroy_mesh},
        {"set_mesh_material", l_gfx_set_mesh_material},
        {"update_instance_buffer", l_gfx_update_instance_buffer},
        {"draw_instanced", l_gfx_draw_instanced},
        {"draw_mesh", l_gfx_draw_mesh},
        {"draw_billboard", l_gfx_draw_billboard},
        {"set_fog", l_gfx_set_fog},
        {"set_light_dir", l_gfx_set_light_dir},
        {"set_sun_color", l_gfx_set_sun_color},
        {"set_ambient_color", l_gfx_set_ambient_color},
        {"set_camera_pos", l_gfx_set_camera_pos},
        {"set_sky_gradient", l_gfx_set_sky_gradient},
        {"clear_sky_gradient", l_gfx_clear_sky_gradient},
        {"enable_shadows", l_gfx_enable_shadows},
        {"set_shadow_params", l_gfx_set_shadow_params},
        {"set_shadow_focus", l_gfx_set_shadow_focus},
        {"set_frustum_culling", l_gfx_set_frustum_culling},
        {"set_instance_cull_radius", l_gfx_set_instance_cull_radius},
        {"set_lod_chain", l_gfx_set_lod_chain},
        {"screen_to_ray", l_gfx_screen_to_ray},
        {"set_quality_preset", l_gfx_set_quality_preset},
        {"set_render_scale", l_gfx_set_render_scale},
        {"clear_unused_resources", l_gfx_clear_unused_resources},
        {"load_model_parts", l_gfx_load_model_parts},
        {"create_shader", l_gfx_create_shader},
        {"destroy_shader", l_gfx_destroy_shader},
        {"set_uniform_1f", l_gfx_set_uniform_1f},
        {"set_uniform_2f", l_gfx_set_uniform_2f},
        {"set_uniform_3f", l_gfx_set_uniform_3f},
        {"set_uniform_4f", l_gfx_set_uniform_4f},
        {"set_uniform_1i", l_gfx_set_uniform_1i},
        {"set_uniform_mat4", l_gfx_set_uniform_mat4},
        {"set_uniform_texture", l_gfx_set_uniform_texture},
        {"set_point_lights", l_gfx_set_point_lights},
        {"set_sun_disc", l_gfx_set_sun_disc},
        {"set_post_fx", l_gfx_set_post_fx},
        {"set_material_state", l_gfx_set_material_state},
        {"load_animated_model", l_gfx_load_animated_model},
        {"play_anim", l_gfx_play_anim},
        {"set_anim_speed", l_gfx_set_anim_speed},
        {"get_anim_names", l_gfx_get_anim_names},
        {"draw_animated_model", l_gfx_draw_animated_model},
        {"destroy_animated_model", l_gfx_destroy_animated_model},
        {"create_fbo", l_gfx_create_fbo},
        {"bind_fbo", l_gfx_bind_fbo},
        {"destroy_fbo", l_gfx_destroy_fbo},
        {"set_lut", l_gfx_set_lut},
        {"set_view_proj_3d", l_gfx_set_view_proj_3d},
        {nullptr, nullptr}
    };
    luaL_register(L_, "gfx", kGfxLib);
    lua_pop(L_, 1);

    // 1b. fx (Native 3D particles)
    static const luaL_Reg kFxLib[] = {
        {"create_emitter", l_fx_create_emitter},
        {"burst", l_fx_burst},
        {"set_emitter_pos", l_fx_set_emitter_pos},
        {"set_emitter_active", l_fx_set_emitter_active},
        {"destroy_emitter", l_fx_destroy_emitter},
        {nullptr, nullptr}
    };
    luaL_register(L_, "fx", kFxLib);
    lua_pop(L_, 1);

    // Override print() to stream to on-screen Engine Console + Logcat
    lua_pushcfunction(L_, l_lua_print);
    lua_setglobal(L_, "print");

    // 2. audio
    static const luaL_Reg kAudioLib[] = {
        {"play_bgm", l_audio_play_bgm},
        {"crossfade_bgm", l_audio_crossfade_bgm},
        {"stop_bgm", l_audio_stop_bgm},
        {"pause_bgm", l_audio_pause_bgm},
        {"resume_bgm", l_audio_resume_bgm},
        {"set_bgm_volume", l_audio_set_bgm_volume},
        {"load_sfx", l_audio_load_sfx},
        {"play_sfx", l_audio_play_sfx},
        {"play_sfx_3d", l_audio_play_sfx_3d},
        {"set_listener", l_audio_set_listener},
        {"set_channel_volume", l_audio_set_channel_volume},
        {"get_channel_volume", l_audio_get_channel_volume},
        {"play_ambience", l_audio_play_ambience},
        {"crossfade_ambience", l_audio_crossfade_ambience},
        {"stop_ambience", l_audio_stop_ambience},
        {"set_sfx_pitch", l_audio_set_sfx_pitch},
        {"stop_all", l_audio_stop_all},
        {nullptr, nullptr}
    };
    luaL_register(L_, "audio", kAudioLib);
    lua_pop(L_, 1);

    // 2b. phys (lightweight collision + spatial PhysWorld controller/raycast)
    static const luaL_Reg kPhysLib[] = {
        {"aabb_overlap", l_phys_aabb_overlap},
        {"sphere_overlap", l_phys_sphere_overlap},
        {"ray_aabb", l_phys_ray_aabb},
        {"create_world", l_phys_create_world},
        {"clear_world", l_phys_clear_world},
        {"add_collider", l_phys_add_collider},
        {"remove_collider", l_phys_remove_collider},
        {"move_and_slide", l_phys_move_and_slide},
        {"raycast", l_phys_raycast},
        {nullptr, nullptr}
    };
    luaL_register(L_, "phys", kPhysLib);
    lua_pop(L_, 1);

    // 2c. vfs (read & list ROM assets from Lua)
    static const luaL_Reg kVfsLib[] = {
        {"exists", l_vfs_exists},
        {"read_text", l_vfs_read_text},
        {"read_bytes", l_vfs_read_bytes},
        {"list_dir", l_vfs_list_dir},
        {"get_file_size", l_vfs_get_file_size},
        {nullptr, nullptr}
    };
    luaL_register(L_, "vfs", kVfsLib);
    lua_pop(L_, 1);

    // 2d. ui (Native Android Compose HUD, Toast, Prompt, Dialog & Declarative Tree)
    static const luaL_Reg kUiLib[] = {
        {"set_hud", l_ui_set_hud},
        {"clear_hud", l_ui_clear_hud},
        {"toast", l_ui_toast},
        {"prompt", l_ui_prompt},
        {"clear_prompt", l_ui_clear_prompt},
        {"show_dialog", l_ui_show_dialog},
        {"hide_dialog", l_ui_hide_dialog},
        {"set_screen", l_ui_set_screen},
        {"patch", l_ui_patch},
        {"remove", l_ui_remove},
        {"clear_all", l_ui_clear_all},
        {"on_event", l_ui_on_event},
        {nullptr, nullptr}
    };
    luaL_register(L_, "ui", kUiLib);
    lua_pop(L_, 1);

    // 3. input
    lua_newtable(L_);
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const uint32_t mask = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        lua_pushboolean(L, (self->input_.buttons & mask) != 0);
        return 1;
    });
    lua_setfield(L_, -2, "is_button_down");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const uint32_t mask = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        lua_pushboolean(L, ((self->input_.buttons & mask) != 0) && ((self->prev_buttons_ & mask) == 0));
        return 1;
    });
    lua_setfield(L_, -2, "is_button_pressed");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const uint32_t mask = static_cast<uint32_t>(luaL_checkinteger(L, 1));
        lua_pushboolean(L, ((self->input_.buttons & mask) == 0) && ((self->prev_buttons_ & mask) != 0));
        return 1;
    });
    lua_setfield(L_, -2, "is_button_released");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushnumber(L, self->input_.left_x);
        lua_pushnumber(L, self->input_.left_y);
        return 2;
    });
    lua_setfield(L_, -2, "get_left_stick");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushnumber(L, self->input_.right_x);
        lua_pushnumber(L, self->input_.right_y);
        return 2;
    });
    lua_setfield(L_, -2, "get_right_stick");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        int count = 0;
        for (const auto& t : self->input_.touches) {
            if (t.down) ++count;
        }
        lua_pushinteger(L, count);
        return 1;
    });
    lua_setfield(L_, -2, "get_touch_count");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const int idx = static_cast<int>(luaL_checkinteger(L, 1));
        if (idx < 0 || idx >= 10 || !self->input_.touches[idx].down) {
            lua_pushboolean(L, false);
            return 1;
        }
        const auto& tp = self->input_.touches[idx];
        lua_pushboolean(L, true);
        lua_pushnumber(L, tp.x);
        lua_pushnumber(L, tp.y);
        lua_pushinteger(L, tp.id);
        lua_pushstring(L, tp.is_free ? "free" : "ui");
        return 5;
    });
    lua_setfield(L_, -2, "get_touch");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const float dx = self->input_.camera_drag_dx * self->cam_sens_yaw_;
        const float dy = self->input_.camera_drag_dy * self->cam_sens_pitch_ * (self->cam_invert_y_ ? -1.0f : 1.0f);
        lua_pushnumber(L, dx);
        lua_pushnumber(L, dy);
        lua_pushinteger(L, self->input_.free_pointer_count);
        return 3;
    });
    lua_setfield(L_, -2, "get_camera_drag");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushnumber(L, self->input_.pinch_zoom_dz * self->cam_sens_pinch_);
        return 1;
    });
    lua_setfield(L_, -2, "get_pinch_zoom");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushboolean(L, self->input_.tap_triggered ? 1 : 0);
        lua_pushnumber(L, self->input_.tap_x);
        lua_pushnumber(L, self->input_.tap_y);
        return 3;
    });
    lua_setfield(L_, -2, "get_tap");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushboolean(L, self->input_.double_tap_triggered ? 1 : 0);
        lua_pushnumber(L, self->input_.double_tap_x);
        lua_pushnumber(L, self->input_.double_tap_y);
        return 3;
    });
    lua_setfield(L_, -2, "get_double_tap");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushboolean(L, self->input_.long_press_held ? 1 : 0);
        lua_pushnumber(L, self->input_.long_press_x);
        lua_pushnumber(L, self->input_.long_press_y);
        return 3;
    });
    lua_setfield(L_, -2, "get_long_press");
    lua_setglobal(L_, "input");

    // 3b. controls (Runtime virtual pad/touch area customization)
    static const luaL_Reg kControlsLib[] = {
        {"set_layout", l_controls_set_layout},
        {"set_visible", l_controls_set_visible},
        {"set_label", l_controls_set_label},
        {"set_opacity", l_controls_set_opacity},
        {"add_button", l_controls_add_button},
        {"remove_button", l_controls_remove_button},
        {"set_touch_area", l_controls_set_touch_area},
        {"set_sensitivity", l_controls_set_sensitivity},
        {"get_sensitivity", l_controls_get_sensitivity},
        {nullptr, nullptr}
    };
    luaL_register(L_, "controls", kControlsLib);
    lua_pop(L_, 1);

    // 4. sys
    lua_newtable(L_);
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const char* key = luaL_checkstring(L, 1);
        const char* json = luaL_checkstring(L, 2);
        const bool ok = self->callbacks_.on_save_json ? self->callbacks_.on_save_json(self->rom_id_, key, json) : false;
        lua_pushboolean(L, ok);
        return 1;
    });
    lua_setfield(L_, -2, "save_json");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const char* key = luaL_checkstring(L, 1);
        std::string data = self->callbacks_.on_load_json ? self->callbacks_.on_load_json(self->rom_id_, key) : "";
        if (data.empty()) lua_pushnil(L);
        else lua_pushlstring(L, data.data(), data.size());
        return 1;
    });
    lua_setfield(L_, -2, "load_json");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const int32_t ms = static_cast<int32_t>(luaL_optinteger(L, 1, 30));
        if (self->callbacks_.on_vibrate) self->callbacks_.on_vibrate(ms);
        return 0;
    });
    lua_setfield(L_, -2, "vibrate");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        if (lua_istable(L, 1)) {
            int32_t total_ms = 0;
            const int len = static_cast<int>(lua_objlen(L, 1));
            for (int i = 1; i <= len; ++i) {
                lua_rawgeti(L, 1, i);
                if (i % 2 == 1) total_ms += static_cast<int32_t>(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
            if (total_ms > 0 && self->callbacks_.on_vibrate) {
                self->callbacks_.on_vibrate(std::min(total_ms, 500));
            }
        }
        return 0;
    });
    lua_setfield(L_, -2, "vibrate_pattern");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        lua_pushnumber(L, GetBridge(L)->fps_);
        return 1;
    });
    lua_setfield(L_, -2, "get_fps");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        lua_pushinteger(L, static_cast<lua_Integer>(GetBridge(L)->memory_kb_));
        return 1;
    });
    lua_setfield(L_, -2, "get_memory_kb");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
        const auto st = r ? r->Stats() : RenderStats{};
        lua_createtable(L, 0, 9);
        auto setInt = [&](const char* k, uint32_t v) {
            lua_pushinteger(L, static_cast<lua_Integer>(v));
            lua_setfield(L, -2, k);
        };
        setInt("rss_kb", self ? self->memory_kb_ : 0);
        setInt("tex_vram_kb", st.tex_vram_kb);
        setInt("mesh_vram_kb", st.mesh_vram_kb);
        setInt("fbo_vram_kb", st.fbo_vram_kb);
        setInt("lua_heap_kb", self ? self->QueryLuaHeapKb() : 0);
        setInt("draw_calls", st.draw_calls);
        setInt("instances", st.instances_drawn);
        setInt("triangles", st.triangles_drawn);
        setInt("shadow_triangles", st.shadow_triangles);
        return 1;
    });
    lua_setfield(L_, -2, "get_memory_stats");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const char* key = luaL_checkstring(L, 1);
        const bool ok = (self && self->callbacks_.on_delete_save) ? self->callbacks_.on_delete_save(self->rom_id_, key) : false;
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    });
    lua_setfield(L_, -2, "delete_save");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        std::vector<std::string> slots;
        if (self && self->callbacks_.on_list_saves) {
            slots = self->callbacks_.on_list_saves(self->rom_id_);
        }
        lua_createtable(L, static_cast<int>(slots.size()), 0);
        for (size_t i = 0; i < slots.size(); ++i) {
            lua_pushlstring(L, slots[i].data(), slots[i].size());
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
        return 1;
    });
    lua_setfield(L_, -2, "list_saves");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const bool keep = lua_toboolean(L, 1) != 0;
        if (self && self->callbacks_.on_set_keep_screen_on) {
            self->callbacks_.on_set_keep_screen_on(keep);
        }
        return 0;
    });
    lua_setfield(L_, -2, "set_keep_screen_on");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const int32_t fps = static_cast<int32_t>(luaL_checkinteger(L, 1));
        if (self && self->callbacks_.on_set_target_fps) {
            self->callbacks_.on_set_target_fps(fps);
        }
        return 0;
    });
    lua_setfield(L_, -2, "set_target_fps");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
        lua_createtable(L, 0, 11);
        lua_pushstring(L, "arm64-v8a");
        lua_setfield(L, -2, "abi");
        lua_pushstring(L, r ? r->GlRendererName().c_str() : "Unknown");
        lua_setfield(L, -2, "gpu");
        lua_pushstring(L, r ? r->GlVendor().c_str() : "Unknown");
        lua_setfield(L, -2, "gl_vendor");
        lua_pushstring(L, r ? r->GlVersion().c_str() : "OpenGL ES 3.0");
        lua_setfield(L, -2, "gl_version");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->InternalWidth()) : 960);
        lua_setfield(L, -2, "internal_w");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->InternalHeight()) : 540);
        lua_setfield(L, -2, "internal_h");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->SurfaceWidth()) : 1280);
        lua_setfield(L, -2, "surface_w");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->SurfaceHeight()) : 720);
        lua_setfield(L, -2, "surface_h");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->SurfaceWidth()) : 1280);
        lua_setfield(L, -2, "screen_w");
        lua_pushinteger(L, r ? static_cast<lua_Integer>(r->SurfaceHeight()) : 720);
        lua_setfield(L, -2, "screen_h");
        lua_pushboolean(L, (r && r->SupportsAstc()) ? 1 : 0);
        lua_setfield(L, -2, "astc");
        return 1;
    });
    lua_setfield(L_, -2, "get_platform_info");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const bool vis = lua_toboolean(L, 1) != 0;
        if (self && self->Callbacks().on_overlay_config) {
            self->Callbacks().on_overlay_config(vis ? "{\"show_stats\":true}" : "{\"show_stats\":false,\"stats_corner\":\"hidden\"}");
        }
        return 0;
    });
    lua_setfield(L_, -2, "set_stats_visible");
    lua_setglobal(L_, "sys");

    // 5. net (async HTTP GET/POST routed to Kotlin OkHttp via JNI)
    lua_newtable(L_);
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const char* url = luaL_checkstring(L, 1);
        luaL_checktype(L, 2, LUA_TFUNCTION);
        lua_pushvalue(L, 2);
        const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
        const int32_t req_id = self->next_net_id_++;
        self->net_callback_refs_[req_id] = ref;
        if (self->callbacks_.on_http_request) {
            self->callbacks_.on_http_request(NetRequestPayload{req_id, "GET", url, ""});
        }
        lua_pushinteger(L, req_id);
        return 1;
    });
    lua_setfield(L_, -2, "http_get");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        const char* url = luaL_checkstring(L, 1);
        const char* body = luaL_optstring(L, 2, "");
        luaL_checktype(L, 3, LUA_TFUNCTION);
        lua_pushvalue(L, 3);
        const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
        const int32_t req_id = self->next_net_id_++;
        self->net_callback_refs_[req_id] = ref;
        if (self->callbacks_.on_http_request) {
            self->callbacks_.on_http_request(NetRequestPayload{req_id, "POST", url, body});
        }
        lua_pushinteger(L, req_id);
        return 1;
    });
    lua_setfield(L_, -2, "http_post");
    lua_setglobal(L_, "net");
}

bool LuaJitBridge::RunEntryScript(const std::string& entry_path) {
    if (!L_ || !vfs_) return false;
    ClearError();

    std::string src, err;
    if (!vfs_->ReadText(entry_path, src, &err)) {
        ReportError("Entry script missing: " + err);
        return false;
    }

    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    if (luaL_loadbuffer(L_, src.data(), src.size(), ("@" + entry_path).c_str()) != 0) {
        ReportError(std::string("Lua syntax error:\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return false;
    }
    if (lua_pcall(L_, 0, 0, errfunc) != 0) {
        ReportError(std::string("Lua runtime error:\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return false;
    }
    lua_pop(L_, 1);
    return CallGlobalProtected("on_init", 0);
}

bool LuaJitBridge::CallGlobalProtected(const char* fn_name, int nargs) {
    if (!L_ || !last_error_.empty()) return false;
    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    lua_getglobal(L_, fn_name);
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 2);
        return true;  // Optional hook
    }
    // Move pushed args after function
    if (nargs > 0) {
        lua_insert(L_, errfunc);
    }
    if (lua_pcall(L_, nargs, 0, errfunc) != 0) {
        ReportError(std::string("Error in ") + fn_name + "():\n" + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return false;
    }
    lua_pop(L_, 1);
    return true;
}

void LuaJitBridge::CallUpdate(float dt) {
    if (!L_ || !last_error_.empty()) return;
    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    lua_getglobal(L_, "on_update");
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 2);
        return;
    }
    lua_pushnumber(L_, dt);
    if (lua_pcall(L_, 1, 0, errfunc) != 0) {
        ReportError(std::string("Error in on_update():\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return;
    }
    lua_pop(L_, 1);
}

bool LuaJitBridge::HasGlobalFunction(const char* fn_name) const {
    if (!L_ || !last_error_.empty()) return false;
    lua_getglobal(L_, fn_name);
    const bool is_fn = lua_isfunction(L_, -1);
    lua_pop(L_, 1);
    return is_fn;
}

void LuaJitBridge::CallDrawShadow() {
    CallGlobalProtected("on_draw_shadow", 0);
}

void LuaJitBridge::CallDrawMain() {
    CallGlobalProtected("on_draw", 0);
}

void LuaJitBridge::CallDrawGlow() {
    CallGlobalProtected("on_draw_glow", 0);
}

void LuaJitBridge::CallOnPause() {
    CallGlobalProtected("on_pause", 0);
}

void LuaJitBridge::CallOnResume() {
    CallGlobalProtected("on_resume", 0);
}

void LuaJitBridge::CallOnResize(uint32_t width, uint32_t height) {
    if (!L_ || !last_error_.empty()) return;
    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    lua_getglobal(L_, "on_resize");
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 2);
        return;
    }
    lua_pushinteger(L_, static_cast<lua_Integer>(width));
    lua_pushinteger(L_, static_cast<lua_Integer>(height));
    if (lua_pcall(L_, 2, 0, errfunc) != 0) {
        ReportError(std::string("Error in on_resize():\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return;
    }
    lua_pop(L_, 1);
}

void LuaJitBridge::CallOnKey(int32_t keycode, bool down) {
    if (!L_ || !last_error_.empty()) return;
    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    lua_getglobal(L_, "on_key");
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 2);
        return;
    }
    lua_pushinteger(L_, static_cast<lua_Integer>(keycode));
    lua_pushboolean(L_, down ? 1 : 0);
    if (lua_pcall(L_, 2, 0, errfunc) != 0) {
        ReportError(std::string("Error in on_key():\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return;
    }
    lua_pop(L_, 1);
}

void LuaJitBridge::CallOnUiEvent(const std::string& id, const std::string& event, const std::string& value) {
    if (!L_ || !last_error_.empty()) return;
    if (ui_event_cb_ref_ != LUA_NOREF) {
        lua_pushcfunction(L_, TracebackHandler);
        const int errfunc = lua_gettop(L_);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, ui_event_cb_ref_);
        if (lua_isfunction(L_, -1)) {
            lua_pushlstring(L_, id.data(), id.size());
            lua_pushlstring(L_, event.data(), event.size());
            lua_pushlstring(L_, value.data(), value.size());
            if (lua_pcall(L_, 3, 0, errfunc) != 0) {
                ReportError(std::string("Error in ui.on_event callback:\n") + lua_tostring(L_, -1));
                lua_pop(L_, 2);
                return;
            }
            lua_pop(L_, 1);
            return;
        }
        lua_pop(L_, 2);
    }

    lua_pushcfunction(L_, TracebackHandler);
    const int errfunc = lua_gettop(L_);
    lua_getglobal(L_, "on_ui_event");
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 2);
        return;
    }
    lua_pushlstring(L_, id.data(), id.size());
    lua_pushlstring(L_, event.data(), event.size());
    lua_pushlstring(L_, value.data(), value.size());
    if (lua_pcall(L_, 3, 0, errfunc) != 0) {
        ReportError(std::string("Error in on_ui_event():\n") + lua_tostring(L_, -1));
        lua_pop(L_, 2);
        return;
    }
    lua_pop(L_, 1);
}

void LuaJitBridge::AdvanceInputFrame() {
    prev_buttons_ = input_.buttons;
}

void LuaJitBridge::EnqueueNetResponse(NetResponsePayload resp) {
    std::lock_guard<std::mutex> lock(net_mutex_);
    net_queue_.push_back(std::move(resp));
}

void LuaJitBridge::FlushNetResponses() {
    if (!L_) return;
    std::vector<NetResponsePayload> batch;
    {
        std::lock_guard<std::mutex> lock(net_mutex_);
        batch.swap(net_queue_);
    }
    for (const auto& r : batch) {
        auto it = net_callback_refs_.find(r.request_id);
        if (it == net_callback_refs_.end()) continue;
        const int ref = it->second;
        net_callback_refs_.erase(it);

        lua_pushcfunction(L_, TracebackHandler);
        const int errfunc = lua_gettop(L_);
        lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
        luaL_unref(L_, LUA_REGISTRYINDEX, ref);

        lua_pushinteger(L_, r.status_code);
        lua_pushlstring(L_, r.body.data(), r.body.size());
        if (r.error.empty()) lua_pushnil(L_);
        else lua_pushlstring(L_, r.error.data(), r.error.size());

        if (lua_pcall(L_, 3, 0, errfunc) != 0) {
            ReportError(std::string("Error in net callback:\n") + lua_tostring(L_, -1));
            lua_pop(L_, 1);
        }
        lua_pop(L_, 1);
    }
}

void LuaJitBridge::SetInputSnapshot(const InputState& state) {
    input_ = state;
}

void LuaJitBridge::SetTelemetry(float fps, uint32_t memory_kb) {
    fps_ = fps;
    memory_kb_ = memory_kb;
}

uint32_t LuaJitBridge::QueryLuaHeapKb() const {
    if (!L_) return 0;
    const int kb = lua_gc(L_, LUA_GCCOUNT, 0);
    return kb > 0 ? static_cast<uint32_t>(kb) : 0u;
}

void LuaJitBridge::EmitLog(const std::string& line) {
    LOGI("%s", line.c_str());
    if (callbacks_.on_log) {
        callbacks_.on_log(line);
    }
}

void LuaJitBridge::ReportError(const std::string& msg) {
    last_error_ = msg;
    LOGE("[LuaJIT] %s", msg.c_str());
    if (callbacks_.on_log) {
        callbacks_.on_log("[ERROR] " + msg);
    }
    if (callbacks_.on_lua_error) {
        callbacks_.on_lua_error(msg);
    }
}

}  // namespace myengine
