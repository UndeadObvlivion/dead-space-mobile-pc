#include "host_file.h"
#include "ktx_texture.h"
#include "texpack.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void require(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}

void push_u32(std::vector<u8>& out, u32 v) {
    out.push_back(u8(v & 0xFFu));
    out.push_back(u8((v >> 8) & 0xFFu));
    out.push_back(u8((v >> 16) & 0xFFu));
    out.push_back(u8((v >> 24) & 0xFFu));
}

// Builds a synthetic KTX1 file with `num_mips` levels filled with `block_bytes` repeated per block.
std::vector<u8> make_ktx1(u32 internal_format, u32 w, u32 h, u32 num_mips,
                          const std::vector<u8>& block_pattern, u32 endian = 0x04030201u,
                          u32 gl_type = 0, u32 gl_format = 0, u32 depth = 0, u32 faces = 1) {
    std::vector<u8> out;
    const u8 magic[12] = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
    out.insert(out.end(), magic, magic + 12);
    push_u32(out, endian);
    push_u32(out, gl_type);
    push_u32(out, 1);  // glTypeSize
    push_u32(out, gl_format);
    push_u32(out, internal_format);
    push_u32(out, 0x1908u);  // glBaseInternalFormat
    push_u32(out, w);
    push_u32(out, h);
    push_u32(out, depth);
    push_u32(out, 0);  // numberOfArrayElements
    push_u32(out, faces);
    push_u32(out, num_mips);
    push_u32(out, 0);  // bytesOfKeyValueData

    u32 mw = w, mh = h;
    const u32 count = num_mips == 0 ? 1u : num_mips;
    for (u32 level = 0; level < count; ++level) {
        const u32 bw = (mw + 3u) / 4u;
        const u32 bh = (mh + 3u) / 4u;
        const u32 bytes = bw * bh * u32(block_pattern.size());
        push_u32(out, bytes);
        for (u32 i = 0; i < bw * bh; ++i) out.insert(out.end(), block_pattern.begin(), block_pattern.end());
        while (out.size() & 3u) out.push_back(0);
        mw = std::max(1u, mw >> 1);
        mh = std::max(1u, mh >> 1);
    }
    return out;
}

void write_bytes(const fs::path& p, const std::vector<u8>& bytes) {
    fs::create_directories(p.parent_path());
    std::FILE* f = host_file::open(host_file::utf8(p), "wb");
    require(f != nullptr, "open test file for write");
    require(std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size(), "write test file");
    std::fclose(f);
}

