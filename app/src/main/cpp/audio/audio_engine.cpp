#include "audio/audio_engine.h"
#include "core/log.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#if __has_include("miniaudio.h")
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#define MYENGINE_HAS_MINIAUDIO 1
#else
#define MYENGINE_HAS_MINIAUDIO 0
#endif

namespace myengine {

#if MYENGINE_HAS_MINIAUDIO

// Custom miniaudio read-only slice handle that streams directly from a MYROM1 fd+offset via pread().
struct RomStreamFile {
    int      fd = -1;
    uint64_t base_offset = 0;
    uint64_t length = 0;
    uint64_t cursor = 0;
};

static ma_result RomStreamOnRead(ma_decoder* dec, void* buf, size_t bytes_to_read, size_t* bytes_read) {
    auto* f = static_cast<RomStreamFile*>(dec->pUserData);
    if (!f || f->fd < 0 || f->cursor >= f->length) {
        if (bytes_read) *bytes_read = 0;
        return MA_AT_END;
    }
    const uint64_t remain = f->length - f->cursor;
    const size_t want = static_cast<size_t>(std::min<uint64_t>(remain, bytes_to_read));
    const ssize_t got = ::pread(f->fd, buf, want, static_cast<off_t>(f->base_offset + f->cursor));
    if (got <= 0) {
        if (bytes_read) *bytes_read = 0;
        return got == 0 ? MA_AT_END : MA_IO_ERROR;
    }
    f->cursor += static_cast<uint64_t>(got);
    if (bytes_read) *bytes_read = static_cast<size_t>(got);
    return MA_SUCCESS;
}

static ma_result RomStreamOnSeek(ma_decoder* dec, ma_int64 offset, ma_seek_origin origin) {
    auto* f = static_cast<RomStreamFile*>(dec->pUserData);
    if (!f) return MA_ERROR;
    int64_t target = static_cast<int64_t>(f->cursor);
    if (origin == ma_seek_origin_start) target = offset;
    else if (origin == ma_seek_origin_current) target += offset;
    else if (origin == ma_seek_origin_end) target = static_cast<int64_t>(f->length) + offset;

    if (target < 0 || static_cast<uint64_t>(target) > f->length) return MA_BAD_SEEK;
    f->cursor = static_cast<uint64_t>(target);
    return MA_SUCCESS;
}

struct CachedSfx {
    std::vector<uint8_t> encoded;
};

struct ActiveVoice {
    uint32_t voice_id = 0;
    ma_decoder decoder{};
    ma_sound sound{};
    bool active = false;
    float base_vol = 1.0f;
};

struct StreamSlot {
    RomStreamFile slice{};
    ma_decoder decoder{};
    ma_sound sound{};
    bool active = false;
    float volume = 0.8f;
};

struct StreamChannel {
    StreamSlot slots[2]{};
    int active_slot = 0;
    bool paused = false;
    bool fade_active = false;
    float fade_duration = 0.0f;
    float fade_elapsed = 0.0f;
    float fade_from_vol = 0.8f;
    float fade_target_vol = 0.8f;
    float master_vol = 1.0f;

    static void UninitSlot(StreamSlot& s) {
        if (s.active) {
            ma_sound_uninit(&s.sound);
            ma_decoder_uninit(&s.decoder);
            s.active = false;
        }
        s.slice = RomStreamFile{};
    }

    void Stop() {
        UninitSlot(slots[0]);
        UninitSlot(slots[1]);
        fade_active = false;
        paused = false;
    }

    bool StartSlot(ma_engine* engine, StreamSlot& s, const AssetSpan& span, bool loop, float initial_vol) {
        UninitSlot(s);
        ma_decoder_config dcfg = ma_decoder_config_init(ma_format_f32, 2, 48000);
        if (span.is_dev_file) {
            if (ma_decoder_init_file(span.abs_path.c_str(), &dcfg, &s.decoder) != MA_SUCCESS) {
                return false;
            }
        } else if (span.compression == CompressionType::None) {
            s.slice = RomStreamFile{span.fd, span.offset, span.length, 0};
            if (ma_decoder_init(RomStreamOnRead, RomStreamOnSeek, &s.slice, &dcfg, &s.decoder) != MA_SUCCESS) {
                s.slice = RomStreamFile{};
                return false;
            }
        } else {
            return false;
        }

        if (ma_sound_init_from_data_source(engine, &s.decoder, MA_SOUND_FLAG_STREAM, nullptr, &s.sound) != MA_SUCCESS) {
            ma_decoder_uninit(&s.decoder);
            s.slice = RomStreamFile{};
            return false;
        }
        ma_sound_set_spatialization_enabled(&s.sound, MA_FALSE);
        ma_sound_set_looping(&s.sound, loop ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&s.sound, std::clamp(initial_vol * master_vol, 0.0f, 1.0f));
        ma_sound_start(&s.sound);
        s.active = true;
        return true;
    }

