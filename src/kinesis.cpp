#include "kinesis.h"

#include <algorithm>
#include <cmath>

#include "cpu.h"
#include "elf_loader.h"
#include "guest_util.h"
#include "log.h"
#include "memory.h"
#include "objects.h"

namespace kinesis {

namespace {

using objs::rf;
using objs::Vec3;
using objs::wf;

constexpr int kLostMs = 1000;        // out of sight and out of place this long: let go
constexpr float kOutOfPlace = 1.0f;  // metres from where it is held
constexpr float kTooFar = 15.0f;
constexpr u32 kSees = 0x997;         // what blocks the view of an object (the game's own mask)

Vec3 at(u32 a) { return {rf(a), rf(a + 4), rf(a + 8)}; }
float distance(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

// How far one can see from a to b, 0..1, looking past `obj`.
float clear_part(u32 world, u32 a, u32 b, u32 obj) {
    static const u32 fn = elf::find("_ZNK9GameWorld14isPointVisibleERK9btVector3S2_PfsP10GameObject"), out = mem::heap_alloc(16);
    if (!fn || !world) return 1;
    wf(out, 1);
    return cpu::call(fn, {world, a, b, out, kSees, obj}) & 0xff ? 1.0f : rf(out);
}

// Where the class keeps "can be picked up", the byte that its isTelekinesisable returns.
u32 can_take_flag(u32 obj) {
    static const u32 limb = elf::find("_ZNK14GameObjectLimb17isTelekinesisableEv");
    return obj + (mem::r32(mem::r32(obj) + 0x5c) == limb ? 0x243u : 0x21bu);
}

// GameObjectTelekinesisBeam::onUpdate, before it asks whether the object it holds (+0x174) could be picked up
// anew, and lets go if not: in front of the player, near, and with four clear lines to it. A quick turn, a
// corner or a door frame was enough. r4 = beam, r5 = milliseconds.
void on_ask(cpu::Ctx& c) {
    static u32 held = 0;
    static int lost_ms = 0;
    const u32 beam = c.reg(4), obj = mem::r32(beam + 0x174);
    if (obj != held) held = obj, lost_ms = 0;
    if (!obj || (guest::vcall(obj, 0x5c) & 0xff)) {
        lost_ms = 0;
        return;
    }
    static const u32 fn_player = elf::find("_ZNK10GameObject9getPlayerEv"), points = mem::heap_alloc(32, 16);
    const Vec3 p = objs::pos(cpu::call(fn_player, {beam})), o = objs::pos(obj);
    const float apart = distance(p, o);
    if (apart > kTooFar) return;
    wf(points, p.x), wf(points + 4, p.y), wf(points + 8, p.z), wf(points + 12, 0);
    wf(points + 16, o.x), wf(points + 20, o.y), wf(points + 24, o.z), wf(points + 28, 0);
    const bool lost = distance(o, at(beam + 0x18c)) > kOutOfPlace && clear_part(mem::r32(beam + 0x10), points, points + 16, obj) < 1;
    lost_ms = lost ? lost_ms + s32(c.reg(5)) : 0;
    if (lost_ms < kLostMs) mem::w8(can_take_flag(obj), 1);
}

// GameObjectTelekinesisBeam::updateTransform(place): the place the object is held at stays on this side of
// walls. Power cells are left alone, their docks are in the wall.
void on_place(cpu::Ctx& c) {
    const u32 beam = c.reg(0), place = c.reg(1), obj = mem::r32(beam + 0x174);
    if (!obj || mem::r32(beam + 0x1a8) != 3) return;  // (3 = held)
    if (const u32 type = mem::r32(obj + 0x28); type == 0x48 || type == 0x49) return;
    const Vec3 from = at(beam + 0x17c), to = at(place);
    const float all = distance(from, to), see = clear_part(mem::r32(beam + 0x10), beam + 0x17c, place, obj);
    if (see >= 1 || all < 0.5f) return;
    const float k = std::max(see * all - rf(beam + 0x1c0) * 0.5f, 0.4f) / all;  // (+0x1c0: the object's size)
    if (k >= 1) return;
    wf(place, from.x + (to.x - from.x) * k), wf(place + 4, from.y + (to.y - from.y) * k), wf(place + 8, from.z + (to.z - from.z) * k);
}

}  // namespace

void install() {
    const u32 update = elf::find("_ZN25GameObjectTelekinesisBeam8onUpdateEi"), place = elf::find("_ZN25GameObjectTelekinesisBeam15updateTransformERK9btVector3");
    // (ldr r3, [r4, #0x174]; mov r0, r3)
    const u32 ask = update + 0x7c;
    if (!update || !place || mem::r32(ask) != 0xE5943174 || mem::r32(ask + 4) != 0xE1A00003 || !cpu::hook_entry(ask, "kinesis: still held", on_ask) ||
        !cpu::hook_entry(place, "TelekinesisBeam::updateTransform", on_place))
        LOGW("kinesis: the game's own hold is used");
}

}  // namespace kinesis
