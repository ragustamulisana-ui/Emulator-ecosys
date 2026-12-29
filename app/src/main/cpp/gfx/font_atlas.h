#pragma once

#include <GLES3/gl3.h>
#include <cstdint>
#include <string>
#include <vector>

namespace myengine {

struct BakedGlyph {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // pixel offsets
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;   // UV coordinates inside atlas
    float x_advance = 0;
    bool  valid = false;
};

struct BitmapFont {
    uint32_t tex_handle = 0;
    float pixel_height = 24.0f;
    float ascent = 20.0f;
    float line_height = 28.0f;
    int first_char = 32;
    int char_count = 95;  // ASCII 32..126
    std::vector<BakedGlyph> glyphs;
};

// Bakes a TTF/OTF buffer into an RGBA8 white-alpha atlas using stb_truetype.h so all
// gfx.draw_text() calls render directly through the existing Sprite Batcher (1 draw call!).
bool BakeTrueTypeFont(
    const uint8_t* ttf_bytes,
    size_t ttf_size,
    float pixel_height,
    std::vector<uint8_t>& out_rgba,
    int& out_atlas_w,
    int& out_atlas_h,
    BitmapFont& out_font,
    std::string* out_err = nullptr
);

}  // namespace myengine
