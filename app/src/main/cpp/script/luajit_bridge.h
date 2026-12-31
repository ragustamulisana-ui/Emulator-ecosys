#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct lua_State;

namespace myengine {

class MyRomVfs;
class GlRenderer;
class AudioEngine;
class PhysWorld;

struct InputState {
    // Up to 10 simultaneous touch points (x/y normalized 0.0..1.0 across SurfaceView)
    struct TouchPoint {
        int32_t id = -1;
        float x = 0.0f;
        float y = 0.0f;
        float start_x = 0.0f;
        float start_y = 0.0f;
        double down_time_sec = 0.0;
        float moved_dist = 0.0f;
        bool down = false;
        bool is_free = true;
        bool long_press_fired = false;
    };
    TouchPoint touches[10]{};
    // Virtual gamepad & hardware controller bitmask (A,B,X,Y,Up,Down,Left,Right,L1,R1,Start,Select)
    uint32_t buttons = 0;
    float left_x = 0.0f;
    float left_y = 0.0f;
    float right_x = 0.0f;
    float right_y = 0.0f;
    // Normalized single-free-finger drag delta and 2-free-finger pinch delta for camera control
    float camera_drag_dx = 0.0f;
    float camera_drag_dy = 0.0f;
    int32_t free_pointer_count = 0;
    float pinch_zoom_dz = 0.0f;
    // Built-in free-area touch gestures
    bool tap_triggered = false;
    float tap_x = 0.0f;
    float tap_y = 0.0f;
    bool double_tap_triggered = false;
    float double_tap_x = 0.0f;
    float double_tap_y = 0.0f;
    bool long_press_held = false;
    float long_press_x = 0.0f;
    float long_press_y = 0.0f;
};

struct NetRequestPayload {
    int32_t request_id = 0;
    std::string method;  // GET / POST
    std::string url;
    std::string body;
};

struct NetResponsePayload {
    int32_t request_id = 0;
    int32_t status_code = 0;
    std::string body;
    std::string error;
};

struct HostCallbacks {
    std::function<void(const std::string& err)> on_lua_error;
    std::function<void(int32_t ms)> on_vibrate;
    std::function<bool(const std::string& rom_id, const std::string& key, const std::string& json)> on_save_json;
    std::function<std::string(const std::string& rom_id, const std::string& key)> on_load_json;
    std::function<bool(const std::string& rom_id, const std::string& key)> on_delete_save;
    std::function<std::vector<std::string>(const std::string& rom_id)> on_list_saves;
    std::function<void(const NetRequestPayload& req)> on_http_request;
    std::function<void(const std::string& controls_json)> on_controls_layout;
    std::function<void(const std::string& overlay_json)> on_overlay_config;
    std::function<void(const std::string& line)> on_log;
    std::function<void(const std::string& type, const std::string& json)> on_ui_event;
    std::function<void(float x, float y, float w, float h)> on_touch_area;
    std::function<void(bool keep_on)> on_set_keep_screen_on;
    std::function<void(int32_t fps)> on_set_target_fps;
};

// LuaJIT 2.1 + FFI bridge exposing: engine, gfx, input, controls, audio, sys, net, phys, vfs, ui
// Guarantees Dev Mode safety: all Lua script calls run inside xpcall with debug.traceback,
// forwarding errors to the on-screen Dev Mode overlay without Force Closing.
class LuaJitBridge {
public:
    LuaJitBridge() = default;
    ~LuaJitBridge();

    bool Init(MyRomVfs* vfs, GlRenderer* renderer, AudioEngine* audio, PhysWorld* phys,
              const std::string& rom_id, const HostCallbacks& callbacks);
    void Shutdown();

    bool RunEntryScript(const std::string& entry_path);
    bool HasGlobalFunction(const char* fn_name) const;
    void CallUpdate(float dt);
    void CallDrawShadow();
    void CallDrawMain();
    void CallDrawGlow();
    void CallOnPause();
    void CallOnResume();
    void CallOnResize(uint32_t width, uint32_t height);
    void CallOnKey(int32_t keycode, bool down);
    void CallOnUiEvent(const std::string& id, const std::string& event, const std::string& value);
    void AdvanceInputFrame();
    void EnqueueNetResponse(NetResponsePayload resp);
    void FlushNetResponses();

    void SetInputSnapshot(const InputState& state);
    void SetTelemetry(float fps, uint32_t memory_kb);
    uint32_t QueryLuaHeapKb() const;
    void EmitLog(const std::string& line);

    bool HasError() const { return !last_error_.empty(); }
    const std::string& LastError() const { return last_error_; }
    void ClearError() { last_error_.clear(); }
    const HostCallbacks& Callbacks() const { return callbacks_; }

private:
    void RegisterModules();
    void ReportError(const std::string& msg);
    bool CallGlobalProtected(const char* fn_name, int nargs);

    lua_State* L_ = nullptr;
    MyRomVfs* vfs_ = nullptr;
    GlRenderer* renderer_ = nullptr;
    AudioEngine* audio_ = nullptr;
    PhysWorld* phys_ = nullptr;
    std::string rom_id_;
    HostCallbacks callbacks_;

    InputState input_{};
    uint32_t prev_buttons_ = 0;
    float fps_ = 0.0f;
    uint32_t memory_kb_ = 0;
    int32_t next_net_id_ = 1;
    std::unordered_map<int32_t, int> net_callback_refs_;
    std::mutex net_mutex_;
    std::vector<NetResponsePayload> net_queue_;
    std::string last_error_;

public:
    int ui_event_cb_ref_ = -2; // LUA_NOREF
    std::string last_hud_json_;
    std::string last_prompt_json_;
    float cam_sens_yaw_ = 1.0f;
    float cam_sens_pitch_ = 1.0f;
    float cam_sens_pinch_ = 1.0f;
    bool cam_invert_y_ = false;
};

// Exported C FFI fast-path (visible to LuaJIT ffi.C via -Wl,--export-dynamic)
extern "C" {
    __attribute__((visibility("default")))
    int myengine_update_instance_buffer_ffi(uint32_t mesh_id, const float* data, uint32_t float_count, uint32_t instance_count);

    __attribute__((visibility("default")))
    void myengine_draw_instanced_ffi(uint32_t mesh_id, uint32_t tex_id, uint32_t shader_id, uint32_t count);
}

}  // namespace myengine
