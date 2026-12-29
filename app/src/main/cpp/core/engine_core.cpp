#include "core/engine_core.h"
#include "core/log.h"

#include <chrono>
#include <cstdio>
#include <cstring>

namespace myengine {

EngineCore::~EngineCore() {
    Stop();
}

bool EngineCore::Start(const std::string& rom_path, bool is_dev_mode, const HostCallbacks& callbacks) {
    Stop();
    rom_path_ = rom_path;
    is_dev_mode_ = is_dev_mode;
    callbacks_ = callbacks;

    std::string err;
    if (!vfs_.Open(rom_path_, is_dev_mode_, err)) {
        last_error_ = err;
        if (callbacks_.on_lua_error) callbacks_.on_lua_error(err);
        LOGE("VFS open failed: %s", err.c_str());
        return false;
    }

    // Parse rom.json (optional in Dev Mode; falls back to PowerVR GE8320 960x540 defaults)
    std::string manifest_text;
    if (vfs_.ReadText("rom.json", manifest_text)) {
        manifest_ = ParseRomManifest(manifest_text);
    } else {
        manifest_ = RomManifest{};
    }

    if (!manifest_.controls_json.empty() && callbacks_.on_controls_layout) {
        callbacks_.on_controls_layout(manifest_.controls_json);
    }

    audio_.Init(&vfs_);

    running_.store(true);
    paused_.store(false);
    render_thread_ = std::thread(&EngineCore::RenderLoop, this);
    return true;
}

void EngineCore::Stop() {
    running_.store(false);
    if (render_thread_.joinable()) {
        render_thread_.join();
    }
    audio_.Shutdown();
    vfs_.Close();
}

void EngineCore::SetSurface(ANativeWindow* window, uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (window_) ANativeWindow_release(window_);
    window_ = window;
    if (window_) ANativeWindow_acquire(window_);
    surface_w_ = width;
    surface_h_ = height;
    surface_dirty_.store(true);
}

void EngineCore::DestroySurface() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (window_) {
        ANativeWindow_release(window_);
        window_ = nullptr;
    }
    surface_dirty_.store(true);
}

void EngineCore::OnResize(uint32_t width, uint32_t height) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    surface_w_ = width;
    surface_h_ = height;
    renderer_.ResizeSurface(width, height);
}

void EngineCore::SetPaused(bool paused) {
    paused_.store(paused);
    audio_.SetPaused(paused);
}

void EngineCore::RequestReload() {
    reload_requested_.store(true);
}

void EngineCore::OnTouch(int32_t pointer_id, int32_t action, float x, float y) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const bool is_down = (action == 0 || action == 5 || action == 2); // DOWN, POINTER_DOWN, MOVE
    for (auto& t : input_.touches) {
        if (t.down && t.id == pointer_id) {
            t.x = x; t.y = y; t.down = is_down;
            if (!is_down) t.id = -1;
            return;
        }
    }
    if (is_down) {
        for (auto& t : input_.touches) {
            if (!t.down) {
                t.id = pointer_id; t.x = x; t.y = y; t.down = true;
                return;
            }
        }
    }
}

void EngineCore::SetButtonState(uint32_t button_mask, bool pressed) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (pressed) input_.buttons |= button_mask;
    else input_.buttons &= ~button_mask;
}

void EngineCore::SetAxis(float lx, float ly, float rx, float ry) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    input_.left_x = lx;
    input_.left_y = ly;
    input_.right_x = rx;
    input_.right_y = ry;
}

void EngineCore::DeliverNetResponse(int32_t request_id, int32_t status_code, const std::string& body, const std::string& error) {
    lua_.EnqueueNetResponse(NetResponsePayload{request_id, status_code, body, error});
}

EngineTelemetry EngineCore::GetTelemetry() const {
    std::lock_guard<std::mutex> lock(telemetry_mutex_);
    return telemetry_;
}

std::string EngineCore::GetLastError() const {
    std::lock_guard<std::mutex> lock(telemetry_mutex_);
    return last_error_;
}

bool EngineCore::InitEgl(ANativeWindow* window) {
    egl_display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (egl_display_ == EGL_NO_DISPLAY) return false;
    if (!eglInitialize(egl_display_, nullptr, nullptr)) return false;

    const EGLint config_attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_BLUE_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0, // Depth lives inside Main FBO, not default backbuffer (PowerVR win!)
        EGL_NONE
    };
    EGLConfig config = nullptr;
    EGLint num_configs = 0;
    if (!eglChooseConfig(egl_display_, config_attribs, &config, 1, &num_configs) || num_configs == 0) {
        return false;
    }

    EGLint format = 0;
    eglGetConfigAttrib(egl_display_, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(window, 0, 0, format);

    egl_surface_ = eglCreateWindowSurface(egl_display_, config, window, nullptr);
    const EGLint ctx_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    egl_context_ = eglCreateContext(egl_display_, config, EGL_NO_CONTEXT, ctx_attribs);
    if (egl_surface_ == EGL_NO_SURFACE || egl_context_ == EGL_NO_CONTEXT) {
        DestroyEgl();
        return false;
    }
    if (!eglMakeCurrent(egl_display_, egl_surface_, egl_surface_, egl_context_)) {
        DestroyEgl();
        return false;
    }
    eglSwapInterval(egl_display_, manifest_.target_fps <= 30 ? 2 : 1);
    return true;
}

