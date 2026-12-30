#include "texture_codec.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace texcodec {

namespace {

using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;

constexpr u32 k_ATC_RGB = 0x8C92, k_ATC_RGBA_EXPLICIT = 0x8C93, k_ATC_RGBA_INTERP = 0x87EE;
constexpr u32 k_ETC1_RGB = 0x8D64, k_ETC2_RGB = 0x9274, k_ETC2_RGBA = 0x9278;
constexpr u32 k_DXT1_RGB = 0x83F0, k_DXT1_RGBA = 0x83F1, k_DXT3 = 0x83F2, k_DXT5 = 0x83F3;
constexpr u32 k_PVRTC4_RGB = 0x8C00, k_PVRTC2_RGB = 0x8C01, k_PVRTC4_RGBA = 0x8C02, k_PVRTC2_RGBA = 0x8C03;

// ETC2 RGB block (superset of ETC1: adds T, H and planar modes). out: 16 x RGBA, row-major.
void decode_etc2_color(const u8* b, u8* out) {
    static const int etc1_tbl[8][4] = {{2, 8, -2, -8}, {5, 17, -5, -17}, {9, 29, -9, -29}, {13, 42, -13, -42},
                                       {18, 60, -18, -60}, {24, 80, -24, -80}, {33, 106, -33, -106},
                                       {47, 183, -47, -183}};
    static const int dist[8] = {3, 6, 11, 16, 23, 32, 41, 64};
    u32 hi = (u32(b[0]) << 24) | (u32(b[1]) << 16) | (u32(b[2]) << 8) | b[3];
    u32 lo = (u32(b[4]) << 24) | (u32(b[5]) << 16) | (u32(b[6]) << 8) | b[7];
    auto cl = [](int v) { return v < 0 ? 0 : v > 255 ? 255 : v; };
    auto idx = [&](int x, int y) {
        int i = x * 4 + y;
        return int(((lo >> i) & 1) | (((lo >> (i + 16)) & 1) << 1));
    };
    auto put = [&](int x, int y, int r, int g, int bl) {
        u8* p = out + (y * 4 + x) * 4;
        p[0] = u8(cl(r));
        p[1] = u8(cl(g));
        p[2] = u8(cl(bl));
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
void decode_eac_alpha(const u8* b, u8* out) {
    static const int tbl[16][8] = {
        {-3, -6, -9, -15, 2, 5, 8, 14}, {-3, -7, -10, -13, 2, 6, 9, 12}, {-2, -5, -8, -13, 1, 4, 7, 12},
        {-2, -4, -6, -13, 1, 3, 5, 12}, {-3, -6, -8, -12, 2, 5, 7, 11}, {-3, -7, -9, -11, 2, 6, 8, 10},
        {-4, -7, -8, -11, 3, 6, 7, 10}, {-3, -5, -8, -11, 2, 4, 7, 10}, {-2, -6, -8, -10, 1, 5, 7, 9},
        {-2, -5, -8, -10, 1, 4, 7, 9},  {-2, -4, -8, -10, 1, 3, 7, 9},  {-2, -5, -7, -10, 1, 4, 6, 9},
        {-3, -4, -7, -10, 2, 3, 6, 9},  {-1, -2, -3, -10, 0, 1, 2, 9},  {-4, -6, -8, -9, 3, 5, 7, 8},
        {-3, -5, -7, -9, 2, 4, 6, 8}};
    int base = b[0], mult = b[1] >> 4;
    const int* t = tbl[b[1] & 15];
    u64 bits = 0;
    for (int i = 0; i < 6; i++) bits = (bits << 8) | b[2 + i];
    for (int x = 0; x < 4; x++)
        for (int y = 0; y < 4; y++) {
            int i = x * 4 + y;
            int v = base + t[(bits >> (45 - 3 * i)) & 7] * mult;
            out[(y * 4 + x) * 4 + 3] = u8(v < 0 ? 0 : v > 255 ? 255 : v);
        }
}

// AMD/Qualcomm ATC (ATITC). Color block: c0 = method bit + RGB555, c1 = RGB565, 2-bit indices.
void decode_atc_color(const u8* b, u8* out /* 16 x RGBA */) {
    u32 c0 = b[0] | (b[1] << 8), c1 = b[2] | (b[3] << 8);
    auto e5 = [](u32 v) { return int((v << 3) | (v >> 2)); };
    auto e6 = [](u32 v) { return int((v << 2) | (v >> 4)); };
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
    u32 idx = b[4] | (b[5] << 8) | (b[6] << 16) | (u32(b[7]) << 24);
    for (int i = 0; i < 16; i++) {
        int s = (idx >> (2 * i)) & 3;
        out[i * 4 + 0] = u8(col[s][0]);
        out[i * 4 + 1] = u8(col[s][1]);
        out[i * 4 + 2] = u8(col[s][2]);
        out[i * 4 + 3] = 255;
    }
}

// DXT5-style interpolated alpha block
void decode_interp_alpha(const u8* b, u8* out) {
    int a0 = b[0], a1 = b[1];
    int pal[8] = {a0, a1};
    if (a0 > a1)
        for (int i = 1; i < 7; i++) pal[i + 1] = ((7 - i) * a0 + i * a1) / 7;
    else {
        for (int i = 1; i < 5; i++) pal[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        pal[6] = 0;
        pal[7] = 255;
    }
    u64 bits = 0;
    for (int i = 0; i < 6; i++) bits |= u64(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; i++) out[i * 4 + 3] = u8(pal[(bits >> (3 * i)) & 7]);
}

// 4 bits of alpha per texel (ATC "explicit" and DXT3)
void decode_explicit_alpha(const u8* b, u8* out) {
    for (int i = 0; i < 16; i++) out[i * 4 + 3] = u8(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
}

// S3TC/DXT color block: two RGB565 colors, 2-bit indices. DXT1 blocks with c0 <= c1 have a middle color and
// black (see-through with one_bit_alpha) in place of the two thirds.
void decode_dxt_color(const u8* b, u8* out, bool dxt1, bool one_bit_alpha) {
    const u32 c[2] = {u32(b[0] | (b[1] << 8)), u32(b[2] | (b[3] << 8))};
    int col[4][4];
    for (int i = 0; i < 2; i++) {
        const u32 r = c[i] >> 11, g = (c[i] >> 5) & 63, bl = c[i] & 31;
        col[i][0] = int((r << 3) | (r >> 2));
        col[i][1] = int((g << 2) | (g >> 4));
        col[i][2] = int((bl << 3) | (bl >> 2));
        col[i][3] = 255;
    }
    const bool thirds = !dxt1 || c[0] > c[1];
    for (int k = 0; k < 3; k++) {
        col[2][k] = thirds ? (2 * col[0][k] + col[1][k]) / 3 : (col[0][k] + col[1][k]) / 2;
        col[3][k] = thirds ? (col[0][k] + 2 * col[1][k]) / 3 : 0;
    }
    col[2][3] = 255;
    col[3][3] = thirds || !one_bit_alpha ? 255 : 0;
    const u32 idx = b[4] | (b[5] << 8) | (b[6] << 16) | (u32(b[7]) << 24);
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 4; k++) out[i * 4 + k] = u8(col[(idx >> (2 * i)) & 3][k]);
}

struct Format {
    int block;          // bytes per 4x4 block
    bool atc_or_etc2;   // one of the ATC labels
};

Format format(u32 f) {
    switch (f) {
    case k_ATC_RGB: return {8, true};
    case k_ATC_RGBA_EXPLICIT: case k_ATC_RGBA_INTERP: return {16, true};
    case k_ETC1_RGB: case k_ETC2_RGB: case k_DXT1_RGB: case k_DXT1_RGBA: return {8, false};
    case k_ETC2_RGBA: case k_DXT3: case k_DXT5: return {16, false};
    default: return {0, false};
    }
}

// one 4x4 block of any format but PVRTC
void decode_block(u32 f, const u8* b, bool real_atc, u8* out) {
    switch (f) {
    case k_DXT1_RGB: case k_DXT1_RGBA: return decode_dxt_color(b, out, true, f == k_DXT1_RGBA);
    case k_DXT3: decode_dxt_color(b + 8, out, false, false); return decode_explicit_alpha(b, out);
    case k_DXT5: decode_dxt_color(b + 8, out, false, false); return decode_interp_alpha(b, out);
    default: break;
    }
    const Format fm = format(f);
    const bool alpha = fm.block == 16;
    if (fm.atc_or_etc2 && real_atc) {
        decode_atc_color(b + (alpha ? 8 : 0), out);
        if (f == k_ATC_RGBA_EXPLICIT) decode_explicit_alpha(b, out);
        else if (alpha) decode_interp_alpha(b, out);
        return;
    }
    decode_etc2_color(b + (alpha ? 8 : 0), out);
    if (alpha) decode_eac_alpha(b, out);
}

// ---------------------------------------------------------------- PVRTC (version 1)
// A block is 64 bits: 32 of modulation, then two colors, A and B. Each color is the middle of its block in a
// small image that is stretched smoothly over the whole texture; the modulation mixes the two per texel.
// Blocks cover 4x4 texels (4 bits per texel) or 8x4 (2 bits), lie in Z order and wrap round at the edges.
bool pvrtc(u32 f) { return f >= k_PVRTC4_RGB && f <= k_PVRTC2_RGBA; }
bool pvrtc_2bit(u32 f) { return f == k_PVRTC2_RGB || f == k_PVRTC2_RGBA; }

struct PvrColor {
    int c[4];  // red, green, blue: 5 bits; alpha: 4 bits
};

// Color A (the low half; its lowest bit is the modulation mode, so opaque blue has 4 bits and see-through 3)
// or B (the high half).
PvrColor pvr_color(u32 word, bool second) {
    const u32 v = second ? word >> 16 : word & 0xfffe;
    auto widen4 = [](u32 x) { return int((x << 1) | (x >> 3)); };
    if (v & 0x8000) {
        const int blue = second ? int(v & 31) : widen4((v >> 1) & 15);
        return {{int((v >> 10) & 31), int((v >> 5) & 31), blue, 15}};
    }
    const u32 b3 = (v >> 1) & 7;
    const int blue = second ? widen4(v & 15) : int((b3 << 2) | (b3 >> 1));
    return {{widen4((v >> 8) & 15), widen4((v >> 4) & 15), blue, int((v >> 12) & 7) << 1}};
}

// position of block (x, y): the bits of both interleaved (y lowest), the rest of the longer side on top
size_t z_order(int x, int y, int bw, int bh) {
    size_t r = 0;
    int bit = 0;
    for (; (1 << bit) < std::min(bw, bh); bit++) {
        r |= size_t((y >> bit) & 1) << (2 * bit);
        r |= size_t((x >> bit) & 1) << (2 * bit + 1);
    }
    return r | size_t((bw > bh ? x : y) >> bit) << (2 * bit);
}

std::vector<u8> decode_pvrtc(u32 f, const u8* src, int w, int h) {
    auto pow2 = [](int v) { return v > 0 && (v & (v - 1)) == 0; };
    if (!pow2(w) || !pow2(h)) return {};
    const int xs = pvrtc_2bit(f) ? 8 : 4;  // block width
    const int tw = std::max(w, xs * 2), th = std::max(h, 8);  // (smaller images are the corner of a 2x2 block one)
    const int bw = tw / xs, bh = th / 4;

    std::vector<PvrColor> a(size_t(bw) * bh), b(a.size());
    std::vector<u8> mix(size_t(tw) * th);   // per texel: eighths of B; +16 = see-through
    std::vector<u8> fill(a.size());         // 2-bit blocks with every second texel left out: 1 all round, 2 left-right, 3 up-down
    constexpr u8 k_eighths[4] = {0, 3, 5, 8}, k_punch[4] = {0, 4, 4 + 16, 8};
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            const u8* p = src + z_order(bx, by, bw, bh) * 8;
            u32 mod, col;
            std::memcpy(&mod, p, 4);
            std::memcpy(&col, p + 4, 4);
            const size_t bi = size_t(by) * bw + bx;
            a[bi] = pvr_color(col, false);
            b[bi] = pvr_color(col, true);
            const bool mode = col & 1;
            auto texel = [&](int x, int y) -> u8& { return mix[size_t(by * 4 + y) * tw + bx * xs + x]; };
            if (xs == 4) {
                for (int i = 0; i < 16; i++) texel(i & 3, i >> 2) = (mode ? k_punch : k_eighths)[(mod >> (2 * i)) & 3];
            } else if (!mode) {
                for (int i = 0; i < 32; i++) texel(i & 7, i >> 3) = (mod >> i) & 1 ? 8 : 0;
            } else {
                // the lowest bit of the first and of a middle texel say how to fill the gaps; those texels
                // then have only their high bit, used twice
                fill[bi] = 1;
                if (mod & 1) {
                    fill[bi] = mod & (1u << 20) ? 3 : 2;
                    mod = (mod & ~(1u << 20)) | (((mod >> 21) & 1) << 20);
                }
                mod = (mod & ~1u) | ((mod >> 1) & 1);
                int i = 0;
                for (int y = 0; y < 4; y++)
                    for (int x = 0; x < 8; x++)
                        if (((x ^ y) & 1) == 0) texel(x, y) = k_eighths[(mod >> (2 * i++)) & 3];
            }
        }
    if (xs == 8)
        for (int y = 0; y < th; y++)
            for (int x = (y & 1) ^ 1; x < tw; x += 2) {
                const int how = fill[size_t(y / 4) * bw + x / 8];
                if (!how) continue;
                auto at = [&](int dx, int dy) { return int(mix[size_t((y + dy) & (th - 1)) * tw + ((x + dx) & (tw - 1))]); };
                const int lr = at(-1, 0) + at(1, 0), ud = at(0, -1) + at(0, 1);
                mix[size_t(y) * tw + x] = u8(how == 1 ? (lr + ud + 2) / 4 : how == 2 ? (lr + 1) / 2 : (ud + 1) / 2);
            }

    const bool alpha = f == k_PVRTC4_RGBA || f == k_PVRTC2_RGBA;
    std::vector<u8> img(size_t(w) * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const int px = (x - xs / 2) & (tw - 1), py = (y - 2) & (th - 1);  // (a block's colors sit at its middle)
            const int x0 = px / xs, y0 = py / 4, x1 = (x0 + 1) % bw, y1 = (y0 + 1) % bh, fx = px % xs, fy = py % 4;
            const size_t c[4] = {size_t(y0) * bw + x0, size_t(y0) * bw + x1, size_t(y1) * bw + x0, size_t(y1) * bw + x1};
            const int wt[4] = {(xs - fx) * (4 - fy), fx * (4 - fy), (xs - fx) * fy, fx * fy};
            const int m = mix[size_t(y) * tw + x], eighths = m & 15;
            u8* o = &img[(size_t(y) * w + x) * 4];
            for (int k = 0; k < 4; k++) {
                int va = 0, vb = 0;
                for (int i = 0; i < 4; i++) va += a[c[i]].c[k] * wt[i], vb += b[c[i]].c[k] * wt[i];
                // to 8 bits: the weights add up to 16 or 32, the colors have 5 bits and the alpha 4
                const int s = (xs == 8 ? 2 : 1) - (k == 3 ? 1 : 0), bits = k == 3 ? 4 : 5;
                auto widen = [&](int v) { return (v >> s) + (v >> (s + bits)); };
                o[k] = u8((widen(va) * (8 - eighths) + widen(vb) * eighths) >> 3);
            }
            if (!alpha) o[3] = 255;
            else if (m & 16) o[3] = 0;
        }
    return img;
}

}  // namespace

size_t data_size(u32 f, int w, int h) {
    if (w <= 0 || h <= 0) return 0;
    if (pvrtc(f)) {
        const bool two = pvrtc_2bit(f);
        return size_t(std::max(w, two ? 16 : 8)) * size_t(std::max(h, 8)) / (two ? 4 : 2);
    }
    return size_t((w + 3) / 4) * size_t((h + 3) / 4) * size_t(format(f).block);
}

size_t block_size(u32 f) { return pvrtc(f) ? 8 : size_t(format(f).block); }

bool atc_label(u32 f) { return format(f).atc_or_etc2; }

int guess_atc(u32 f, const u8* data, int w, int h) {
    const int bw = w / 4, bh = h / 4, size = format(f).block, off = size - 8;
    if (!atc_label(f) || bw < 4 || bh < 4) return 0;
    // How much the color jumps from one block to the next: a picture read with the wrong decoder is noise.
    // Some 500 pairs of neighbours from all over the image are plenty.
    const int step = std::max(1, bw * bh / 509);
    u64 jump[2] = {};
    for (int i = 0; i < bw * bh; i += step) {
        const int bx = std::min(i % bw, bw - 2), by = i / bw;
        const u8* b = data + (size_t(by) * ((w + 3) / 4) + bx) * size + off;
        for (int atc = 0; atc < 2; atc++) {
            u8 l[64], r[64];
            (atc ? decode_atc_color : decode_etc2_color)(b, l);
            (atc ? decode_atc_color : decode_etc2_color)(b + size, r);
            for (int y = 0; y < 4; y++)
                for (int k = 0; k < 3; k++) jump[atc] += u64(std::abs(int(l[(y * 4 + 3) * 4 + k]) - int(r[y * 16 + k])));
        }
    }
    if (jump[0] * 3 < jump[1] * 2) return -1;
    if (jump[1] * 3 < jump[0] * 2) return 1;
    return 0;
}

std::vector<u8> decode(u32 f, const u8* src, int w, int h, bool real_atc) {
    if (pvrtc(f)) return decode_pvrtc(f, src, w, h);
    const int size = format(f).block, bw = (w + 3) / 4, bh = (h + 3) / 4;
    std::vector<u8> img(size_t(w) * h * 4);
    u8 blk[64];
    for (int by = 0; by < bh; by++)
        for (int bx = 0; bx < bw; bx++) {
            decode_block(f, src + (size_t(by) * bw + bx) * size, real_atc, blk);
            const int nx = std::min(4, w - bx * 4), ny = std::min(4, h - by * 4);
            for (int y = 0; y < ny; y++) std::memcpy(&img[(size_t(by * 4 + y) * w + bx * 4) * 4], &blk[y * 16], size_t(nx) * 4);
        }
    return img;
}

}  // namespace texcodec
