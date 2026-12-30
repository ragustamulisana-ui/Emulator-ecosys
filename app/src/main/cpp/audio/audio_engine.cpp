#include "audio/audio_engine.h"
#include "core/log.h"

#include <algorithm>
#include <cstring>
#include <unistd.h>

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
    ma_decoder decoder{};
    ma_sound   sound{};
    bool       loaded = false;
};

struct BgmSlot {
    RomStreamFile slice{};
    ma_decoder decoder{};
    ma_sound sound{};
    bool active = false;
    float volume = 0.8f;
};

struct AudioEngine::Impl {
    const MyRomVfs* vfs = nullptr;
    ma_engine engine{};
    bool engine_ready = false;

    BgmSlot slots[2]{};
    int active_slot = 0;
    bool bgm_paused = false;

    bool fade_active = false;
    float fade_duration = 0.0f;
    float fade_elapsed = 0.0f;
    float fade_from_vol = 0.8f;
    float fade_target_vol = 0.8f;

    uint32_t next_sfx_id = 1;
    std::unordered_map<uint32_t, std::unique_ptr<CachedSfx>> sfx_cache;

    static void UninitSlot(BgmSlot& s) {
        if (s.active) {
            ma_sound_uninit(&s.sound);
            ma_decoder_uninit(&s.decoder);
            s.active = false;
        }
        s.slice = RomStreamFile{};
    }

    bool StartSlot(BgmSlot& s, const AssetSpan& span, bool loop, float initial_vol) {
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

        if (ma_sound_init_from_data_source(&engine, &s.decoder, MA_SOUND_FLAG_STREAM, nullptr, &s.sound) != MA_SUCCESS) {
            ma_decoder_uninit(&s.decoder);
            s.slice = RomStreamFile{};
            return false;
        }
        ma_sound_set_looping(&s.sound, loop ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&s.sound, std::clamp(initial_vol, 0.0f, 1.0f));
        ma_sound_start(&s.sound);
        s.active = true;
        return true;
    }
};

#else

struct AudioEngine::Impl {
    const MyRomVfs* vfs = nullptr;
    uint32_t next_sfx_id = 1;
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
    if (ma_engine_init(&cfg, &impl_->engine) != MA_SUCCESS) {
        LOGE("miniaudio engine init failed");
        return false;
    }
    impl_->engine_ready = true;
    LOGI("AudioEngine initialized (miniaudio 48kHz stereo, offset streaming enabled)");
    return true;
#else
    LOGW("miniaudio.h not installed; audio subsystem running in stub mode");
    return true;
#endif
}

void AudioEngine::Shutdown() {
    StopBgm();
#if MYENGINE_HAS_MINIAUDIO
    for (auto& [_, sfx] : impl_->sfx_cache) {
        if (sfx->loaded) {
            ma_sound_uninit(&sfx->sound);
            ma_decoder_uninit(&sfx->decoder);
        }
    }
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
#endif
}

void AudioEngine::Update(float dt) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->fade_active || impl_->bgm_paused) return;
    const int cur = impl_->active_slot;
    const int old = 1 - cur;
    impl_->fade_elapsed += dt;
    const float t = (impl_->fade_duration > 0.001f)
        ? std::clamp(impl_->fade_elapsed / impl_->fade_duration, 0.0f, 1.0f)
        : 1.0f;
    if (impl_->slots[old].active) {
        ma_sound_set_volume(&impl_->slots[old].sound, impl_->fade_from_vol * (1.0f - t));
    }
    if (impl_->slots[cur].active) {
        ma_sound_set_volume(&impl_->slots[cur].sound, impl_->fade_target_vol * t);
    }
    if (t >= 1.0f) {
        Impl::UninitSlot(impl_->slots[old]);
        impl_->fade_active = false;
    }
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
    if (!impl_->StartSlot(impl_->slots[impl_->active_slot], span, loop, clamped)) {
        return false;
    }
    impl_->slots[impl_->active_slot].volume = clamped;
    impl_->bgm_paused = false;
    return true;
#else
    return false;
#endif
}

