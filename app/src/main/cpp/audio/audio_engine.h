#pragma once

#include "core/myrom_vfs.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace myengine {

// Audio subsystem backed by miniaudio.h:
//   - Streams BGM directly from MYROM1 archive fd + byte offset via custom pread() data source
//     (zero full-track RAM load on 2-3 GB entry-level devices).
//   - Caches short SFX assets in RAM for ultra-low-latency triggering.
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

    // SFX cache
    uint32_t LoadSfx(const std::string& rel_path);
    void     PlaySfx(uint32_t sfx_id, float volume = 1.0f);
    void     UnloadSfx(uint32_t sfx_id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace myengine
