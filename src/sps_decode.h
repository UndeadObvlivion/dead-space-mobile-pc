// Pure C++20 decoder for EA SNS/SPS audio containers using EA-XAS1 ADPCM (codec 0x14).
// All 686 .sps audio clips in Dead Space Mobile (Android) use codec 0x14 at 22,050 Hz (1 or 2 ch).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sps_decode {

constexpr std::uint8_t kChunkHeader = 0x48;
constexpr std::uint8_t kChunkData = 0x44;
constexpr std::uint8_t kChunkEnd = 0x45;
constexpr std::uint8_t kCodecXas1 = 0x14;
constexpr std::size_t kXas1BlockBytes = 76;
constexpr std::size_t kXas1BlockSamples = 128;

struct Header {
    std::uint8_t codec = 0;
    std::uint8_t channels = 0;
    std::uint16_t sample_rate = 0;
    std::uint8_t flags = 0;          // 0x2 = one-shot, 0x3 = looped
    std::uint32_t sample_count = 0;  // total frames per channel
    std::uint32_t loop_start = 0;    // loop start sample (valid when has_loop)
    std::uint32_t loop_offset = 0;   // file byte offset of loop-start chunk (valid when has_loop)
    std::uint32_t header_bytes = 0;  // total size of the 0x48 chunk
    bool has_loop = false;

    std::uint32_t duration_ms() const {
        if (sample_rate == 0) return 0;
        return std::uint32_t((std::uint64_t(sample_count) * 1000u) / sample_rate);
    }
};

namespace detail {

inline std::uint32_t rd24_be(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 16) | (std::uint32_t(p[1]) << 8) | std::uint32_t(p[2]);
}

inline std::uint32_t rd32_be(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) |
           std::uint32_t(p[3]);
}

inline std::uint16_t rd16_be(const std::uint8_t* p) {
    return std::uint16_t((std::uint16_t(p[0]) << 8) | std::uint16_t(p[1]));
}

inline std::int16_t float_to_s16(float v) {
    const float clamped = std::clamp(v * 32768.0f, -32768.0f, 32767.0f);
    return static_cast<std::int16_t>(std::lrintf(clamped));
}

}  // namespace detail

// Parses the 0x48 SPS header chunk (O(1), only inspects the first 12..20 bytes).
inline bool parse_header(const std::uint8_t* data, std::size_t size, Header& out, std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    out = {};
    if (!data || size < 12) return fail("buffer too small for SPS header");
    if (data[0] != kChunkHeader) return fail("missing SPS 0x48 header chunk");
    const std::uint32_t chunk_sz = detail::rd24_be(data + 1);
    if (chunk_sz < 12 || chunk_sz > size) return fail("invalid SPS header chunk size");

    out.codec = data[4];
    out.channels = std::uint8_t(((data[5] >> 2) & 0x3Fu) + 1u);
    out.sample_rate = detail::rd16_be(data + 6);
    out.flags = std::uint8_t(data[8] >> 5);
    out.sample_count = detail::rd32_be(data + 8) & 0x1FFFFFFFu;
    out.header_bytes = chunk_sz;
    out.has_loop = (out.flags & 1u) != 0;

    if (out.channels == 0 || out.channels > 8) return fail("invalid SPS channel count");
    if (out.sample_rate == 0) return fail("invalid SPS sample rate");
    if (out.has_loop && chunk_sz >= 20) {
        out.loop_start = detail::rd32_be(data + 12);
        out.loop_offset = detail::rd32_be(data + 16);
    }
    return true;
}

