#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "fsb4.h"
#include "m3g_image.h"
#include "tex_decode.h"

namespace {

void wr32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(std::uint8_t(v & 0xFFu));
    buf.push_back(std::uint8_t((v >> 8) & 0xFFu));
    buf.push_back(std::uint8_t((v >> 16) & 0xFFu));
    buf.push_back(std::uint8_t((v >> 24) & 0xFFu));
}

void wr16(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(std::uint8_t(v & 0xFFu));
    buf.push_back(std::uint8_t((v >> 8) & 0xFFu));
}

std::uint32_t pack_opaque_a(int r5, int g5, int b4) {
    return 0x8000u | (std::uint32_t(r5 & 31) << 10) | (std::uint32_t(g5 & 31) << 5) | (std::uint32_t(b4 & 15) << 1);
}

std::uint32_t pack_opaque_b(int r5, int g5, int b5) {
    return (0x8000u | (std::uint32_t(r5 & 31) << 10) | (std::uint32_t(g5 & 31) << 5) | std::uint32_t(b5 & 31)) << 16;
}

std::uint32_t pack_trans_a(int a3, int r4, int g4, int b3) {
    return (std::uint32_t(a3 & 7) << 12) | (std::uint32_t(r4 & 15) << 8) | (std::uint32_t(g4 & 15) << 4) |
           (std::uint32_t(b3 & 7) << 1);
}

std::uint32_t pack_trans_b(int a3, int r4, int g4, int b4) {
    return ((std::uint32_t(a3 & 7) << 12) | (std::uint32_t(r4 & 15) << 8) | (std::uint32_t(g4 & 15) << 4) |
            std::uint32_t(b4 & 15)) << 16;
}

std::vector<std::uint8_t> build_m3g_image(std::uint8_t fmt, std::uint32_t w, std::uint32_t h,
                                          const std::vector<std::uint8_t>& pixels, bool with_user_param = false) {
    std::vector<std::uint8_t> obj;
    wr32(obj, 0);  // userID
    wr32(obj, 0);  // animTrackCount
    wr32(obj, with_user_param ? 1u : 0u);
    if (with_user_param) {
        wr32(obj, 42u);
        wr32(obj, 4u);
        obj.insert(obj.end(), {'t', 'e', 's', 't'});
    }
    obj.push_back(fmt);
    obj.push_back(0);  // immutable
    wr32(obj, w);
    wr32(obj, h);
    wr32(obj, 0);  // palette size
    wr32(obj, std::uint32_t(pixels.size()));
    obj.insert(obj.end(), pixels.begin(), pixels.end());

    std::vector<std::uint8_t> sec;
    sec.push_back(10);  // Image2D
    wr32(sec, std::uint32_t(obj.size()));
    sec.insert(sec.end(), obj.begin(), obj.end());

    static const std::uint8_t kMagic[12] = {0xAB, 'I', 'M', '-', 'M', '3', 'G', 0xBB, '\r', '\n', 0x1A, '\n'};
    std::vector<std::uint8_t> file(kMagic, kMagic + 12);
    file.push_back(0);  // uncompressed
    wr32(file, std::uint32_t(9 + sec.size() + 4));
    wr32(file, std::uint32_t(sec.size()));
    file.insert(file.end(), sec.begin(), sec.end());
    wr32(file, 0);  // dummy checksum
    return file;
}

