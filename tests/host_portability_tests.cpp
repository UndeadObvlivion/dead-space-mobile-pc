// Asset-free host portability tests for ARM64 / Linux support:
//   - host page-size policy (4096..65536 powers of two accepted; invalid sizes rejected)
//   - SubpageTracker simulation for 4 KiB, 16 KiB, and 64 KiB host kernels
//   - OpenGL capability & shadow-atlas sizing resolution for Mesa/ARM64 GPUs
//   - char signedness edge cases (0x00, 0x7F, 0x80, 0xFF, EOF)
//   - guest fixed-width integer and unaligned memory read/write contracts
#include "host_page_policy.h"
#include "hle/hle.h"
#include "memory.h"
#include "render/gl_caps.h"
#include "save_io.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

std::vector<u8> g_guest(1 << 20);
std::map<std::string, cpu::HleFn> g_imports;

struct Registers {
    u32 r[16]{};
    cpu::Ctx ctx{reinterpret_cast<cpu::Cpu*>(this)};
    Registers() { r[13] = 0x70000; }
};

void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

void test_host_page_policy() {
    for (long size : {4096L, 8192L, 16384L, 32768L, 65536L}) {
        auto ok = host_page_policy::evaluate(size);
        require(ok.supported && ok.detected == size && ok.message.empty(),
                "power-of-two host page size in 4096..65536 must be accepted");
    }

    for (long bad : {0L, -1L, 2048L, 12288L, 131072L}) {
        auto res = host_page_policy::evaluate(bad);
        require(!res.supported && res.detected == bad, "unsupported host page size must be rejected");
        require(!res.message.empty(), "rejected host page size must provide diagnostic message");
    }
}