void test_fnv1a_and_hex() {
    const u8 pixels[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const u64 h1 = ktx::fnv1a_64_upload_hash(2, 2, 0x1908u, pixels, sizeof pixels);
    const u64 h2 = ktx::fnv1a_64_upload_hash(2, 2, 0x1908u, pixels, sizeof pixels);
    const u64 h_diff_w = ktx::fnv1a_64_upload_hash(4, 2, 0x1908u, pixels, sizeof pixels);
    const u64 h_diff_fmt = ktx::fnv1a_64_upload_hash(2, 2, 0x1907u, pixels, sizeof pixels);
    u8 pixels2[16];
    std::memcpy(pixels2, pixels, sizeof pixels);
    pixels2[15] ^= 1;
    const u64 h_diff_px = ktx::fnv1a_64_upload_hash(2, 2, 0x1908u, pixels2, sizeof pixels2);
    require(h1 == h2 && h1 != 0, "FNV-1a upload hash deterministic");
    require(h1 != h_diff_w && h1 != h_diff_fmt && h1 != h_diff_px, "FNV-1a sensitive to dimensions/format/bytes");

    const std::string hex = ktx::hex16(h1);
    require(hex.size() == 16, "hex16 length");
    u64 parsed = 0;
    require(ktx::parse_hex16(hex, parsed) && parsed == h1, "parse_hex16 lowercase round-trip");
    require(ktx::parse_hex16("0123456789ABCDEF", parsed) && parsed == 0x0123456789abcdefull, "parse_hex16 uppercase");
    require(!ktx::parse_hex16("0123456789abcde", parsed), "reject 15-char hex");
    require(!ktx::parse_hex16("0123456789abcdef0", parsed), "reject 17-char hex");
    require(!ktx::parse_hex16("0123456789abcdeg", parsed), "reject non-hex char");
}

void test_ktx1_parse_and_decode() {
    // ETC1 individual-mode block: R0=0xF, R1=0xF, G0=0x0, G1=0x0, B0=0x0, B1=0x0, table 0, diff=0, flip=0 -> solid red (~255,2,2,255)
    const std::vector<u8> etc1_red = {0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    auto ktx_etc1 = make_ktx1(tex_decode::k_ETC1_RGB8, 8, 8, 4, etc1_red);
    ktx::KtxFile parsed;
    require(ktx::parse_ktx1(ktx_etc1.data(), ktx_etc1.size(), parsed), "parse valid 4-mip ETC1 KTX1");
    require(parsed.width == 8 && parsed.height == 8 && parsed.mips.size() == 4, "ETC1 mip count and size");
    require(parsed.mips[0].w == 8 && parsed.mips[1].w == 4 && parsed.mips[2].w == 2 && parsed.mips[3].w == 1, "ETC1 mip dimensions");

    std::vector<u8> rgba;
    require(ktx::decode_level(ktx_etc1.data(), parsed, 0, rgba), "decode ETC1 level 0");
    require(rgba.size() == 8 * 8 * 4, "decoded ETC1 RGBA size");
    require(rgba[0] >= 250 && rgba[1] <= 10 && rgba[2] <= 10 && rgba[3] == 255, "decoded ETC1 red pixel + opaque alpha");

    // ATC RGBA interpolated block: a0=128, a1=128, all alpha idx=0 -> alpha=128; c0=RGB555 green(0,31,0), c1=0, all idx=0 -> green(0,255,0)
    const std::vector<u8> atc_green = {
        128, 128, 0, 0, 0, 0, 0, 0,        // alpha block
        0xE0, 0x03, 0x00, 0x00, 0, 0, 0, 0 // color block: c0 = 31<<5 = 0x03E0
    };
    auto ktx_atc = make_ktx1(tex_decode::k_ATC_RGBA_INTERP, 8, 8, 4, atc_green);
    require(ktx::parse_ktx1(ktx_atc.data(), ktx_atc.size(), parsed), "parse valid 4-mip ATC RGBA KTX1");
    require(ktx::decode_level(ktx_atc.data(), parsed, 1, rgba), "decode ATC level 1 (4x4)");
    require(rgba.size() == 4 * 4 * 4, "decoded ATC 4x4 RGBA size");
    require(rgba[0] == 0 && rgba[1] == 255 && rgba[2] == 0 && rgba[3] == 128, "decoded ATC green pixel + alpha=128");

    // Malformed / rejected cases.
    ktx::KtxFile bad;
    require(!ktx::parse_ktx1(ktx_etc1.data(), 32, bad), "reject truncated header");
    require(!ktx::parse_ktx1(ktx_etc1.data(), ktx_etc1.size() - 1, bad), "reject truncated mip payload");
    auto bad_endian = make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 1, etc1_red, 0x01020304u);
    require(!ktx::parse_ktx1(bad_endian.data(), bad_endian.size(), bad), "reject big-endian KTX1");
    auto bad_uncomp = make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 1, etc1_red, 0x04030201u, 0x1401u, 0x1908u);
    require(!ktx::parse_ktx1(bad_uncomp.data(), bad_uncomp.size(), bad), "reject uncompressed KTX1");
    auto bad_fmt = make_ktx1(0x1234u, 4, 4, 1, etc1_red);
    require(!ktx::parse_ktx1(bad_fmt.data(), bad_fmt.size(), bad), "reject unsupported internal format");
    auto bad_cube = make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 1, etc1_red, 0x04030201u, 0, 0, 0, 6);
    require(!ktx::parse_ktx1(bad_cube.data(), bad_cube.size(), bad), "reject cubemap KTX1");
    auto bad_3d = make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 1, etc1_red, 0x04030201u, 0, 0, 2, 1);
    require(!ktx::parse_ktx1(bad_3d.data(), bad_3d.size(), bad), "reject 3D KTX1");
    auto bad_dim = make_ktx1(tex_decode::k_ETC1_RGB8, 16384, 4, 1, etc1_red);
    require(!ktx::parse_ktx1(bad_dim.data(), bad_dim.size(), bad), "reject oversized dimension");
}

