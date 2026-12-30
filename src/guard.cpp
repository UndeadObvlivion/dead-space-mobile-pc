#include "guard.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <vector>

#include "cpu.h"
#include "elf_loader.h"
#include "log.h"

namespace guard {
namespace {

// The upper part of the heap's range (the port's own malloc grows from the bottom)
constexpr u32 kBegin = 0x38000000, kEnd = mem::HEAP_END, kPad = 0xE7;
constexpr u32 kSlack = 64;  // zeros behind each block: the game reads a little too far in places (names in models), which is harmless

struct Block {
    u32 pages = 0, size = 0;  // bytes with the padding in front; the block itself
    bool live = false;
    std::vector<u32> from;    // who allocated it, or freed it: return addresses on the stack
};
std::map<u32, Block> g_blocks;  // by the first page
std::mutex g_lock;
u32 g_next = kBegin;
bool g_on = false;

std::vector<u32> callers(cpu::Ctx& c) {
    std::vector<u32> v{c.lr()};
    const u32 lo = mem::ELF_BASE + 0x35000, hi = mem::ELF_BASE + 0x3c0000;
    for (u32 sp = c.sp(), i = 0; i < 160 && v.size() < 12 && mem::is_mapped(sp + i * 4); i++)
        if (const u32 w = mem::r32(sp + i * 4); w > lo && w < hi && !(w & 3) && (mem::r32(w - 4) >> 24 & 15) == 11) v.push_back(w);  // (after a BL)
    return v;
}
void print(const char* what, const std::vector<u32>& from) {
    LOGE("  %s", what);
    for (u32 a : from) LOGE("    %08x %s", a, cpu::symbolize(a).c_str());
}

Block* find(u32 addr) {
    auto it = g_blocks.upper_bound(addr);
    if (it == g_blocks.begin()) return nullptr;
    --it;
    return addr < it->first + it->second.pages ? &it->second : nullptr;
}

u32 allocate(cpu::Ctx& c, u32 size, u32 align) {
    std::lock_guard lk(g_lock);
    align = std::max(align, 8u);
    const u32 pages = (std::max(size, 1u) + kSlack + align - 1 + mem::PAGE_SIZE - 1) & ~(mem::PAGE_SIZE - 1);
    for (int turn = 0; turn < 2; turn++) {
        while (g_next + pages <= kEnd) {  // the longest freed go first
            u32 past = 0;
            for (auto it = g_blocks.lower_bound(g_next); it != g_blocks.end() && it->first < g_next + pages; ++it)
                if (it->second.live) past = it->first + it->second.pages;
            if (!past) {
                g_blocks.erase(g_blocks.lower_bound(g_next), g_blocks.lower_bound(g_next + pages));
                const u32 first = g_next;
                g_next += pages;
                mem::commit(first, pages);
                std::memset(mem::host(first), kPad, pages);
                g_blocks[first] = {pages, size, true, callers(c)};
                const u32 at = (first + pages - kSlack - std::max(size, 1u)) & ~(align - 1);
                std::memset(mem::host(at + size), 0, first + pages - (at + size));
                return at;
            }
            g_next = past;
        }
        g_next = kBegin;
    }
    LOGE("guard heap: full");
    return 0;
}
void check_ends(u32 first, const Block& b, u32 at) {
    for (u32 a = first; a < first + b.pages; a++)
        if ((a < at || a >= at + b.size) && mem::r8(a) != (a < at ? kPad : 0)) {
            LOGE("guard heap: block %08x (%u bytes) was written outside of itself, at %+d", at, b.size, int(a - at));
            return print("allocated by", b.from);
        }
}
bool release(cpu::Ctx& c, u32 at) {
    std::lock_guard lk(g_lock);
    Block* b = find(at);
    if (!b) return false;
    const u32 first = std::prev(g_blocks.upper_bound(at))->first;
    if (!b->live) {
        LOGE("guard heap: block %08x (%u bytes) is freed twice", at, b->size);
        print("freed the first time by", b->from);
        print("now by", callers(c));
        return true;
    }
    check_ends(first, *b, at);
    b->live = false;
    b->from = callers(c);
    mem::decommit(first, b->pages);
    return true;
}

void on_malloc(cpu::Ctx& c) {
    if (const u32 a = allocate(c, c.reg(1), 8)) cpu::skip_function(c, a);
}
void on_malloc_aligned(cpu::Ctx& c) {  // (this, size, alignment, offset, flags)
    if (c.reg(3)) return;
    if (const u32 a = allocate(c, c.reg(1), c.reg(2))) cpu::skip_function(c, a);
}
void on_free(cpu::Ctx& c) {
    if (c.reg(1) >= kBegin && c.reg(1) < kEnd && release(c, c.reg(1))) cpu::skip_function(c, 0);
}
void on_realloc(cpu::Ctx& c) {  // (this, block, size, flags)
    const u32 old = c.reg(1), size = c.reg(2);
    if (old && (old < kBegin || old >= kEnd)) return;
    const u32 a = size ? allocate(c, size, 8) : 0;
    if (a && old) {
        u32 had = 0;
        {
            std::lock_guard lk(g_lock);
            if (Block* b = find(old)) had = b->size;
        }
        std::memcpy(mem::host(a), mem::host(old), std::min(had, size));
    }
    if (old) release(c, old);
    cpu::skip_function(c, a);
}

}  // namespace

void explain(u32 addr) {
    if (!g_on) return;
    std::lock_guard lk(g_lock);
    const Block* b = find(addr);
    if (!b) return LOGE("guard heap: %08x is in no block", addr);
    const u32 first = std::prev(g_blocks.upper_bound(addr))->first;
    LOGE("guard heap: %08x is in %s block of %u bytes (pages %08x+%x)", addr, b->live ? "a live" : "an already freed", b->size, first, b->pages);
    print(b->live ? "allocated by" : "freed by", b->from);
}

void install() {
    const std::string cls = "_ZN2EA9Allocator16GeneralAllocator";
    const struct {
        const char* name;
        cpu::HleFn fn;
    } hooks[] = {{"6MallocEji", on_malloc}, {"13MallocAlignedEjjji", on_malloc_aligned}, {"4FreeEPv", on_free}, {"7ReallocEPvji", on_realloc}};
    for (auto& h : hooks) {
        const u32 f = elf::find((cls + h.name).c_str());
        if (!f || !cpu::hook_entry(f, h.name, h.fn)) return LOGE("guard heap: no %s", h.name);
    }
    g_on = true;
    LOGI("guard heap on");
}

}  // namespace guard
