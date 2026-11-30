// Asset-free host portability tests for ARM64 / Linux support:
//   - host page-size policy (4096 accepted; 16384, 65536, <=0 rejected clearly)
//   - char signedness edge cases (0x00, 0x7F, 0x80, 0xFF, EOF)
//   - guest fixed-width integer and unaligned memory read/write contracts
#include "host_page_policy.h"
#include "hle/hle.h"
#include "memory.h"
#include "save_io.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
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
    auto ok = host_page_policy::evaluate(4096);
    require(ok.supported && ok.detected == 4096 && ok.message.empty(), "4096-byte pages must be accepted");

    for (long size : {16384L, 65536L}) {
        auto res = host_page_policy::evaluate(size);
        require(!res.supported && res.detected == size, "larger host page size must be rejected");
        require(res.message.find("4096") != std::string::npos, "error message must state required page size");
        require(res.message.find(std::to_string(size)) != std::string::npos, "error message must state detected page size");
    }

    for (long bad : {0L, -1L}) {
        auto res = host_page_policy::evaluate(bad);
        require(!res.supported && res.detected == bad, "failed page-size query must be rejected");
        require(res.message.find("4096") != std::string::npos, "query failure message must state required page size");
    }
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
        test_char_signedness_and_fixed_width_abi();
        std::cout << "host_portability_tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