void test_pvrtc4_basic_and_punchthrough() {
    // 8x8 = 2x2 blocks (32 bytes): solid red in A, solid blue in B.
    std::vector<std::uint8_t> raw;
    const std::uint32_t col_std = pack_opaque_a(31, 0, 0) | pack_opaque_b(0, 0, 31);
    const std::uint32_t mod_a = 0x00000000u;  // all 0 -> color A (red)
    for (int i = 0; i < 4; i++) {
        wr32(raw, mod_a);
        wr32(raw, col_std);
    }
    assert(tex_decode::pvrtc4_data_size(8, 8) == 32);
    assert(tex_decode::pvrtc4_data_size(4, 4) == 32);  // minimum 8x8 block grid
    auto img = tex_decode::decode_pvrtc4(raw.data(), 8, 8, false);
    assert(img.size() == 8 * 8 * 4);
    for (std::size_t i = 0; i < 64; i++) {
        assert(img[i * 4 + 0] == 255);
        assert(img[i * 4 + 1] == 0);
        assert(img[i * 4 + 2] == 0);
        assert(img[i * 4 + 3] == 255);
    }

    // All 3 -> color B (blue)
    raw.clear();
    for (int i = 0; i < 4; i++) {
        wr32(raw, 0xFFFFFFFFu);
        wr32(raw, col_std);
    }
    img = tex_decode::decode_pvrtc4(raw.data(), 8, 8, true);
    for (std::size_t i = 0; i < 64; i++) {
        assert(img[i * 4 + 0] == 0);
        assert(img[i * 4 + 1] == 0);
        assert(img[i * 4 + 2] == 255);
        assert(img[i * 4 + 3] == 255);
    }

    // Punch-through mode (bit 0 = 1) with modulation index 2 -> forced alpha=0 when has_alpha=true,
    // and alpha=255 when has_alpha=false.
    raw.clear();
    const std::uint32_t col_punch = col_std | 1u;
    const std::uint32_t mod_punch = 0xAAAAAAAAu;  // every 2-bit entry == 2
    for (int i = 0; i < 4; i++) {
        wr32(raw, mod_punch);
        wr32(raw, col_punch);
    }
    auto img_rgba = tex_decode::decode_pvrtc4(raw.data(), 8, 8, true);
    auto img_rgb = tex_decode::decode_pvrtc4(raw.data(), 8, 8, false);
    for (std::size_t i = 0; i < 64; i++) {
        assert(img_rgba[i * 4 + 0] >= 127 && img_rgba[i * 4 + 0] <= 128);
        assert(img_rgba[i * 4 + 2] >= 127 && img_rgba[i * 4 + 2] <= 128);
        assert(img_rgba[i * 4 + 3] == 0);
        assert(img_rgb[i * 4 + 3] == 255);
    }

    // Transparent endpoints (A3=4 -> A4=8 -> 136)
    raw.clear();
    const std::uint32_t col_trans = pack_trans_a(4, 15, 0, 0) | pack_trans_b(4, 15, 0, 0);
    for (int i = 0; i < 4; i++) {
        wr32(raw, 0x00000000u);
        wr32(raw, col_trans);
    }
    img = tex_decode::decode_pvrtc4(raw.data(), 8, 8, true);
    assert(img[0] == 255 && img[1] == 0 && img[2] == 0 && img[3] == 136);

    // Non-square twiddle verification (16x8 -> bw=4, bh=2)
    assert(tex_decode::pvrtc_twiddle(0, 0, 4, 2) == 0);
    assert(tex_decode::pvrtc_twiddle(0, 1, 4, 2) == 1);
    assert(tex_decode::pvrtc_twiddle(1, 0, 4, 2) == 2);
    assert(tex_decode::pvrtc_twiddle(1, 1, 4, 2) == 3);
    assert(tex_decode::pvrtc_twiddle(2, 0, 4, 2) == 4);
    assert(tex_decode::pvrtc_twiddle(3, 1, 4, 2) == 7);
}

void test_m3g_image_parser() {
    // Uncompressed RGB888 with user parameter
    std::vector<std::uint8_t> rgb = {10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120};
    auto m3g = build_m3g_image(m3g_image::kFormatRgb, 2, 2, rgb, true);
    m3g_image::Image2D info;
    std::string err;
    assert(m3g_image::parse_image2d(m3g.data(), m3g.size(), info, &err));
    assert(info.format == m3g_image::kFormatRgb && info.width == 2 && info.height == 2);
    std::vector<std::uint8_t> rgba;
    assert(m3g_image::decode_image2d_rgba(m3g.data(), m3g.size(), info, rgba, &err));
    assert(rgba.size() == 16);
    assert(rgba[0] == 10 && rgba[1] == 20 && rgba[2] == 30 && rgba[3] == 255);
    assert(rgba[12] == 100 && rgba[13] == 110 && rgba[14] == 120 && rgba[15] == 255);

    // PVRTC4 RGBA inside M3G
    std::vector<std::uint8_t> pvrtc;
    const std::uint32_t col = pack_opaque_a(0, 31, 0) | pack_opaque_b(0, 31, 0);
    for (int i = 0; i < 4; i++) {
        wr32(pvrtc, 0u);
        wr32(pvrtc, col);
    }
    auto m3g_pvr = build_m3g_image(m3g_image::kFormatPvrtc4Rgba, 8, 8, pvrtc);
    assert(m3g_image::parse_image2d(m3g_pvr.data(), m3g_pvr.size(), info, &err));
    assert(m3g_image::decode_image2d_rgba(m3g_pvr.data(), m3g_pvr.size(), info, rgba, &err));
    assert(rgba.size() == 8 * 8 * 4);
    assert(rgba[0] == 0 && rgba[1] == 255 && rgba[2] == 0 && rgba[3] == 255);

    // Truncated file rejected cleanly
    assert(!m3g_image::parse_image2d(m3g_pvr.data(), 10, info, &err));
    assert(!m3g_image::parse_image2d(m3g_pvr.data(), m3g_pvr.size() - 5, info, &err));
}

