#include "physics_fixes.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstring>
#include <string>
#include <vector>

#include "cpu.h"
#include "elf_loader.h"
#include "guest_util.h"
#include "log.h"
#include "memory.h"
#include "objects.h"

namespace physics_fixes {

namespace {

using objs::Vec3;
using objs::rf;
using objs::wf;

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 a) { return std::sqrt(dot(a, a)); }

constexpr float kStep = 1.0f / 60;

void put(u32 at, Vec3 v) { wf(at, v.x), wf(at + 4, v.y), wf(at + 8, v.z), wf(at + 12, 0); }

// ---------------------------------------------------------------- physics in step with the picture
// GameWorld::update moves lifts, cameras and enemies every frame, but the physics (the player, loose objects)
// only in whole steps of 1/60 s. Above 60 frames a second some frames had no step, and the two shook against
// each other. Now such a frame has one step as long as the frame. Up to 60 nothing changes.
void on_step_simulation(cpu::Ctx& c) {
    const u32 world = c.reg(0), left_over = world + 0xfc;
    float dt, fixed;
    const u32 rdt = c.reg(1), rfixed = c.reg(3);
    std::memcpy(&dt, &rdt, 4);
    std::memcpy(&fixed, &rfixed, 4);
    if (std::fabs(fixed - kStep) > 1e-5f || !(dt > 0) || dt >= kStep - 1e-4f) return;
    float all = dt + rf(left_over);
    if (all < 0.0035f) {  // (hundreds of frames a second: collect a few)
        fixed = 0.0035f;
    } else {
        fixed = all > kStep ? all * 0.5f : all;  // (time left over from frames that were slower)
        dt = all;
        wf(left_over, 0);
    }
    u32 v;
    std::memcpy(&v, &dt, 4), c.set_reg(1, v);
    std::memcpy(&v, &fixed, 4), c.set_reg(3, v);
}

// ---------------------------------------------------------------- floors
}  // namespace

Hit sweep(u32 world, Vec3 from, Vec3 to, float radius, u32 group, u32 mask) {
    static const u32 fn_ray = elf::find("_ZNK16btCollisionWorld7rayTestERK9btVector3S2_RNS_17RayResultCallbackE"),
                     fn_ball = elf::find("_ZNK16btCollisionWorld15convexSweepTestEPK13btConvexShapeRK11btTransformS5_RNS_20ConvexResultCallbackEf"),
                     fn_shape = elf::find("_ZN21btConvexInternalShapeC2Ev"), vt_ball = elf::find("_ZTV13btSphereShape"),
                     vt_ray_cb = elf::find("_ZTVN16btCollisionWorld24ClosestRayResultCallbackE"),
                     vt_ball_cb = elf::find("_ZTVN16btCollisionWorld27ClosestConvexResultCallbackE");
    static const u32 mem_ = mem::heap_alloc(512, 16);
    const u32 a = mem_, b = mem_ + 0x40, cb = mem_ + 0x80, shape = mem_ + 0x100;
    const u32 bullet = world ? mem::r32(world + 0xc) : 0;
    Hit h;
    if (!bullet || !fn_ray || !fn_ball || !fn_shape || !vt_ball || !vt_ray_cb || !vt_ball_cb) return h;
    std::memset(mem::host(mem_), 0, 0x100);
    wf(cb + 4, 1);
    if (radius <= 0) {
        // +8 object, +c group, +10 mask, +14 flags, +18 from, +28 to, +38 normal, +48 point
        mem::w32(cb, vt_ray_cb + 8);
        mem::w32(cb + 0xc, group), mem::w32(cb + 0x10, mask);
        put(a, from), put(b, to), put(cb + 0x18, from), put(cb + 0x28, to);
        cpu::call(fn_ray, {bullet, a, b, cb});
        h.hit = mem::r32(cb + 8) != 0;
        h.normal = {rf(cb + 0x38), rf(cb + 0x3c), rf(cb + 0x40)};
    } else {
        // +8 group, +c mask, +10 from, +20 to, +30 normal, +40 point, +50 object
        mem::w32(cb, vt_ball_cb + 8);
        mem::w32(cb + 8, group), mem::w32(cb + 0xc, mask);
        put(cb + 0x10, from), put(cb + 0x20, to);
        for (u32 t : {a, b}) wf(t, 1), wf(t + 0x14, 1), wf(t + 0x28, 1);
        put(a + 0x30, from), put(b + 0x30, to);
        cpu::call(fn_shape, {shape});
        mem::w32(shape, vt_ball + 8), mem::w32(shape + 4, 8);  // SPHERE_SHAPE_PROXYTYPE
        wf(shape + 0x1c, radius), wf(shape + 0x2c, radius);
        cpu::call(fn_ball, {bullet, shape, a, b, cb, 0});
        h.hit = mem::r32(cb + 0x50) != 0;
        h.normal = {rf(cb + 0x30), rf(cb + 0x34), rf(cb + 0x38)};
    }
    h.at = rf(cb + 4);
    return h;
}