void test_texpack_hd_ktx_loading() {
    fs::path root = fs::temp_directory_path() / "deadspace-ktx-tests";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);

    const std::vector<u8> etc1_red = {0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::vector<u8> etc1_blue = {0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00};
    const u64 h_hd = 0x1122334455667788ull;
    const u64 h_override = 0x8877665544332211ull;
    const u64 h_corrupt = 0xdeadbeefcafebabeull;

    const fs::path hd_dir = root / "gamedata/texture_hd";
    write_bytes(hd_dir / (ktx::hex16(h_hd) + ".ktx"), make_ktx1(tex_decode::k_ETC1_RGB8, 8, 8, 4, etc1_red));
    write_bytes(hd_dir / (ktx::hex16(h_override) + ".ktx"), make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 3, etc1_red));
    write_bytes(hd_dir / (ktx::hex16(h_corrupt) + ".ktx"), {1, 2, 3, 4});
    // User mods/textures pack overrides h_override with blue.
    write_bytes(root / "mods/textures/01_override" / (ktx::hex16(h_override) + ".ktx"),
                make_ktx1(tex_decode::k_ETC1_RGB8, 4, 4, 3, etc1_blue));

    const std::string base = host_file::utf8(root) + "/";
    const std::string hd_str = host_file::utf8(hd_dir);

    // Packs disabled: nothing active.
    texpack::init(base, false, false, hd_str);
    require(texpack::hd_ktx_files() == 0 && !texpack::has_hd_ktx(h_hd), "packs_enabled=false disables HD KTX");

    // Packs enabled: finds all 3 hashes; mods/textures overrides texture_hd.
    texpack::init(base, true, false, hd_str);
    require(texpack::hd_ktx_files() == 3, "discovers all unique HD KTX hashes");
    require(!texpack::need_decoded_stock(), "no PNG pack or dump means stock decode can be skipped on HD KTX hit");
    require(texpack::has_hd_ktx(h_hd) && texpack::has_hd_ktx(h_override), "has_hd_ktx finds staged hashes");

    // Dump mode requires decoded stock RGBA.
    texpack::init(base, true, true, hd_str);
    require(texpack::need_decoded_stock(), "dump mode requires decoded stock RGBA");
    texpack::init(base, true, false, hd_str);

    // Mip clamping: 8x8 with max_gl_dim=4 starts at 4x4 (3 mips: 4x4, 2x2, 1x1).
    std::vector<texpack::Image> mips;
    require(texpack::load_hd_ktx(h_hd, 4, mips), "load_hd_ktx with max_gl_dim=4");
    require(mips.size() == 3 && mips[0].w == 4 && mips[0].h == 4 && mips[2].w == 1, "clamped top mip to 4x4");

    // Override check: h_override should decode blue (B >= 250, R <= 10).
    require(texpack::load_hd_ktx(h_override, 4096, mips), "load overridden HD KTX");
    require(mips.size() == 3 && mips[0].px[2] >= 250 && mips[0].px[0] <= 10, "mods/textures KTX overrides texture_hd");

    // Corrupt KTX fails cleanly and memoizes failure.
    require(!texpack::load_hd_ktx(h_corrupt, 4096, mips), "corrupt KTX returns false");
    require(!texpack::has_hd_ktx(h_corrupt), "failed KTX hash is memoized");

    fs::remove_all(root, ec);
}

}  // namespace

int main() {
    test_fnv1a_and_hex();
    test_ktx1_parse_and_decode();
    test_texpack_hd_ktx_loading();
    std::puts("ktx_texture_tests: OK");
    return 0;
}
