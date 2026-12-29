#pragma once

#include <GLES3/gl3.h>
#include <cstdint>
#include <string>
#include <vector>

namespace myengine {

struct KtxMipLevel {
    uint32_t width = 0;
    uint32_t height = 0;
    size_t   data_offset = 0;
    size_t   data_size = 0;
};

struct KtxTextureData {
    GLenum   gl_internal_format = 0;
    GLenum   gl_format = 0;
    GLenum   gl_type = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_count = 0;
    bool     is_compressed = false;
    std::vector<KtxMipLevel> mips;
    const uint8_t* raw_base = nullptr;
};

// Lightweight zero-copy KTX1 parser for ETC2 and ASTC LDR textures (optimal for PowerVR GE8320).
// Supports:
//   - GL_COMPRESSED_RGB8_ETC2 (0x9274), GL_COMPRESSED_SRGB8_ETC2 (0x9275)
//   - GL_COMPRESSED_RGBA8_ETC2_EAC (0x9278), GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC (0x9279)
//   - GL_COMPRESSED_RGBA_ASTC_{4x4,5x5,6x6,8x8}_KHR (0x93B0..0x93B7)
//   - Uncompressed RGBA8 fallback
bool ParseKtx1(const uint8_t* bytes, size_t size, KtxTextureData& out, std::string* out_error = nullptr);

// Uploads parsed KTX1 data to a new GLES 3.0 texture object. Returns 0 on failure.
GLuint UploadKtxTexture(const KtxTextureData& ktx, bool linear_filter = true);

// Checks if the active GLES 3.0 context supports ASTC LDR extension.
bool SupportsAstcLdr();

}  // namespace myengine
