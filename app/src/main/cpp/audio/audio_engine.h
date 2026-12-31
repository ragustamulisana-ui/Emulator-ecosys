#pragma once

#include "core/myrom_vfs.h"

#include <cstdint>
#include <memory>
#include <string>

namespace myengine {

// Audio subsystem backed by miniaudio.h:
//   - Streams BGM & Ambience directly from MYROM1 archive fd + byte offset via custom pread() data source
//     (zero full-track RAM load on 2-3 GB entry-level devices).
//   - Supports 2D & 3D spatialized SFX playback, listener orientation, per-channel mixer, and voice pitch.
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Init(const MyRomVfs* vfs);
    void Shutdown();
    void SetPaused(bool paused);
    void Update(float dt);

    // BGM streaming from offset inside .myrom (uncompressed) or Dev Mode file path
    bool PlayBgm(const std::string& rel_path, bool loop = true, float volume = 0.8f);
    bool CrossfadeBgm(const std::string& rel_path, float duration_sec = 1.0f, bool loop = true, float volume = 0.8f);
    void StopBgm();
    void PauseBgm(bool paused);
    void SetBgmVolume(float volume);

    // Ambience streaming channel (rain, wind, forest birds, town crowd)
    bool PlayAmbience(const std::string& rel_path, bool loop = true, float volume = 0.6f);
    bool CrossfadeAmbience(const std::string& rel_path, float duration_sec = 1.0f, bool loop = true, float volume = 0.6f);
    void StopAmbience();

    // Channel mixer ("bgm" | "sfx" | "ambience" | "voice")
    void SetChannelVolume(const std::string& channel, float volume);
    float GetChannelVolume(const std::string& channel) const;

    // 3D spatial listener
    void SetListener(float cx, float cy, float cz,
                     float fx, float fy, float fz,
                     float ux = 0.0f, float uy = 1.0f, float uz = 0.0f);

    // SFX cache & polyphonic 2D/3D voices
    uint32_t LoadSfx(const std::string& rel_path);
    uint32_t PlaySfx(uint32_t sfx_id, float volume = 1.0f);
    uint32_t PlaySfx3D(uint32_t sfx_id, float x, float y, float z,
                       float volume = 1.0f, float min_dist = 2.0f, float max_dist = 32.0f);
    void     SetSfxPitch(uint32_t voice_id, float pitch);
    void     UnloadSfx(uint32_t sfx_id);
    void     StopAll();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace myengine