    void Update(float dt) {
        if (!fade_active || paused) return;
        const int cur = active_slot;
        const int old = 1 - cur;
        fade_elapsed += dt;
        const float t = (fade_duration > 0.001f)
            ? std::clamp(fade_elapsed / fade_duration, 0.0f, 1.0f)
            : 1.0f;
        if (slots[old].active) {
            ma_sound_set_volume(&slots[old].sound, std::clamp(fade_from_vol * (1.0f - t) * master_vol, 0.0f, 1.0f));
        }
        if (slots[cur].active) {
            ma_sound_set_volume(&slots[cur].sound, std::clamp(fade_target_vol * t * master_vol, 0.0f, 1.0f));
        }
        if (t >= 1.0f) {
            UninitSlot(slots[old]);
            fade_active = false;
        }
    }

    void ApplyMasterVolume() {
        if (slots[active_slot].active && !fade_active) {
            ma_sound_set_volume(&slots[active_slot].sound, std::clamp(slots[active_slot].volume * master_vol, 0.0f, 1.0f));
        }
    }
};

struct AudioEngine::Impl {
    static constexpr size_t kMaxVoices = 16;

    const MyRomVfs* vfs = nullptr;
    ma_engine engine{};
    bool engine_ready = false;

    StreamChannel bgm{};
    StreamChannel ambience{};

    float sfx_channel_vol = 1.0f;
    float voice_channel_vol = 1.0f;

    uint32_t next_sfx_id = 1;
    uint32_t next_voice_id = 1;
    std::unordered_map<uint32_t, std::unique_ptr<CachedSfx>> sfx_cache;
    std::vector<std::unique_ptr<ActiveVoice>> voices;

    void CleanupFinishedVoices() {
        auto it = voices.begin();
        while (it != voices.end()) {
            ActiveVoice* v = it->get();
            if (!v->active || ma_sound_at_end(&v->sound) == MA_TRUE || ma_sound_is_playing(&v->sound) == MA_FALSE) {
                if (v->active) {
                    ma_sound_uninit(&v->sound);
                    ma_decoder_uninit(&v->decoder);
                    v->active = false;
                }
                it = voices.erase(it);
            } else {
                ++it;
            }
        }
    }

    void ClearAllVoices() {
        for (auto& v : voices) {
            if (v && v->active) {
                ma_sound_uninit(&v->sound);
                ma_decoder_uninit(&v->decoder);
                v->active = false;
            }
        }
        voices.clear();
    }

    uint32_t SpawnVoice(uint32_t sfx_id, float volume, bool spatial,
                        float x, float y, float z, float min_dist, float max_dist) {
        if (!engine_ready) return 0;
        auto it = sfx_cache.find(sfx_id);
        if (it == sfx_cache.end() || it->second->encoded.empty()) return 0;

        CleanupFinishedVoices();
        if (voices.size() >= kMaxVoices && !voices.empty()) {
            if (voices.front()->active) {
                ma_sound_uninit(&voices.front()->sound);
                ma_decoder_uninit(&voices.front()->decoder);
                voices.front()->active = false;
            }
            voices.erase(voices.begin());
        }

        auto v = std::make_unique<ActiveVoice>();
        ma_decoder_config dcfg = ma_decoder_config_init(ma_format_f32, spatial ? 1 : 2, 48000);
        if (ma_decoder_init_memory(it->second->encoded.data(), it->second->encoded.size(), &dcfg, &v->decoder) != MA_SUCCESS) {
            return 0;
        }
        const ma_uint32 flags = MA_SOUND_FLAG_DECODE | (spatial ? 0u : MA_SOUND_FLAG_NO_SPATIALIZATION);
        if (ma_sound_init_from_data_source(&engine, &v->decoder, flags, nullptr, &v->sound) != MA_SUCCESS) {
            ma_decoder_uninit(&v->decoder);
            return 0;
        }
        if (spatial) {
            ma_sound_set_spatialization_enabled(&v->sound, MA_TRUE);
            ma_sound_set_attenuation_model(&v->sound, ma_attenuation_model_inverse);
            ma_sound_set_min_distance(&v->sound, std::max(0.1f, min_dist));
            ma_sound_set_max_distance(&v->sound, std::max(min_dist + 0.5f, max_dist));
            ma_sound_set_position(&v->sound, x, y, z);
        } else {
            ma_sound_set_spatialization_enabled(&v->sound, MA_FALSE);
        }

        v->base_vol = std::clamp(volume, 0.0f, 1.0f);
        ma_sound_set_volume(&v->sound, std::clamp(v->base_vol * sfx_channel_vol, 0.0f, 1.0f));
        ma_sound_start(&v->sound);
        v->active = true;
        v->voice_id = next_voice_id++;
        const uint32_t out_id = v->voice_id;
        voices.push_back(std::move(v));
        return out_id;
    }
};

#else

struct AudioEngine::Impl {
    const MyRomVfs* vfs = nullptr;
    uint32_t next_sfx_id = 1;
    float bgm_vol = 1.0f;
    float sfx_vol = 1.0f;
    float ambience_vol = 1.0f;
    float voice_vol = 1.0f;
};

#endif

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}
AudioEngine::~AudioEngine() { Shutdown(); }