void test_subpage_tracker_16k_and_64k() {
    // Simulated 256 KiB address space on a 16 KiB host kernel (16 host pages, 4 subpages each).
    constexpr std::uint64_t kSpace = 256 * 1024;
    constexpr std::size_t kHost16 = 16384;
    host_page_policy::SubpageTracker tr;
    require(tr.init(kHost16, kSpace), "SubpageTracker 16 KiB init");
    require(tr.host_page_size() == kHost16 && tr.subpages_per_host() == 4, "16 KiB geometry");

    std::vector<bool> os_mapped(kSpace / kHost16, false);
    std::vector<u8> backing(kSpace, 0);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> commits, decommits;

    auto os_commit = [&](std::uint64_t base, std::uint64_t len) {
        require((base % kHost16) == 0 && (len % kHost16) == 0 && len > 0, "16 KiB commit must be host-aligned");
        commits.emplace_back(base, len);
        for (std::uint64_t a = base; a < base + len; a += kHost16) {
            require(!os_mapped[a / kHost16], "must not redundantly OS-commit live host page");
            os_mapped[a / kHost16] = true;
        }
        return true;
    };
    auto zero_sub = [&](std::uint64_t addr, std::uint64_t len) {
        require(os_mapped[addr / kHost16], "zeroing subpage requires live host page");
        std::memset(backing.data() + addr, 0, std::size_t(len));
    };
    auto os_decommit = [&](std::uint64_t base, std::uint64_t len) {
        require((base % kHost16) == 0 && (len % kHost16) == 0 && len > 0, "16 KiB decommit must be host-aligned");
        decommits.emplace_back(base, len);
        for (std::uint64_t a = base; a < base + len; a += kHost16) {
            require(os_mapped[a / kHost16], "must only OS-decommit live host page");
            os_mapped[a / kHost16] = false;
            std::memset(backing.data() + a, 0, kHost16);
        }
    };

    // Commit subpage 0 (0x0000..0x1000) -> commits host page 0.
    require(tr.commit_range(0x0000, 0x1000, os_commit), "commit subpage 0");
    require(commits.size() == 1 && commits[0] == std::make_pair(std::uint64_t(0), std::uint64_t(kHost16)),
            "single 16 KiB OS commit");
    std::memset(backing.data() + 0x0000, 0xAA, 4096);

    // Commit sibling subpage 1 (0x1000..0x2000) -> no new OS commit; subpage 0 data preserved.
    require(tr.commit_range(0x1000, 0x2000, os_commit), "commit subpage 1");
    require(commits.size() == 1, "sibling subpage reuses live 16 KiB host page");
    require(backing[0x0000] == 0xAA, "sibling commit preserves existing subpage");
    std::memset(backing.data() + 0x1000, 0xBB, 4096);

    // Overlapping re-commit of subpage 0 (e.g. adjacent ELF segments) must not touch data.
    require(tr.commit_range(0x0000, 0x1000, os_commit), "re-commit subpage 0");
    require(commits.size() == 1 && backing[0x0000] == 0xAA && backing[0x1000] == 0xBB,
            "overlapping re-commit preserves data");

    // Decommit subpage 0 while subpage 1 is still live -> host page stays mapped, subpage 0 zeroed, subpage 1 intact.
    tr.decommit_range(0x0000, 0x1000, zero_sub, os_decommit);
    require(decommits.empty() && os_mapped[0], "host page stays mapped while sibling subpage is live");
    require(backing[0x0000] == 0x00 && backing[0x0FFF] == 0x00, "decommitted subpage zeroed");
    require(backing[0x1000] == 0xBB && backing[0x1FFF] == 0xBB, "live sibling subpage untouched");

    // Decommit last live subpage 1 -> now host page 0 is OS-decommitted.
    tr.decommit_range(0x1000, 0x2000, zero_sub, os_decommit);
    require(decommits.size() == 1 && decommits[0] == std::make_pair(std::uint64_t(0), std::uint64_t(kHost16)),
            "host page OS-decommitted once last subpage freed");
    require(!os_mapped[0], "host page 0 unmapped");

    // Multi-host-page span (0x3000..0xD000 spans host pages 0,1,2,3 -> coalesced single 64 KiB OS commit).
    commits.clear();
    decommits.clear();
    require(tr.commit_range(0x3000, 0xD000, os_commit), "commit multi-host span");
    require(commits.size() == 1 && commits[0] == std::make_pair(std::uint64_t(0), std::uint64_t(4 * kHost16)),
            "multi-host commit coalesced");
    // Decommit middle two host pages (0x4000..0xC000) -> outer partial pages stay live, middle 32 KiB freed in 1 call.
    tr.decommit_range(0x4000, 0xC000, zero_sub, os_decommit);
    require(decommits.size() == 1 && decommits[0] == std::make_pair(std::uint64_t(kHost16), std::uint64_t(2 * kHost16)),
            "middle host pages coalesced decommit");
    require(os_mapped[0] && !os_mapped[1] && !os_mapped[2] && os_mapped[3], "outer host pages remain live");

    // 64 KiB host page kernel (16 subpages per host page).
    host_page_policy::SubpageTracker tr64;
    require(tr64.init(65536, 256 * 1024), "SubpageTracker 64 KiB init");
    int c64 = 0, d64 = 0;
    require(tr64.commit_range(0x0000, 0x10000, [&](std::uint64_t b, std::uint64_t l) {
        require(b == 0 && l == 65536, "64 KiB commit alignment");
        ++c64;
        return true;
    }), "64 KiB full page commit");
    require(c64 == 1 && tr64.host_mask_at(0) == 0xFFFFu, "64 KiB mask has all 16 bits set");
    tr64.decommit_range(0x0000, 0xF000, [](std::uint64_t, std::uint64_t) {},
                        [&](std::uint64_t, std::uint64_t) { ++d64; });
    require(d64 == 0 && tr64.host_mask_at(0) == 0x8000u, "64 KiB stays live with 1 subpage left");
    tr64.decommit_range(0xF000, 0x10000, [](std::uint64_t, std::uint64_t) {},
                        [&](std::uint64_t b, std::uint64_t l) {
                            require(b == 0 && l == 65536, "64 KiB decommit alignment");
                            ++d64;
                        });
    require(d64 == 1 && tr64.host_mask_at(0) == 0u, "64 KiB decommitted when empty");

    // 4 KiB host page fast path passes ranges straight through.
    host_page_policy::SubpageTracker tr4;
    require(tr4.init(4096, 65536), "SubpageTracker 4 KiB init");
    bool saw_4k = false;
    require(tr4.commit_range(0x2000, 0x5000, [&](std::uint64_t b, std::uint64_t l) {
        saw_4k = (b == 0x2000 && l == 0x3000);
        return true;
    }), "4 KiB direct commit");
    require(saw_4k, "4 KiB fast path passes exact range");
}

