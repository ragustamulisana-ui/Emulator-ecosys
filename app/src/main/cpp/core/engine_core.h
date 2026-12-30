#pragma once

#include "audio/audio_engine.h"
#include "core/myrom_vfs.h"
#include "core/rom_manifest.h"
#include "gfx/gl_renderer.h"
#include "script/luajit_bridge.h"

#include <EGL/egl.h>
#include <android/native_window.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace myengine {

struct EngineTelemetry {
    float fps = 0.0f;
    uint32_t memory_kb = 0;
    uint32_t draw_calls = 0;
    uint32_t instances = 0;
    uint32_t main_w = 960;
    uint32_t main_h = 540;
    bool dev_mode = false;
    bool has_error = false;
};

class EngineCore {
public:
    EngineCore() = default;
    ~EngineCore();

    bool Start(const std::string& rom_path, bool is_dev_mode, const HostCallbacks& callbacks);
    void Stop();

    void SetSurface(ANativeWindow* window, uint32_t width, uint32_t height);
    void DestroySurface();
    void OnResize(uint32_t width, uint32_t height);
    void SetPaused(bool paused);
    void RequestReload();

    void OnTouch(int32_t pointer_id, int32_t action, float x, float y);
    void OnKey(int32_t keycode, bool down);
    void SetButtonState(uint32_t button_mask, bool pressed);
    void SetAxis(float lx, float ly, float rx, float ry);
    void DeliverNetResponse(int32_t request_id, int32_t status_code, const std::string& body, const std::string& error);

    EngineTelemetry GetTelemetry() const;
    std::string GetLastError() const;
    bool ReadAssetBytes(const std::string& rel_path, std::vector<uint8_t>& out_bytes) const;

private:
    bool InitEgl(ANativeWindow* window);
    void DestroyEgl();
    void RenderLoop();
    uint32_t QueryRssKb() const;

    std::string rom_path_;
    bool is_dev_mode_ = false;
    HostCallbacks callbacks_;

    MyRomVfs vfs_;
    mutable std::mutex vfs_mutex_;
    std::atomic<bool> vfs_ready_{false};
    RomManifest manifest_{};
    GlRenderer renderer_;
    AudioEngine audio_;
    LuaJitBridge lua_;

    EGLDisplay egl_display_ = EGL_NO_DISPLAY;
    EGLSurface egl_surface_ = EGL_NO_SURFACE;
    EGLContext egl_context_ = EGL_NO_CONTEXT;
    ANativeWindow* window_ = nullptr;
    uint32_t surface_w_ = 0;
    uint32_t surface_h_ = 0;

    std::mutex state_mutex_;
    InputState input_{};
    bool has_prev_pinch_dist_ = false;
    float prev_pinch_dist_ = 0.0f;
    uint32_t pending_resize_w_ = 0;
    uint32_t pending_resize_h_ = 0;
    std::vector<std::pair<int32_t, bool>> pending_keys_;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> reload_requested_{false};
    std::atomic<bool> surface_dirty_{false};
    std::atomic<bool> pause_hook_pending_{false};
    std::atomic<bool> resume_hook_pending_{false};
    std::atomic<bool> resize_hook_pending_{false};
    std::thread render_thread_;

    mutable std::mutex telemetry_mutex_;
    EngineTelemetry telemetry_{};
    std::string last_error_;
};

}  // namespace myengine
