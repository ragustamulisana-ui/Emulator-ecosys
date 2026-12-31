#include "core/myrom_vfs.h"
#include "core/log.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#if __has_include("lz4.h")
#include "lz4.h"
#define MYENGINE_HAS_LZ4 1
#else
#define MYENGINE_HAS_LZ4 0
#endif

namespace myengine {

namespace {

inline uint16_t ReadLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t ReadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t ReadLE64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

bool PreadAll(int fd, uint64_t offset, void* dst, size_t count) {
    uint8_t* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    while (done < count) {
        ssize_t n = ::pread(fd, out + done, count - done, static_cast<off_t>(offset + done));
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        done += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

MyRomVfs::~MyRomVfs() {
    Close();
}

void MyRomVfs::Close() {
    if (mapped_ != nullptr && mapped_size_ > 0) {
        ::munmap(mapped_, mapped_size_);
        mapped_ = nullptr;
        mapped_size_ = 0;
    }
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    entries_.clear();
    path_index_.clear();
    header_ = MyRomHeader{};
    root_path_.clear();
    is_open_ = false;
    is_dev_mode_ = false;
}

std::string MyRomVfs::NormalizePath(std::string_view path) {
    std::string out;
    out.reserve(path.size());
    for (char c : path) {
        if (c == '\\') c = '/';
        if (c == '/' && (out.empty() || out.back() == '/')) continue;
        out.push_back(c);
    }
    while (out.rfind("./", 0) == 0) {
        out.erase(0, 2);
    }
    return out;
}

uint64_t MyRomVfs::HashPath64(std::string_view normalized_path) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : normalized_path) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

uint32_t MyRomVfs::Crc32(const void* data, size_t len) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= bytes[i];
        for (int b = 0; b < 8; ++b) {
            const uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

bool MyRomVfs::Open(const std::string& path, bool dev_mode, std::string& out_error) {
    Close();
    if (path.empty()) {
        out_error = "ROM path is empty";
        return false;
    }
    if (dev_mode) {
        return OpenDevDirectory(path, out_error);
    }
    return OpenArchive(path, out_error);
}

bool MyRomVfs::OpenDevDirectory(const std::string& dir_path, std::string& out_error) {
    struct stat st{};
    if (::stat(dir_path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        out_error = "Dev Mode folder not accessible: " + dir_path;
        return false;
    }
    root_path_ = dir_path;
    if (!root_path_.empty() && root_path_.back() == '/') {
        root_path_.pop_back();
    }
    is_dev_mode_ = true;
    is_open_ = true;
    LOGI("VFS opened in DEV MODE directory: %s", root_path_.c_str());
    return true;
}

bool MyRomVfs::OpenArchive(const std::string& file_path, std::string& out_error) {
    fd_ = ::open(file_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) {
        out_error = "Failed to open .myrom file: " + std::string(std::strerror(errno));
        return false;
    }

    struct stat st{};
    if (::fstat(fd_, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(MyRomHeader))) {
        out_error = "Invalid .myrom file size (< 64 bytes header)";
        Close();
        return false;
    }
    const uint64_t file_size = static_cast<uint64_t>(st.st_size);

    // Read ONLY the 64-byte header into RAM
    uint8_t hdr_buf[64];
    if (!PreadAll(fd_, 0, hdr_buf, sizeof(hdr_buf))) {
        out_error = "Failed to pread MYROM1 64-byte header";
        Close();
        return false;
    }

    if (std::memcmp(hdr_buf, "MYROM1", 6) != 0) {
        out_error = "Invalid magic signature (expected MYROM1)";
        Close();
        return false;
    }

    std::memcpy(header_.magic, hdr_buf, 6);
    header_.version      = ReadLE16(hdr_buf + 6);
    header_.flags        = ReadLE32(hdr_buf + 8);
    header_.entry_count  = ReadLE32(hdr_buf + 12);
    header_.toc_offset   = ReadLE64(hdr_buf + 16);
    header_.toc_size     = ReadLE64(hdr_buf + 24);
    header_.data_offset  = ReadLE64(hdr_buf + 32);
    header_.rom_size     = ReadLE64(hdr_buf + 40);
    header_.rom_id_crc32 = ReadLE32(hdr_buf + 48);
    header_.header_crc32 = ReadLE32(hdr_buf + 52);

    if (header_.version != 1) {
        out_error = "Unsupported MYROM1 version: " + std::to_string(header_.version);
        Close();
        return false;
    }
    if (header_.toc_offset + header_.toc_size > file_size) {
        out_error = "Corrupt MYROM1 TOC bounds exceed archive size";
        Close();
        return false;
    }

    // Optional mmap mode (disabled by default to keep RSS minimal on 2-3 GB Helio P35 devices)
#if MYENGINE_USE_MMAP
    void* ptr = ::mmap(nullptr, static_cast<size_t>(file_size), PROT_READ, MAP_PRIVATE, fd_, 0);
    if (ptr != MAP_FAILED) {
        mapped_ = static_cast<uint8_t*>(ptr);
        mapped_size_ = static_cast<size_t>(file_size);
        ::madvise(mapped_, mapped_size_, MADV_RANDOM);
    }
#endif

    // Read ONLY the TOC bytes into RAM and index entries
    std::vector<uint8_t> toc_buf(static_cast<size_t>(header_.toc_size));
    if (!toc_buf.empty() && !ReadRange(header_.toc_offset, header_.toc_size, toc_buf.data())) {
        out_error = "Failed to read MYROM1 TOC";
        Close();
        return false;
    }

    entries_.reserve(header_.entry_count);
    size_t cursor = 0;
    for (uint32_t i = 0; i < header_.entry_count; ++i) {
        if (cursor + 36 > toc_buf.size()) {
            out_error = "Truncated MYROM1 TOC entry #" + std::to_string(i);
            Close();
            return false;
        }
        TocEntry e;
        e.hash64          = ReadLE64(toc_buf.data() + cursor); cursor += 8;
        e.offset          = ReadLE64(toc_buf.data() + cursor); cursor += 8;
        e.compressed_size = ReadLE64(toc_buf.data() + cursor); cursor += 8;
        e.raw_size        = ReadLE64(toc_buf.data() + cursor); cursor += 8;
        e.compression     = static_cast<CompressionType>(toc_buf[cursor++]);
        e.asset_type      = static_cast<AssetType>(toc_buf[cursor++]);
        const uint16_t path_len = ReadLE16(toc_buf.data() + cursor); cursor += 2;

        if (cursor + path_len > toc_buf.size()) {
            out_error = "Truncated MYROM1 TOC path at entry #" + std::to_string(i);
            Close();
            return false;
        }
        e.path = NormalizePath(std::string_view(reinterpret_cast<const char*>(toc_buf.data() + cursor), path_len));
        cursor += path_len;

        if (e.offset + e.compressed_size > file_size) {
            out_error = "TOC entry payload out of bounds: " + e.path;
            Close();
            return false;
        }

        path_index_[e.path] = entries_.size();
        entries_.push_back(std::move(e));
    }

    root_path_ = file_path;
    is_dev_mode_ = false;
    is_open_ = true;
    LOGI("MYROM1 opened: %u entries, TOC=%llu bytes, file=%llu bytes (%s)",
         header_.entry_count,
         static_cast<unsigned long long>(header_.toc_size),
         static_cast<unsigned long long>(file_size),
         mapped_ ? "mmap" : "pread");
    return true;
}

bool MyRomVfs::ReadRange(uint64_t abs_offset, uint64_t size, void* dst) const {
    if (size == 0) return true;
    if (mapped_ != nullptr) {
        if (abs_offset + size > mapped_size_) return false;
        std::memcpy(dst, mapped_ + abs_offset, static_cast<size_t>(size));
        return true;
    }
    if (fd_ < 0) return false;
    return PreadAll(fd_, abs_offset, dst, static_cast<size_t>(size));
}

bool MyRomVfs::Exists(std::string_view rel_path) const {
    if (!is_open_) return false;
    const std::string norm = NormalizePath(rel_path);
    if (is_dev_mode_) {
        const std::string full = root_path_ + "/" + norm;
        struct stat st{};
        return ::stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    }
    return path_index_.find(norm) != path_index_.end();
}

bool MyRomVfs::GetFileSize(std::string_view rel_path, uint64_t& out_size) const {
    out_size = 0;
    if (!is_open_) return false;
    const std::string norm = NormalizePath(rel_path);
    if (is_dev_mode_) {
        const std::string full = root_path_ + "/" + norm;
        struct stat st{};
        if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) return false;
        out_size = static_cast<uint64_t>(st.st_size);
        return true;
    }
    auto it = path_index_.find(norm);
    if (it == path_index_.end()) return false;
    out_size = entries_[it->second].raw_size;
    return true;
}

std::vector<std::string> MyRomVfs::ListDir(std::string_view prefix) const {
    std::vector<std::string> out;
    if (!is_open_) return out;

    std::string norm_prefix = NormalizePath(prefix);
    while (!norm_prefix.empty() && norm_prefix.back() == '/') {
        norm_prefix.pop_back();
    }

    if (!is_dev_mode_) {
        const std::string dir_prefix = norm_prefix.empty() ? "" : (norm_prefix + "/");
        for (const auto& e : entries_) {
            if (norm_prefix.empty() || e.path == norm_prefix || e.path.rfind(dir_prefix, 0) == 0) {
                out.push_back(e.path);
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    // Dev Mode: walk directory recursively using POSIX opendir/readdir
    auto walk = [&](auto& self, const std::string& rel_dir) -> void {
        const std::string abs_dir = rel_dir.empty() ? root_path_ : (root_path_ + "/" + rel_dir);
        DIR* dir = ::opendir(abs_dir.c_str());
        if (!dir) return;
        struct dirent* ent = nullptr;
        while ((ent = ::readdir(dir)) != nullptr) {
            if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
            const std::string rel = rel_dir.empty() ? std::string(ent->d_name) : (rel_dir + "/" + ent->d_name);
            const std::string full = root_path_ + "/" + rel;
            struct stat st{};
            if (::stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                self(self, rel);
            } else if (S_ISREG(st.st_mode)) {
                out.push_back(rel);
            }
        }
        ::closedir(dir);
    };

    if (norm_prefix.empty()) {
        walk(walk, "");
    } else {
        const std::string full = root_path_ + "/" + norm_prefix;
        struct stat st{};
        if (::stat(full.c_str(), &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                walk(walk, norm_prefix);
            } else if (S_ISREG(st.st_mode)) {
                out.push_back(norm_prefix);
            }
        } else {
            // Fallback: prefix substring inside root
            std::vector<std::string> all;
            auto walk_root = [&](auto& self, const std::string& rel_dir) -> void {
                const std::string abs_dir = rel_dir.empty() ? root_path_ : (root_path_ + "/" + rel_dir);
                DIR* dir = ::opendir(abs_dir.c_str());
                if (!dir) return;
                struct dirent* ent = nullptr;
                while ((ent = ::readdir(dir)) != nullptr) {
                    if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
                    const std::string rel = rel_dir.empty() ? std::string(ent->d_name) : (rel_dir + "/" + ent->d_name);
                    const std::string f = root_path_ + "/" + rel;
                    struct stat st2{};
                    if (::stat(f.c_str(), &st2) != 0) continue;
                    if (S_ISDIR(st2.st_mode)) self(self, rel);
                    else if (S_ISREG(st2.st_mode)) all.push_back(rel);
                }
                ::closedir(dir);
            };
            walk_root(walk_root, "");
            for (const auto& p : all) {
                if (p.rfind(norm_prefix, 0) == 0) out.push_back(p);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool MyRomVfs::ReadRawFile(const std::string& full_path, std::vector<uint8_t>& out_bytes, std::string* out_error) const {
    const int fd = ::open(full_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (out_error) *out_error = "Open failed: " + full_path + " (" + std::strerror(errno) + ")";
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_size < 0) {
        ::close(fd);
        if (out_error) *out_error = "Stat failed: " + full_path;
        return false;
    }
    out_bytes.resize(static_cast<size_t>(st.st_size));
    const bool ok = out_bytes.empty() || PreadAll(fd, 0, out_bytes.data(), out_bytes.size());
    ::close(fd);
    if (!ok && out_error) {
        *out_error = "Read failed: " + full_path;
    }
    return ok;
}

bool MyRomVfs::ReadAsset(std::string_view rel_path, std::vector<uint8_t>& out_bytes, std::string* out_error) const {
    if (!is_open_) {
        if (out_error) *out_error = "VFS not open";
        return false;
    }
    const std::string norm = NormalizePath(rel_path);

    if (is_dev_mode_) {
        return ReadRawFile(root_path_ + "/" + norm, out_bytes, out_error);
    }

    auto it = path_index_.find(norm);
    if (it == path_index_.end()) {
        if (out_error) *out_error = "Asset not found in MYROM1: " + norm;
        return false;
    }

    const TocEntry& e = entries_[it->second];
    if (e.compression == CompressionType::None) {
        out_bytes.resize(static_cast<size_t>(e.raw_size));
        if (!ReadRange(e.offset, e.raw_size, out_bytes.data())) {
            if (out_error) *out_error = "pread failed for asset: " + norm;
            return false;
        }
        return true;
    }

    if (e.compression == CompressionType::LZ4) {
#if MYENGINE_HAS_LZ4
        std::vector<uint8_t> comp(static_cast<size_t>(e.compressed_size));
        if (!ReadRange(e.offset, e.compressed_size, comp.data())) {
            if (out_error) *out_error = "pread failed for compressed asset: " + norm;
            return false;
        }
        out_bytes.resize(static_cast<size_t>(e.raw_size));
        const int decoded = LZ4_decompress_safe(
            reinterpret_cast<const char*>(comp.data()),
            reinterpret_cast<char*>(out_bytes.data()),
            static_cast<int>(comp.size()),
            static_cast<int>(out_bytes.size())
        );
        if (decoded < 0 || static_cast<uint64_t>(decoded) != e.raw_size) {
            out_bytes.clear();
            if (out_error) *out_error = "LZ4 decompression failed for asset: " + norm;
            return false;
        }
        return true;
#else
        if (out_error) *out_error = "LZ4 header not available in build for: " + norm;
        return false;
#endif
    }

    if (out_error) *out_error = "Unsupported compression type for: " + norm;
    return false;
}

bool MyRomVfs::ReadText(std::string_view rel_path, std::string& out_text, std::string* out_error) const {
    std::vector<uint8_t> bytes;
    if (!ReadAsset(rel_path, bytes, out_error)) return false;
    out_text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool MyRomVfs::GetAssetSpan(std::string_view rel_path, AssetSpan& out_span) const {
    if (!is_open_) return false;
    const std::string norm = NormalizePath(rel_path);
    if (is_dev_mode_) {
        const std::string full = root_path_ + "/" + norm;
        struct stat st{};
        if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
        out_span.fd = -1;
        out_span.abs_path = full;
        out_span.offset = 0;
        out_span.length = static_cast<uint64_t>(st.st_size);
        out_span.compression = CompressionType::None;
        out_span.is_dev_file = true;
        return true;
    }

    auto it = path_index_.find(norm);
    if (it == path_index_.end()) return false;
    const TocEntry& e = entries_[it->second];
    out_span.fd = fd_;
    out_span.abs_path.clear();
    out_span.offset = e.offset;
    out_span.length = e.compressed_size;
    out_span.compression = e.compression;
    out_span.is_dev_file = false;
    return true;
}

}  // namespace myengine