bool AudioEngine::CrossfadeBgm(const std::string& rel_path, float duration_sec, bool loop, float volume) {
#if MYENGINE_HAS_MINIAUDIO
    const int cur = impl_->active_slot;
    if (duration_sec <= 0.05f || !impl_->slots[cur].active) {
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
    if (!impl_->StartSlot(impl_->slots[next_slot], span, loop, 0.0f)) {
        return false;
    }
    impl_->slots[next_slot].volume = clamped;

    impl_->fade_from_vol = impl_->slots[cur].volume;
    impl_->fade_target_vol = clamped;
    impl_->fade_duration = duration_sec;
    impl_->fade_elapsed = 0.0f;
    impl_->fade_active = true;
    impl_->active_slot = next_slot;
    impl_->bgm_paused = false;
    return true;
#else
    (void)rel_path; (void)duration_sec; (void)loop; (void)volume;
    return false;
#endif
}

void AudioEngine::StopBgm() {
#if MYENGINE_HAS_MINIAUDIO
    Impl::UninitSlot(impl_->slots[0]);
    Impl::UninitSlot(impl_->slots[1]);
    impl_->fade_active = false;
    impl_->bgm_paused = false;
#endif
}

void AudioEngine::PauseBgm(bool paused) {
#if MYENGINE_HAS_MINIAUDIO
    BgmSlot& cur = impl_->slots[impl_->active_slot];
    BgmSlot& old = impl_->slots[1 - impl_->active_slot];
    if (!cur.active) return;
    if (paused && !impl_->bgm_paused) {
        ma_sound_stop(&cur.sound);
        if (impl_->fade_active && old.active) ma_sound_stop(&old.sound);
        impl_->bgm_paused = true;
    } else if (!paused && impl_->bgm_paused) {
        ma_sound_start(&cur.sound);
        if (impl_->fade_active && old.active) ma_sound_start(&old.sound);
        impl_->bgm_paused = false;
    }
#endif
}

void AudioEngine::SetBgmVolume(float volume) {
#if MYENGINE_HAS_MINIAUDIO
    const float clamped = std::clamp(volume, 0.0f, 1.0f);
    BgmSlot& cur = impl_->slots[impl_->active_slot];
    cur.volume = clamped;
    if (impl_->fade_active) {
        impl_->fade_target_vol = clamped;
    } else if (cur.active) {
        ma_sound_set_volume(&cur.sound, clamped);
    }
#endif
}

uint32_t AudioEngine::LoadSfx(const std::string& rel_path) {
#if MYENGINE_HAS_MINIAUDIO
    if (!impl_->engine_ready || !impl_->vfs) return 0;
    auto sfx = std::make_unique<CachedSfx>();
    if (!impl_->vfs->ReadAsset(rel_path, sfx->encoded)) return 0;
    ma_decoder_config dcfg = ma_decoder_config_init(ma_format_f32, 2, 48000);
    if (ma_decoder_init_memory(sfx->encoded.data(), sfx->encoded.size(), &dcfg, &sfx->decoder) != MA_SUCCESS) {
        return 0;
    }
    if (ma_sound_init_from_data_source(&impl_->engine, &sfx->decoder, MA_SOUND_FLAG_DECODE, nullptr, &sfx->sound) != MA_SUCCESS) {
        ma_decoder_uninit(&sfx->decoder);
        return 0;
    }
    sfx->loaded = true;
    const uint32_t id = impl_->next_sfx_id++;
    impl_->sfx_cache[id] = std::move(sfx);
    return id;
#else
    return 0;
#endif
}

void AudioEngine::PlaySfx(uint32_t sfx_id, float volume) {
#if MYENGINE_HAS_MINIAUDIO
    auto it = impl_->sfx_cache.find(sfx_id);
    if (it == impl_->sfx_cache.end() || !it->second->loaded) return;
    ma_sound_seek_to_pcm_frame(&it->second->sound, 0);
    ma_sound_set_volume(&it->second->sound, std::clamp(volume, 0.0f, 1.0f));
    ma_sound_start(&it->second->sound);
#endif
}

void AudioEngine::UnloadSfx(uint32_t sfx_id) {
#if MYENGINE_HAS_MINIAUDIO
    auto it = impl_->sfx_cache.find(sfx_id);
    if (it == impl_->sfx_cache.end()) return;
    if (it->second->loaded) {
        ma_sound_uninit(&it->second->sound);
        ma_decoder_uninit(&it->second->decoder);
    }
    impl_->sfx_cache.erase(it);
#endif
}

}  // namespace myengine
