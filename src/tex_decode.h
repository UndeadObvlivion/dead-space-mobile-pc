// Shared software block decoders for ETC1/ETC2 and AMD/Qualcomm ATC textures.
// Used by both the GLES translation layer and optional HD KTX1 texture packs.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tex_decode {

constexpr std::uint32_t k_ETC1_RGB8 = 0x8D64;
constexpr std::uint32_t k_ETC2_RGB8 = 0x9274;
constexpr std::uint32_t k_ETC2_RGBA8 = 0x9278;
constexpr std::uint32_t k_ATC_RGB = 0x8C92;
constexpr std::uint32_t k_ATC_RGBA_EXPLICIT = 0x8C93;
constexpr std::uint32_t k_ATC_RGBA_INTERP = 0x87EE;

// ETC2 RGB block (superset of ETC1: adds T, H and planar modes). out: 16 x RGBA, row-major.
inline void decode_etc2_color(const std::uint8_t* b, std::uint8_t* out) {
    static const int etc1_tbl[8][4] = {{2, 8, -2, -8}, {5, 17, -5, -17}, {9, 29, -9, -29}, {13, 42, -13, -42},
                                       {18, 60, -18, -60}, {24, 80, -24, -80}, {33, 106, -33, -106},
                                       {47, 183, -47, -183}};
    static const int dist[8] = {3, 6, 11, 16, 23, 32, 41, 64};
    std::uint32_t hi = (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) | (std::uint32_t(b[2]) << 8) | b[3];
    std::uint32_t lo = (std::uint32_t(b[4]) << 24) | (std::uint32_t(b[5]) << 16) | (std::uint32_t(b[6]) << 8) | b[7];
    auto cl = [](int v) { return v < 0 ? 0 : v > 255 ? 255 : v; };
    auto idx = [&](int x, int y) {
        int i = x * 4 + y;
        return int(((lo >> i) & 1) | (((lo >> (i + 16)) & 1) << 1));
    };
    auto put = [&](int x, int y, int r, int g, int bl) {
        std::uint8_t* p = out + (y * 4 + x) * 4;
        p[0] = std::uint8_t(cl(r));
        p[1] = std::uint8_t(cl(g));
        p[2] = std::uint8_t(cl(bl));
        p[3] = 255;
    };
    bool diff = (hi >> 1) & 1, flip = hi & 1;
    int base[2][3];
    if (diff) {
        int r = (hi >> 27) & 31, g = (hi >> 19) & 31, bl = (hi >> 11) & 31;
        auto s3 = [](int v) { return v & 4 ? v - 8 : v; };
        int r2 = r + s3((hi >> 24) & 7), g2 = g + s3((hi >> 16) & 7), b2 = bl + s3((hi >> 8) & 7);
        if (r2 < 0 || r2 > 31) {  // T mode
            int R1 = int((((hi >> 27) & 3) << 2) | ((hi >> 24) & 3)), G1 = (hi >> 20) & 15, B1 = (hi >> 16) & 15;
            int R2 = (hi >> 12) & 15, G2 = (hi >> 8) & 15, B2 = (hi >> 4) & 15;
            int d = dist[(((hi >> 2) & 3) << 1) | (hi & 1)];
            int p[4][3] = {{R1 * 17, G1 * 17, B1 * 17}, {R2 * 17 + d, G2 * 17 + d, B2 * 17 + d},
                           {R2 * 17, G2 * 17, B2 * 17}, {R2 * 17 - d, G2 * 17 - d, B2 * 17 - d}};
            for (int x = 0; x < 4; x++)
                for (int y = 0; y < 4; y++) {
                    int* c = p[idx(x, y)];
                    put(x, y, c[0], c[1], c[2]);
                }
            return;
        }
        if (g2 < 0 || g2 > 31) {  // H mode
            int R1 = (hi >> 27) & 15, G1 = int((((hi >> 24) & 7) << 1) | ((hi >> 20) & 1));
            int B1 = int((((hi >> 19) & 1) << 3) | ((hi >> 15) & 7));
            int R2 = (hi >> 11) & 15, G2 = (hi >> 7) & 15, B2 = (hi >> 3) & 15;
            int o1 = (R1 << 8) | (G1 << 4) | B1, o2 = (R2 << 8) | (G2 << 4) | B2;
            int d = dist[(((hi >> 2) & 1) << 2) | ((hi & 1) << 1) | (o1 >= o2 ? 1 : 0)];
            int p[4][3] = {{R1 * 17 + d, G1 * 17 + d, B1 * 17 + d}, {R1 * 17 - d, G1 * 17 - d, B1 * 17 - d},
                           {R2 * 17 + d, G2 * 17 + d, B2 * 17 + d}, {R2 * 17 - d, G2 * 17 - d, B2 * 17 - d}};
            for (int x = 0; x < 4; x++)
                for (int y = 0; y < 4; y++) {
                    int* c = p[idx(x, y)];
                    put(x, y, c[0], c[1], c[2]);
                }
            return;
        }
        if (b2 < 0 || b2 > 31) {  // planar
            int R0 = (hi >> 25) & 63, G0 = int((((hi >> 24) & 1) << 6) | ((hi >> 17) & 63));
            int B0 = int((((hi >> 16) & 1) << 5) | (((hi >> 11) & 3) << 3) | ((hi >> 7) & 7));
            int RH = int((((hi >> 2) & 31) << 1) | (hi & 1)), GH = (lo >> 25) & 127, BH = (lo >> 19) & 63;
            int RV = (lo >> 13) & 63, GV = (lo >> 6) & 127, BV = lo & 63;
            auto e6 = [](int v) { return (v << 2) | (v >> 4); };
            auto e7 = [](int v) { return (v << 1) | (v >> 6); };
            int O[3] = {e6(R0), e7(G0), e6(B0)}, H[3] = {e6(RH), e7(GH), e6(BH)}, V[3] = {e6(RV), e7(GV), e6(BV)};
            for (int x = 0; x < 4; x++)
                for (int y = 0; y < 4; y++) {
                    int c[3];
                    for (int k = 0; k < 3; k++) c[k] = (x * (H[k] - O[k]) + y * (V[k] - O[k]) + 4 * O[k] + 2) >> 2;
                    put(x, y, c[0], c[1], c[2]);
                }
            return;
        }
        auto e5 = [](int v) { return (v << 3) | (v >> 2); };
        base[0][0] = e5(r); base[0][1] = e5(g); base[0][2] = e5(bl);
        base[1][0] = e5(r2); base[1][1] = e5(g2); base[1][2] = e5(b2);
    } else {
        base[0][0] = ((hi >> 28) & 15) * 17; base[1][0] = ((hi >> 24) & 15) * 17;
        base[0][1] = ((hi >> 20) & 15) * 17; base[1][1] = ((hi >> 16) & 15) * 17;
        base[0][2] = ((hi >> 12) & 15) * 17; base[1][2] = ((hi >> 8) & 15) * 17;
    }
    int t[2] = {int((hi >> 5) & 7), int((hi >> 2) & 7)};
    for (int x = 0; x < 4; x++)
        for (int y = 0; y < 4; y++) {
            int sub = flip ? (y >= 2) : (x >= 2);
            int m = etc1_tbl[t[sub]][idx(x, y)];
            put(x, y, base[sub][0] + m, base[sub][1] + m, base[sub][2] + m);
        }
}

