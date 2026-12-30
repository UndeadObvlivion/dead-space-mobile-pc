#include "pad_icons.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <mutex>

#include "config.h"
#include "cpu.h"
#include "elf_loader.h"
#include "guest_util.h"
#include "log.h"
#include "pad_icons_png.h"  // generated from pad_icons.png (CMakeLists.txt)
#include "texpack.h"

namespace pad_icons {

namespace {

constexpr unsigned kFirst = 0xE000, kRow = 32;  // character = kFirst + family * kRow + button
constexpr int kCell = 128;                      // pixels per button in pad_icons.png (tools/make_pad_icons.py)
constexpr float kSize = 2.05f;                  // height of a cell, in heights of a capital letter
constexpr float kGap = 0.12f;                   // space on both sides of a picture, likewise

// The part of the cell that has something in it, left to right.
struct Icon {
    int x0 = 0, x1 = 0;
};
texpack::Image g_png;
Icon g_icons[FAMILIES][BUTTONS];

u8 at(int family, int button, int x, int y) { return g_png.px[(size_t(family * kCell + y) * size_t(g_png.w) + size_t(button * kCell + x)) * 4]; }

bool find(unsigned ch, int& family, int& button) {
    if (ch < kFirst || ch >= kFirst + FAMILIES * kRow) return false;
    family = int((ch - kFirst) / kRow), button = int((ch - kFirst) % kRow);
    return button < BUTTONS && g_png.w && g_icons[family][button].x1 > 0;
}

// Where icons were drawn, by page. The game empties a full page and starts again: what is no longer there is dropped.
struct Drawn {
    unsigned ch;
    int x, y, w, h;  // y from the top
    std::vector<u8> alpha;
};
std::map<u32, std::vector<Drawn>> g_drawn;
std::mutex g_drawn_lock;
bool still_there(const Drawn& d, u32 page, int size) {
    const u8* px = mem::ptr<u8>(page);
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            const int tx = d.x + x, ty = size - 1 - (d.y + y);
            if (tx >= 0 && tx < size && ty >= 0 && ty < size && px[ty * size + tx] != d.alpha[size_t(y * d.w + x)]) return false;
        }
    return true;
}

float f32(u32 a) { return std::bit_cast<float>(mem::r32(a)); }

// ---- im::FontUIFont. A font has one size; measured once against its capital H.
struct Metrics {
    float cap = 0;
    int height = 0;  // of the picture's cell
};
u32 fn_box = 0, fn_width = 0, fn_pixels = 0;
Metrics metrics(u32 font) {
    static std::map<u32, Metrics> known;  // by the font's id
    static u32 fn_id = elf::find("_ZNK2im10FontUIFont5getIDEv"), rect = mem::heap_alloc(16);
    Metrics& m = known[cpu::call(fn_id, {font})];
    if (m.height == 0) {
        cpu::call(fn_box, {rect, font, 'H'});  // {left, top (up is negative), width, height}
        m.cap = f32(rect + 12);
        m.height = std::max(1, int(std::lround(m.cap * kSize)));
    }
    return m;
}
int width_of(int family, int button, int height) {
    const Icon& i = g_icons[family][button];
    return std::max(1, int(std::ceil(float(i.x1 - i.x0) * float(height) / float(kCell))));
}

// float measureCharAdvance(wchar_t)
void on_advance(cpu::Ctx& c) {
    int family, button;
    if (!find(c.reg(1) & 0xffff, family, button)) return;
    const Metrics m = metrics(c.reg(0));
    cpu::skip_function(c, std::bit_cast<u32>(float(width_of(family, button, m.height)) + 2 * kGap * m.cap));
}
// Rectangle measureCharBoundingBox(wchar_t): r0 = result
void on_box(cpu::Ctx& c) {
    const u32 out = c.reg(0);
    int family, button;
    if (!find(c.reg(2) & 0xffff, family, button)) return;
    const Metrics m = metrics(c.reg(1));
    const float box[4] = {kGap * m.cap, -std::round(m.cap * 0.5f + float(m.height) * 0.5f), float(width_of(family, button, m.height)), float(m.height)};
    for (int i = 0; i < 4; i++) mem::w32(out + 4 * u32(i), std::bit_cast<u32>(box[i]));
    cpu::skip_function(c, out);
}
// void drawChar(IGraphicsContext&, wchar_t, float x, float y): into a page of opacities, bottom row first
void on_draw(cpu::Ctx& c) {
    const unsigned ch = c.reg(2) & 0xffff;
    int family, button;
    if (!find(ch, family, button)) return;
    const u32 font = c.reg(0), context = c.reg(1);
    const int x0 = int(std::bit_cast<float>(c.reg(3))), y0 = int(f32(c.reg(13)));
    const Metrics m = metrics(font);
    int w = 0;
    std::vector<u8> alpha;
    picture(ch, m.height, w, alpha);
    const u32 holder = guest::vcall(context, 8), page = holder ? mem::r32(holder) : 0;
    if (page) {
        const int size = int(cpu::call(fn_width, {page}));  // (square)
        const u32 px = cpu::call(fn_pixels, {page, 0});
        if (px) {
            std::lock_guard lk(g_drawn_lock);
            g_drawn[px].push_back({ch, x0, y0, w, m.height, alpha});
        }
        for (int y = 0; px && y < m.height; y++)
            for (int x = 0; x < w; x++) {
                const int tx = x0 + x, ty = size - 1 - (y0 + y);
                if (tx >= 0 && tx < size && ty >= 0 && ty < size) mem::w8(px + u32(ty) * u32(size) + u32(tx), alpha[size_t(y * w + x)]);
            }
    }
    cpu::skip_function(c, 0);
}

}  // namespace

