#pragma once

#include <cstdint>
#include <string>
#include <vector>

// One embedded cover image and its MIME type ("image/jpeg", "image/png", ...;
// empty when it cannot be determined from the tag or the image signature).
struct ArtworkBlob {
    std::vector<uint8_t> data;
    std::wstring mime;
};

// Extracts embedded cover art from the file headers (no audio decoding).
// Supported containers:
//   - ID3v2.2/2.3/2.4 APIC / PIC frames (MP3, AAC, WAV/AIFF ID3 chunks)
//   - FLAC PICTURE metadata blocks
//   - Ogg Vorbis / Opus METADATA_BLOCK_PICTURE comments (base64)
//   - MP4 / M4A moov/udta/meta/ilst/covr and moov/meta/ilst/covr
// Front covers (picture type 3) are preferred over other picture types.
// Reads are bounded (12 MiB max image, 64 MiB max scanned per call), never
// throws. Returns false and leaves out cleared when no artwork is found, the
// file cannot be read, or the embedded data is corrupt/unsupported.
bool extract_embedded_artwork(const std::wstring& path, ArtworkBlob& out);

// Finds a conventional sidecar cover image in the track's own folder.
// Candidate names (case-insensitive, in preference order):
//   cover.jpg, cover.jpeg, cover.png, folder.jpg, folder.jpeg, folder.png,
//   front.jpg, front.jpeg, front.png, album.jpg, album.png, albumart.jpg,
//   albumart.png, thumb.jpg
// Directories, hidden/system entries and empty files are skipped. Returns
// true with the full path (actual on-disk casing) of the best match; clears
// out_image_path and returns false when nothing matches. Never throws.
bool find_sidecar_artwork(const std::wstring& track_path, std::wstring& out_image_path);

// Maps a sidecar image extension (.jpg/.jpeg/.png, case-insensitive) to its
// MIME type. Returns false and clears mime for any other extension.
bool artwork_mime_from_extension(const std::wstring& path, std::wstring& mime);