// EAC alpha block (as used by ETC2 RGBA8)
inline void decode_eac_alpha(const std::uint8_t* b, std::uint8_t* out) {
    static const int tbl[16][8] = {
        {-3, -6, -9, -15, 2, 5, 8, 14}, {-3, -7, -10, -13, 2, 6, 9, 12}, {-2, -5, -8, -13, 1, 4, 7, 12},
        {-2, -4, -6, -13, 1, 3, 5, 12}, {-3, -6, -8, -12, 2, 5, 7, 11}, {-3, -7, -9, -11, 2, 6, 8, 10},
        {-4, -7, -8, -11, 3, 6, 7, 10}, {-3, -5, -8, -11, 2, 4, 7, 10}, {-2, -6, -8, -10, 1, 5, 7, 9},
        {-2, -5, -8, -10, 1, 4, 7, 9},  {-2, -4, -8, -10, 1, 3, 7, 9},  {-2, -5, -7, -10, 1, 4, 6, 9},
        {-3, -4, -7, -10, 2, 3, 6, 9},  {-1, -2, -3, -10, 0, 1, 2, 9},  {-4, -6, -8, -9, 3, 5, 7, 8},
        {-3, -5, -7, -9, 2, 4, 6, 8}};
    int base = b[0], mult = b[1] >> 4;
    const int* t = tbl[b[1] & 15];
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits = (bits << 8) | b[2 + i];
    for (int x = 0; x < 4; x++)
        for (int y = 0; y < 4; y++) {
            int i = x * 4 + y;
            int v = base + t[(bits >> (45 - 3 * i)) & 7] * mult;
            out[(y * 4 + x) * 4 + 3] = std::uint8_t(v < 0 ? 0 : v > 255 ? 255 : v);
        }
}

