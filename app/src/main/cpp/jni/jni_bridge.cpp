#include "core/engine_core.h"
#include "core/log.h"

#include <android/native_window_jni.h>
#include <cstdint>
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
    if (!env || !s) return "";
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string out = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(s, chars);
    return out;
}

void ClearJniException(JNIEnv* env, const char* context) {
    if (env && env->ExceptionCheck()) {
        LOGE("JNI exception in %s", context ? context : "unknown");
        env->ExceptionClear();
    }
}

jstring SafeNewString(JNIEnv* env, const std::string& utf8) {
    if (!env) return nullptr;
    std::vector<jchar> utf16;
    utf16.reserve(utf8.size());
    size_t i = 0;
    const size_t n = utf8.size();
    while (i < n) {
        const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0xFFFD;
        if (b0 < 0x80) {
            cp = b0;
            i += 1;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < n) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            if ((b1 & 0xC0) == 0x80) {
                cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
                i += 2;
            } else {
                i += 1;
            }
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < n) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
                cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
                i += 3;
            } else {
                i += 1;
            }
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < n) {
            const uint8_t b1 = static_cast<uint8_t>(utf8[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(utf8[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(utf8[i + 3]);
            if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
                cp = ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
                i += 4;
            } else {
                i += 1;
            }
        } else {
            i += 1;
        }
        if (cp <= 0xFFFFu) {
            if (cp >= 0xD800u && cp <= 0xDFFFu) cp = 0xFFFDu;
            utf16.push_back(static_cast<jchar>(cp));
        } else if (cp <= 0x10FFFFu) {
            cp -= 0x10000u;
            utf16.push_back(static_cast<jchar>(0xD800u | (cp >> 10)));
            utf16.push_back(static_cast<jchar>(0xDC00u | (cp & 0x3FFu)));
        } else {
            utf16.push_back(static_cast<jchar>(0xFFFDu));
        }
    }
    const jchar empty_char = 0;
    return env->NewString(utf16.empty() ? &empty_char : utf16.data(), static_cast<jsize>(utf16.size()));
}

jmethodID LookupMethod(JNIEnv* env, jclass cls, const char* name, const char* sig) {
    if (!env || !cls) return nullptr;
    jmethodID mid = env->GetMethodID(cls, name, sig);
    if (!mid) {
        ClearJniException(env, name);
    }
    return mid;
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
    g_mid_on_lua_error          = LookupMethod(env, cls, "onNativeLuaError", "(Ljava/lang/String;)V");
    g_mid_on_vibrate            = LookupMethod(env, cls, "onNativeVibrate", "(I)V");
    g_mid_on_save_json          = LookupMethod(env, cls, "onNativeSaveJson", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z");
    g_mid_on_load_json          = LookupMethod(env, cls, "onNativeLoadJson", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    g_mid_on_http_request       = LookupMethod(env, cls, "onNativeHttpRequest", "(ILjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    g_mid_on_controls_layout    = LookupMethod(env, cls, "onNativeControlsLayout", "(Ljava/lang/String;)V");
    g_mid_on_overlay_config     = LookupMethod(env, cls, "onNativeOverlayConfig", "(Ljava/lang/String;)V");
    g_mid_on_engine_log         = LookupMethod(env, cls, "onNativeEngineLog", "(Ljava/lang/String;)V");
    g_mid_on_ui_event           = LookupMethod(env, cls, "onNativeUiEvent", "(Ljava/lang/String;Ljava/lang/String;)V");
    g_mid_on_delete_save        = LookupMethod(env, cls, "onNativeDeleteSave", "(Ljava/lang/String;Ljava/lang/String;)Z");
    g_mid_on_list_saves         = LookupMethod(env, cls, "onNativeListSaves", "(Ljava/lang/String;)[Ljava/lang/String;");
    g_mid_on_set_keep_screen_on = LookupMethod(env, cls, "onNativeSetKeepScreenOn", "(Z)V");
    if (cls) env->DeleteLocalRef(cls);

    myengine::HostCallbacks cb;
    cb.on_lua_error = [](const std::string& err) {
        ScopedJniEnv j;
        if (j.get() && g_bridge_global && g_mid_on_lua_error) {
            jstring s = SafeNewString(j.get(), err);
            if (s) {
                j.get()->CallVoidMethod(g_bridge_global, g_mid_on_lua_error, s);
                ClearJniException(j.get(), "onNativeLuaError");
                j.get()->DeleteLocalRef(s);
            }
        }
    };
    cb.on_vibrate = [](int32_t ms) {
        ScopedJniEnv j;
        if (j.get() && g_bridge_global && g_mid_on_vibrate) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_vibrate, static_cast<jint>(ms));
            ClearJniException(j.get(), "onNativeVibrate");
        }
    };
    cb.on_save_json = [](const std::string& rom_id, const std::string& key, const std::string& json) -> bool {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_save_json) return false;
        jstring jrom = SafeNewString(j.get(), rom_id);
        jstring jkey = SafeNewString(j.get(), key);
        jstring jval = SafeNewString(j.get(), json);
        jboolean ok = JNI_FALSE;
        if (jrom && jkey && jval) {
            ok = j.get()->CallBooleanMethod(g_bridge_global, g_mid_on_save_json, jrom, jkey, jval);
            ClearJniException(j.get(), "onNativeSaveJson");
        }
        if (jrom) j.get()->DeleteLocalRef(jrom);
        if (jkey) j.get()->DeleteLocalRef(jkey);
        if (jval) j.get()->DeleteLocalRef(jval);
        return ok == JNI_TRUE;
    };
    cb.on_load_json = [](const std::string& rom_id, const std::string& key) -> std::string {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_load_json) return "";
        jstring jrom = SafeNewString(j.get(), rom_id);
        jstring jkey = SafeNewString(j.get(), key);
        std::string out;
        if (jrom && jkey) {
            auto res = static_cast<jstring>(j.get()->CallObjectMethod(g_bridge_global, g_mid_on_load_json, jrom, jkey));
            ClearJniException(j.get(), "onNativeLoadJson");
            if (res) {
                out = FromJString(j.get(), res);
                j.get()->DeleteLocalRef(res);
            }
        }
        if (jrom) j.get()->DeleteLocalRef(jrom);
        if (jkey) j.get()->DeleteLocalRef(jkey);
        return out;
    };
    cb.on_delete_save = [](const std::string& rom_id, const std::string& key) -> bool {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_delete_save) return false;
        jstring jrom = SafeNewString(j.get(), rom_id);
        jstring jkey = SafeNewString(j.get(), key);
        jboolean ok = JNI_FALSE;
        if (jrom && jkey) {
            ok = j.get()->CallBooleanMethod(g_bridge_global, g_mid_on_delete_save, jrom, jkey);
            ClearJniException(j.get(), "onNativeDeleteSave");
        }
        if (jrom) j.get()->DeleteLocalRef(jrom);
        if (jkey) j.get()->DeleteLocalRef(jkey);
        return ok == JNI_TRUE;
    };
    cb.on_list_saves = [](const std::string& rom_id) -> std::vector<std::string> {
        std::vector<std::string> out;
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_list_saves) return out;
        jstring jrom = SafeNewString(j.get(), rom_id);
        if (!jrom) return out;
        auto arr = static_cast<jobjectArray>(j.get()->CallObjectMethod(g_bridge_global, g_mid_on_list_saves, jrom));
        ClearJniException(j.get(), "onNativeListSaves");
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
            ClearJniException(j.get(), "onNativeSetKeepScreenOn");
        }
    };
    cb.on_http_request = [](const myengine::NetRequestPayload& req) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_http_request) return;
        jstring jm = SafeNewString(j.get(), req.method);
        jstring ju = SafeNewString(j.get(), req.url);
        jstring jb = SafeNewString(j.get(), req.body);
        if (jm && ju && jb) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_http_request, static_cast<jint>(req.request_id), jm, ju, jb);
            ClearJniException(j.get(), "onNativeHttpRequest");
        }
        if (jm) j.get()->DeleteLocalRef(jm);
        if (ju) j.get()->DeleteLocalRef(ju);
        if (jb) j.get()->DeleteLocalRef(jb);
    };
    cb.on_controls_layout = [](const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_controls_layout) return;
        jstring s = SafeNewString(j.get(), json);
        if (s) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_controls_layout, s);
            ClearJniException(j.get(), "onNativeControlsLayout");
            j.get()->DeleteLocalRef(s);
        }
    };
    cb.on_overlay_config = [](const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_overlay_config) return;
        jstring s = SafeNewString(j.get(), json);
        if (s) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_overlay_config, s);
            ClearJniException(j.get(), "onNativeOverlayConfig");
            j.get()->DeleteLocalRef(s);
        }
    };
    cb.on_log = [](const std::string& line) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_engine_log) return;
        jstring s = SafeNewString(j.get(), line);
        if (s) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_engine_log, s);
            ClearJniException(j.get(), "onNativeEngineLog");
            j.get()->DeleteLocalRef(s);
        }
    };
    cb.on_ui_event = [](const std::string& type, const std::string& json) {
        ScopedJniEnv j;
        if (!j.get() || !g_bridge_global || !g_mid_on_ui_event) return;
        jstring jt = SafeNewString(j.get(), type);
        jstring jj = SafeNewString(j.get(), json);
        if (jt && jj) {
            j.get()->CallVoidMethod(g_bridge_global, g_mid_on_ui_event, jt, jj);
            ClearJniException(j.get(), "onNativeUiEvent");
        }
        if (jt) j.get()->DeleteLocalRef(jt);
        if (jj) j.get()->DeleteLocalRef(jj);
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
