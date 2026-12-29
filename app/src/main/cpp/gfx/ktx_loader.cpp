#include "gfx/ktx_loader.h"
#include "core/log.h"

#include <algorithm>
#include <cstring>

namespace myengine {

namespace {

constexpr uint8_t kKtx1Magic[12] = {
    0xAB, 0x4B, 0x54, 0x58, 0x20, 0x31, 0x31, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A
};

inline uint32_t ReadU32(const uint8_t* p, bool swap) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    if (!swap) return v;
    return ((v & 0xFF000000u) >> 24) |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x000000FFu) << 24);
}

bool IsSupportedCompressedFormat(GLenum fmt) {
    switch (fmt) {
        case 0x9274: // GL_COMPRESSED_RGB8_ETC2
        case 0x9275: // GL_COMPRESSED_SRGB8_ETC2
        case 0x9276: // GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2
        case 0x9278: // GL_COMPRESSED_RGBA8_ETC2_EAC
        case 0x9279: // GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC
        case 0x93B0: // GL_COMPRESSED_RGBA_ASTC_4x4_KHR
        case 0x93B2: // GL_COMPRESSED_RGBA_ASTC_5x5_KHR
        case 0x93B4: // GL_COMPRESSED_RGBA_ASTC_6x6_KHR
        case 0x93B7: // GL_COMPRESSED_RGBA_ASTC_8x8_KHR
        case 0x93D0: // GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR
        case 0x93D2: // GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5_KHR
        case 0x93D4: // GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6_KHR
        case 0x93D7: // GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x8_KHR
            return true;
        default:
            return false;
    }
}

bool IsAstcFormat(GLenum fmt) {
    return (fmt >= 0x93B0 && fmt <= 0x93DD);
}

}  // namespace

bool SupportsAstcLdr() {
    static int cached = -1;
    if (cached >= 0) return cached == 1;

    GLint num_ext = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    for (GLint i = 0; i < num_ext; ++i) {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
        if (ext && std::strcmp(ext, "GL_KHR_texture_compression_astc_ldr") == 0) {
            cached = 1;
            return true;
        }
    }
    cached = 0;
    return false;
}

bool ParseKtx1(const uint8_t* bytes, size_t size, KtxTextureData& out, std::string* out_error) {
    if (!bytes || size < 64) {
        if (out_error) *out_error = "KTX buffer too small (< 64 bytes)";
        return false;
    }
    if (std::memcmp(bytes, kKtx1Magic, sizeof(kKtx1Magic)) != 0) {
        if (out_error) *out_error = "Invalid KTX1 identifier magic";
        return false;
    }

    const uint32_t endianness = ReadU32(bytes + 12, false);
    const bool swap = (endianness == 0x01020304u);
    if (endianness != 0x04030201u && !swap) {
        if (out_error) *out_error = "Invalid KTX1 endianness tag";
        return false;
    }

    const GLenum gl_type                = ReadU32(bytes + 16, swap);
    const GLenum gl_format              = ReadU32(bytes + 24, swap);
    const GLenum gl_internal_format     = ReadU32(bytes + 28, swap);
    const uint32_t pixel_width          = ReadU32(bytes + 36, swap);
    const uint32_t pixel_height         = ReadU32(bytes + 40, swap);
    uint32_t mip_count                  = ReadU32(bytes + 56, swap);
    const uint32_t bytes_of_kv          = ReadU32(bytes + 60, swap);

    if (mip_count == 0) mip_count = 1;
    if (pixel_width == 0 || pixel_height == 0) {
        if (out_error) *out_error = "KTX1 zero dimension texture";
        return false;
    }

    const bool is_compressed = (gl_type == 0 && gl_format == 0);
    if (is_compressed) {
        if (!IsSupportedCompressedFormat(gl_internal_format)) {
            if (out_error) *out_error = "Unsupported KTX1 compressed format (expected ETC2/ASTC LDR)";
            return false;
        }
        if (IsAstcFormat(gl_internal_format) && !SupportsAstcLdr()) {
            if (out_error) *out_error = "Device GPU lacks GL_KHR_texture_compression_astc_ldr; use ETC2 fallback";
            return false;
        }
    }

    size_t cursor = 64 + bytes_of_kv;
    if (cursor > size) {
        if (out_error) *out_error = "KTX1 key-value metadata overflows buffer";
        return false;
    }

    out = KtxTextureData{};
    out.gl_internal_format = gl_internal_format;
    out.gl_format = gl_format;
    out.gl_type = gl_type;
    out.width = pixel_width;
    out.height = pixel_height;
    out.mip_count = mip_count;
    out.is_compressed = is_compressed;
    out.raw_base = bytes;
    out.mips.reserve(mip_count);

    uint32_t mw = pixel_width;
    uint32_t mh = pixel_height;
    for (uint32_t level = 0; level < mip_count; ++level) {
        if (cursor + 4 > size) {
            if (out_error) *out_error = "Truncated KTX1 mip size field";
            return false;
        }
        const uint32_t image_size = ReadU32(bytes + cursor, swap);
        cursor += 4;
        if (cursor + image_size > size) {
            if (out_error) *out_error = "Truncated KTX1 mip payload";
            return false;
        }

        out.mips.push_back(KtxMipLevel{mw, mh, cursor, image_size});

        // KTX1 pads each mip level to 4-byte boundary
        cursor += (image_size + 3u) & ~3u;
        mw = std::max(1u, mw >> 1u);
        mh = std::max(1u, mh >> 1u);
    }

    return true;
}

GLuint UploadKtxTexture(const KtxTextureData& ktx, bool linear_filter) {
    if (!ktx.raw_base || ktx.mips.empty()) return 0;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear_filter ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(
        GL_TEXTURE_2D,
        GL_TEXTURE_MIN_FILTER,
        ktx.mip_count > 1
            ? (linear_filter ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST)
            : (linear_filter ? GL_LINEAR : GL_NEAREST)
    );
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(ktx.mip_count - 1));

    for (uint32_t i = 0; i < ktx.mip_count; ++i) {
        const auto& mip = ktx.mips[i];
        const void* ptr = ktx.raw_base + mip.data_offset;
        if (ktx.is_compressed) {
            glCompressedTexImage2D(
                GL_TEXTURE_2D,
                static_cast<GLint>(i),
                ktx.gl_internal_format,
                static_cast<GLsizei>(mip.width),
                static_cast<GLsizei>(mip.height),
                0,
                static_cast<GLsizei>(mip.data_size),
                ptr
            );
        } else {
            glTexImage2D(
                GL_TEXTURE_2D,
                static_cast<GLint>(i),
                static_cast<GLint>(ktx.gl_internal_format),
                static_cast<GLsizei>(mip.width),
                static_cast<GLsizei>(mip.height),
                0,
                ktx.gl_format,
                ktx.gl_type,
                ptr
            );
        }
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

}  // namespace myengine
