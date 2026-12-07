// Synthetic A32 JIT execution tests exercising the production src/cpu.cpp +
// src/memory.cpp + Dynarmic::A32::Jit integration on the host CPU (x86-64 or ARM64).
// Uses only tiny hand-authored synthetic ARM/Thumb snippets; no game code or assets.
#include "cpu.h"
#include "memory.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cpu {
std::string symbolize(u32) { return "synthetic"; }
}  // namespace cpu

namespace {

void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

constexpr u32 kCodeBase = mem::ELF_BASE + 0x10000u;
constexpr u32 kDataBase = mem::ELF_BASE + 0x20000u;
u32 g_code_cursor = kCodeBase;

u32 emit_arm(std::initializer_list<u32> words) {
    g_code_cursor = (g_code_cursor + 3u) & ~3u;
    u32 start = g_code_cursor;
    for (u32 w : words) {
        mem::w32(g_code_cursor, w);
        g_code_cursor += 4;
    }
    return start;
}

u32 emit_thumb(std::initializer_list<u16> halfwords) {
    g_code_cursor = (g_code_cursor + 3u) & ~3u;
    u32 start = g_code_cursor;
    for (u16 h : halfwords) {
        mem::w16(g_code_cursor, h);
        g_code_cursor += 2;
    }
    return start | 1u;
}

u32 g_sum_fn = 0;

void test_arm_arith_and_branch() {
    // Sum 1..r0:
    //   0: mov r1, #0
    //   4: cmp r0, #0
    //   8: ble +2 (to 24)
    //  12: add r1, r1, r0
    //  16: sub r0, r0, #1
    //  20: b -6 (to 4)
    //  24: mov r0, r1
    //  28: bx lr
    g_sum_fn = emit_arm({
        0xE3A01000u,
        0xE3500000u,
        0xDA000002u,
        0xE0811000u,
        0xE2400001u,
        0xEAFFFFFAu,
        0xE1A00001u,
        0xE12FFF1Eu,
    });
    require(cpu::call(g_sum_fn, {0}) == 0u, "sum(0) == 0");
    require(cpu::call(g_sum_fn, {10}) == 55u, "sum(10) == 55");
    require(cpu::call(g_sum_fn, {100}) == 5050u, "sum(100) == 5050");
}

void test_thumb_entry_and_return() {
    // Thumb: (r0 + r1) << 1
    //   adds r0, r0, r1  -> 0x1840
    //   lsls r0, r0, #1  -> 0x0040
    //   bx lr            -> 0x4770
    //   nop              -> 0x46C0
    u32 fn = emit_thumb({0x1840u, 0x0040u, 0x4770u, 0x46C0u});
    require(cpu::call(fn, {13, 8}) == 42u, "Thumb (13 + 8) * 2 == 42");
}

void test_svc_callback() {
    u32 stub = cpu::register_hle("jit_test_add5", [](cpu::Ctx& c) {
        // Exercises r0..r3 plus 5th argument on stack.
        c.ret(c.arg(0) + c.arg(1) + c.arg(2) + c.arg(3) + c.arg(4));
    });
    require(cpu::call(stub, {10, 20, 30, 40, 50}) == 150u, "SVC callback with 5 args == 150");
}

void test_guest_memory_ops() {
    // Load u8 at [r0+0], u16 at [r0+2], u32 at [r0+4], store sum at [r0+8], return sum.
    u32 fn = emit_arm({
        0xE5D01000u,  // ldrb r1, [r0, #0]
        0xE1D020B2u,  // ldrh r2, [r0, #2]
        0xE5903004u,  // ldr  r3, [r0, #4]
        0xE0811002u,  // add  r1, r1, r2
        0xE0811003u,  // add  r1, r1, r3
        0xE5801008u,  // str  r1, [r0, #8]
        0xE1A00001u,  // mov  r0, r1
        0xE12FFF1Eu,  // bx   lr
    });
    mem::w8(kDataBase + 0, 0x85u);
    mem::w16(kDataBase + 2, 0x1234u);
    mem::w32(kDataBase + 4, 0x00010000u);
    mem::w32(kDataBase + 8, 0u);
    u32 expected = 0x85u + 0x1234u + 0x00010000u;
    require(cpu::call(fn, {kDataBase}) == expected, "memory load/store sum return");
    require(mem::r32(kDataBase + 8) == expected, "memory store persisted to guest RAM");

    // Unaligned 32-bit load: ldr r0, [r0, #1]; bx lr
    u32 unaligned = emit_arm({0xE5900001u, 0xE12FFF1Eu});
    mem::w32(kDataBase + 0x21, 0xCAFEBABEu);
    require(cpu::call(unaligned, {kDataBase + 0x20}) == 0xCAFEBABEu, "unaligned guest 32-bit load");
}

void test_vfp_and_fpscr() {
    // *(float*)r0 = (*(float*)r0 + *(float*)r1) * *(float*)r2
    u32 fn = emit_arm({
        0xED900A00u,  // vldr s0, [r0]
        0xED911A00u,  // vldr s2, [r1]
        0xED922A00u,  // vldr s4, [r2]
        0xEE300A01u,  // vadd.f32 s0, s0, s2
        0xEE200A02u,  // vmul.f32 s0, s0, s4
        0xED800A00u,  // vstr s0, [r0]
        0xE12FFF1Eu,  // bx lr
    });
    auto put_f = [](u32 a, float v) {
        u32 bits = 0;
        std::memcpy(&bits, &v, 4);
        mem::w32(a, bits);
    };
    auto get_f = [](u32 a) {
        u32 bits = mem::r32(a);
        float v = 0;
        std::memcpy(&v, &bits, 4);
        return v;
    };
    put_f(kDataBase + 0x40, 1.5f);
    put_f(kDataBase + 0x44, 2.25f);
    put_f(kDataBase + 0x48, 4.0f);
    cpu::call(fn, {kDataBase + 0x40, kDataBase + 0x44, kDataBase + 0x48});
    require(std::fabs(get_f(kDataBase + 0x40) - 15.0f) < 1e-6f, "VFP (1.5 + 2.25) * 4.0 == 15.0");
}

void test_nested_calls() {
    u32 cb = cpu::register_hle("jit_test_nested", [](cpu::Ctx& c) {
        // Guest -> host callback -> nested guest call (depth 1 JIT)
        u32 inner = cpu::call(g_sum_fn, {c.arg(0)});
        c.ret(inner + 1000u);
    });
    // Outer ARM function: push {r4, lr}; mov r4, r0; blx r1; add r0, r0, r4; pop {r4, pc}
    u32 outer = emit_arm({
        0xE92D4010u,  // push {r4, lr}
        0xE1A04000u,  // mov r4, r0
        0xE12FFF31u,  // blx r1
        0xE0800004u,  // add r0, r0, r4
        0xE8BD8010u,  // pop {r4, pc}
    });
    require(cpu::call(outer, {10, cb}) == 1065u, "nested guest->host->guest call == 55 + 1000 + 10");
}

void test_exclusives_and_kuser() {
    // Atomic add via LDREX/STREX loop (exercises Dynarmic global_monitor on both x86-64 and ARM64):
    //   0: ldrex r2, [r0]
    //   4: add   r2, r2, r1
    //   8: strex r3, r2, [r0]
    //  12: cmp   r3, #0
    //  16: bne   -6 (to 0)
    //  20: mov   r0, r2
    //  24: bx    lr
    u32 atomic_add = emit_arm({
        0xE1902F9Fu,
        0xE0822001u,
        0xE1803F92u,
        0xE3530000u,
        0x1AFFFFFAu,
        0xE1A00002u,
        0xE12FFF1Eu,
    });
    constexpr u32 kCounter = kDataBase + 0x80;
    mem::w32(kCounter, 5u);
    require(cpu::call(atomic_add, {kCounter, 7u}) == 12u, "LDREX/STREX add returns 12");
    require(mem::r32(kCounter) == 12u, "LDREX/STREX updated guest memory");

    // Exercise __kuser_memory_barrier (DMB SY; BX LR) and __kuser_cmpxchg.
    cpu::call(0xFFFF0FA0u, {});
    require(cpu::call(0xFFFF0FC0u, {12u, 99u, kCounter}) == 0u, "__kuser_cmpxchg succeeds on match");
    require(mem::r32(kCounter) == 99u, "__kuser_cmpxchg stored new value");
    require(cpu::call(0xFFFF0FC0u, {12u, 100u, kCounter}) == 1u, "__kuser_cmpxchg fails on mismatch");
    require(mem::r32(kCounter) == 99u, "__kuser_cmpxchg preserved value on mismatch");

    // Multi-threaded concurrent LDREX/STREX + independent per-thread JIT state.
    mem::w32(kCounter, 0u);
    constexpr int kThreads = 4;
    constexpr int kIters = 200;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; t++) {
        threads.emplace_back([&] {
            for (int i = 0; i < kIters; i++) {
                cpu::call(atomic_add, {kCounter, 1u});
                if ((i & 31) == 0) {
                    require(cpu::call(g_sum_fn, {10}) == 55u, "thread-local sum(10) == 55");
                }
            }
            cpu::thread_detach();
        });
    }
    for (auto& th : threads) th.join();
    require(mem::r32(kCounter) == u32(kThreads * kIters), "concurrent LDREX/STREX atomic count exact");
}