bool AudioEngine::Init(const MyRomVfs* vfs) {
    Shutdown();
    impl_->vfs = vfs;
#if MYENGINE_HAS_MINIAUDIO
    ma_engine_config cfg = ma_engine_config_init();
    cfg.channels = 2;
    cfg.sampleRate = 48000;
    cfg.listenerCount = 1;
    if (ma_engine_init(&cfg, &impl_->engine) != MA_SUCCESS) {
        LOGE("miniaudio engine init failed");
        return false;
    }
    ma_engine_listener_set_world_up(&impl_->engine, 0, 0.0f, 1.0f, 0.0f);
    impl_->engine_ready = true;
    LOGI("AudioEngine initialized (miniaudio 48kHz stereo, 3D spatial + ambience + offset streaming)");
    return true;
#else
    LOGW("miniaudio.h not installed; audio subsystem running in stub mode");
    return true;
#endif
}

void AudioEngine::Shutdown() {
    StopAll();
#if MYENGINE_HAS_MINIAUDIO
    impl_->sfx_cache.clear();
    if (impl_->engine_ready) {
        ma_engine_uninit(&impl_->engine);
        impl_->engine_ready = false;
    }
#endif
    impl_->vfs = nullptr;
}

void AudioEngine::SetPaused(bool paused) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready) return;
    if (paused) ma_engine_stop(&impl_->engine);
    else ma_engine_start(&impl_->engine);
#else
    (void)paused;
#endif
}

void AudioEngine::Update(float dt) {
#if MYENGINE_HAS_MINIAUDIO
    impl_->bgm.Update(dt);
    impl_->ambience.Update(dt);
    impl_->CleanupFinishedVoices();
#else
    (void)dt;
#endif
}

bool AudioEngine::PlayBgm(const std::string& rel_path, bool loop, float volume) {
    StopBgm();
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready || !impl_->vfs) return false;
    AssetSpan span;
    if (!impl_->vfs->GetAssetSpan(rel_path, span)) {
        LOGW("BGM asset not found: %s", rel_path.c_str());
        return false;
    }
    if (!span.is_dev_file && span.compression != CompressionType::None) {
        LOGW("Compressed BGM streams are not recommended for RAM budget; store BGM uncompressed in MYROM1: %s", rel_path.c_str());
        return false;
    }
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    if (!impl_->bgm.StartSlot(&impl_->engine, impl_->bgm.slots[impl_->bgm.active_slot], span, loop, clamped)) {
        return false;
    }
    impl_->bgm.slots[impl_->bgm.active_slot].volume = clamped;
    impl_->bgm.paused = false;
    return true;
#else
    (void)rel_path; (void)loop; (void)volume;
    return false;
#endif
}

bool AudioEngine::CrossfadeBgm(const std::string& rel_path, float duration_sec, bool loop, float volume) {
#if MYENGINE_HAS_MINIAUDIO
    const int cur = impl_->bgm.active_slot;
    if (duration_sec <= 0.05f || !impl_->bgm.slots[cur].active) {
        return PlayBgm(rel_path, loop, volume);
    }
    if (!impl_->engine_ready || !impl_->vfs) return false;
    AssetSpan span;
    if (!impl_->vfs->GetAssetSpan(rel_path, span)) {
        LOGW("Crossfade BGM asset not found: %s", rel_path.c_str());
        return false;
    }
    if (!span.is_dev_file && span.compression != CompressionType::None) {
        LOGW("Compressed BGM streams cannot crossfade; store BGM uncompressed: %s", rel_path.c_str());
        return false;
    }

    const int next_slot = 1 - cur;
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    if (!impl_->bgm.StartSlot(&impl_->engine, impl_->bgm.slots[next_slot], span, loop, 0.0f)) {
        return false;
    }
    impl_->bgm.slots[next_slot].volume = clamped;
    impl_->bgm.fade_from_vol = impl_->bgm.slots[cur].volume;
    impl_->bgm.fade_target_vol = clamped;
    impl_->bgm.fade_duration = duration_sec;
    impl_->bgm.fade_elapsed = 0.0f;
    impl_->bgm.fade_active = true;
    impl_->bgm.active_slot = next_slot;
    impl_->bgm.paused = false;
    return true;
#else
    (void)rel_path; (void)duration_sec; (void)loop; (void)volume;
    return false;
#endif
}

