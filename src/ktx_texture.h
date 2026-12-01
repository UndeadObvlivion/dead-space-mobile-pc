// Bounded KTX1 compressed texture parser and 64-bit FNV-1a raw upload identity
// for Reanimated-compatible HD texture packs.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "tex_decode.h"

namespace ktx {

constexpr std::uint32_t kMaxDimension = 8192;
constexpr std::uint32_t kMaxMipLevels = 14;  // up to 8192 -> 1

struct MipLevel {
    int w = 0;
    int h = 0;
    std::size_t offset = 0;
    std::uint32_t size = 0;
};

struct KtxFile {
    std::uint32_t internal_format = 0;
    int width = 0;
    int height = 0;
    std::vector<MipLevel> mips;
};

inline std::uint32_t rd32le(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
           (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

// 64-bit FNV-1a over little-endian (width, height, gl_format) followed by the
// tightly packed level-0 upload bytes.
inline std::uint64_t fnv1a_64_upload_hash(std::uint32_t width, std::uint32_t height, std::uint32_t gl_format,
                                          const std::uint8_t* data, std::size_t size) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    auto feed = [&](std::uint8_t b) {
        h ^= b;
        h *= 0x100000001b3ull;
    };
    auto feed32 = [&](std::uint32_t v) {
        feed(std::uint8_t(v & 0xFFu));
        feed(std::uint8_t((v >> 8) & 0xFFu));
        feed(std::uint8_t((v >> 16) & 0xFFu));
        feed(std::uint8_t((v >> 24) & 0xFFu));
    };
    feed32(width);
    feed32(height);
    feed32(gl_format);
    if (data) {
        for (std::size_t i = 0; i < size; ++i) feed(data[i]);
    }
    return h;
}

inline std::string hex16(std::uint64_t h) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

inline bool parse_hex16(const std::string& stem, std::uint64_t& out) {
    if (stem.size() != 16) return false;
    std::uint64_t v = 0;
    for (char ch : stem) {
        std::uint64_t d = 0;
        if (ch >= '0' && ch <= '9') d = std::uint64_t(ch - '0');
        else if (ch >= 'a' && ch <= 'f') d = std::uint64_t(10 + (ch - 'a'));
        else if (ch >= 'A' && ch <= 'F') d = std::uint64_t(10 + (ch - 'A'));
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

inline std::uint32_t block_size_bytes(std::uint32_t internal_format) {
    switch (internal_format) {
    case tex_decode::k_ETC1_RGB8:
    case tex_decode::k_ETC2_RGB8:
    case tex_decode::k_ATC_RGB:
        return 8u;
    case tex_decode::k_ETC2_RGBA8:
    case tex_decode::k_ATC_RGBA_EXPLICIT:
    case tex_decode::k_ATC_RGBA_INTERP:
        return 16u;
    default:
        return 0u;
    }
}

inline std::uint64_t expected_level_bytes(std::uint32_t internal_format, std::uint32_t w, std::uint32_t h) {
    const std::uint32_t bpb = block_size_bytes(internal_format);
    if (!bpb || !w || !h) return 0;
    return ((std::uint64_t(w) + 3u) / 4u) * ((std::uint64_t(h) + 3u) / 4u) * std::uint64_t(bpb);
}

inline bool parse_ktx1(const std::uint8_t* bytes, std::size_t size, KtxFile& out) {
    out = {};
    static constexpr std::uint8_t kMagic[12] = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    if (!bytes || size < 64 || std::memcmp(bytes, kMagic, 12) != 0) return false;
    if (rd32le(bytes + 12) != 0x04030201u) return false;  // little-endian only
    const std::uint32_t gl_type = rd32le(bytes + 16);
    const std::uint32_t gl_format = rd32le(bytes + 24);
    const std::uint32_t gl_internal_format = rd32le(bytes + 28);
    const std::uint32_t width = rd32le(bytes + 36);
    const std::uint32_t height = rd32le(bytes + 40);
    const std::uint32_t depth = rd32le(bytes + 44);
    const std::uint32_t array_elems = rd32le(bytes + 48);
    const std::uint32_t faces = rd32le(bytes + 52);
    const std::uint32_t raw_mips = rd32le(bytes + 56);
    const std::uint32_t kv_bytes = rd32le(bytes + 60);

    if (gl_type != 0 || gl_format != 0) return false;  // compressed KTX1 only
    if (block_size_bytes(gl_internal_format) == 0) return false;
    if (width == 0 || height == 0 || width > kMaxDimension || height > kMaxDimension) return false;
    if (depth > 1 || array_elems > 1 || faces != 1) return false;
    const std::uint32_t num_mips = raw_mips == 0 ? 1u : raw_mips;
    if (num_mips > kMaxMipLevels) return false;
    if (kv_bytes > size - 64) return false;

    std::size_t pos = 64u + kv_bytes;
    out.internal_format = gl_internal_format;
    out.width = int(width);
    out.height = int(height);
    out.mips.reserve(num_mips);

    std::uint32_t mw = width, mh = height;
    for (std::uint32_t level = 0; level < num_mips; ++level) {
        if (pos + 4 > size) {
            out = {};
            return false;
        }
        const std::uint32_t img_size = rd32le(bytes + pos);
        pos += 4;
        const std::uint64_t expected = expected_level_bytes(gl_internal_format, mw, mh);
        if (expected == 0 || img_size < expected || img_size > size - pos) {
            out = {};
            return false;
        }
        out.mips.push_back({int(mw), int(mh), pos, img_size});
        const std::size_t padded = (std::size_t(img_size) + 3u) & ~std::size_t(3u);
        if (padded > size - pos) {
            if (level + 1 < num_mips) {
                out = {};
                return false;
            }
            pos += img_size;
        } else {
            pos += padded;
        }
        mw = std::max(1u, mw >> 1);
        mh = std::max(1u, mh >> 1);
    }
    return !out.mips.empty();
}

inline bool decode_level(const std::uint8_t* file_bytes, const KtxFile& ktx, std::size_t level_idx,
                         std::vector<std::uint8_t>& rgba_out) {
    if (!file_bytes || level_idx >= ktx.mips.size()) return false;
    const MipLevel& m = ktx.mips[level_idx];
    const std::uint8_t* src = file_bytes + m.offset;
    switch (ktx.internal_format) {
    case tex_decode::k_ETC1_RGB8:
    case tex_decode::k_ETC2_RGB8:
        rgba_out = tex_decode::decode_etc2(src, m.w, m.h, false);
        return true;
    case tex_decode::k_ETC2_RGBA8:
        rgba_out = tex_decode::decode_etc2(src, m.w, m.h, true);
        return true;
    case tex_decode::k_ATC_RGB:
    case tex_decode::k_ATC_RGBA_EXPLICIT:
    case tex_decode::k_ATC_RGBA_INTERP:
        rgba_out = tex_decode::decode_atc(ktx.internal_format, src, m.w, m.h);
        return true;
    default:
        return false;
    }
}

}  // namespace ktx