void test_gl_caps_resolution() {
    int maj = 0, min = 0;
    require(render::gl_caps::parse_gl_version("4.5 (Compatibility Profile) Mesa 25.0.7", maj, min) && maj == 4 && min == 5,
            "parse Mesa 4.5 version string");
    require(render::gl_caps::parse_gl_version("3.1 Mesa 23.2.1-1", maj, min) && maj == 3 && min == 1,
            "parse Mesa 3.1 version string");
    require(!render::gl_caps::parse_gl_version(nullptr, maj, min) && maj == 0 && min == 0,
            "null GL version rejected");
    require(!render::gl_caps::parse_gl_version("invalid", maj, min), "malformed GL version rejected");

    // Desktop / llvmpipe GL 4.5, 16384 max texture size.
    render::gl_caps::Inputs desk{};
    desk.gl_major = 4;
    desk.gl_minor = 5;
    desk.have_clip_proc = true;
    desk.have_sampler_procs = true;
    desk.ext_aniso = true;
    desk.reported_max_aniso = 16.0f;
    desk.have_gbuf_procs = true;
    desk.max_draw_buffers = 8;
    desk.max_color_attachments = 8;
    desk.max_texture_size = 16384;
    auto r_desk = render::gl_caps::resolve(desk);
    require(r_desk.clip_control_ok && r_desk.samplers_ok && r_desk.aniso_ok && r_desk.max_aniso == 16 && r_desk.gbuf_ok,
            "desktop 4.5 full feature set");
    require(r_desk.shadow_size == 2048 && r_desk.tile_size == 1024 && r_desk.bake_size == 512,
            "desktop 16384 keeps full shadow atlas sizes");

    // ARM64 Mesa V3D / Panfrost profile: GL 3.1, max_tex=4096, non-null glXGetProcAddress stub for glClipControl!
    render::gl_caps::Inputs arm{};
    arm.gl_major = 3;
    arm.gl_minor = 1;
    arm.have_clip_proc = true;        // Mesa GLX returns non-null stub even when unsupported!
    arm.ext_clip_control = false;
    arm.have_sampler_procs = true;
    arm.ext_sampler_objects = false;  // GL 3.1 without ARB_sampler_objects
    arm.ext_aniso = false;
    arm.reported_max_aniso = 16.0f;
    arm.have_gbuf_procs = true;
    arm.max_draw_buffers = 4;
    arm.max_color_attachments = 4;
    arm.max_texture_size = 4096;
    auto r_arm = render::gl_caps::resolve(arm);
    require(!r_arm.clip_control_ok, "Mesa GL 3.1 without ARB_clip_control must not enable reversed-Z");
    require(!r_arm.samplers_ok, "GL 3.1 without ARB_sampler_objects must not enable samplers");
    require(!r_arm.aniso_ok && r_arm.max_aniso == 1, "missing anisotropy extension clamps aniso to 1");
    require(r_arm.gbuf_ok, "4 draw buffers & attachments enables gbuf");
    require(r_arm.shadow_size == 2048 && r_arm.tile_size == 512 && r_arm.bake_size == 256,
            "4096 max_tex scales tile (2048x3072) and bake (4096x2048) atlases within 4096");
    require(r_arm.tile_size * 6 <= 4096 && r_arm.bake_size * 16 <= 4096,
            "scaled atlases fit strictly inside GL_MAX_TEXTURE_SIZE");

    // Render target clamping preserves aspect ratio when display exceeds GPU limit.
    int w = 5120, h = 2880;
    render::gl_caps::clamp_render_target_dims(w, h, 4096);
    require(w == 4096 && h == 2304, "5K target clamps proportionally to 4096x2304");
    int w2 = 1920, h2 = 1080;
    render::gl_caps::clamp_render_target_dims(w2, h2, 4096);
    require(w2 == 1920 && h2 == 1080, "1080p target unchanged under 4096 limit");
}