void AudioEngine::StopBgm() {
#if MYENGINE_HAS_MINIAUDIO
    impl_->bgm.Stop();
#endif
}

void AudioEngine::PauseBgm(bool paused) {
#if MYENGINE_HAS_MINIAUDIO
    StreamSlot& cur = impl_->bgm.slots[impl_->bgm.active_slot];
    StreamSlot& old = impl_->bgm.slots[1 - impl_->bgm.active_slot];
    if (!cur.active) return;
    if (paused && !impl_->bgm.paused) {
        ma_sound_stop(&cur.sound);
        if (impl_->bgm.fade_active && old.active) ma_sound_stop(&old.sound);
        impl_->bgm.paused = true;
    } else if (!paused && impl_->bgm.paused) {
        ma_sound_start(&cur.sound);
        if (impl_->bgm.fade_active && old.active) ma_sound_start(&old.sound);
        impl_->bgm.paused = false;
    }
#else
    (void)paused;
#endif
}

void AudioEngine::SetBgmVolume(float volume) {
#if MYENGINE_HAS_MINIAUDIO
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    StreamSlot& cur = impl_->bgm.slots[impl_->bgm.active_slot];
    cur.volume = clamped;
    if (impl_->bgm.fade_active) {
        impl_->bgm.fade_target_vol = clamped;
    } else if (cur.active) {
        ma_sound_set_volume(&cur.sound, std::clamp(clamped * impl_->bgm.master_vol, 0.0f, 1.0f));
    }
#else
    (void)volume;
#endif
}

bool AudioEngine::PlayAmbience(const std::string& rel_path, bool loop, float volume) {
    StopAmbience();
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready || !impl_->vfs) return false;
    AssetSpan span;
    if (!impl_->vfs->GetAssetSpan(rel_path, span)) {
        LOGW("Ambience asset not found: %s", rel_path.c_str());
        return false;
    }
    if (!span.is_dev_file && span.compression != CompressionType::None) {
        LOGW("Store Ambience uncompressed in MYROM1 for streaming: %s", rel_path.c_str());
        return false;
    }
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    if (!impl_->ambience.StartSlot(&impl_->engine, impl_->ambience.slots[impl_->ambience.active_slot], span, loop, clamped)) {
        return false;
    }
    impl_->ambience.slots[impl_->ambience.active_slot].volume = clamped;
    impl_->ambience.paused = false;
    return true;
#else
    (void)rel_path; (void)loop; (void)volume;
    return false;
#endif
}

bool AudioEngine::CrossfadeAmbience(const std::string& rel_path, float duration_sec, bool loop, float volume) {
#if MYENGINE_HAS_MINIAUDIO
    const int cur = impl_->ambience.active_slot;
    if (duration_sec <= 0.05f || !impl_->ambience.slots[cur].active) {
        return PlayAmbience(rel_path, loop, volume);
    }
    if (!impl_->engine_ready || !impl_->vfs) return false;
    AssetSpan span;
    if (!impl_->vfs->GetAssetSpan(rel_path, span)) return false;
    if (!span.is_dev_file && span.compression != CompressionType::None) return false;

    const int next_slot = 1 - cur;
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    if (!impl_->ambience.StartSlot(&impl_->engine, impl_->ambience.slots[next_slot], span, loop, 0.0f)) {
        return false;
    }
    impl_->ambience.slots[next_slot].volume = clamped;
    impl_->ambience.fade_from_vol = impl_->ambience.slots[cur].volume;
    impl_->ambience.fade_target_vol = clamped;
    impl_->ambience.fade_duration = duration_sec;
    impl_->ambience.fade_elapsed = 0.0f;
    impl_->ambience.fade_active = true;
    impl_->ambience.active_slot = next_slot;
    impl_->ambience.paused = false;
    return true;
#else
    (void)rel_path; (void)duration_sec; (void)loop; (void)volume;
    return false;
#endif
}

void AudioEngine::StopAmbience() {
#if MYENGINE_HAS_MINIAUDIO
    impl_->ambience.Stop();
#endif
}