namespace {

// Every update the game puts the player on the floor that a ray finds under the middle of the body. At a low
// step, or where a slope begins, the round lower end of the body gets there first, is pushed up by the physics
// and pulled down again by the ray: the shorter the updates, the less gets past. So after the ray, a ball as
// wide as the body finds what the body really stands on, and lifts it there. This only looks at where the
// player is, so it is the same at every frame rate.
constexpr float kLift = 0.35f;
void on_player_on_floor(cpu::Ctx& c) {
    const u32 player = c.reg(4), body = mem::r32(player + 0x58);
    const u32 flags = mem::r32(player + 0x48);
    if (!body || !(flags & 0x40000) || (flags & 0x80000)) return;
    static const u32 fn_tweaks = elf::find("_ZN6Tweaks3getEv"), fn_moved = elf::find("_ZN10GameObject16registerMovementEv");
    static Vec3 last;
    const Vec3 p = objs::pos(player), up = objs::up(player);
    const bool still = length(p - last) < 1e-5f;
    last = p;
    if (still || !fn_tweaks || !fn_moved) return;
    const u32 t = cpu::call(fn_tweaks, {});
    const float height = rf(t + 0x18), radius = rf(t + 0x1c);
    if (!(radius > 0.05f && radius < 2 && height > radius)) return;
    const Vec3 rest = p - up * (height * 0.5f - radius);  // the middle of the ball that touches the floor
    const Hit h = sweep(mem::r32(player + 0x10), rest + up * kLift, rest, radius, mem::r32(player + 0x118), mem::r32(player + 0x120));
    if (!h.hit || h.at <= 0.001f || h.at >= 1 || dot(h.normal, up) < 0.1f) return;
    last = p + up * (kLift * (1 - h.at));
    put(body + 0x34, last);
    cpu::call(fn_moved, {player});
}

// ---------------------------------------------------------------- zero-G jumps
// A jump ends when what is left of the way is less than one update's flight. Next to a door frame the walls
// hold the player off by a few tenths of a metre: enough at 60 frames a second, too far at 144, where they hung
// in the air for good. When the flight makes no way any more so near its end, he is put there.
void on_update_jumping(cpu::Ctx& c) {
    const u32 player = c.reg(0), body = mem::r32(player + 0x58);
    const int dt_ms = int(c.reg(1));
    const u32 state = mem::r32(player + 0x494);  // 1 turning, 2 in flight, 3 landing
    static Vec3 last;
    static float expected = 0;
    static int stuck_ms = 0;
    static const u32 fn_tweaks = elf::find("_ZN6Tweaks3getEv");
    if (!body || !fn_tweaks || (state != 2 && state != 3)) {
        expected = 0, stuck_ms = 0;
        return;
    }
    const Vec3 p = objs::pos(player), to = {rf(player + (state == 2 ? 0x4b4 : 0x504)), rf(player + (state == 2 ? 0x4b8 : 0x508)),
                                            rf(player + (state == 2 ? 0x4bc : 0x50c))};
    const float speed = rf(cpu::call(fn_tweaks, {}) + 0x38), left = length(to - p);
    stuck_ms = expected > 0 && length(p - last) < expected * 0.25f ? stuck_ms + dt_ms : 0;
    last = p, expected = speed * float(dt_ms) * 0.001f;
    if (stuck_ms < 100 || left < 1e-3f || left > 0.8f) return;
    LOGD("zero-G jump: %.2f m short of its end, put there", left);
    put(body + 0x34, to);
    stuck_ms = 0;
}

// ---------------------------------------------------------------- holes in the floor
// The floor of the mines' corridor pieces has two gaps where pillars stand. The pieces beside some doors are the
// same without the pillars, so power cells and items fell out of the level there. Both gaps are closed in every
// such piece; under a pillar nothing gets to them.
void on_new_mesh(cpu::Ctx& c) {
    static const u32 kCorridor[24] = {0, 1, 2, 3, 2, 4, 5, 6, 7, 6, 4, 2, 6, 2, 7, 8, 7, 9, 1, 9, 7, 1, 7, 2};
    static const u32 kGaps[6] = {0, 2, 3, 5, 7, 8};
    const u32 array = c.reg(1);  // btTriangleIndexVertexArray: +0x18 how many parts, +0x20 the parts
    const u32 parts = array ? mem::r32(array + 0x20) : 0, n = array ? mem::r32(array + 0x18) : 0;
    int closed = 0;
    for (u32 i = 0; parts && i < n && n < 4096; i++) {
        const u32 part = parts + 32 * i;  // triangles, indices, bytes per triangle, vertices, ...
        if (mem::r32(part) != 8 || mem::r32(part + 0xc) != 10 || mem::r32(part + 8) != 12) continue;
        const u32 old = mem::r32(part + 4);
        if (!old || std::memcmp(mem::host(old), kCorridor, sizeof kCorridor) != 0) continue;
        const u32 now = mem::heap_alloc(sizeof kCorridor + sizeof kGaps);
        std::memcpy(mem::host(now), kCorridor, sizeof kCorridor);
        std::memcpy(mem::host(now + sizeof kCorridor), kGaps, sizeof kGaps);
        mem::w32(part + 4, now);
        mem::w32(part, 10);
        closed++;
    }
    if (closed) LOGI("physics: gaps in %d floor pieces closed", closed);
}

// ---------------------------------------------------------------- items under the floor
// An enemy drops its item at a bone of its body, and on a slope or in some death poses that is below the floor:
// the item fell out of the level. It now starts on the floor, and is brought back if it still gets away.
struct Drop {
    u32 obj;
    Vec3 safe;
    int left_ms;
};
std::vector<Drop> g_drops;

void on_dropped(cpu::Ctx& c) {  // in GameObject::dropPickup, after the item has been made
    const u32 owner = c.reg(4), item = mem::r32(c.reg(13) + 0x7c);
    static const u32 fn_zero_g = elf::find("_ZNK10GameObject20isInZeroGEnvironmentEv");
    if (!item || !owner || !mem::r32(item + 0x58) || !fn_zero_g || (cpu::call(fn_zero_g, {owner}) & 0xff)) return;
    static const char* const kEnemies[] = {"Slasher", "Lurker", "Brute", "Exploder", "Pregnant", "Swarm", "Boss"};
    const std::string who = objs::class_name(owner);
    if (std::none_of(std::begin(kEnemies), std::end(kEnemies), [&](const char* e) { return who.find(e) != std::string::npos; })) return;
    const u32 world = mem::r32(owner + 0x10);
    const Vec3 from = objs::pos(owner), p = objs::pos(item);
    const float top = std::max(from.y, p.y) + 0.1f;
    constexpr float kDown = 4, kAbove = 0.3f;
    auto floor_under = [&](float x, float z, float& y) {
        const Hit h = sweep(world, {x, top, z}, {x, top - kDown, z}, 0, 0x40, 1);
        y = top - kDown * h.at;
        return h.hit && h.normal.y > 0.3f;
    };
    float y = 0;
    Vec3 safe = p;
    if (!sweep(world, {from.x, top, from.z}, {p.x, top, p.z}, 0, 0x40, 1).hit && floor_under(p.x, p.z, y)) safe.y = std::max(p.y, y + kAbove);
    else if (floor_under(from.x, from.z, y)) safe = {from.x, y + kAbove, from.z};
    else return;
    if (length(safe - p) > 1e-3f) {
        LOGD("item of a %s: from %.2f %.2f %.2f up to %.2f %.2f %.2f", who.c_str(), p.x, p.y, p.z, safe.x, safe.y, safe.z);
        put(mem::r32(item + 0x58) + 0x34, safe);
    }
    g_drops.push_back({item, safe, 4000});
}

void watch_drops(u32 world, int dt_ms) {
    if (g_drops.empty()) return;
    const std::vector<u32> all = objs::world_objects(world);
    for (size_t i = 0; i < g_drops.size();) {
        Drop& d = g_drops[i];
        const bool there = std::find(all.begin(), all.end(), d.obj) != all.end() && !(objs::flags(d.obj) & 1);
        const u32 body = there ? mem::r32(d.obj + 0x58) : 0;
        if (body && objs::pos(d.obj).y < d.safe.y - 2) {
            LOGD("item %08x fell through the floor, brought back", d.obj);
            put(body + 0x34, d.safe);
            put(body + 0x130, {});  // its speed
            d.left_ms = 0;
        }
        d.left_ms -= dt_ms;
        if (!body || d.left_ms <= 0) g_drops.erase(g_drops.begin() + long(i));
        else i++;
    }
}

}  // namespace

