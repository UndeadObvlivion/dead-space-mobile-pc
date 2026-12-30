#include "app_icon.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "log.h"
#include "texture_codec.h"

namespace app_icon {

namespace fs = std::filesystem;

namespace {

fs::path path_of(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

// RGBA, 0..1, colour multiplied by alpha, rows from the top
struct Img {
    int w = 0, h = 0;
    std::vector<float> p;
    Img() = default;
    Img(int w_, int h_) : w(w_), h(h_), p(size_t(w_) * size_t(h_) * 4) {}
    float* at(int x, int y) { return &p[(size_t(y) * size_t(w) + size_t(x)) * 4]; }
    const float* at(int x, int y) const { return &p[(size_t(y) * size_t(w) + size_t(x)) * 4]; }
};

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0] | (p[1] << 8) | (p[2] << 16)) | (uint32_t(p[3]) << 24); }

// The picture of the given size in one of the game's texture files (.m3g): its header has a format byte
// (0x79 = labelled ATC with alpha, see gles.cpp), width and height, then come the byte count and the data.
bool load(const fs::path& file, int w, int h, Img& out) {
    std::ifstream f(file, std::ios::binary);
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
    const uint32_t kLabel = 0x87EE;  // GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD
    const size_t need = texcodec::data_size(kLabel, w, h);
    for (size_t p = 0; need && p + 28 < d.size() && p < 4096; p++) {
        if (d[p] != 0x79 || d[p + 1] || rd32(&d[p + 2]) != uint32_t(w) || rd32(&d[p + 6]) != uint32_t(h)) continue;
        for (size_t q = p + 10; q < p + 24; q++) {
            const size_t size = rd32(&d[q]);
            if (size < need || size > need * 3 / 2 || size > d.size() - q - 4) continue;  // (with its smaller copies)
            const uint8_t* data = &d[q + 4];
            const auto px = texcodec::decode(kLabel, data, w, h, texcodec::guess_atc(kLabel, data, w, h) == 1);
            if (px.size() < size_t(w) * size_t(h) * 4) return false;
            out = Img(w, h);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {  // (stored bottom row first)
                    const uint8_t* s = &px[(size_t(h - 1 - y) * size_t(w) + size_t(x)) * 4];
                    float* o = out.at(x, y);
                    o[3] = float(s[3]) / 255;
                    for (int c = 0; c < 3; c++) o[c] = float(s[c]) / 255 * o[3];
                }
            return true;
        }
    }
    return false;
}

// The part (cx, cy, cw, ch) of s as a W x H picture.
Img cut(const Img& s, float cx, float cy, float cw, float ch, int W, int H) {
    Img r(W, H);
    const int n = std::max(1, int(std::ceil(cw / float(W))) * 2);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int k = 0; k < n * n; k++) {
                const float fx = cx + (float(x) + (float(k % n) + .5f) / float(n)) * cw / float(W) - .5f;
                const float fy = cy + (float(y) + (float(k / n) + .5f) / float(n)) * ch / float(H) - .5f;
                const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
                const float tx = fx - float(x0), ty = fy - float(y0);
                for (int b = 0; b < 4; b++) {
                    const float* q = s.at(std::clamp(x0 + (b & 1), 0, s.w - 1), std::clamp(y0 + (b >> 1), 0, s.h - 1));
                    const float part = ((b & 1) ? tx : 1 - tx) * ((b >> 1) ? ty : 1 - ty) / float(n * n);
                    for (int c = 0; c < 4; c++) r.at(x, y)[c] += q[c] * part;
                }
            }
    return r;
}

const int kBig = 512;

