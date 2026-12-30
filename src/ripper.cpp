#include "ripper.h"

#include "cpu.h"
#include "elf_loader.h"
#include "log.h"
#include "objects.h"
#include "physics_fixes.h"

namespace ripper {

namespace {

using objs::rf;
using objs::Vec3;
using objs::wf;

// WeaponRipper: +0x175 in the hand, +0x240 state, +0x248 secondary mode, +0x24c place of the held blade
constexpr u32 kSwitching = 5;

void reverse(u32 weapon, bool on) {
    static const u32 fn = elf::find("_ZN12AnimPlayer3D10setReverseEa");
    const u32 model = mem::r32(weapon + 0x4c), anim = model ? mem::r32(model + 0x18) : 0;
    if (fn && anim) cpu::call(fn, {anim, on});
}
bool g_back = false;  // the switch now playing runs backwards

// WeaponRipper::onTilt: only took a change of mode while idle. The other guns turn round where they are.
void on_tilt(cpu::Ctx& c) {
    const u32 weapon = c.reg(0);
    if (!switching(weapon) || !mem::r8(weapon + 0x175)) return;
    mem::w8(weapon + 0x248, !mem::r8(weapon + 0x248));
    reverse(weapon, g_back = !g_back);
    cpu::skip_function(c, 0);
}
// WeaponRipper::stateTransition: whatever comes next is played forwards again.
void on_state(cpu::Ctx& c) {
    if (g_back) reverse(c.reg(0), g_back = false);
}

// WeaponRipper::updateBlade, with the new place of the blade just set. It is moved out of the one thing it
// touched first; under a body on the floor that is always the body, which pushed the blade down through the
// floor bit by bit. A move into the level is done again with only the level in the way: the blade cuts on
// through the body.
void on_blade_moved(cpu::Ctx& c) {
    static const u32 fn_tweaks = elf::find("_ZN6Tweaks3getEv");
    const u32 weapon = c.reg(4), world = mem::r32(weapon + 0x10), sp = c.sp();
    auto at = [](u32 a) { return Vec3{rf(a), rf(a + 4), rf(a + 8)}; };
    const Vec3 from = at(sp + 0x20), wanted = at(sp + 0x30), to = at(weapon + 0x24c);
    const float radius = rf(cpu::call(fn_tweaks, {}) + 0xa40);
    if (!physics_fixes::sweep(world, from, to, radius, 0x400, 1).hit) return;
    const physics_fixes::Hit h = physics_fixes::sweep(world, from, wanted, radius, 0x400, 1);
    const float k = h.hit ? h.at : 1, off = h.hit ? radius * 0.5f : 0;  // (the game keeps the same distance)
    wf(weapon + 0x24c, from.x + (wanted.x - from.x) * k + h.normal.x * off);
    wf(weapon + 0x250, from.y + (wanted.y - from.y) * k + h.normal.y * off);
    wf(weapon + 0x254, from.z + (wanted.z - from.z) * k + h.normal.z * off);
}

}  // namespace

bool switching(u32 weapon) {
    static const u32 vt = elf::find("_ZTV12WeaponRipper") + 8;
    return weapon && mem::r32(weapon) == vt && mem::r32(weapon + 0x240) == kSwitching;
}

void install() {
    const u32 tilt = elf::find("_ZN12WeaponRipper6onTiltEv"), state = elf::find("_ZN12WeaponRipper15stateTransitionENS_5StateE");
    if (!tilt || !state || !cpu::hook_entry(tilt, "WeaponRipper::onTilt", on_tilt) || !cpu::hook_entry(state, "WeaponRipper::stateTransition", on_state))
        LOGW("ripper: its fire mode switch is the game's own");
    // (ldr r3, [r4, #0x26c]; rsb sb, sb, r3)
    const u32 moved = elf::find("_ZN12WeaponRipper11updateBladeEi") + 0x2b0;
    if (mem::r32(moved) != 0xE594326C || mem::r32(moved + 4) != 0xE0699003 || !cpu::hook_entry(moved, "ripper: blade moved", on_blade_moved))
        LOGW("ripper: bodies can push the blade");
}

}  // namespace ripper