void EngineCore::DestroyEgl() {
    if (egl_display_ != EGL_NO_DISPLAY) {
        eglMakeCurrent(egl_display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (egl_context_ != EGL_NO_CONTEXT) eglDestroyContext(egl_display_, egl_context_);
        if (egl_surface_ != EGL_NO_SURFACE) eglDestroySurface(egl_display_, egl_surface_);
        eglTerminate(egl_display_);
    }
    egl_display_ = EGL_NO_DISPLAY;
    egl_surface_ = EGL_NO_SURFACE;
    egl_context_ = EGL_NO_CONTEXT;
}

uint32_t EngineCore::QueryRssKb() const {
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    long pages = 0, rss = 0;
    std::fscanf(f, "%ld %ld", &pages, &rss);
    std::fclose(f);
    return static_cast<uint32_t>(rss * 4);
}

void EngineCore::RenderLoop() {
    using Clock = std::chrono::steady_clock;
    auto prev = Clock::now();
    float fps_acc = 0.0f;
    int fps_frames = 0;
    float current_fps = 0.0f;

    while (running_.load()) {
        if (surface_dirty_.exchange(false)) {
            ANativeWindow* w = nullptr;
            uint32_t sw = 0, sh = 0;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                w = window_;
                sw = surface_w_;
                sh = surface_h_;
            }
            if (egl_display_ != EGL_NO_DISPLAY) {
                lua_.Shutdown();
                renderer_.Shutdown();
                DestroyEgl();
            }
            if (w && InitEgl(w)) {
                renderer_.Init(sw, sh, manifest_.internal_width, manifest_.internal_height);
                renderer_.SetPostProcess(manifest_.enable_bloom, manifest_.enable_cas, manifest_.cas_sharpness);

                if (!manifest_.lut_path.empty()) {
                    std::vector<uint8_t> lut_bytes;
                    std::string err;
                    if (vfs_.ReadAsset(manifest_.lut_path, lut_bytes, &err)) {
                        uint32_t tex = renderer_.LoadTextureFromMemory(lut_bytes.data(), lut_bytes.size(), false, true, &err);
                        if (tex) renderer_.SetColorLutTexture(tex);
                    }
                }

                lua_.Init(&vfs_, &renderer_, &audio_, manifest_.rom_id, callbacks_);
                lua_.RunEntryScript(manifest_.entry);
            }
        }

        if (egl_display_ == EGL_NO_DISPLAY || paused_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            prev = Clock::now();
            continue;
        }

        if (reload_requested_.exchange(false)) {
            lua_.ClearError();
            lua_.Shutdown();
            lua_.Init(&vfs_, &renderer_, &audio_, manifest_.rom_id, callbacks_);
            lua_.RunEntryScript(manifest_.entry);
        }

        const auto now = Clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        if (dt > 0.1f) dt = 0.016f;

        fps_acc += dt;
        ++fps_frames;
        if (fps_acc >= 0.5f) {
            current_fps = static_cast<float>(fps_frames) / fps_acc;
            fps_acc = 0.0f;
            fps_frames = 0;
        }

        InputState snap;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            snap = input_;
        }
        const uint32_t rss_kb = QueryRssKb();
        lua_.SetInputSnapshot(snap);
        lua_.SetTelemetry(current_fps, rss_kb);
        lua_.FlushNetResponses();
        lua_.CallUpdate(dt);

        // --- 3-Pass OpenGL ES 3.0 Pipeline ---
        renderer_.BeginMainPass(0.04f, 0.07f, 0.10f, 1.0f);
        lua_.CallDrawMain();
        renderer_.EndMainPass();       // Calls glInvalidateFramebuffer() on depth/stencil

        renderer_.BeginLightPass();    // 1/4 res additive glow FBO
        lua_.CallDrawGlow();
        renderer_.EndLightPass();

        renderer_.ExecuteScreenPass(); // Upscale + CAS sharpening + LUT
        eglSwapBuffers(egl_display_, egl_surface_);

        const auto stats = renderer_.Stats();
        {
            std::lock_guard<std::mutex> lock(telemetry_mutex_);
            telemetry_.fps = current_fps;
            telemetry_.memory_kb = rss_kb;
            telemetry_.draw_calls = stats.draw_calls;
            telemetry_.instances = stats.instances_drawn;
            telemetry_.main_w = stats.main_width;
            telemetry_.main_h = stats.main_height;
            telemetry_.dev_mode = is_dev_mode_;
            telemetry_.has_error = lua_.HasError();
            last_error_ = lua_.LastError();
        }
    }

    lua_.Shutdown();
    renderer_.Shutdown();
    DestroyEgl();
}

}  // namespace myengine
