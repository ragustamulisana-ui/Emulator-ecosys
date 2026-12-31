#include "core/engine_core.h"
#include "core/log.h"

#include <android/native_window_jni.h>
#include <jni.h>
#include <memory>
#include <string>
#include <vector>

namespace {

JavaVM* g_jvm = nullptr;
jobject g_bridge_global = nullptr;
std::unique_ptr<myengine::EngineCore> g_engine;

jmethodID g_mid_on_lua_error = nullptr;
jmethodID g_mid_on_vibrate = nullptr;
jmethodID g_mid_on_save_json = nullptr;
jmethodID g_mid_on_load_json = nullptr;
jmethodID g_mid_on_http_request = nullptr;
jmethodID g_mid_on_controls_layout = nullptr;
jmethodID g_mid_on_overlay_config = nullptr;
jmethodID g_mid_on_engine_log = nullptr;
jmethodID g_mid_on_ui_event = nullptr;
jmethodID g_mid_on_delete_save = nullptr;
jmethodID g_mid_on_list_saves = nullptr;
jmethodID g_mid_on_set_keep_screen_on = nullptr;

class ScopedJniEnv {
public:
    ScopedJniEnv() {
        if (!g_jvm) return;
        const jint status = g_jvm->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6);
        if (status == JNI_EDETACHED) {
            if (g_jvm->AttachCurrentThread(&env_, nullptr) == JNI_OK) {
                attached_ = true;
            }
        }
    }
    ~ScopedJniEnv() {
        if (attached_ && g_jvm) g_jvm->DetachCurrentThread();
    }
    JNIEnv* get() const { return env_; }

private:
    JNIEnv* env_ = nullptr;
    bool attached_ = false;
};

