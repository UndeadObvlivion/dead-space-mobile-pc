#include "game_fixes.h"

#include <cmath>

#include "cpu.h"
#include "elf_loader.h"
#include "log.h"
#include "objects.h"

namespace fixes {

namespace {

struct Patch {
    const char* what;
    u32 at, was, now;  // offset in the library, expected instruction, new instruction
};
const Patch kPatches[] = {
    // The chase of a Pregnant / Exploder ends at 2 m or less from the player, the attack that follows needed
    // less than 2 m and otherwise began another chase: at exactly 2 m the two called each other until the
    // stack was full. BPL (not less) -> BHI (greater).
    {"Pregnant at exactly 2 m", 0x157834, 0x5AFFFFCE, 0x8AFFFFCE},
    {"Exploder at exactly 2 m", 0x14836c, 0x5A000021, 0x8A000021},
    // ActionHeadlessRage::onDealDamageTriggerSuccessful takes the normal Slasher's damage for the enhanced
    // one and the other way round. BEQ -> BNE.
    {"Headless Slasher damage", 0x15c188, 0x0A000096, 0x1A000096},
    // LayerGameWorld::getPickupQuad: an item can only be taken while it shows its label, and there were four
    // labels at most. The game makes them as they are needed, so only the limit changes (to eight).
    {"item labels", 0xb2fc8, 0xE3500003, 0xE3500007},
    // btSequentialImpulseConstraintSolver: each new joint constraint should be cleared (r0, 0, 0x88), but the
    // library calls memchr here, not memset, and it starts from whatever was in memory. Limbs flew apart.
    {"joint setup", 0x26325c, 0xEB00A0A0, 0xEBF748B6},
    // GameObjectPlayable::fromSerialized puts the saved health back with the "health low" voice switched on.
    {"health voice on load", 0x19d508, 0xE3A02000, 0xE3A02001},
    // Settings::resetSettingsNotBrightness: subtitles start switched on in every language but English. Now in
    // English too; a choice that is saved stays as it is.
    {"subtitles on at first", 0x1bdc58, 0x13A01000, 0x13A01001},
};

}  // namespace

void install() {
    int done = 0;
    for (auto& p : kPatches) {
        const u32 a = mem::ELF_BASE + p.at;
        if (mem::r32(a) != p.was) {
            LOGW("game fixes: %s: unexpected instruction %08x, left alone", p.what, mem::r32(a));
            continue;
        }
        mem::w32(a, p.now);
        done++;
    }
    LOGI("game fixes: %d of %d in place", done, int(std::size(kPatches)));
}

void remove_broken_limbs(u32 world, u32 held) {
    static u32 fn_destroy = elf::find("_ZN10GameObject7destroyEv");
    if (!world || !fn_destroy) return;
    for (u32 o : objs::world_objects(world)) {
        if (o == held || objs::class_name(o) != "GameObjectLimb" || (objs::flags(o) & 1)) continue;  // (bit 0: going already)
        const objs::Vec3 p = objs::pos(o);
        if (std::isfinite(p.x + p.y + p.z) && std::fabs(p.x) < 5000 && std::fabs(p.y) < 5000 && std::fabs(p.z) < 5000) continue;
        LOGW("game fixes: limb %08x at %g %g %g taken away", o, p.x, p.y, p.z);
        cpu::call(fn_destroy, {o});
        return;  // (one at a time: the list changes)
    }
}

}  // namespace fixes
