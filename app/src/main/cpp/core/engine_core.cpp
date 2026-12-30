#include "core/engine_core.h"
#include "core/log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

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
    {
        std::lock_guard<std::mutex> vlock(vfs_mutex_);
        if (!vfs_.Open(rom_path_, is_dev_mode_, err)) {
            last_error_ = err;
            if (callbacks_.on_lua_error) callbacks_.on_lua_error(err);
            LOGE("VFS open failed: %s", err.c_str());
            return false;
        }
        vfs_ready_.store(true);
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
    if (!manifest_.overlay_json.empty() && callbacks_.on_overlay_config) {
        callbacks_.on_overlay_config(manifest_.overlay_json);
    }
    if (callbacks_.on_log) {
        callbacks_.on_log(std::string("[Engine] Started ") + (is_dev_mode ? "DEV " : "ROM ") +
                          manifest_.title + " (" + std::to_string(manifest_.internal_width) + "x" +
                          std::to_string(manifest_.internal_height) + ")");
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
    {
        std::lock_guard<std::mutex> vlock(vfs_mutex_);
        vfs_ready_.store(false);
        vfs_.Close();
    }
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
    pending_resize_w_ = width;
    pending_resize_h_ = height;
    resize_hook_pending_.store(true);
}

void EngineCore::SetPaused(bool paused) {
    const bool prev = paused_.exchange(paused);
    audio_.SetPaused(paused);
    if (paused && !prev) pause_hook_pending_.store(true);
    else if (!paused && prev) resume_hook_pending_.store(true);
}

void EngineCore::RequestReload() {
    reload_requested_.store(true);
}

void EngineCore::OnTouch(int32_t pointer_id, int32_t action, float x, float y) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const float nx = (surface_w_ > 0) ? std::clamp(x / static_cast<float>(surface_w_), 0.0f, 1.0f) : 0.0f;
    const float ny = (surface_h_ > 0) ? std::clamp(y / static_cast<float>(surface_h_), 0.0f, 1.0f) : 0.0f;

    if (action == 3) { // ACTION_CANCEL
        for (auto& t : input_.touches) {
            t.down = false;
            t.id = -1;
        }
        has_prev_pinch_dist_ = false;
        return;
    }

    const bool is_move = (action == 2);
    const bool is_down = (action == 0 || action == 5 || is_move); // DOWN, POINTER_DOWN, MOVE

    InputState::TouchPoint* matched = nullptr;
    for (auto& t : input_.touches) {
        if (t.down && t.id == pointer_id) {
            matched = &t;
            break;
        }
    }

    if (!is_down) {
        if (matched) {
            matched->x = nx;
            matched->y = ny;
            matched->down = false;
            matched->id = -1;
        }
        has_prev_pinch_dist_ = false;
        return;
    }

    if (matched) {
        const float dx = nx - matched->x;
        const float dy = ny - matched->y;
        matched->x = nx;
        matched->y = ny;
        matched->down = true;

        if (is_move) {
            int active_count = 0;
            const InputState::TouchPoint* first = nullptr;
            const InputState::TouchPoint* second = nullptr;
            for (const auto& t : input_.touches) {
                if (t.down) {
                    if (!first) first = &t;
                    else if (!second) second = &t;
                    ++active_count;
                }
            }
            if (active_count == 1) {
                input_.camera_drag_dx += dx;
                input_.camera_drag_dy += dy;
                has_prev_pinch_dist_ = false;
            } else if (active_count >= 2 && first && second) {
                const float dist = std::hypot(second->x - first->x, second->y - first->y);
                if (has_prev_pinch_dist_) {
                    input_.pinch_zoom_dz += (dist - prev_pinch_dist_);
                }
                prev_pinch_dist_ = dist;
                has_prev_pinch_dist_ = true;
            }
        }
        return;
    }

    // New pointer down
    for (auto& t : input_.touches) {
        if (!t.down) {
            t.id = pointer_id;
            t.x = nx;
            t.y = ny;
            t.down = true;
            has_prev_pinch_dist_ = false;
            return;
        }
    }
}

void EngineCore::OnKey(int32_t keycode, bool down) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (pending_keys_.size() < 64) {
        pending_keys_.emplace_back(keycode, down);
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

bool EngineCore::ReadAssetBytes(const std::string& rel_path, std::vector<uint8_t>& out_bytes) const {
    std::lock_guard<std::mutex> vlock(vfs_mutex_);
    if (!vfs_ready_.load()) return false;
    return vfs_.ReadAsset(rel_path, out_bytes, nullptr);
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

        if (egl_display_ != EGL_NO_DISPLAY) {
            if (pause_hook_pending_.exchange(false)) {
                lua_.CallOnPause();
            }
            if (resume_hook_pending_.exchange(false)) {
                lua_.CallOnResume();
            }
            if (resize_hook_pending_.exchange(false)) {
                uint32_t rw = 0, rh = 0;
                {
                    std::lock_guard<std::mutex> lock(state_mutex_);
                    rw = pending_resize_w_;
                    rh = pending_resize_h_;
                }
                if (rw > 0 && rh > 0) {
                    renderer_.ResizeSurface(rw, rh);
                    lua_.CallOnResize(rw, rh);
                }
            }
        }

        if (egl_display_ == EGL_NO_DISPLAY || paused_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            prev = Clock::now();
            continue;
        }

        if (reload_requested_.exchange(false)) {
            if (callbacks_.on_ui_event) callbacks_.on_ui_event("reset", "{}");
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
        std::vector<std::pair<int32_t, bool>> keys_batch;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            snap = input_;
            input_.camera_drag_dx = 0.0f;
            input_.camera_drag_dy = 0.0f;
            input_.pinch_zoom_dz = 0.0f;
            keys_batch.swap(pending_keys_);
        }
        const uint32_t rss_kb = QueryRssKb();
        lua_.SetInputSnapshot(snap);
        lua_.SetTelemetry(current_fps, rss_kb);
        lua_.FlushNetResponses();
        for (const auto& k : keys_batch) {
            lua_.CallOnKey(k.first, k.second);
        }
        audio_.Update(dt);
        lua_.CallUpdate(dt);
        lua_.AdvanceInputFrame();

        // --- 4-Pass OpenGL ES 3.0 Pipeline ---
        if (renderer_.ShadowsEnabled()) {
            renderer_.BeginShadowPass();
            if (lua_.HasGlobalFunction("on_draw_shadow")) {
                lua_.CallDrawShadow();
            } else {
                renderer_.ReplayShadowCasters();
            }
            renderer_.EndShadowPass();
        }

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
