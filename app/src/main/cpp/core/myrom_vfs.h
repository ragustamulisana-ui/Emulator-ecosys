#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace myengine {

// MYROM1 64-byte binary archive header (little-endian)
struct __attribute__((packed)) MyRomHeader {
    char     magic[6];        // "MYROM1"
    uint16_t version;         // 1
    uint32_t flags;           // bit0: LE, bit1: compressed TOC
    uint32_t entry_count;     // number of assets in TOC
    uint64_t toc_offset;      // byte offset to TOC
    uint64_t toc_size;        // byte size of TOC
    uint64_t data_offset;     // byte offset to payload data region
    uint64_t rom_size;        // total archive size in bytes
    uint32_t rom_id_crc32;    // CRC32 of rom_id string
    uint32_t header_crc32;    // CRC32 of bytes [0..51]
    uint8_t  reserved[8];     // zero-padded to 64 bytes
};
static_assert(sizeof(MyRomHeader) == 64, "MyRomHeader must be exactly 64 bytes");

enum class CompressionType : uint8_t {
    None = 0,
    LZ4  = 1,
};

enum class AssetType : uint8_t {
    Other  = 0,
    Lua    = 1,
    Json   = 2,
    Gltf   = 3,
    Ktx    = 4,
    Image  = 5,
    Audio  = 6,
    Shader = 7,
};

struct TocEntry {
    uint64_t        hash64 = 0;
    uint64_t        offset = 0;
    uint64_t        compressed_size = 0;
    uint64_t        raw_size = 0;
    CompressionType compression = CompressionType::None;
    AssetType       asset_type = AssetType::Other;
    std::string     path;
};

// Direct slice descriptor for streaming uncompressed audio/assets from disk without loading all into RAM.
struct AssetSpan {
    int             fd = -1;            // Owned by VFS; do NOT close
    std::string     abs_path;           // Populated in Dev Mode
    uint64_t        offset = 0;
    uint64_t        length = 0;
    CompressionType compression = CompressionType::None;
    bool            is_dev_file = false;
};

// Dual-mode VFS:
//   - Archive mode (.myrom): reads only 64-byte header + TOC to RAM, then serves assets on-demand via pread() / mmap().
//   - Dev mode (raw directory): reads live files directly from disk with zero packing step.
class MyRomVfs {
public:
    MyRomVfs() = default;
    ~MyRomVfs();

    MyRomVfs(const MyRomVfs&) = delete;
    MyRomVfs& operator=(const MyRomVfs&) = delete;

    bool Open(const std::string& path, bool dev_mode, std::string& out_error);
    void Close();

    bool IsOpen() const { return is_open_; }
    bool IsDevMode() const { return is_dev_mode_; }
    const MyRomHeader& Header() const { return header_; }
    const std::string& RootPath() const { return root_path_; }
    const std::vector<TocEntry>& Entries() const { return entries_; }

    bool Exists(std::string_view rel_path) const;
    bool GetFileSize(std::string_view rel_path, uint64_t& out_size) const;
    std::vector<std::string> ListDir(std::string_view prefix) const;
    bool ReadAsset(std::string_view rel_path, std::vector<uint8_t>& out_bytes, std::string* out_error = nullptr) const;
    bool ReadText(std::string_view rel_path, std::string& out_text, std::string* out_error = nullptr) const;

    // For streaming audio (miniaudio) directly from .myrom offset or raw Dev Mode file
    bool GetAssetSpan(std::string_view rel_path, AssetSpan& out_span) const;

    // Direct pread() helper from an open MYROM1 archive fd (thread-safe on POSIX)
    bool ReadRange(uint64_t abs_offset, uint64_t size, void* dst) const;

    static std::string NormalizePath(std::string_view path);
    static uint64_t HashPath64(std::string_view normalized_path);
    static uint32_t Crc32(const void* data, size_t len);

private:
    bool OpenArchive(const std::string& file_path, std::string& out_error);
    bool OpenDevDirectory(const std::string& dir_path, std::string& out_error);
    bool ReadRawFile(const std::string& full_path, std::vector<uint8_t>& out_bytes, std::string* out_error) const;

    bool is_open_ = false;
    bool is_dev_mode_ = false;
    std::string root_path_;
    int fd_ = -1;
    uint8_t* mapped_ = nullptr;
    size_t mapped_size_ = 0;

    MyRomHeader header_{};
    std::vector<TocEntry> entries_;
    std::unordered_map<std::string, size_t> path_index_;
};

}  // namespace myengine