void test_hook_entry_pc_relative_ldr() {
    // Case A: GCC destructor prologue pattern `push {r4, lr}; ldr r3, [pc, #imm]`
    //   +0: push {r4, lr}       (0xE92D4010)
    //   +4: ldr r3, [pc, #8]    (0xE59F3008) -> PC is +12, target is +20 (literal)
    //   +8: add r0, r0, r3      (0xE0800003)
    //  +12: pop {r4, pc}        (0xE8BD8010)
    //  +16: nop                 (0xE1A00000)
    //  +20: literal 0x12340000
    u32 fn_a = emit_arm({
        0xE92D4010u,
        0xE59F3008u,
        0xE0800003u,
        0xE8BD8010u,
        0xE1A00000u,
        0x12340000u,
    });
    static u32 seen_a = 0;
    seen_a = 0;
    require(cpu::hook_entry(fn_a, "test_dtor_i1", [](cpu::Ctx& c) { seen_a = c.arg(0); }),
            "hook_entry must accept PC-relative LDR in instruction 1");
    require(cpu::call(fn_a, {0x5678u}) == 0x12345678u, "hooked fn_a preserves relocated literal in r3");
    require(seen_a == 0x5678u, "fn_a hook callback ran with original arg0");

    // Case B: Hud::~Hud pattern `ldr r3, [pc, #imm]; push {r4, lr}; add r3, pc, r3` (PIC offset)
    //   +0: ldr r3, [pc, #12]   (0xE59F300C) -> PC is +8, target is +20 (literal 0x00000100)
    //   +4: push {r4, lr}       (0xE92D4010)
    //   +8: add r3, pc, r3      (0xE08F3003) -> PC is (fn_b + 8) + 8 = fn_b + 16
    //  +12: mov r0, r3          (0xE1A00003)
    //  +16: pop {r4, pc}        (0xE8BD8010)
    //  +20: literal 0x00000100
    u32 fn_b = emit_arm({
        0xE59F300Cu,
        0xE92D4010u,
        0xE08F3003u,
        0xE1A00003u,
        0xE8BD8010u,
        0x00000100u,
    });
    static bool ran_b = false;
    ran_b = false;
    require(cpu::hook_entry(fn_b, "test_dtor_i0_pic", [](cpu::Ctx&) { ran_b = true; }),
            "hook_entry must accept PC-relative LDR in instruction 0");
    require(cpu::call(fn_b, {}) == fn_b + 16u + 0x100u, "hooked fn_b preserves PIC add r3, pc, r3 semantics");
    require(ran_b, "fn_b hook callback ran");

    // Case C: Both i0 and i1 are PC-relative LDR (including negative offset U=0 on i0).
    //   -4: literal 0x0000ABCD
    //   +0: ldr r1, [pc, #-12]  (0xE51F100C) -> PC is +8, target is -4
    //   +4: ldr r2, [pc, #4]    (0xE59F2004) -> PC is +12, target is +16
    //   +8: add r0, r1, r2      (0xE0810002)
    //  +12: bx lr               (0xE12FFF1E)
    //  +16: literal 0x00100000
    u32 pre_c = emit_arm({
        0x0000ABCDu,
        0xE51F100Cu,
        0xE59F2004u,
        0xE0810002u,
        0xE12FFF1Eu,
        0x00100000u,
    });
    u32 fn_c = pre_c + 4u;
    static bool skip_c = false;
    skip_c = false;
    require(cpu::hook_entry(fn_c, "test_dual_ldr", [](cpu::Ctx& c) {
                if (skip_c) cpu::skip_function(c, 0xCAFEu);
            }),
            "hook_entry must accept PC-relative LDR in both i0 (U=0) and i1 (U=1)");
    require(cpu::call(fn_c, {}) == 0x0010ABCDu, "dual relocated literals do not collide");
    skip_c = true;
    require(cpu::call(fn_c, {}) == 0xCAFEu, "skip_function works on PC-relative hooked function");

    // Case D: Non-LDR PC-relative prologues (branch, LDR PC, ADD PC) must still be rejected.
    u32 bad_branch = emit_arm({0xEA000000u, 0xE12FFF1Eu});  // b +0; bx lr
    require(!cpu::hook_entry(bad_branch, "bad_b", [](cpu::Ctx&) {}), "branch prologue must be rejected");
    u32 bad_ldrpc = emit_arm({0xE59FF000u, 0xE12FFF1Eu});   // ldr pc, [pc, #0]
    require(!cpu::hook_entry(bad_ldrpc, "bad_ldrpc", [](cpu::Ctx&) {}), "LDR PC prologue must be rejected");
    u32 bad_addpc = emit_arm({0xE92D4010u, 0xE08F0000u});   // push {r4, lr}; add r0, pc, r0
    require(!cpu::hook_entry(bad_addpc, "bad_addpc", [](cpu::Ctx&) {}), "ADD PC prologue must be rejected");

    // Case E: replace_function handles prologues with PC-relative BL (e.g. SoundManager::stopAllOneShotSounds).
    u32 bl_prologue = emit_arm({0xE92D41F0u, 0xEBFFFFA1u, 0xE8BD81F0u});
    static u32 replaced_arg = 0;
    replaced_arg = 0;
    require(cpu::replace_function(bl_prologue, "test_replace_bl", [](cpu::Ctx& c) {
                replaced_arg = c.arg(0);
                c.ret(c.arg(0) + 42u);
            }),
            "replace_function must accept PC-relative BL in prologue");
    require(cpu::call(bl_prologue, {100u}) == 142u, "replaced function returns host handler value");
    require(replaced_arg == 100u, "replaced function received original arg0");
    require(!cpu::replace_function(bl_prologue | 1u, "test_replace_thumb", [](cpu::Ctx&) {}),
            "replace_function must reject Thumb addresses");
}

}  // namespace

int main() {
    try {
        require(mem::init(), "mem::init");
        mem::commit(kCodeBase, 0x10000u);
        mem::commit(kDataBase, 0x10000u);
        require(cpu::init(), "cpu::init");
        test_arm_arith_and_branch();
        test_thumb_entry_and_return();
        test_svc_callback();
        test_guest_memory_ops();
        test_vfp_and_fpscr();
        test_nested_calls();
        test_exclusives_and_kuser();
        test_hook_entry_pc_relative_ldr();
        std::cout << "jit_execution_tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