std::string FromJString(JNIEnv* env, jstring s) {
    if (!s) return "";
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string out = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(s, chars);
    return out;
}

}  // namespace

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_jvm = vm;
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_vendor_myapp_EngineBridge_nativeStart(
    JNIEnv* env, jobject thiz, jstring rom_path, jboolean is_dev_mode
) {
    if (g_bridge_global) {
        env->DeleteGlobalRef(g_bridge_global);
        g_bridge_global = nullptr;
    }
    g_bridge_global = env->NewGlobalRef(thiz);
    jclass cls = env->GetObjectClass(thiz);
    g_mid_on_lua_error      = env->GetMethodID(cls, "onNativeLuaError", "(Ljava/lang/String;)V");
    g_mid_on_vibrate        = env->GetMethodID(cls, "onNativeVibrate", "(I)V");
    g_mid_on_save_json      = env->GetMethodID(cls, "onNativeSaveJson", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z");
    g_mid_on_load_json      = env->GetMethodID(cls, "onNativeLoadJson", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    g_mid_on_http_request   = env->GetMethodID(cls, "onNativeHttpRequest", "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    g_mid_on_controls_layout = env->GetMethodID(cls, "onNativeControlsLayout", "(Ljava/lang/String;)V");
    g_mid_on_overlay_config  = env->GetMethodID(cls, "onNativeOverlayConfig", "(Ljava/lang/String;)V");
    g_mid_on_engine_log      = env->GetMethodID(cls, "onNativeEngineLog", "(Ljava/lang/String;)V");
    g_mid_on_ui_event        = env->GetMethodID(cls, "onNativeUiEvent", "(Ljava/lang/String;Ljava/lang/String;)V");
    g_mid_on_delete_save     = env->GetMethodID(cls, "onNativeDeleteSave", "(Ljava/lang/String;Ljava/lang/String;)Z");
    g_mid_on_list_saves      = env->GetMethodID(cls, "onNativeListSaves", "(Ljava/lang/String;)[Ljava/lang/String;");
    g_mid_on_set_keep_screen_on = env->GetMethodID(cls, "onNativeSetKeepScreenOn", "(Z)V");

    myengine::HostCallbacks cb;
    cb.on_lua_error = [](const std::string& err) {
        ScopedJniEnv j;
        if (j.get() && g_bridge_global && g_mid_on_lua_error) {
            jstring s = j.get()->NewStringUTF(err.c_str());
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_lua_error, s);
            j.get()->DeleteLocalRef(s);
        }
    };
    cb.on_vibrate = [](int32_t ms) {
        ScopedJniEnv j;
        if (j.get() && g_bridge_global && g_mid_on_vibrate) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_vibrate, static_cast<jint>(ms));
        }
    };
    cb.on_save_json = [](const std::string& rom_id, const std::string& key, const std::string& json) -> bool {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_save_json) return false;
        jstring jrom = j.get()->NewStringUTF(rom_id.c_str());
        jstring jkey = j.get()->NewStringUTF(key.c_str());
        jstring jval = j.get()->NewStringUTF(json.c_str());
        jboolean ok = j.get()->CallBooleanMethod(g_bridge_global, g_mid_on_save_json, jrom, jkey, jval);
        j.get()->DeleteLocalRef(jrom);
        j.get()->DeleteLocalRef(jkey);
        j.get()->DeleteLocalRef(jval);
        return ok == JNI_TRUE;
    };
    cb.on_load_json = [](const std::string& rom_id, const std::string& key) -> std::string {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_load_json) return "";
        jstring jrom = j.get()->NewStringUTF(rom_id.c_str());
        jstring jkey = j.get()->NewStringUTF(key.c_str());
        auto res = static_cast<jstring>(j.get()->CallObjectMethod(g_bridge_global, g_mid_on_load_json, jrom, jkey));
        std::string out = FromJString(j.get(), res);
        if (res) j.get()->DeleteLocalRef(res);
        j.get()->DeleteLocalRef(jrom);
        j.get()->DeleteLocalRef(jkey);
        return out;
    };
    cb.on_delete_save = [](const std::string& rom_id, const std::string& key) -> bool {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_delete_save) return false;
        jstring jrom = j.get()->NewStringUTF(rom_id.c_str());
        jstring jkey = j.get()->NewStringUTF(key.c_str());
        jboolean ok = j.get()->CallBooleanMethod(g_bridge_global, g_mid_on_delete_save, jrom, jkey);
        j.get()->DeleteLocalRef(jrom);
        j.get()->DeleteLocalRef(jkey);
        return ok == JNI_TRUE;
    };
    cb.on_list_saves = [](const std::string& rom_id) -> std::vector<std::string> {
        std::vector<std::string> out;
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_list_saves) return out;
        jstring jrom = j.get()->NewStringUTF(rom_id.c_str());
        auto arr = static_cast<jobjectArray>(j.get()->CallObjectMethod(g_bridge_global, g_mid_on_list_saves, jrom));
        j.get()->DeleteLocalRef(jrom);
        if (arr) {
            const jsize len = j.get()->GetArrayLength(arr);
            out.reserve(static_cast<size_t>(len));
            for (jsize i = 0; i < len; ++i) {
                auto elem = static_cast<jstring>(j.get()->GetObjectArrayElement(arr, i));
                if (elem) {
                    out.push_back(FromJString(j.get(), elem));
                    j.get()->DeleteLocalRef(elem);
                }
            }
            j.get()->DeleteLocalRef(arr);
        }
        return out;
    };
    cb.on_set_keep_screen_on = [](bool keep_on) {
        ScopedJniEnv j;
        if (j.get() && g_bridge_global && g_mid_on_set_keep_screen_on) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_set_keep_screen_on, keep_on ? JNI_TRUE : JNI_FALSE);
        }
    };
    cb.on_http_request = [](const myengine::NetRequestPayload& req) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_http_request) return;
        jstring jm = j.get()->NewStringUTF(req.method.c_str());
        jstring ju = j.get()->NewStringUTF(req.url.c_str());
        jstring jb = j.get()->NewStringUTF(req.body.c_str());
        j.get()->CallVoidMethod(g_bridge_global, g_mid_on_http_request, static_cast<jint>(req.request_id), jm, ju, jb);
        j.get()->DeleteLocalRef(jm);
        j.get()->DeleteLocalRef(ju);
        j.get()->DeleteLocalRef(jb);
    };
    cb.on_controls_layout = [](const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_controls_layout) return;
        jstring s = j.get()->NewStringUTF(json.c_str());
        j.get()->CallVoidMethod(g_bridge_global, g_mid_on_controls_layout, s);
        j.get()->DeleteLocalRef(s);
    };
    cb.on_overlay_config = [](const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_overlay_config) return;
        jstring s = j.get()->NewStringUTF(json.c_str());
        j.get()->CallVoidMethod(g_bridge_global, g_mid_on_overlay_config, s);
        j.get()->DeleteLocalRef(s);
    };
    cb.on_log = [](const std::string& line) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_engine_log) return;
        jstring s = j.get()->NewStringUTF(line.c_str());
        j.get()->CallVoidMethod(g_bridge_global, g_mid_on_engine_log, s);
        j.get()->DeleteLocalRef(s);
    };
    cb.on_ui_event = [](const std::string& type, const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_ui_event) return;
        jstring jt = j.get()->NewStringUTF(type.c_str());
        jstring jj = j.get()->NewStringUTF(json.c_str());
        j.get()->CallVoidMethod(g_bridge_global, g_mid_on_ui_event, jt, jj);
        j.get()->DeleteLocalRef(jt);
        j.get()->DeleteLocalRef(jj);
    };

    g_engine = std::make_unique<myengine::EngineCore>();
    return g_engine->Start(FromJString(env, rom_path), is_dev_mode == JNI_TRUE, cb) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeStop(JNIEnv* env, jobject) {
    if (g_engine) {
        g_engine->Stop();
        g_engine.reset();
    }
    if (g_bridge_global) {
        env->DeleteGlobalRef(g_bridge_global);
        g_bridge_global = nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeSetSurface(JNIEnv* env, jobject, jobject surface, jint width, jint height) {
    if (!g_engine || !surface) return;
    ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
    g_engine->SetSurface(window, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    if (window) ANativeWindow_release(window);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeResizeSurface(JNIEnv*, jobject, jint width, jint height) {
    if (g_engine) g_engine->OnResize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeDestroySurface(JNIEnv*, jobject) {
    if (g_engine) g_engine->DestroySurface();
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeSetPaused(JNIEnv*, jobject, jboolean paused) {
    if (g_engine) g_engine->SetPaused(paused == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeReloadScript(JNIEnv*, jobject) {
    if (g_engine) g_engine->RequestReload();
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeOnTouch(JNIEnv*, jobject, jint pointer_id, jint action, jfloat x, jfloat y) {
    if (g_engine) g_engine->OnTouch(pointer_id, action, x, y);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeOnKey(JNIEnv*, jobject, jint key_code, jboolean down) {
    if (g_engine) g_engine->OnKey(static_cast<int32_t>(key_code), down == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeSetButtonState(JNIEnv*, jobject, jint mask, jboolean pressed) {
    if (g_engine) g_engine->SetButtonState(static_cast<uint32_t>(mask), pressed == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeSetAxis(JNIEnv*, jobject, jfloat lx, jfloat ly, jfloat rx, jfloat ry) {
    if (g_engine) g_engine->SetAxis(lx, ly, rx, ry);
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeDeliverNetResponse(
    JNIEnv* env, jobject, jint request_id, jint status_code, jstring body, jstring error
) {
    if (!g_engine) return;
    g_engine->DeliverNetResponse(request_id, status_code, FromJString(env, body), FromJString(env, error));
}

extern "C" JNIEXPORT void JNICALL
Java_com_vendor_myapp_EngineBridge_nativeSendUiEvent(
    JNIEnv* env, jobject, jstring id, jstring event, jstring value
) {
    if (!g_engine) return;
    g_engine->SendUiEvent(FromJString(env, id), FromJString(env, event), FromJString(env, value));
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_com_vendor_myapp_EngineBridge_nativeGetTelemetry(JNIEnv* env, jobject) {
    jfloatArray arr = env->NewFloatArray(12);
    jfloat vals[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    if (g_engine) {
        const auto t = g_engine->GetTelemetry();
        vals[0]  = t.fps;
        vals[1]  = static_cast<float>(t.memory_kb);
        vals[2]  = static_cast<float>(t.draw_calls);
        vals[3]  = static_cast<float>(t.instances);
        vals[4]  = static_cast<float>(t.main_w);
        vals[5]  = static_cast<float>(t.main_h);
        vals[6]  = static_cast<float>(t.tex_vram_kb);
        vals[7]  = static_cast<float>(t.mesh_vram_kb);
        vals[8]  = static_cast<float>(t.fbo_vram_kb);
        vals[9]  = static_cast<float>(t.lua_heap_kb);
        vals[10] = static_cast<float>(t.triangles);
        vals[11] = static_cast<float>(t.shadow_triangles);
    }
    env->SetFloatArrayRegion(arr, 0, 12, vals);
    return arr;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_vendor_myapp_EngineBridge_nativeReadAsset(JNIEnv* env, jobject, jstring rel_path) {
    if (!g_engine || !rel_path) return nullptr;
    std::vector<uint8_t> bytes;
    if (!g_engine->ReadAssetBytes(FromJString(env, rel_path), bytes) || bytes.empty()) {
        return nullptr;
    }
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(bytes.size()));
    if (!arr) return nullptr;
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(bytes.size()),
                            reinterpret_cast<const jbyte*>(bytes.data()));
    return arr;
}
