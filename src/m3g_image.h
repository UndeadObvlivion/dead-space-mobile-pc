// Lightweight parser/decoder for IronMonkey IM-M3G and JSR-184 Image2D textures
// (uncompressed RGB/RGBA and iOS PVRTC1 4bpp RGB/RGBA).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "tex_decode.h"

namespace m3g_image {

constexpr std::uint8_t kFormatRgb = 99;          // 0x63: RGB888
constexpr std::uint8_t kFormatRgba = 100;        // 0x64: RGBA8888
constexpr std::uint8_t kFormatPvrtc4Rgb = 124;   // 0x7C: PVRTC1 4bpp RGB (with mip chain)
constexpr std::uint8_t kFormatPvrtc4Rgba = 125;  // 0x7D: PVRTC1 4bpp RGBA (with mip chain)

struct Image2D {
    std::uint8_t format = 0;
    bool is_mutable = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::size_t pixel_offset = 0;  // offset of level-0 pixel bytes within source buffer
    std::size_t pixel_bytes = 0;   // total pixel payload bytes (including any mip levels)
};

namespace detail {

inline bool read_u32(const std::uint8_t* data, std::size_t size, std::size_t& pos, std::uint32_t& out) {
    if (pos + 4 > size) return false;
    out = std::uint32_t(data[pos]) | (std::uint32_t(data[pos + 1]) << 8) | (std::uint32_t(data[pos + 2]) << 16) |
          (std::uint32_t(data[pos + 3]) << 24);
    pos += 4;
    return true;
}

}  // namespace detail

// Finds and parses the first Image2D object (type 10) inside an uncompressed IM-M3G or JSR-184 file.
inline bool parse_image2d(const std::uint8_t* data, std::size_t size, Image2D& out, std::string* err = nullptr) {
    static constexpr std::uint8_t kMagicIm[12] = {0xAB, 'I', 'M', '-', 'M', '3', 'G', 0xBB, '\r', '\n', 0x1A, '\n'};
    static constexpr std::uint8_t kMagicJsr[12] = {0xAB, 'J', 'S', 'R', '1', '8', '4', 0xBB, '\r', '\n', 0x1A, '\n'};
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    if (!data || size < 12) return fail("buffer too small for M3G header");
    if (std::memcmp(data, kMagicIm, 12) != 0 && std::memcmp(data, kMagicJsr, 12) != 0)
        return fail("unrecognized M3G magic");

    std::size_t sec_pos = 12;
    while (sec_pos + 13 <= size) {
        const std::uint8_t comp = data[sec_pos];
        std::size_t p = sec_pos + 1;
        std::uint32_t total_size = 0, uncomp_size = 0;
        if (!detail::read_u32(data, size, p, total_size) || !detail::read_u32(data, size, p, uncomp_size))
            return fail("truncated M3G section header");
        if (total_size < 13 || sec_pos + total_size > size) return fail("invalid M3G section size");
        if (comp == 0) {
            const std::size_t sec_end = sec_pos + total_size - 4;  // exclude trailing Adler-32
            std::size_t obj_pos = sec_pos + 9;
            while (obj_pos + 5 <= sec_end) {
                const std::uint8_t obj_type = data[obj_pos];
                std::size_t lp = obj_pos + 1;
                std::uint32_t obj_len = 0;
                if (!detail::read_u32(data, sec_end, lp, obj_len) || lp + obj_len > sec_end)
                    return fail("truncated M3G object");
                if (obj_type == 10) {  // Image2D
                    std::size_t ip = lp;
                    const std::size_t iend = lp + obj_len;
                    std::uint32_t user_id = 0, anim_tracks = 0, user_params = 0;
                    if (!detail::read_u32(data, iend, ip, user_id) ||
                        !detail::read_u32(data, iend, ip, anim_tracks))
                        return fail("truncated M3G Image2D Object3D header");
                    if (std::size_t(anim_tracks) * 4 > iend - ip) return fail("invalid Image2D animTrackCount");
                    ip += std::size_t(anim_tracks) * 4;
                    if (!detail::read_u32(data, iend, ip, user_params)) return fail("truncated Image2D userParamCount");
                    for (std::uint32_t u = 0; u < user_params; u++) {
                        std::uint32_t key = 0, plen = 0;
                        if (!detail::read_u32(data, iend, ip, key) || !detail::read_u32(data, iend, ip, plen) ||
                            plen > iend - ip)
                            return fail("truncated Image2D user parameter");
                        ip += plen;
                    }
                    if (ip + 10 > iend) return fail("truncated Image2D fields");
                    const std::uint8_t fmt = data[ip++];
                    const bool is_mut = data[ip++] != 0;
                    std::uint32_t w = 0, h = 0;
                    if (!detail::read_u32(data, iend, ip, w) || !detail::read_u32(data, iend, ip, h))
                        return fail("truncated Image2D dimensions");
                    if (is_mut) {
                        out = Image2D{fmt, true, w, h, 0, 0};
                        return true;
                    }
                    std::uint32_t pal_size = 0, pix_size = 0;
                    if (!detail::read_u32(data, iend, ip, pal_size) || pal_size > iend - ip)
                        return fail("truncated Image2D palette");
                    ip += pal_size;
                    if (!detail::read_u32(data, iend, ip, pix_size) || pix_size > iend - ip)
                        return fail("truncated Image2D pixel payload");
                    out = Image2D{fmt, false, w, h, ip, pix_size};
                    return true;
                }
                obj_pos = lp + obj_len;
            }
        }
        sec_pos += total_size;
    }
    return fail("no Image2D object found in M3G file");
}

// Decodes level-0 pixels of an Image2D into tightly packed RGBA8888 (width * height * 4 bytes).
inline bool decode_image2d_rgba(const std::uint8_t* data, std::size_t size, const Image2D& img,
                                std::vector<std::uint8_t>& rgba_out, std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    if (!data || img.is_mutable || img.width == 0 || img.height == 0)
        return fail("Image2D has no immutable pixel data");
    if (img.pixel_offset > size || img.pixel_bytes > size - img.pixel_offset)
        return fail("Image2D pixel range out of bounds");

    const std::uint8_t* px = data + img.pixel_offset;
    const std::size_t n_pix = std::size_t(img.width) * std::size_t(img.height);
    switch (img.format) {
    case kFormatRgb: {
        if (img.pixel_bytes < n_pix * 3) return fail("truncated RGB888 Image2D payload");
        rgba_out.resize(n_pix * 4);
        for (std::size_t i = 0; i < n_pix; i++) {
            rgba_out[i * 4 + 0] = px[i * 3 + 0];
            rgba_out[i * 4 + 1] = px[i * 3 + 1];
            rgba_out[i * 4 + 2] = px[i * 3 + 2];
            rgba_out[i * 4 + 3] = 255;
        }
        return true;
    }
    case kFormatRgba: {
        if (img.pixel_bytes < n_pix * 4) return fail("truncated RGBA8888 Image2D payload");
        rgba_out.assign(px, px + n_pix * 4);
        return true;
    }
    case kFormatPvrtc4Rgb:
    case kFormatPvrtc4Rgba: {
        const std::size_t need = tex_decode::pvrtc4_data_size(int(img.width), int(img.height));
        if (need == 0 || img.pixel_bytes < need) return fail("truncated PVRTC4 Image2D payload");
        rgba_out = tex_decode::decode_pvrtc4(px, int(img.width), int(img.height), img.format == kFormatPvrtc4Rgba);
        return !rgba_out.empty();
    }
    default:
        return fail("unsupported M3G Image2D pixel format");
    }
}

}  // namespace m3g_image