bool ready() { return g_png.w != 0; }

std::string text(Family family, int button) {
    if (g_icons[family][button].x1 == 0) return {};
    const unsigned ch = kFirst + unsigned(family) * kRow + unsigned(button);
    return {char(0xE0 | ch >> 12), char(0x80 | (ch >> 6 & 63)), char(0x80 | (ch & 63))};
}

bool picture(unsigned ch, int height, int& width, std::vector<u8>& alpha) {
    int family, button;
    if (height < 1 || !find(ch, family, button)) return false;
    const Icon& i = g_icons[family][button];
    width = width_of(family, button, height);
    alpha.assign(size_t(width) * size_t(height), 0);
    const float k = float(kCell) / float(height);  // each pixel is the average of what it covers
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const float sx = float(i.x0) + float(x) * k, sy = float(y) * k;
            float sum = 0, area = 0;
            for (int v = int(sy); v < std::max(int(std::ceil(sy + k)), int(sy) + 1); v++)
                for (int u = int(sx); u < std::max(int(std::ceil(sx + k)), int(sx) + 1); u++) {
                    const float part = std::max(0.0f, std::min(float(u + 1), sx + k) - std::max(float(u), sx)) *
                                       std::max(0.0f, std::min(float(v + 1), sy + k) - std::max(float(v), sy));
                    area += part;
                    if (u < i.x1 && v < kCell) sum += part * float(at(family, button, u, v));
                }
            alpha[size_t(y * width + x)] = area > 0 ? u8(std::lround(sum / area)) : 0;
        }
    return true;
}

int page_scale(u32 page, int size) {
    std::lock_guard lk(g_drawn_lock);
    auto it = g_drawn.find(page);
    if (it == g_drawn.end()) return 1;
    std::erase_if(it->second, [&](const Drawn& d) { return !still_there(d, page, size); });
    if (it->second.empty()) return g_drawn.erase(it), 1;
    return std::clamp((g_config.screen_h + 319) / 320, 1, 5);  // (the menus are 320 high; 5: all the pictures have)
}

