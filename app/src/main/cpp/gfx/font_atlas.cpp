#include "gfx/font_atlas.h"

#include <algorithm>
#include <cstring>

#if __has_include("stb_truetype.h")
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#define MYENGINE_HAS_STB_TRUETYPE 1
#else
#define MYENGINE_HAS_STB_TRUETYPE 0
#endif

namespace myengine {

bool BakeTrueTypeFont(
    const uint8_t* ttf_bytes,
    size_t ttf_size,
    float pixel_height,
    std::vector<uint8_t>& out_rgba,
    int& out_atlas_w,
    int& out_atlas_h,
    BitmapFont& out_font,
    std::string* out_err
) {
#if MYENGINE_HAS_STB_TRUETYPE
    if (!ttf_bytes || ttf_size == 0) {
        if (out_err) *out_err = "TTF buffer is empty";
        return false;
    }

    pixel_height = std::clamp(pixel_height, 8.0f, 96.0f);
    out_atlas_w = 512;
    out_atlas_h = (pixel_height > 44.0f) ? 1024 : 512;

    std::vector<uint8_t> alpha_buf(static_cast<size_t>(out_atlas_w * out_atlas_h), 0);
    stbtt_bakedchar baked[95]{};

    const int res = stbtt_BakeFontBitmap(
        ttf_bytes,
        0,
        pixel_height,
        alpha_buf.data(),
        out_atlas_w,
        out_atlas_h,
        32,
        95,
        baked
    );
    if (res <= 0) {
        if (out_err) *out_err = "stbtt_BakeFontBitmap failed (try smaller pixel_height)";
        return false;
    }

    // Expand single-channel alpha bitmap into white-RGBA8 so Sprite Batcher tint color works directly
    out_rgba.resize(static_cast<size_t>(out_atlas_w * out_atlas_h * 4));
    for (size_t i = 0; i < alpha_buf.size(); ++i) {
        out_rgba[i * 4 + 0] = 255;
        out_rgba[i * 4 + 1] = 255;
        out_rgba[i * 4 + 2] = 255;
        out_rgba[i * 4 + 3] = alpha_buf[i];
    }

    stbtt_fontinfo info{};
    float ascent = pixel_height * 0.8f;
    float line_h = pixel_height * 1.18f;
    if (stbtt_InitFont(&info, ttf_bytes, stbtt_GetFontOffsetForIndex(ttf_bytes, 0))) {
        const float scale = stbtt_ScaleForPixelHeight(&info, pixel_height);
        int a = 0, d = 0, lg = 0;
        stbtt_GetFontVMetrics(&info, &a, &d, &lg);
        ascent = static_cast<float>(a) * scale;
        line_h = static_cast<float>(a - d + lg) * scale;
    }

    out_font = BitmapFont{};
    out_font.pixel_height = pixel_height;
    out_font.ascent = ascent;
    out_font.line_height = line_h;
    out_font.first_char = 32;
    out_font.char_count = 95;
    out_font.glyphs.resize(95);

    const float inv_w = 1.0f / static_cast<float>(out_atlas_w);
    const float inv_h = 1.0f / static_cast<float>(out_atlas_h);
    for (int i = 0; i < 95; ++i) {
        const stbtt_bakedchar& c = baked[i];
        BakedGlyph g;
        g.u0 = static_cast<float>(c.x0) * inv_w;
        g.v0 = static_cast<float>(c.y0) * inv_h;
        g.u1 = static_cast<float>(c.x1) * inv_w;
        g.v1 = static_cast<float>(c.y1) * inv_h;
        g.x0 = c.xoff;
        g.y0 = c.yoff;
        g.x1 = c.xoff + static_cast<float>(c.x1 - c.x0);
        g.y1 = c.yoff + static_cast<float>(c.y1 - c.y0);
        g.x_advance = c.xadvance;
        g.valid = true;
        out_font.glyphs[static_cast<size_t>(i)] = g;
    }
    return true;
#else
    if (out_err) *out_err = "stb_truetype.h not installed in third_party/stb/";
    return false;
#endif
}

}  // namespace myengine