// rgba: 16-byte EAC+ETC2 blocks; otherwise 8-byte ETC2 (or ETC1) color blocks.
inline std::vector<std::uint8_t> decode_etc2(const std::uint8_t* src, int w, int h, bool rgba) {
    std::vector<std::uint8_t> img(std::size_t(w) * std::size_t(h) * 4);
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bsize = rgba ? 16 : 8;
    std::uint8_t blk[64];
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            const std::uint8_t* b = src + (std::size_t(by) * bw + bx) * bsize;
            decode_etc2_color(b + (rgba ? 8 : 0), blk);
            if (rgba) decode_eac_alpha(b, blk);
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    int px = bx * 4 + x, py = by * 4 + y;
                    if (px < w && py < h) std::memcpy(&img[(std::size_t(py) * w + px) * 4], &blk[(y * 4 + x) * 4], 4);
                }
        }
    return img;
}

// AMD/Qualcomm ATC (ATITC). Color block: c0 = method bit + RGB555, c1 = RGB565, 2-bit indices.
inline void decode_atc_color(const std::uint8_t* b, std::uint8_t* out /* 16 x RGBA */) {
    std::uint32_t c0 = b[0] | (b[1] << 8), c1 = b[2] | (b[3] << 8);
    auto e5 = [](std::uint32_t v) { return int((v << 3) | (v >> 2)); };
    auto e6 = [](std::uint32_t v) { return int((v << 2) | (v >> 4)); };
    int col[4][3];
    int a[3] = {e5((c0 >> 10) & 31), e5((c0 >> 5) & 31), e5(c0 & 31)};
    int z[3] = {e5((c1 >> 11) & 31), e6((c1 >> 5) & 63), e5(c1 & 31)};
    for (int k = 0; k < 3; k++) {
        if (!(c0 & 0x8000)) {
            col[0][k] = a[k];
            col[1][k] = (5 * a[k] + 3 * z[k]) / 8;
            col[2][k] = (3 * a[k] + 5 * z[k]) / 8;
            col[3][k] = z[k];
        } else {
            col[0][k] = 0;
            col[1][k] = std::max(0, a[k] - z[k] / 4);
            col[2][k] = a[k];
            col[3][k] = z[k];
        }
    }
    std::uint32_t idx = b[4] | (b[5] << 8) | (b[6] << 16) | (std::uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; i++) {
        int s = (idx >> (2 * i)) & 3;
        out[i * 4 + 0] = std::uint8_t(col[s][0]);
        out[i * 4 + 1] = std::uint8_t(col[s][1]);
        out[i * 4 + 2] = std::uint8_t(col[s][2]);
        out[i * 4 + 3] = 255;
    }
}

// DXT5-style interpolated alpha block
inline void decode_interp_alpha(const std::uint8_t* b, std::uint8_t* out) {
    int a0 = b[0], a1 = b[1];
    int pal[8] = {a0, a1};
    if (a0 > a1)
        for (int i = 1; i < 7; i++) pal[i + 1] = ((7 - i) * a0 + i * a1) / 7;
    else {
        for (int i = 1; i < 5; i++) pal[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        pal[6] = 0;
        pal[7] = 255;
    }
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= std::uint64_t(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; i++) out[i * 4 + 3] = std::uint8_t(pal[(bits >> (3 * i)) & 7]);
}

inline std::vector<std::uint8_t> decode_atc(std::uint32_t fmt, const std::uint8_t* src, int w, int h) {
    std::vector<std::uint8_t> img(std::size_t(w) * std::size_t(h) * 4);
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    int bsize = fmt == k_ATC_RGB ? 8 : 16;
    std::uint8_t blk[64];
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            const std::uint8_t* b = src + (std::size_t(by) * bw + bx) * bsize;
            decode_atc_color(b + (bsize - 8), blk);
            if (fmt == k_ATC_RGBA_EXPLICIT)
                for (int i = 0; i < 16; i++) blk[i * 4 + 3] = std::uint8_t(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
            else if (fmt == k_ATC_RGBA_INTERP)
                decode_interp_alpha(b, blk);
            for (int y = 0; y < 4; y++)
                for (int x = 0; x < 4; x++) {
                    int px = bx * 4 + x, py = by * 4 + y;
                    if (px < w && py < h) std::memcpy(&img[(std::size_t(py) * w + px) * 4], &blk[(y * 4 + x) * 4], 4);
                }
        }
    return img;
}

}  // namespace tex_decode
