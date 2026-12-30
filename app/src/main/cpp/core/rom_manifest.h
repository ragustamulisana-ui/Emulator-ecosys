#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

namespace myengine {

struct RomManifest {
    std::string rom_id = "untitled_rom";
    std::string title = "Untitled ROM";
    std::string entry = "main.lua";
    uint32_t internal_width = 960;   // Optimized default for Helio P35 / PowerVR GE8320
    uint32_t internal_height = 540;
    uint32_t target_fps = 60;
    bool enable_bloom = true;
    bool enable_cas = true;
    float cas_sharpness = 0.5f;
    std::string lut_path;
    std::string controls_json;       // Raw JSON forwarded to Kotlin VirtualGamepadOverlay
    std::string overlay_json;        // Raw JSON forwarded to Kotlin HUD overlay settings
};

inline std::string ExtractJsonObjectSlice(std::string_view json, std::string_view key) {
    std::string needle = "\"";
    needle.append(key);
    needle.push_back('"');
    size_t key_pos = json.find(needle);
    if (key_pos == std::string_view::npos) return "";
    size_t colon = json.find(':', key_pos + needle.size());
    if (colon == std::string_view::npos) return "";
    size_t start = json.find_first_of("[{", colon);
    if (start == std::string_view::npos) return "";
    char open = json[start];
    char close = (open == '[') ? ']' : '}';
    int depth = 0;
    bool in_str = false;
    for (size_t i = start; i < json.size(); ++i) {
        char c = json[i];
        if (c == '\\' && in_str) {
            ++i;
            continue;
        }
        if (c == '"') {
            in_str = !in_str;
            continue;
        }
        if (in_str) continue;
        if (c == open) ++depth;
        else if (c == close && --depth == 0) {
            return std::string(json.substr(start, i - start + 1));
        }
    }
    return "";
}

// Zero-dependency mini JSON string/int/bool extractor for rom.json (avoids pulling nlohmann/json
// into the tight entry-level binary).
inline bool ExtractJsonField(std::string_view json, std::string_view key, std::string_view& out_val, bool& is_string) {
    std::string needle = "\"";
    needle.append(key);
    needle.push_back('"');

    size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size()) return false;

    if (json[pos] == '"') {
        is_string = true;
        size_t start = pos + 1;
        size_t end = start;
        while (end < json.size()) {
            if (json[end] == '\\' && end + 1 < json.size()) {
                end += 2;
                continue;
            }
            if (json[end] == '"') break;
            ++end;
        }
        out_val = json.substr(start, end - start);
        return true;
    }

    is_string = false;
    size_t start = pos;
    while (pos < json.size() && json[pos] != ',' && json[pos] != '}' && json[pos] != ']' &&
           json[pos] != ' ' && json[pos] != '\n' && json[pos] != '\r') {
        ++pos;
    }
    out_val = json.substr(start, pos - start);
    return !out_val.empty();
}

inline RomManifest ParseRomManifest(std::string_view json) {
    RomManifest m;
    std::string_view val;
    bool is_str = false;

    if (ExtractJsonField(json, "rom_id", val, is_str) && is_str) m.rom_id = std::string(val);
    if (ExtractJsonField(json, "title", val, is_str) && is_str) m.title = std::string(val);
    if (ExtractJsonField(json, "entry", val, is_str) && is_str) m.entry = std::string(val);
    if (ExtractJsonField(json, "lut", val, is_str) && is_str) m.lut_path = std::string(val);

    if (ExtractJsonField(json, "internal_width", val, is_str)) {
        long v = std::strtol(std::string(val).c_str(), nullptr, 10);
        if (v >= 240 && v <= 1920) m.internal_width = static_cast<uint32_t>(v);
    }
    if (ExtractJsonField(json, "internal_height", val, is_str)) {
        long v = std::strtol(std::string(val).c_str(), nullptr, 10);
        if (v >= 160 && v <= 1080) m.internal_height = static_cast<uint32_t>(v);
    }
    if (ExtractJsonField(json, "target_fps", val, is_str)) {
        long v = std::strtol(std::string(val).c_str(), nullptr, 10);
        if (v == 30 || v == 60) m.target_fps = static_cast<uint32_t>(v);
    }
    if (ExtractJsonField(json, "enable_bloom", val, is_str)) {
        m.enable_bloom = (val == "true" || val == "1");
    }
    if (ExtractJsonField(json, "enable_cas", val, is_str)) {
        m.enable_cas = (val == "true" || val == "1");
    }
    if (ExtractJsonField(json, "cas_sharpness", val, is_str)) {
        float f = std::strtof(std::string(val).c_str(), nullptr);
        if (f >= 0.0f && f <= 1.0f) m.cas_sharpness = f;
    }

    m.controls_json = ExtractJsonObjectSlice(json, "controls");
    m.overlay_json = ExtractJsonObjectSlice(json, "overlay");

    return m;
}

}  // namespace myengine
