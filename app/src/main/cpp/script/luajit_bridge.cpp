#include "script/luajit_bridge.h"
#include "audio/audio_engine.h"
#include "core/log.h"
#include "core/myrom_vfs.h"
#include "gfx/gl_renderer.h"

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

int l_gfx_set_uniform_4f(lua_State* L) {
    auto* r = GetRegPtr<GlRenderer>(L, "MYENGINE_RENDERER_PTR");
    r->SetUniform4f(static_cast<uint32_t>(luaL_checkinteger(L, 1)), luaL_checkstring(L, 2),
                    static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)),
                    static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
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
    a->PlaySfx(static_cast<uint32_t>(luaL_checkinteger(L, 1)), static_cast<float>(luaL_optnumber(L, 2, 1.0)));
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
    if (depth > 6) {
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

bool LuaJitBridge::Init(MyRomVfs* vfs, GlRenderer* renderer, AudioEngine* audio,
                        const std::string& rom_id, const HostCallbacks& callbacks) {
    Shutdown();
    vfs_ = vfs;
    renderer_ = renderer;
    audio_ = audio;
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
        lua_close(L_);
        L_ = nullptr;
    }
    net_callback_refs_.clear();
    last_hud_json_.clear();
    last_prompt_json_.clear();
    if (g_ffi_renderer == renderer_) g_ffi_renderer = nullptr;
}

void LuaJitBridge::RegisterModules() {
    // 1. gfx
    static const luaL_Reg kGfxLib[] = {
        {"load_texture", l_gfx_load_texture},
        {"destroy_texture", l_gfx_destroy_texture},
        {"load_font", l_gfx_load_font},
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
        {"set_sky_gradient", l_gfx_set_sky_gradient},
        {"clear_sky_gradient", l_gfx_clear_sky_gradient},
        {"enable_shadows", l_gfx_enable_shadows},
        {"set_shadow_focus", l_gfx_set_shadow_focus},
        {"set_frustum_culling", l_gfx_set_frustum_culling},
        {"load_model_parts", l_gfx_load_model_parts},
        {"create_shader", l_gfx_create_shader},
        {"set_uniform_1f", l_gfx_set_uniform_1f},
        {"set_uniform_4f", l_gfx_set_uniform_4f},
        {"create_fbo", l_gfx_create_fbo},
        {"bind_fbo", l_gfx_bind_fbo},
        {"set_lut", l_gfx_set_lut},
        {"set_view_proj_3d", l_gfx_set_view_proj_3d},
        {nullptr, nullptr}
    };
    luaL_register(L_, "gfx", kGfxLib);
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
        {nullptr, nullptr}
    };
    luaL_register(L_, "audio", kAudioLib);
    lua_pop(L_, 1);

    // 2b. phys (lightweight collision queries for 2D/3D gameplay)
    static const luaL_Reg kPhysLib[] = {
        {"aabb_overlap", l_phys_aabb_overlap},
        {"sphere_overlap", l_phys_sphere_overlap},
        {"ray_aabb", l_phys_ray_aabb},
        {nullptr, nullptr}
    };
    luaL_register(L_, "phys", kPhysLib);
    lua_pop(L_, 1);

    // 2c. vfs (read ROM assets from Lua)
    static const luaL_Reg kVfsLib[] = {
        {"exists", l_vfs_exists},
        {"read_text", l_vfs_read_text},
        {"read_bytes", l_vfs_read_bytes},
        {nullptr, nullptr}
    };
    luaL_register(L_, "vfs", kVfsLib);
    lua_pop(L_, 1);

    // 2d. ui (Native Android Compose HUD, Toast, Prompt, Dialog)
    static const luaL_Reg kUiLib[] = {
        {"set_hud", l_ui_set_hud},
        {"clear_hud", l_ui_clear_hud},
        {"toast", l_ui_toast},
        {"prompt", l_ui_prompt},
        {"clear_prompt", l_ui_clear_prompt},
        {"show_dialog", l_ui_show_dialog},
        {"hide_dialog", l_ui_hide_dialog},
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
        lua_pushboolean(L, true);
        lua_pushnumber(L, self->input_.touches[idx].x);
        lua_pushnumber(L, self->input_.touches[idx].y);
        lua_pushinteger(L, self->input_.touches[idx].id);
        return 4;
    });
    lua_setfield(L_, -2, "get_touch");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushnumber(L, self->input_.camera_drag_dx);
        lua_pushnumber(L, self->input_.camera_drag_dy);
        return 2;
    });
    lua_setfield(L_, -2, "get_camera_drag");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        auto* self = GetBridge(L);
        lua_pushnumber(L, self->input_.pinch_zoom_dz);
        return 1;
    });
    lua_setfield(L_, -2, "get_pinch_zoom");
    lua_setglobal(L_, "input");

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
        lua_pushnumber(L, GetBridge(L)->fps_);
        return 1;
    });
    lua_setfield(L_, -2, "get_fps");
    lua_pushcfunction(L_, [](lua_State* L) -> int {
        lua_pushinteger(L, static_cast<lua_Integer>(GetBridge(L)->memory_kb_));
        return 1;
    });
    lua_setfield(L_, -2, "get_memory_kb");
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