void test_fsb4_reader() {
    // Build a synthetic 2-sample FSB4 bank (mono + stereo, with FMOD 16B/32B loop-overlap padding).
    std::vector<std::uint8_t> shdr;
    auto push_sample_hdr = [&](const char* name, std::uint32_t frames, std::uint32_t bytes, std::uint32_t rate,
                               std::uint16_t ch) {
        std::size_t base = shdr.size();
        shdr.resize(base + 80, 0);
        shdr[base + 0] = 80;
        shdr[base + 1] = 0;
        std::strncpy(reinterpret_cast<char*>(shdr.data() + base + 2), name, 30);
        auto set32 = [&](std::size_t off, std::uint32_t v) {
            shdr[base + off + 0] = std::uint8_t(v & 0xFFu);
            shdr[base + off + 1] = std::uint8_t((v >> 8) & 0xFFu);
            shdr[base + off + 2] = std::uint8_t((v >> 16) & 0xFFu);
            shdr[base + off + 3] = std::uint8_t((v >> 24) & 0xFFu);
        };
        set32(32, frames);
        set32(36, bytes);
        set32(40, 0);
        set32(44, frames > 0 ? frames - 1 : 0);
        set32(48, fsb4::kModePcm16);
        set32(52, rate);
        shdr[base + 62] = std::uint8_t(ch & 0xFFu);
        shdr[base + 63] = std::uint8_t((ch >> 8) & 0xFFu);
    };
    push_sample_hdr("fire_loop", 4, 4 * 2 + 16, 44100, 1);
    push_sample_hdr("active_reload", 3, 3 * 4 + 32, 22050, 2);

    std::vector<std::uint8_t> pcm_data;
    const std::int16_t s0[4] = {100, -200, 32767, -32768};
    for (std::int16_t v : s0) wr16(pcm_data, static_cast<std::uint16_t>(v));
    pcm_data.resize(pcm_data.size() + 16, 0x77);  // FMOD trailing mono padding
    const std::int16_t s1[6] = {1, 2, 3, 4, -5, -6};
    for (std::int16_t v : s1) wr16(pcm_data, static_cast<std::uint16_t>(v));
    pcm_data.resize(pcm_data.size() + 32, 0x55);  // FMOD trailing stereo padding

    std::vector<std::uint8_t> bank;
    bank.insert(bank.end(), {'F', 'S', 'B', '4'});
    wr32(bank, 2u);
    wr32(bank, std::uint32_t(shdr.size()));
    wr32(bank, std::uint32_t(pcm_data.size()));
    wr32(bank, 0x00040000u);
    wr32(bank, 0x00000040u);
    bank.resize(48, 0);
    bank.insert(bank.end(), shdr.begin(), shdr.end());
    bank.insert(bank.end(), pcm_data.begin(), pcm_data.end());

    std::vector<fsb4::Sample> samples;
    std::string err;
    assert(fsb4::parse_bank(bank.data(), bank.size(), samples, &err));
    assert(samples.size() == 2);
    assert(samples[0].name == "fire_loop" && samples[0].channels == 1 && samples[0].sample_rate == 44100);
    assert(samples[1].name == "active_reload" && samples[1].channels == 2 && samples[1].sample_rate == 22050);

    std::vector<std::int16_t> out0, out1;
    assert(fsb4::extract_pcm16(bank.data(), bank.size(), samples[0], out0, &err));
    assert(out0.size() == 4 && out0[0] == 100 && out0[1] == -200 && out0[2] == 32767 && out0[3] == -32768);

    assert(fsb4::extract_pcm16(bank.data(), bank.size(), samples[1], out1, &err));
    assert(out1.size() == 6 && out1[0] == 1 && out1[4] == -5 && out1[5] == -6);

    auto wav = fsb4::make_wav(out0.data(), 4, 44100, 1);
    assert(wav.size() == 44 + 8);
    assert(std::memcmp(wav.data(), "RIFF", 4) == 0 && std::memcmp(wav.data() + 8, "WAVE", 4) == 0);

    // Reject bad magic / truncated buffer
    assert(!fsb4::parse_bank(bank.data(), 16, samples, &err));
    bank[0] = 'X';
    assert(!fsb4::parse_bank(bank.data(), bank.size(), samples, &err));
}

}  // namespace

int main() {
    test_pvrtc4_basic_and_punchthrough();
    test_m3g_image_parser();
    test_fsb4_reader();
    std::puts("ios_asset_decoders_tests: PASS");
    return 0;
}