std::vector<u8> sharp_rows(u32 page, int size, int scale, int y0, int y1) {
    std::vector<u8> low(mem::ptr<u8>(page), mem::ptr<u8>(page) + size_t(size) * size_t(size));
    std::lock_guard lk(g_drawn_lock);
    const auto& drawn = g_drawn[page];
    for (auto& d : drawn)
        for (int y = 0; y < d.h; y++)
            for (int x = 0; x < d.w; x++)
                if (const int tx = d.x + x, ty = size - 1 - (d.y + y); tx >= 0 && tx < size && ty >= 0 && ty < size) low[size_t(ty * size + tx)] = 0;
    // the letters: what the graphics card's own smoothing makes of the small page
    const int n = size * scale;
    std::vector<int> from(static_cast<size_t>(n)), part(static_cast<size_t>(n));  // the texel before, and 1/256ths of the next
    for (int i = 0; i < n; i++) {
        const float at = std::clamp((float(i) + 0.5f) / float(scale) - 0.5f, 0.0f, float(size - 1));
        from[size_t(i)] = std::min(int(at), size - 2), part[size_t(i)] = int(std::lround((at - float(from[size_t(i)])) * 256));
    }
    std::vector<u8> out(size_t(n) * size_t(y1 - y0));
    for (int y = y0; y < y1; y++) {
        const u8 *a = &low[size_t(from[size_t(y)] * size)], *b = a + size;
        const int v = part[size_t(y)];
        u8* o = &out[size_t(y - y0) * size_t(n)];
        for (int x = 0; x < n; x++) {
            const int f = from[size_t(x)], u = part[size_t(x)];
            o[x] = u8(((a[f] * (256 - u) + a[f + 1] * u) * (256 - v) + (b[f] * (256 - u) + b[f + 1] * u) * v + 32768) >> 16);
        }
    }
    for (auto& d : drawn) {
        int w = 0;
        std::vector<u8> alpha;
        if (!picture(d.ch, d.h * scale, w, alpha)) continue;
        for (int y = 0; y < d.h * scale; y++)
            for (int x = 0; x < w; x++) {
                const int tx = d.x * scale + x, ty = n - 1 - (d.y * scale + y);
                if (tx >= 0 && tx < n && ty >= y0 && ty < y1) out[size_t(ty - y0) * size_t(n) + size_t(tx)] = alpha[size_t(y * w + x)];
            }
    }
    return out;
}

void install() {
    if (!texpack::decode_png(kPadIconsPng, sizeof kPadIconsPng, "controller icons", g_png) || g_png.w != kCell * BUTTONS || g_png.h != kCell * FAMILIES) {
        g_png = {};
        return LOGW("controller icons: cannot read the picture");
    }
    for (int f = 0; f < FAMILIES; f++)
        for (int b = 0; b < BUTTONS; b++) {
            Icon& i = g_icons[f][b];
            i.x0 = kCell;
            for (int y = 0; y < kCell; y++)
                for (int x = 0; x < kCell; x++)
                    if (at(f, b, x, y) > 8) i.x0 = std::min(i.x0, x), i.x1 = std::max(i.x1, x + 1);
        }
    fn_width = elf::find("_ZNK3m3g7Image2D8getWidthEv");
    fn_pixels = elf::find("_ZNK3m3g7Image2D13getMipMapDataEi");
    fn_box = elf::find("_ZNK2im10FontUIFont22measureCharBoundingBoxEw");
    const u32 advance = elf::find("_ZNK2im10FontUIFont18measureCharAdvanceEw"), draw = elf::find("_ZNK2im10FontUIFont8drawCharERNS_16IGraphicsContextEwff");
    if (!fn_width || !fn_pixels || !fn_box || !advance || !draw || !cpu::hook_entry(advance, "FontUIFont::measureCharAdvance", on_advance) ||
        !cpu::hook_entry(fn_box, "FontUIFont::measureCharBoundingBox", on_box) || !cpu::hook_entry(draw, "FontUIFont::drawChar", on_draw)) {
        g_png = {};
        LOGW("controller icons: the game's font functions were not found");
    }
}

}  // namespace pad_icons