// The wallpaper's figure, head and shoulders, with the title across the middle.
bool compose(const std::string& assets, Img& icon) {
    const fs::path dir = path_of(assets) / "published" / "texturepacks_ui";
    Img wall, logo;
    if (!load(dir / "wallpaper13.m3g", 1024, 1024, wall) || !load(dir / "splash_deadspace.m3g", 1024, 256, logo)) return false;
    icon = cut(wall, 14, 60, 418, 418, kBig, kBig);  // (the wallpaper's own title starts at x = 436)
    const Img title = cut(logo, 100, 0, 600, 220, kBig, 188);
    const int top = 222;
    for (int y = 0; y < kBig; y++)
        for (int x = 0; x < kBig; x++) {
            float* o = icon.at(x, y);
            // (darker behind the title, so that it reads)
            const float off = (float(y) - float(top + 94)) / 90, dim = 1 - .5f * std::exp(-off * off);
            for (int c = 0; c < 3; c++) o[c] *= dim;
            o[3] = 1;
            if (y < top || y >= top + title.h) continue;
            const float* t = title.at(x, y - top);
            for (int c = 0; c < 3; c++) o[c] = t[c] + o[c] * (1 - t[3]);
        }
    return true;
}

// The finished icon in one size, with round corners: 8-bit BGRA, rows from the bottom (as icon files want it).
std::vector<uint8_t> finish(const Img& icon, int size) {
    const Img s = cut(icon, 0, 0, kBig, kBig, size, size);
    std::vector<uint8_t> out(size_t(size) * size_t(size) * 4);
    const float half = float(size) / 2, r = float(size) * .16f;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            const float dx = std::max(std::fabs(float(x) + .5f - half) - half + r, 0.f), dy = std::max(std::fabs(float(y) + .5f - half) - half + r, 0.f);
            uint8_t* o = &out[(size_t(size - 1 - y) * size_t(size) + size_t(x)) * 4];
            for (int c = 0; c < 3; c++) o[2 - c] = uint8_t(std::clamp(s.at(x, y)[c], 0.f, 1.f) * 255 + .5f);
            o[3] = uint8_t(std::clamp(r + .5f - std::hypot(dx, dy), 0.f, 1.f) * 255 + .5f);
        }
    return out;
}

void put(std::vector<uint8_t>& v, uint32_t x, int bytes) {
    for (int i = 0; i < bytes; i++) v.push_back(uint8_t(x >> (8 * i)));
}

}  // namespace

std::string make(const std::string& gamedata, const std::string& assets) {
    std::error_code ec;
    const std::string name = gamedata + "/icon.ico";
    const fs::path file = path_of(name);
    if (fs::exists(file, ec)) return name;
    Img icon;
    if (!compose(assets, icon)) {
        LOGW("icon: the pictures for it are not in the game data");
        return "";
    }
    const int sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    std::vector<uint8_t> head, body;
    put(head, 0, 2), put(head, 1, 2), put(head, uint32_t(std::size(sizes)), 2);
    for (int s : sizes) {
        const uint32_t mask = uint32_t((s + 31) / 32 * 4 * s), pixels = uint32_t(s * s * 4);
        put(head, uint32_t(s & 255), 1), put(head, uint32_t(s & 255), 1), put(head, 0, 2), put(head, 1, 2), put(head, 32, 2);
        put(head, 40 + pixels + mask, 4), put(head, uint32_t(6 + 16 * std::size(sizes) + body.size()), 4);
        put(body, 40, 4), put(body, uint32_t(s), 4), put(body, uint32_t(s * 2), 4), put(body, 1, 2), put(body, 32, 2);
        put(body, 0, 4), put(body, pixels + mask, 4), put(body, 0, 4), put(body, 0, 4), put(body, 0, 4), put(body, 0, 4);
        const auto px = finish(icon, s);
        body.insert(body.end(), px.begin(), px.end());
        body.insert(body.end(), mask, 0);  // (the old 1-bit mask: unused with alpha)
    }
    head.insert(head.end(), body.begin(), body.end());
    fs::create_directories(file.parent_path(), ec);
    std::ofstream o(file, std::ios::binary);
    o.write(reinterpret_cast<const char*>(head.data()), std::streamsize(head.size()));
    o.close();
    if (!o) {
        fs::remove(file, ec);
        return "";
    }
    LOGI("icon: made %s", name.c_str());
    return name;
}

}  // namespace app_icon
