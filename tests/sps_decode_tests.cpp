#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "sps_decode.h"

namespace {

void wr24_be(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(std::uint8_t((v >> 16) & 0xFFu));
    out.push_back(std::uint8_t((v >> 8) & 0xFFu));
    out.push_back(std::uint8_t(v & 0xFFu));
}

void wr32_be(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(std::uint8_t((v >> 24) & 0xFFu));
    out.push_back(std::uint8_t((v >> 16) & 0xFFu));
    out.push_back(std::uint8_t((v >> 8) & 0xFFu));
    out.push_back(std::uint8_t(v & 0xFFu));
}

// Builds a synthetic 76-byte XAS1 block where each sub-block starts with (s0, s1) and
// uses coef_idx, shift_idx, and constant byte fill for nibbles.
std::vector<std::uint8_t> make_xas1_block(std::int16_t s0, std::int16_t s1, int coef_idx, int shift_idx,
                                          std::uint8_t nib_byte) {
    std::vector<std::uint8_t> blk(sps_decode::kXas1BlockBytes, 0);
    const std::uint16_t h0 = std::uint16_t((std::uint16_t(s0) & 0xFFF0u) | std::uint16_t(coef_idx & 0x3));
    const std::uint16_t h1 = std::uint16_t((std::uint16_t(s1) & 0xFFF0u) | std::uint16_t(shift_idx & 0xF));
    for (int sub = 0; sub < 4; ++sub) {
        blk[sub * 4 + 0] = std::uint8_t(h0 & 0xFFu);
        blk[sub * 4 + 1] = std::uint8_t((h0 >> 8) & 0xFFu);
        blk[sub * 4 + 2] = std::uint8_t(h1 & 0xFFu);
        blk[sub * 4 + 3] = std::uint8_t((h1 >> 8) & 0xFFu);
    }
    for (std::size_t i = 16; i < 76; ++i) blk[i] = nib_byte;
    return blk;
}

std::vector<std::uint8_t> wrap_sps(std::uint8_t channels, std::uint16_t rate, std::uint32_t total_samples,
                                   const std::vector<std::uint8_t>& block_payload, std::uint32_t chunk_samples,
                                   bool looped = false, std::uint32_t loop_start = 0) {
    std::vector<std::uint8_t> out;
    const std::uint32_t hdr_sz = looped ? 20u : 12u;
    out.push_back(sps_decode::kChunkHeader);
    wr24_be(out, hdr_sz);
    out.push_back(sps_decode::kCodecXas1);
    out.push_back(std::uint8_t((channels - 1u) << 2));
    out.push_back(std::uint8_t(rate >> 8));
    out.push_back(std::uint8_t(rate & 0xFFu));
    const std::uint32_t flag_bits = looped ? (3u << 29) : (2u << 29);
    wr32_be(out, flag_bits | (total_samples & 0x1FFFFFFFu));
    if (looped) {
        wr32_be(out, loop_start);
        wr32_be(out, hdr_sz);
    }

    out.push_back(sps_decode::kChunkData);
    wr24_be(out, std::uint32_t(8 + block_payload.size()));
    wr32_be(out, chunk_samples);
    out.insert(out.end(), block_payload.begin(), block_payload.end());

    out.push_back(sps_decode::kChunkEnd);
    wr24_be(out, 4u);
    return out;
}

void test_xas1_block_math() {
    // 1. Silence block (coef 0, shift 12, s0=0, s1=0, nib=0) -> all zeros.
    auto blk = make_xas1_block(0, 0, 0, 12, 0x00);
    float out[128];
    sps_decode::decode_xas1_block(blk.data(), out);
    for (float v : out) assert(v == 0.0f);

    // 2. Coef 0 (no prediction), shift 0 (step = 4096 / 32768 = 0.125), nibbles = (+1, -1) = 0x1F.
    blk = make_xas1_block(16384, -16384, 0, 0, 0x1Fu);
    sps_decode::decode_xas1_block(blk.data(), out);
    for (int sub = 0; sub < 4; ++sub) {
        assert(std::fabs(out[sub * 32 + 0] - 0.5f) < 1e-6f);
        assert(std::fabs(out[sub * 32 + 1] - (-0.5f)) < 1e-6f);
        for (int i = 0; i < 15; ++i) {
            assert(std::fabs(out[sub * 32 + 2 + i * 2 + 0] - 0.125f) < 1e-6f);
            assert(std::fabs(out[sub * 32 + 2 + i * 2 + 1] - (-0.125f)) < 1e-6f);
        }
    }

    // 3. Coef 1 (c0 = 0.9375, c1 = 0), nibbles = 0 -> geometric decay from s1 = 0.5.
    blk = make_xas1_block(0, 16384, 1, 12, 0x00u);
    sps_decode::decode_xas1_block(blk.data(), out);
    assert(std::fabs(out[1] - 0.5f) < 1e-6f);
    assert(std::fabs(out[2] - 0.5f * 0.9375f) < 1e-6f);
    assert(std::fabs(out[3] - 0.5f * 0.9375f * 0.9375f) < 1e-6f);
}

void test_mono_and_stereo_sps() {
    // Mono with partial final block (100 samples < 128)
    auto blk_l = make_xas1_block(8192, 8192, 0, 0, 0x20u);  // (+2 * 0.125 = +0.25, 0)
    auto sps_mono = wrap_sps(1, 22050, 100, blk_l, 100, false);

    sps_decode::Header hdr;
    std::vector<std::int16_t> pcm;
    std::string err;
    assert(sps_decode::decode_pcm16(sps_mono.data(), sps_mono.size(), hdr, pcm, &err));
    assert(hdr.channels == 1 && hdr.sample_rate == 22050 && hdr.sample_count == 100 && !hdr.has_loop);
    assert(hdr.duration_ms() == 4);
    assert(pcm.size() == 100);
    assert(pcm[0] == 8192 && pcm[1] == 8192 && pcm[2] == 8192 && pcm[3] == 0);

    // Stereo interleaved channel blocks + looped header
    auto blk_r = make_xas1_block(-8192, -8192, 0, 0, 0xE0u);  // (-2 * 0.125 = -0.25, 0)
    std::vector<std::uint8_t> stereo_payload;
    stereo_payload.insert(stereo_payload.end(), blk_l.begin(), blk_l.end());
    stereo_payload.insert(stereo_payload.end(), blk_r.begin(), blk_r.end());
    auto sps_st = wrap_sps(2, 22050, 128, stereo_payload, 128, true, 16);

    assert(sps_decode::decode_pcm16(sps_st.data(), sps_st.size(), hdr, pcm, &err));
    assert(hdr.channels == 2 && hdr.has_loop && hdr.loop_start == 16 && hdr.loop_offset == 20);
    assert(pcm.size() == 256);
    assert(pcm[0] == 8192 && pcm[1] == -8192);
    assert(pcm[4] == 8192 && pcm[5] == -8192);
    assert(pcm[6] == 0 && pcm[7] == 0);

    // Reject malformed / truncated / unsupported codec
    assert(!sps_decode::parse_header(sps_st.data(), 8, hdr, &err));
    auto bad = sps_st;
    bad[4] = 0x02;  // wrong codec
    assert(!sps_decode::decode_pcm16(bad.data(), bad.size(), hdr, pcm, &err));
    assert(!sps_decode::decode_pcm16(sps_st.data(), sps_st.size() - 10, hdr, pcm, &err));
}

}  // namespace

int main() {
    test_xas1_block_math();
    test_mono_and_stereo_sps();
    std::puts("sps_decode_tests: PASS");
    return 0;
}
