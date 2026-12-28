#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Shared pure helpers for binary metadata / artwork parsers.
namespace media {

// ---------------------------------------------------------------------------
// Little / big endian readers
// ---------------------------------------------------------------------------
uint16_t rd16le(const uint8_t* p);
uint32_t rd32le(const uint8_t* p);
uint64_t rd64le(const uint8_t* p);
uint16_t rd16be(const uint8_t* p);
uint32_t rd32be(const uint8_t* p);
uint64_t rd64be(const uint8_t* p);

// ---------------------------------------------------------------------------
// ID3 syncsafe integers and header helpers
// ---------------------------------------------------------------------------
uint32_t syncsafe32(const uint8_t* p);
bool syncsafe_ok(const uint8_t* p, size_t n);

// Validates a 10-byte ID3v2 header (magic, version in [min_version,
// max_version], syncsafe size) and writes the total tag bytes including the
// 10-byte header and optional v2.4 footer.
bool id3v2_total_bytes(const uint8_t* header, uint8_t min_version, uint8_t max_version,
                       uint64_t& total);

// Advances pos past an optional ID3v2 extended header. Returns false when the
// extended header is corrupt or unsupported (v2.2 compression).
bool id3v2_skip_extended_header(const uint8_t* body_data, size_t body_size, uint8_t version,
                                uint8_t flags, size_t& pos);

// ---------------------------------------------------------------------------
// Generic tag text decoding helpers
// ---------------------------------------------------------------------------
std::wstring decode_latin1(const uint8_t* p, size_t n);
// Cuts at the first control character, strips a leading BOM and trims whitespace.
std::wstring sanitize_text(std::wstring value);
std::wstring decode_generic_text(const uint8_t* p, size_t n);

// ---------------------------------------------------------------------------
// Image MIME sniffing from magic bytes
// ---------------------------------------------------------------------------
std::wstring sniff_image_mime(const uint8_t* d, size_t n);

// ---------------------------------------------------------------------------
// Bounded file source: small files are cached, big files use offset reads
// ---------------------------------------------------------------------------
struct FileSourceOptions {
    bool track_mtime = false;    // populate mtime_unix() from the file timestamp
    bool limit_reads = false;    // charge every byte handed out against max_scan_bytes
    uint64_t max_scan_bytes = 0; // per-instance read budget when limit_reads is true
};

class FileSource {
public:
    explicit FileSource(FileSourceOptions options = {});
    FileSource(const FileSource&) = delete;
    FileSource& operator=(const FileSource&) = delete;
    ~FileSource();

    bool open(const std::wstring& path);

    uint64_t size() const { return size_; }
    int64_t mtime_unix() const { return mtime_; }

    size_t read(uint64_t offset, void* buffer, size_t n) const;
    bool read_exact(uint64_t offset, void* buffer, size_t n) const;
    std::vector<uint8_t> read_vec(uint64_t offset, size_t n) const;

private:
    bool read_raw(uint64_t offset, void* buffer, size_t n) const;

    FileSourceOptions options_;
    void* handle_ = nullptr;
    uint64_t size_ = 0;
    int64_t mtime_ = 0;
    bool cached_ = false;
    std::vector<uint8_t> full_;
    mutable uint64_t budget_used_ = 0;
};

// ---------------------------------------------------------------------------
// MP4 / ISO BMFF atom walker
// ---------------------------------------------------------------------------
struct Atom {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t header = 8;
    uint8_t type[4] = {0, 0, 0, 0};
    uint64_t payload() const { return offset + header; }
    uint64_t end() const { return offset + size; }
};

bool atom_type_is(const Atom& a, const char* type);
bool read_atom(const FileSource& src, uint64_t off, uint64_t limit, Atom& a);

template <typename Fn>
void for_each_child(const FileSource& src, uint64_t begin, uint64_t end, Fn&& fn)
{
    uint64_t off = begin;
    for (int guard = 0; guard < 100000 && off + 8 <= end; ++guard) {
        Atom a;
        if (!read_atom(src, off, end, a)) {
            return;
        }
        if (!fn(a)) {
            return;
        }
        if (a.size == 0) {
            return;
        }
        off += a.size;
    }
}

} // namespace media