void AudioEngine::SetChannelVolume(const std::string& channel, float volume) {
    std::string key = channel;
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
#if MYENGINE_HAS_MINIAUDIO
    if (key == "bgm") {
        impl_->bgm.master_vol = clamped;
        impl_->bgm.ApplyMasterVolume();
    } else if (key == "ambience") {
        impl_->ambience.master_vol = clamped;
        impl_->ambience.ApplyMasterVolume();
    } else if (key == "sfx") {
        impl_->sfx_channel_vol = clamped;
        for (auto& v : impl_->voices) {
            if (v && v->active) {
                ma_sound_set_volume(&v->sound, std::clamp(v->base_vol * clamped, 0.0f, 1.0f));
            }
        }
    } else if (key == "voice") {
        impl_->voice_channel_vol = clamped;
    }
#else
    if (key == "bgm") impl_->bgm_vol = clamped;
    else if (key == "ambience") impl_->ambience_vol = clamped;
    else if (key == "sfx") impl_->sfx_vol = clamped;
    else if (key == "voice") impl_->voice_vol = clamped;
#endif
}

float AudioEngine::GetChannelVolume(const std::string& channel) const {
    std::string key = channel;
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#if MYENGINE_HAS_MINIAUDIO
    if (key == "bgm") return impl_->bgm.master_vol;
    if (key == "ambience") return impl_->ambience.master_vol;
    if (key == "sfx") return impl_->sfx_channel_vol;
    if (key == "voice") return impl_->voice_channel_vol;
    return 1.0f;
#else
    if (key == "bgm") return impl_->bgm_vol;
    if (key == "ambience") return impl_->ambience_vol;
    if (key == "sfx") return impl_->sfx_vol;
    if (key == "voice") return impl_->voice_vol;
    return 1.0f;
#endif
}

void AudioEngine::SetListener(float cx, float cy, float cz,
                              float fx, float fy, float fz,
                              float ux, float uy, float uz) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready) return;
    ma_engine_listener_set_position(&impl_->engine, 0, cx, cy, cz);
    ma_engine_listener_set_direction(&impl_->engine, 0, fx, fy, fz);
    ma_engine_listener_set_world_up(&impl_->engine, 0, ux, uy, uz);
#else
    (void)cx; (void)cy; (void)cz; (void)fx; (void)fy; (void)fz; (void)ux; (void)uy; (void)uz;
#endif
}

uint32_t AudioEngine::LoadSfx(const std::string& rel_path) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready || !impl_->vfs) return 0;
    auto sfx = std::make_unique<CachedSfx>();
    if (!impl_->vfs->ReadAsset(rel_path, sfx->encoded) || sfx->encoded.empty()) return 0;
    const uint32_t id = impl_->next_sfx_id++;
    impl_->sfx_cache[id] = std::move(sfx);
    return id;
#else
    (void)rel_path;
    return 0;
#endif
}

uint32_t AudioEngine::PlaySfx(uint32_t sfx_id, float volume) {
#if MYENGINE_HAS_MINIAUDIO
    return impl_->SpawnVoice(sfx_id, volume, false, 0.0f, 0.0f, 0.0f, 1.0f, 32.0f);
#else
    (void)sfx_id; (void)volume;
    return 0;
#endif
}

uint32_t AudioEngine::PlaySfx3D(uint32_t sfx_id, float x, float y, float z,
                                float volume, float min_dist, float max_dist) {
#if MYENGINE_HAS_MINIAUDIO
    return impl_->SpawnVoice(sfx_id, volume, true, x, y, z, min_dist, max_dist);
#else
    (void)sfx_id; (void)x; (void)y; (void)z; (void)volume; (void)min_dist; (void)max_dist;
    return 0;
#endif
}

void AudioEngine::SetSfxPitch(uint32_t voice_id, float pitch) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready || voice_id == 0) return;
    for (auto& v : impl_->voices) {
        if (v && v->active && v->voice_id == voice_id) {
            ma_sound_set_pitch(&v->sound, std::clamp(pitch, 0.25f, 4.0f));
            return;
        }
    }
#else
    (void)voice_id; (void)pitch;
#endif
}

void AudioEngine::UnloadSfx(uint32_t sfx_id) {
#if MYENGINE_HAS_MINIAUDIO
    impl_->sfx_cache.erase(sfx_id);
#else
    (void)sfx_id;
#endif
}

void AudioEngine::StopAll() {
#if MYENGINE_HAS_MINIAUDIO
    impl_->bgm.Stop();
    impl_->ambience.Stop();
    impl_->ClearAllVoices();
#endif
}

}  // namespace myengine
