// Lightweight FMOD Sound Bank v4 (FSB4) reader for uncompressed PCM16 clips.
// All 8 iOS Dead Space audio banks (652 clips) store raw little-endian PCM16 (mode 0x10).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace fsb4 {

constexpr std::uint32_t kModeLoopNormal = 0x00000002u;
constexpr std::uint32_t kModePcm16 = 0x00000010u;

struct Sample {
    std::string name;
    std::uint32_t sample_count = 0;   // frames per channel
    std::uint32_t data_offset = 0;    // byte offset inside the FSB4 buffer
    std::uint32_t data_bytes = 0;     // encoded payload bytes (includes FMOD loop-overlap padding)
    std::uint32_t loop_start = 0;
    std::uint32_t loop_end = 0;
    std::uint32_t mode = 0;
    std::uint32_t sample_rate = 0;
    std::uint16_t channels = 0;
};

namespace detail {

inline std::uint16_t rd16(const std::uint8_t* p) {
    return std::uint16_t(p[0]) | std::uint16_t(std::uint16_t(p[1]) << 8);
}

inline std::uint32_t rd32(const std::uint8_t* p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) |
           (std::uint32_t(p[3]) << 24);
}

inline void wr16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(std::uint8_t(v & 0xFFu));
    out.push_back(std::uint8_t((v >> 8) & 0xFFu));
}

inline void wr32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(std::uint8_t(v & 0xFFu));
    out.push_back(std::uint8_t((v >> 8) & 0xFFu));
    out.push_back(std::uint8_t((v >> 16) & 0xFFu));
    out.push_back(std::uint8_t((v >> 24) & 0xFFu));
}

}  // namespace detail

// Parses an FSB4 bank header and sample table into `out`.
inline bool parse_bank(const std::uint8_t* data, std::size_t size, std::vector<Sample>& out,
                       std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    out.clear();
    constexpr std::size_t kHeaderSize = 48;
    constexpr std::size_t kMinSampleHdr = 80;
    if (!data || size < kHeaderSize) return fail("buffer too small for FSB4 header");
    if (std::memcmp(data, "FSB4", 4) != 0) return fail("not an FSB4 bank");

    const std::uint32_t num_samples = detail::rd32(data + 4);
    const std::uint32_t shdr_size = detail::rd32(data + 8);
    const std::uint32_t data_size = detail::rd32(data + 12);
    if (shdr_size > size - kHeaderSize) return fail("FSB4 sample header table exceeds buffer");
    const std::size_t data_base = kHeaderSize + std::size_t(shdr_size);
    if (data_size > size - data_base) return fail("FSB4 sample data exceeds buffer");

    out.reserve(num_samples);
    std::size_t sh_pos = kHeaderSize;
    const std::size_t sh_end = data_base;
    std::size_t cur_off = data_base;

    for (std::uint32_t i = 0; i < num_samples; i++) {
        if (sh_pos + kMinSampleHdr > sh_end) return fail("truncated FSB4 sample header");
        const std::uint16_t hdr_len = detail::rd16(data + sh_pos);
        if (hdr_len < kMinSampleHdr || sh_pos + hdr_len > sh_end) return fail("invalid FSB4 sample header length");

        const char* raw_name = reinterpret_cast<const char*>(data + sh_pos + 2);
        std::size_t nlen = 0;
        while (nlen < 30 && raw_name[nlen] != '\0') nlen++;

        Sample s;
        s.name.assign(raw_name, nlen);
        s.sample_count = detail::rd32(data + sh_pos + 32);
        s.data_bytes = detail::rd32(data + sh_pos + 36);
        s.loop_start = detail::rd32(data + sh_pos + 40);
        s.loop_end = detail::rd32(data + sh_pos + 44);
        s.mode = detail::rd32(data + sh_pos + 48);
        s.sample_rate = detail::rd32(data + sh_pos + 52);
        s.channels = detail::rd16(data + sh_pos + 62);
        if (s.data_bytes > size - cur_off) return fail("FSB4 sample payload exceeds buffer");
        s.data_offset = std::uint32_t(cur_off);

        out.push_back(std::move(s));
        cur_off += out.back().data_bytes;
        sh_pos += hdr_len;
    }
    return true;
}

// Extracts interleaved signed 16-bit PCM frames for one PCM16 FSB4 sample, stripping trailing loop padding.
inline bool extract_pcm16(const std::uint8_t* data, std::size_t size, const Sample& s,
                          std::vector<std::int16_t>& pcm_out, std::string* err = nullptr) {
    auto fail = [&](const char* msg) {
        if (err) *err = msg;
        return false;
    };
    if (!data || (s.mode & kModePcm16) == 0) return fail("sample is not uncompressed PCM16");
    if (s.channels == 0 || s.channels > 8) return fail("invalid FSB4 channel count");
    const std::size_t total_samples = std::size_t(s.sample_count) * std::size_t(s.channels);
    const std::size_t need_bytes = total_samples * 2;
    if (s.data_bytes < need_bytes) return fail("FSB4 sample payload shorter than PCM16 frame count");
    if (std::size_t(s.data_offset) > size || need_bytes > size - std::size_t(s.data_offset))
        return fail("FSB4 sample range out of bounds");

    pcm_out.resize(total_samples);
    const std::uint8_t* src = data + s.data_offset;
    for (std::size_t i = 0; i < total_samples; i++) {
        pcm_out[i] = static_cast<std::int16_t>(detail::rd16(src + i * 2));
    }
    return true;
}

// Wraps interleaved signed 16-bit PCM frames in a standard RIFF/WAVE header.
inline std::vector<std::uint8_t> make_wav(const std::int16_t* pcm, std::size_t frame_count,
                                          std::uint32_t sample_rate, std::uint16_t channels) {
    if (!pcm || channels == 0 || sample_rate == 0) return {};
    const std::uint32_t byte_len = std::uint32_t(frame_count * channels * 2);
    std::vector<std::uint8_t> wav;
    wav.reserve(44 + byte_len);
    auto put4 = [&](const char tag[4]) { wav.insert(wav.end(), tag, tag + 4); };
    put4("RIFF");
    detail::wr32(wav, 36u + byte_len);
    put4("WAVE");
    put4("fmt ");
    detail::wr32(wav, 16u);
    detail::wr16(wav, 1u);  // PCM
    detail::wr16(wav, channels);
    detail::wr32(wav, sample_rate);
    detail::wr32(wav, sample_rate * std::uint32_t(channels) * 2u);
    detail::wr16(wav, std::uint16_t(channels * 2u));
    detail::wr16(wav, 16u);
    put4("data");
    detail::wr32(wav, byte_len);
    const std::size_t n = frame_count * channels;
    for (std::size_t i = 0; i < n; i++) detail::wr16(wav, static_cast<std::uint16_t>(pcm[i]));
    return wav;
}

}  // namespace fsb4