// Decodes one 76-byte EA-XAS1 block into 128 normalized float samples in [-1, 1].
// Matches EA::Audio::Core::Xas1Dec::DecodeChannel bit-for-bit.
inline void decode_xas1_block(const std::uint8_t blk[kXas1BlockBytes], float out[kXas1BlockSamples]) {
    // 4 predictor coefficient pairs: {0, 0}, {240/256, 0}, {460/256, -208/256}, {392/256, -220/256}.
    static constexpr float kCoef[4][2] = {
        {0.0f, 0.0f},
        {0.9375f, 0.0f},
        {1.796875f, -0.8125f},
        {1.53125f, -0.859375f},
    };
    constexpr float kInv32768 = 1.0f / 32768.0f;

    float c0[4], c1[4], scale[4];
    for (int sub = 0; sub < 4; ++sub) {
        const std::uint8_t b0 = blk[sub * 4 + 0];
        const std::int8_t b1 = static_cast<std::int8_t>(blk[sub * 4 + 1]);
        const std::uint8_t b2 = blk[sub * 4 + 2];
        const std::int8_t b3 = static_cast<std::int8_t>(blk[sub * 4 + 3]);

        const int coef_idx = b0 & 0x03;
        const int shift_idx = std::min<int>(b2 & 0x0F, 12);
        c0[sub] = kCoef[coef_idx][0];
        c1[sub] = kCoef[coef_idx][1];
        scale[sub] = static_cast<float>(1 << (12 - shift_idx)) * kInv32768;

        const std::int32_t s0 = static_cast<std::int32_t>(b0 & 0xF0) + (static_cast<std::int32_t>(b1) << 8);
        const std::int32_t s1 = static_cast<std::int32_t>(b2 & 0xF0) + (static_cast<std::int32_t>(b3) << 8);
        out[sub * 32 + 0] = static_cast<float>(s0) * kInv32768;
        out[sub * 32 + 1] = static_cast<float>(s1) * kInv32768;
    }

    // 15 interleaved rounds of 4 bytes (one byte per sub-block = 2 signed 4-bit nibbles = 30 samples/sub-block).
    const std::uint8_t* p = blk + 16;
    for (int i = 0; i < 15; ++i) {
        for (int sub = 0; sub < 4; ++sub) {
            const std::uint8_t byte = p[i * 4 + sub];
            const int n0 = static_cast<std::int32_t>(static_cast<std::uint32_t>(byte >> 4) << 28) >> 28;
            const int n1 = static_cast<std::int32_t>(static_cast<std::uint32_t>(byte) << 28) >> 28;

            float* dst = out + sub * 32 + 2 + i * 2;
            const float prev2 = dst[-2];
            const float prev1 = dst[-1];
            const float cur0 = static_cast<float>(n0) * scale[sub] + c0[sub] * prev1 + c1[sub] * prev2;
            const float cur1 = static_cast<float>(n1) * scale[sub] + c0[sub] * cur0 + c1[sub] * prev1;
            dst[0] = cur0;
            dst[1] = cur1;
        }
    }
}

// Decodes an entire EA-XAS1 .sps stream into interleaved float samples [-1, 1].
inline bool decode_float(const std::uint8_t* data, std::size_t size, Header& hdr_out, std::vector<float>& pcm_out,
                         std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    pcm_out.clear();
    if (!parse_header(data, size, hdr_out, err)) return false;
    if (hdr_out.codec != kCodecXas1) return fail("unsupported SPS codec (expected 0x14 EA-XAS1)");

    const std::size_t ch = hdr_out.channels;
    pcm_out.reserve(std::size_t(hdr_out.sample_count) * ch);

    std::size_t pos = hdr_out.header_bytes;
    std::vector<float> ch_buf(ch * kXas1BlockSamples);

    while (pos + 4 <= size) {
        const std::uint8_t tag = data[pos];
        const std::uint32_t chunk_sz = detail::rd24_be(data + pos + 1);
        if (chunk_sz < 4 || pos + chunk_sz > size) return fail("truncated SPS chunk");

        if (tag == kChunkEnd) break;
        if (tag == kChunkData) {
            if (chunk_sz < 8) return fail("truncated SPS 0x44 data chunk");
            const std::uint32_t chunk_samples = detail::rd32_be(data + pos + 4);
            const std::size_t payload_bytes = chunk_sz - 8;
            const std::size_t group_bytes = kXas1BlockBytes * ch;
            const std::size_t num_groups = payload_bytes / group_bytes;
            if (payload_bytes % group_bytes != 0) return fail("SPS 0x44 payload not aligned to XAS1 channel blocks");

            const std::uint8_t* cur = data + pos + 8;
            std::size_t remaining = chunk_samples;
            for (std::size_t g = 0; g < num_groups && remaining > 0; ++g) {
                for (std::size_t c = 0; c < ch; ++c) {
                    decode_xas1_block(cur + c * kXas1BlockBytes, ch_buf.data() + c * kXas1BlockSamples);
                }
                cur += group_bytes;
                const std::size_t take = std::min<std::size_t>(remaining, kXas1BlockSamples);
                const std::size_t base = pcm_out.size();
                pcm_out.resize(base + take * ch);
                for (std::size_t f = 0; f < take; ++f) {
                    for (std::size_t c = 0; c < ch; ++c) {
                        pcm_out[base + f * ch + c] = ch_buf[c * kXas1BlockSamples + f];
                    }
                }
                remaining -= take;
            }
        }
        pos += chunk_sz;
    }

    if (hdr_out.sample_count > 0 && pcm_out.size() > std::size_t(hdr_out.sample_count) * ch) {
        pcm_out.resize(std::size_t(hdr_out.sample_count) * ch);
    }
    return true;
}

// Decodes an entire EA-XAS1 .sps stream into interleaved signed 16-bit PCM.
inline bool decode_pcm16(const std::uint8_t* data, std::size_t size, Header& hdr_out,
                         std::vector<std::int16_t>& pcm_out, std::string* err = nullptr) {
    std::vector<float> fpcm;
    if (!decode_float(data, size, hdr_out, fpcm, err)) return false;
    pcm_out.resize(fpcm.size());
    for (std::size_t i = 0; i < fpcm.size(); ++i) {
        pcm_out[i] = detail::float_to_s16(fpcm[i]);
    }
    return true;
}

}  // namespace sps_decode