void update(u32 world, int dt_ms) { watch_drops(world, dt_ms); }

void world_destroyed() { g_drops.clear(); }

void install() {
    const u32 base = mem::ELF_BASE;
    if (u32 f = elf::find("_ZN23btDiscreteDynamicsWorld14stepSimulationEfif"))
        cpu::hook_entry(f, "btDiscreteDynamicsWorld::stepSimulation", on_step_simulation);
    if (u32 f = elf::find("_ZN18GameObjectPlayable13updateJumpingEi")) cpu::hook_entry(f, "updateJumping", on_update_jumping);
    if (u32 f = elf::find("_ZN22btBvhTriangleMeshShapeC1EP23btStridingMeshInterfaceaa")) cpu::hook_entry(f, "btBvhTriangleMeshShape", on_new_mesh);
    // in GameObject::dropPickup, after setItem (ldr r3, [r4, #0x28]; cmp r3, #10)
    if (mem::r32(base + 0x17c660) == 0xE5943028 && mem::r32(base + 0x17c664) == 0xE353000A)
        cpu::hook_entry(base + 0x17c660, "after dropPickup", on_dropped);
    else
        LOGW("physics: dropped items are not watched");
    // in GameObjectPlayable::onUpdate, right after the call of snapToFloor (ldr r7, [r4, #0x210]; cmp r7, #0)
    if (mem::r32(base + 0x19b93c) == 0xE5947210 && mem::r32(base + 0x19b940) == 0xE3570000)
        cpu::hook_entry(base + 0x19b93c, "after snapToFloor", on_player_on_floor);
    else
        LOGW("physics: the floor step is not in place");
}

}  // namespace physics_fixes