void test_char_signedness_and_fixed_width_abi() {
    static_assert(sizeof(u8) == 1 && sizeof(u16) == 2 && sizeof(u32) == 4 && sizeof(u64) == 8);
    static_assert(sizeof(std::int8_t) == 1 && sizeof(std::int16_t) == 2 && sizeof(s32) == 4 && sizeof(s64) == 8);
    static_assert(std::numeric_limits<std::int8_t>::min() == -128 && std::numeric_limits<std::int8_t>::max() == 127);
    static_assert(std::numeric_limits<u8>::min() == 0 && std::numeric_limits<u8>::max() == 255);

    // High-bit bytes and EOF sentinel must remain unambiguous regardless of plain char signedness.
    const u8 samples[] = {0x00, 0x7F, 0x80, 0xFF};
    for (size_t i = 0; i < 4; i++) {
        mem::w8(0x1000 + u32(i), samples[i]);
        require(mem::r8(0x1000 + u32(i)) == samples[i], "mem::r8 must preserve raw unsigned byte");
        int as_getc = int(mem::r8(0x1000 + u32(i)));
        require(as_getc != EOF, "0xFF byte must never collide with EOF (-1)");
    }

    // Little-endian and unaligned guest reads/writes.
    mem::w32(0x1100, 0x89ABCDEFu);
    require(mem::r8(0x1100) == 0xEFu && mem::r8(0x1101) == 0xCDu && mem::r8(0x1102) == 0xABu && mem::r8(0x1103) == 0x89u,
            "guest memory must be little-endian");
    mem::w32(0x1105, 0xDEADBEEFu);
    require(mem::r32(0x1105) == 0xDEADBEEFu, "unaligned 32-bit guest read/write must round-trip");
    mem::w16(0x1109, 0x80FFu);
    require(mem::r16(0x1109) == 0x80FFu, "unaligned 16-bit guest read/write must round-trip");

    // printf signed/unsigned char formatting must not depend on host plain-char signedness.
    Registers regs;
    regs.r[0] = 0xFFu;
    regs.r[1] = 0x80u;
    regs.r[2] = 0xFFu;
    hle::ArgReader ar = hle::ArgReader::slots(regs.ctx, 0);
    std::string formatted = hle::format("%hhd,%hhd,%hhu", ar);
    require(formatted == "-1,-128,255", "printf %hhd/%hhu must follow explicit signed/unsigned semantics");
    require(render::gl_caps::is_below_min_render_target(100, 100), "100x100 is below 320x240 minimum");
    require(render::gl_caps::is_below_min_render_target(640, 120), "640x120 is below 320x240 minimum (height)");
    require(render::gl_caps::is_below_min_render_target(200, 480), "200x480 is below 320x240 minimum (width)");
    require(!render::gl_caps::is_below_min_render_target(320, 240), "exact minimum 320x240 is supported");
    require(!render::gl_caps::is_below_min_render_target(1920, 1080), "1920x1080 is supported");
    int parsed = 0;
    require(!render::gl_caps::parse_positive_int("0", parsed) &&
                !render::gl_caps::parse_positive_int("-1", parsed) &&
                !render::gl_caps::parse_positive_int("", parsed) &&
                !render::gl_caps::parse_positive_int("640px", parsed) &&
                !render::gl_caps::parse_positive_int("999999999999", parsed) &&
                render::gl_caps::parse_positive_int("640", parsed) && parsed == 640,
            "parse_positive_int rejects zero/negative/malformed values and accepts positive integers");
}

}  // namespace

namespace mem {
u8* g_base = ::g_guest.data();
std::array<u8*, (1u << 20)>* g_page_table = nullptr;
bool is_mapped(u32 address) { return address < ::g_guest.size(); }
}  // namespace mem

namespace cpu {
u32 Ctx::reg(int i) const { return reinterpret_cast<const Registers*>(c)->r[i]; }
void Ctx::set_reg(int i, u32 v) { reinterpret_cast<Registers*>(c)->r[i] = v; }
}  // namespace cpu

namespace hle {
void reg(const char* name, cpu::HleFn fn) { g_imports[name] = fn; }
void set_errno(int) {}
std::FILE* stdio_host_file(u32) { return nullptr; }
int host_errno_to_guest(int e) { return e; }
}  // namespace hle

namespace save_io {
std::size_t fwrite(const void*, std::size_t, std::size_t, std::FILE*) { return 0; }
}  // namespace save_io

namespace logging {
bool g_verbose = false;
void write(char, const char*, ...) {}
}  // namespace logging

int main() {
    try {
        test_host_page_policy();
        test_subpage_tracker_16k_and_64k();
        test_gl_caps_resolution();
        test_char_signedness_and_fixed_width_abi();
        std::cout << "host_portability_tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
