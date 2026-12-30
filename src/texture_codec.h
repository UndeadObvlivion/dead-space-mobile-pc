// Decoders for the compressed texture formats the game accepts, which are those of the different phone GPUs:
// ATC (Adreno), DXT (Tegra), PVRTC (PowerVR) and ETC1 (the rest). The "fan-fixed" APK has
// ETC2 under the ATC labels. Everything comes out as RGBA8, rows from the top.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace texcodec {

// The bytes one w x h image takes in this GL format; 0 = not a format decoded here.
size_t data_size(uint32_t gl_format, int w, int h);

// The bytes of one block in that format (0 = not decoded here).
size_t block_size(uint32_t gl_format);

// The three ATC labels, whose data is either real ATC or ETC2.
bool atc_label(uint32_t gl_format);
// Which of the two it is, by which decoder gives the smoother picture: 1 = ATC, -1 = ETC2, 0 = cannot tell
// (too small, or too plain).
int guess_atc(uint32_t gl_format, const uint8_t* data, int w, int h);

// data must hold data_size() bytes. real_atc matters for the ATC labels only. Empty = cannot be decoded
// (PVRTC with sides that are not powers of two).
std::vector<uint8_t> decode(uint32_t gl_format, const uint8_t* data, int w, int h, bool real_atc);

}  // namespace texcodec
