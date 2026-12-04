// Keyboard and mouse controls.
//
// The mobile game turns touches into a small set of player events, which we generate directly:
//   Vector2Event (type 1006): sub 1 = move stick (x, y in -1..1, y < 0 forward, flags bit0 = run),
//                             sub 3 / sub 5 = look deltas in screen pixels (normal / aiming)
//   ActionEvent  (type 1008): action ids handled by GameObjectPlayable::onEvent:
//       6 tap (raise weapon / fire / launch kinesis object), 7 switch fire mode, 8 quick turn,
//       9 lower weapon, 10 reload, 11 stasis, 12 zero-G jump, 13 stomp, 14 melee
//   Interactive objects (doors, power boxes, kinesis targets, benches...) receive action 16.
//   HUD buttons are StringIdEvents (type 1009) such as BTN_RIG.
// Events are queued here and delivered from the player's own update (game thread).
#include "input.h"
#include "host_diagnostics.h"

#include "devmode.h"
#include "interact.h"
#include "limb_cleanup.h"
#include "debugview.h"
#include "render/native.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "config.h"
#include "camera_geometry.h"
#include "control_dispatch.h"
#include "cpu.h"
#include "elf_loader.h"
#include "floor_snap_policy.h"
#include "grapple_recovery.h"
#include "guest_util.h"
#include "input_policy.h"
#include "hle/timing.h"
#include "jni/jni.h"
#include "log.h"
#include "locator_input.h"
#include "memory.h"
#include "movement_handoff.h"
#include "settings.h"

namespace input {

namespace {

enum EventKind {
    EV_MOVE, EV_LOOK, EV_ACTION, EV_RAISE_AIM, EV_THROW_KINESIS, EV_INTERACT, EV_KINESIS, EV_HUD, EV_WEAPON, EV_WEAPON_CYCLE, EV_LOCATOR
};
struct Event {
    EventKind kind;
    int a = 0;            // action id / weapon index
    float x = 0, y = 0;   // move vector / look delta
    int flags = 0;
    std::string id;       // HUD string id
    u32 epoch = 0;        // native input reset generation when this was queued
};

std::mutex g_lock;
std::deque<Event> g_queue;
std::atomic<u32> g_input_epoch{0};

// game objects (written on the game thread)
std::atomic<u32> g_player{0}, g_hud{0}, g_world{0};
std::atomic<u32> g_player_tick{0};
// A limb with an absurd (not just NaN) position draws as a streak across the screen until it is destroyed, so look
// for them often: 6 ticks is about 0.1 s. The phase keeps the sweep off the ticks used by repair_objective_panel (% 30 == 0).
constexpr int kLimbSweepEveryTicks = 6, kLimbSweepPhase = 3;
std::atomic<bool> g_aiming{false}, g_paused{true};
std::atomic<int> g_state{int(PlayableState::normal)};

// Native GameObject / AnimPlayer3D layout
constexpr u32 kObjFlagsOffset = 0x48;
constexpr u32 kObjModelOffset = 0x4c;
constexpr u32 kModelAnimPlayerOffset = 0x18;
constexpr u32 kAnimFlagsOffset = 0x2c;
constexpr u32 kAnimFlagAnimating = 0x2;       // AnimPlayer3D::setAnimating
constexpr u32 kVtableGetPosOffset = 0xc4;     // GameObject::getPos()
constexpr u32 kVtableIsAliveOffset = 0x110;   // GameObject::isAlive()

// Native GameObjectPlayable state & grapple layout
constexpr u32 kPlayerPitchOffset = 0x1b8;
constexpr u32 kPlayerStateOffset = 0x210;
constexpr u32 kGrappleStateOffset = 0x37c;
constexpr u32 kGrappleStateTimeMsOffset = 0x380;
constexpr u32 kGrappleNecromorphOffset = 0x384;
constexpr u32 kGrappleSwarmSlotsOffset = 0x3f4;
constexpr u32 kGrappleSwarmSlotStride = 0x0c;
constexpr u32 kGrappleSwarmSlotCount = 8;

// Native grapple gesture constants
constexpr u32 kGrappleGestureSwipeA = 1;
constexpr u32 kGrappleGestureSwipeB = 0;

// game functions / vtables
u32 fn_player_event, fn_hud_event, fn_is_paused, fn_in_rig, fn_in_pause_menu, fn_is_alive;
u32 fn_get_hud, fn_can_change_facing, fn_can_change_position;
u32 fn_change_weapon, fn_can_change_weapon;
u32 vt_vector2, vt_action;

bool g_trace = false;

// Cinematics (GameObjectCinematic, e.g. the opening fly-by): state +0x174, 1 = starting, 2 = playing,
// 3 = finished. The game ends one by calling stateTransition(3) when its animation is over
// (onAnimEnd); skipping (Space / Enter / click, A / Start) makes that same call at once, from the
// cinematic's own update, so the camera is handed back and the scripts waiting for it go on exactly as
// at its natural end. Should a cinematic still be playing half a second later, the old way takes over:
// the game clock is fast-forwarded until it has finished by itself.
std::atomic<bool> g_cine_skip{false};
std::atomic<int> g_cine_skip_frames{0};  // frames since a skip was asked for (0 = none pending)
u32 fn_cine_transition = 0;
std::atomic<u32> g_cinematic{0};        // cinematic currently playing
std::atomic<u32> g_cinematic_tick{0};
std::atomic<u32> g_cinematic_ms{0};  // immediate live signal, including before the next host frame
bool g_fast_forward = false;
constexpr double kSkipSpeed = 20.0;
u32 g_cine_tick_seen = 0;
int g_frames_without_cine = 1000;
bool g_test = false;  // scripted input: ignore window focus
bool g_give_weapons = false;  // debug: give all weapons on the first gameplay frame
float f32(u32 a);
void wf32(u32 a, float f);
std::string g_teleport_class;   // debug: move the player to the first object of this class
float g_teleport_off[3] = {0, 0, 1.5f};
u32 g_ticks_this_player = 0;

void log_transform(const char* what, u32 t) {
    LOGI("debug: %s origin %.2f %.2f %.2f  rows (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f)", what, f32(t + 48),
         f32(t + 52), f32(t + 56), f32(t), f32(t + 4), f32(t + 8), f32(t + 16), f32(t + 20), f32(t + 24), f32(t + 32),
         f32(t + 36), f32(t + 40));
}

void debug_teleport(u32 player, u32 world) {
    static u32 fn_get = elf::find("_ZNK10GameObject17getWorldTransformER11btTransform");
    u32 list = world + 0xb8;
    for (u32 node = mem::r32(list); node && node != list; node = mem::r32(node)) {
        u32 obj = mem::r32(node + 8);
        if (!obj || cpu::symbolize(mem::r32(obj)).find(g_teleport_class) == std::string::npos) continue;
        u32 t = mem::heap_alloc(64), pt = mem::heap_alloc(64);
        cpu::call(fn_get, {obj, t});
        cpu::call(fn_get, {player, pt});
        log_transform("target", t);
        log_transform("player", pt);
        // keep the player's orientation, stand g_teleport_dist in front of the target (its local +z)
        // world-space offset (debug): x, y, z from --teleport Class:x;y;z
        for (int k = 0; k < 3; k++) wf32(pt + 48 + 4 * k, f32(t + 48 + 4 * k) + g_teleport_off[k]);
        static u32 fn_teleport = elf::find("_ZN18GameObjectPlayable8teleportERK9btVector3");
        cpu::call(fn_teleport, {player, pt + 48});  // btVector3 origin (x, y, z, w)
        log_transform("player moved", pt);
        mem::heap_free(t);
        mem::heap_free(pt);
        return;
    }
    LOGW("debug: no %s found to teleport to", g_teleport_class.c_str());
}
bool g_keys[SDL_NUM_SCANCODES] = {};
bool g_mouse_btn[8] = {};

// Rebindable actions, in menu order
enum Bind {
    B_FORWARD, B_BACK, B_LEFT, B_RIGHT, B_RUN, B_RUN_TOGGLE, B_AIM, B_FIRE, B_INTERACT, B_KINESIS, B_RELOAD, B_STASIS,
    B_QUICK_TURN, B_MELEE, B_STOMP, B_ALT_FIRE, B_JUMP, B_RIG, B_LOCATOR, B_COUNT
};
const Binding kBindings[B_COUNT] = {
    {"move_forward", "Move Forward", SDL_SCANCODE_W},
    {"move_back", "Move Back", SDL_SCANCODE_S},
    {"move_left", "Move Left", SDL_SCANCODE_A},
    {"move_right", "Move Right", SDL_SCANCODE_D},
    {"run", "Run", SDL_SCANCODE_LSHIFT},
    {"run_toggle", "Run (toggle)", SDL_SCANCODE_CAPSLOCK},
    {"aim", "Aim", kMouseCode + SDL_BUTTON_RIGHT},
    {"fire", "Fire / Melee", kMouseCode + SDL_BUTTON_LEFT},
    {"interact", "Interact", SDL_SCANCODE_E},
    {"kinesis", "Kinesis", SDL_SCANCODE_F},
    {"reload", "Reload", SDL_SCANCODE_R},
    {"stasis", "Stasis", SDL_SCANCODE_C},
    {"quick_turn", "Quick Turn", SDL_SCANCODE_Q},
    {"melee", "Melee", SDL_SCANCODE_V},
    {"stomp", "Stomp", SDL_SCANCODE_SPACE},
    {"alt_fire", "Alt Fire", SDL_SCANCODE_X},
    {"jump", "Zero-G Jump", SDL_SCANCODE_LCTRL},
    {"rig", "RIG / Weapons", SDL_SCANCODE_TAB},
    {"locator", "Navigation Line", SDL_SCANCODE_B},
};
int g_bind[B_COUNT];
bool g_bind_custom[B_COUNT] = {};
std::atomic<ControlPreset> g_preset{ControlPreset::modern};
std::atomic<int> g_capture{-1};  // action waiting for a key, or -1

int kb_default_code(ControlPreset p, int b) {
    if (p == ControlPreset::classic) {
        switch (b) {
        case B_RUN_TOGGLE: return 0;
        case B_KINESIS: return 0;
        case B_STASIS: return SDL_SCANCODE_F;
        case B_STOMP: return SDL_SCANCODE_C;
        case B_JUMP: return SDL_SCANCODE_SPACE;
        default: break;
        }
    }
    return kBindings[b].def;
}

const char* mouse_name(int button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return "Mouse Left";
    case SDL_BUTTON_RIGHT: return "Mouse Right";
    case SDL_BUTTON_MIDDLE: return "Mouse Middle";
    case SDL_BUTTON_X1: return "Mouse 4";
    case SDL_BUTTON_X2: return "Mouse 5";
    }
    return nullptr;
}
int code_from_name(const std::string& n) {
    for (int b = 1; b < 8; b++)
        if (const char* m = mouse_name(b); m && n == m) return kMouseCode + b;
    SDL_Scancode sc = SDL_GetScancodeFromName(n.c_str());
    return (sc == SDL_SCANCODE_UNKNOWN || sc == SDL_SCANCODE_LALT) ? 0 : int(sc);
}
// ---- controller bindings (defaults follow the planned modern layout)
enum PadBind {
    P_RUN, P_RUN_TOGGLE, P_AIM, P_FIRE, P_STOMP, P_MELEE, P_ALT_FIRE,
    P_INTERACT, P_KINESIS, P_RELOAD, P_STASIS, P_QUICK_TURN, P_JUMP,
    P_WEAPON_PREV, P_WEAPON_NEXT, P_RIG, P_LOCATOR, P_COUNT
};
constexpr int kLT = kPadCode + 100, kRT = kPadCode + 101;
struct PadDef {
    Binding b;
    Bind act;  // B_COUNT for controller-only actions (weapon cycling)
};
const PadDef kPad[P_COUNT] = {
    {{"run", "Run (hold)", kPadCode + SDL_CONTROLLER_BUTTON_LEFTSHOULDER}, B_RUN},
    {{"run_toggle", "Run (click)", kPadCode + SDL_CONTROLLER_BUTTON_LEFTSTICK}, B_RUN},
    {{"aim", "Aim", kLT}, B_AIM},
    {{"fire", "Fire (aiming)", kRT}, B_FIRE},
    {{"stomp", "Stomp (not aiming)", kRT}, B_STOMP},
    {{"melee", "Melee (not aiming)", kPadCode + SDL_CONTROLLER_BUTTON_RIGHTSHOULDER}, B_MELEE},
    {{"alt_fire", "Alt Fire (aiming)", kPadCode + SDL_CONTROLLER_BUTTON_RIGHTSHOULDER}, B_ALT_FIRE},
    {{"interact", "Interact", kPadCode + SDL_CONTROLLER_BUTTON_A}, B_INTERACT},
    {{"kinesis", "Kinesis", kPadCode + SDL_CONTROLLER_BUTTON_B}, B_KINESIS},
    {{"reload", "Reload", kPadCode + SDL_CONTROLLER_BUTTON_X}, B_RELOAD},
    {{"stasis", "Stasis", kPadCode + SDL_CONTROLLER_BUTTON_Y}, B_STASIS},
    {{"quick_turn", "Quick Turn", kPadCode + SDL_CONTROLLER_BUTTON_DPAD_DOWN}, B_QUICK_TURN},
    {{"jump", "Zero-G Jump", kPadCode + SDL_CONTROLLER_BUTTON_RIGHTSTICK}, B_JUMP},
    {{"weapon_prev", "Previous Weapon", kPadCode + SDL_CONTROLLER_BUTTON_DPAD_LEFT}, B_COUNT},
    {{"weapon_next", "Next Weapon", kPadCode + SDL_CONTROLLER_BUTTON_DPAD_RIGHT}, B_COUNT},
    {{"rig", "RIG / Weapons", kPadCode + SDL_CONTROLLER_BUTTON_BACK}, B_RIG},
    {{"locator", "Navigation Line", kPadCode + SDL_CONTROLLER_BUTTON_DPAD_UP}, B_LOCATOR},
};
int g_padbind[P_COUNT];
bool g_padbind_custom[P_COUNT] = {};
std::mutex g_bind_lock;
std::atomic<u32> g_binding_gen{1};
std::atomic<float> g_health_frac{1.0f};  // player health / maximum
bool g_run_toggle = false;      // sprint switched on with Caps Lock / L3, until movement stops or aiming starts
bool g_pad_down[128] = {};      // by code - kPadCode
float g_axis[8] = {};           // SDL_GameControllerAxis, -1..1
std::atomic<bool> g_pad_active{false};
std::atomic<PadFamily> g_pad_family{PadFamily::xbox};
std::atomic<bool> g_pad_has_touchpad{false};
SDL_GameController* g_pad = nullptr;

constexpr int kPadBack = kPadCode + SDL_CONTROLLER_BUTTON_BACK;
constexpr int kPadTouchpad = kPadCode + SDL_CONTROLLER_BUTTON_TOUCHPAD;

// Canonical INI names for controller bindings (stable across controller families).
const char* pad_name(int code) {
    switch (code - kPadCode) {
    case SDL_CONTROLLER_BUTTON_A: return "A";
    case SDL_CONTROLLER_BUTTON_B: return "B";
    case SDL_CONTROLLER_BUTTON_X: return "X";
    case SDL_CONTROLLER_BUTTON_Y: return "Y";
    case SDL_CONTROLLER_BUTTON_BACK: return "Back";
    case SDL_CONTROLLER_BUTTON_START: return "Start";
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L3";
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R3";
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "LB";
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "RB";
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-pad Up";
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-pad Down";
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-pad Left";
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-pad Right";
    case SDL_CONTROLLER_BUTTON_TOUCHPAD: return "Touchpad";
    case 100: return "LT";
    case 101: return "RT";
    }
    return nullptr;
}
bool pad_code_down(int code) { return code >= kPadCode && code < kPadCode + 128 && g_pad_down[code - kPadCode]; }

int pad_default_code(ControlPreset p, int i, PadFamily family, bool has_touchpad) {
    if (i == P_RIG) return default_rig_pad_code(p, family, has_touchpad, kPadBack, kPadTouchpad);
    if (p == ControlPreset::classic) {
        switch (i) {
        case P_STOMP: return kPadCode + SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        case P_MELEE: return 0;
        case P_KINESIS: return 0;
        case P_QUICK_TURN: return kPadCode + SDL_CONTROLLER_BUTTON_B;
        case P_JUMP: return kPadCode + SDL_CONTROLLER_BUTTON_B;
        case P_WEAPON_PREV: return 0;
        case P_WEAPON_NEXT: return 0;
        case P_LOCATOR: return kPadCode + SDL_CONTROLLER_BUTTON_RIGHTSTICK;
        default: break;
        }
    }
    return kPad[i].b.def;
}

int pad_code_from_name(const std::string& n) {
    if (n.empty()) return 0;
    for (int c = kPadCode; c < kPadCode + 128; c++)
        if (const char* pn = pad_name(c); pn && n == pn) return c;
    return 0;
}

int active_pad_code(int p) {
    if (p < 0 || p >= P_COUNT) return 0;
    int c = g_padbind[p];
    if (p == P_RIG) c = effective_pad_code(c, kPadBack, kPadTouchpad, g_pad_has_touchpad.load());
    return c;
}

void refresh_pad_defaults() {
    const ControlPreset p = g_preset.load();
    const PadFamily fam = g_pad_family.load();
    const bool tp = g_pad_has_touchpad.load();
    {
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < P_COUNT; i++)
            if (!g_padbind_custom[i]) g_padbind[i] = pad_default_code(p, i, fam, tp);
    }
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
}

void refresh_pad_capabilities() {
    if (!g_pad) {
        g_pad_has_touchpad = false;
        refresh_pad_defaults();
        return;
    }
    const PadFamily fam = classify_pad_family(int(SDL_GameControllerGetType(g_pad)));
    const bool has_tp = SDL_GameControllerHasButton(g_pad, SDL_CONTROLLER_BUTTON_TOUCHPAD) != SDL_FALSE;
    g_pad_family = fam;
    g_pad_has_touchpad = has_tp;
    refresh_pad_defaults();
    LOGI("input: controller family=%s touchpad=%s rig=%s",
         fam == PadFamily::playstation ? "PlayStation" : fam == PadFamily::ps3 ? "PS3" : "Xbox",
         has_tp ? "yes" : "no", display_code_name(active_pad_code(P_RIG), fam).c_str());
}

void load_bindings() {
    const std::string saved_preset = settings::get_string("control_preset", "");
    const ControlPreset p = resolve_initial_preset(settings::loaded_from_file(), saved_preset);
    g_preset = p;
    if (saved_preset != "modern" && saved_preset != "classic")
        settings::seed_string("control_preset", preset_setting_name(p));
    LOGI("input: control preset=%s (settings_file=%d)", preset_setting_name(p), settings::loaded_from_file() ? 1 : 0);
    {
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < B_COUNT; i++) {
            const std::string saved = settings::get_string(std::string("bind_") + kBindings[i].key, "");
            const auto resolved = resolve_loaded_binding(saved, code_from_name(saved), kb_default_code(p, i));
            g_bind_custom[i] = resolved.custom;
            g_bind[i] = resolved.code;
        }
        const PadFamily fam = g_pad_family.load();
        const bool tp = g_pad_has_touchpad.load();
        for (int i = 0; i < P_COUNT; i++) {
            const std::string saved = settings::get_string(std::string("padbind_") + kPad[i].b.key, "");
            const auto resolved = resolve_loaded_binding(saved, pad_code_from_name(saved), pad_default_code(p, i, fam, tp));
            g_padbind_custom[i] = resolved.custom;
            g_padbind[i] = resolved.code;
        }
    }
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
}
bool code_down(int code) {
    if (code <= 0) return false;
    if (code >= kMouseCode) return code - kMouseCode < 8 && g_mouse_btn[code - kMouseCode];
    return code < SDL_NUM_SCANCODES && g_keys[code];
}
bool bind_down(Bind b) { return code_down(g_bind[b]); }
bool code_bound(int code) { return code > 0 && std::find(std::begin(g_bind), std::end(g_bind), code) != std::end(g_bind); }

// main-thread input state
bool g_mouse_captured = false;
float g_look_dx = 0, g_look_dy = 0;
// Mouse look is linear: every mouse count turns the camera by the same angle (kLookDegPerCount
// at 100% sensitivity), whatever the speed, resolution or frame rate. Optional smoothing
// averages the last kSmoothFrames frames of movement, so the total turn stays the same.
constexpr float kLookDegPerCount = 0.05f;
constexpr float kLookRadPerCount = kLookDegPerCount * 3.14159265f / 180.0f;
constexpr int kSmoothFrames = 3;
float g_smooth_x[kSmoothFrames] = {}, g_smooth_y[kSmoothFrames] = {};
int g_smooth_i = 0;
bool g_moving = false;
bool g_rmb = false, g_lmb = false;
int g_pending_fire = 0;  // frames left to fire once the weapon is up (LMB while RMB is still raising it)
u32 g_last_tick_seen = 0;
int g_frames_without_player = 1000;

float f32(u32 a) {
    float f;
    u32 v = mem::r32(a);
    std::memcpy(&f, &v, 4);
    return f;
}
void wf32(u32 a, float f) {
    u32 v;
    std::memcpy(&v, &f, 4);
    mem::w32(a, v);
}

std::vector<std::function<void(unsigned)>> g_jobs;  // guarded by g_lock
std::atomic<bool> g_interact_debug{false};
void push(Event e) {
    std::lock_guard lk(g_lock);
    e.epoch = g_input_epoch;
    g_queue.push_back(std::move(e));
}

void action(ActionEventId id) { push({EV_ACTION, int(id)}); }

// ---------------------------------------------------------------- game thread
u32 g_evbuf = 0;
u32 g_movement_release_event = 0;
MovementHandoff g_movement_handoff;  // game-thread delivery state, not physical keys/stick

bool send_vector2(u32 player, Vector2Action sub, float x, float y, int flags, u32 event = 0) {
    if (!event) event = g_evbuf;
    std::memset(mem::host(event), 0, 32);
    mem::w32(event, vt_vector2);
    mem::w32(event + 4, u32(NativeEventType::vector2));
    mem::w32(event + 8, u32(sub));
    wf32(event + 12, x);
    wf32(event + 16, y);
    mem::w32(event + 20, u32(flags));
    return (cpu::call(fn_player_event, {player, event}) & 0xff) != 0;
}

void send_action(u32 target_onevent, u32 target, ActionEventId id) {
    std::memset(mem::host(g_evbuf), 0, 32);
    mem::w32(g_evbuf, vt_action);
    mem::w32(g_evbuf + 4, u32(NativeEventType::action));
    mem::w32(g_evbuf + 8, u32(id));
    cpu::call(target_onevent, {target, g_evbuf});
}

void hud_button(u32 hud, const std::string& id) {
    static u32 fn_ctor = elf::find("_ZN13StringIdEventC1ERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEEi");
    u32 ws = guest::wstring(id);
    u32 ev = mem::heap_alloc(64);
    std::memset(mem::host(ev), 0, 64);
    if (fn_ctor) {
        cpu::call(fn_ctor, {ev, ws, 0});
    } else {  // build it like the constructor does
        mem::w32(ev, elf::find("_ZTV13StringIdEvent") + 8);
        mem::w32(ev + 4, u32(NativeEventType::string_id));
        std::memcpy(mem::host(ev + 8), mem::host(ws), 20);
    }
    cpu::call(fn_hud_event, {hud, ev});
}

// Free look: while the player stands still (not aiming), horizontal look orbits the camera around
// him instead of turning him. g_free_yaw is that orbit (radians, same sense as
// GameObject::adjustYaw); moving, aiming or any action eases the player round by it (draining it),
// so he ends up facing where the camera looks. Game thread only.
float g_free_yaw = 0;
bool g_free_moving = false;  // last move input was non-zero
bool g_free_turning = false;
u32 g_lookat_sites[4] = {};  // return addresses of CameraController's getLookAtTransform calls

bool free_look_enabled() { return settings::get_int("free_look", 1) != 0; }

bool player_owns_input(u32 player);
bool player_owns_free_look(u32 player) {
    return free_look_input_allowed(player_owns_input(player),
                                  player && fn_can_change_facing && (cpu::call(fn_can_change_facing, {player}) & 0xff));
}

void reset_free_look() {
    g_free_moving = false;
    g_free_yaw = 0;
    g_free_turning = false;
}

// Turns the player by `angle` radians of the free-look orbit and removes it from the orbit, so the
// view stays put while he turns.
void turn_free_look(u32 player, float angle) {
    if (!player_owns_free_look(player)) {
        reset_free_look();
        return;
    }
    static u32 fn_adjust_yaw = elf::find("_ZN10GameObject9adjustYawEf");
    g_free_yaw -= angle;
    u32 v;
    std::memcpy(&v, &angle, 4);
    if (player && fn_adjust_yaw) cpu::call(fn_adjust_yaw, {player, v});
}

// Moving, aiming or acting starts turning the player to face the camera; tick_free_look eases him
// round over a few frames (time constant kTurnTau) rather than snapping.
constexpr float kTurnTauMs = 120.0f;
void snap_free_look(u32) {
    if (g_free_yaw != 0) g_free_turning = true;
}
void tick_free_look(u32 player, int dt_ms) {
    if (!g_free_turning) return;
    float step = g_free_yaw * (1.0f - std::exp(-float(std::clamp(dt_ms, 1, 100)) / kTurnTauMs));
    if (std::fabs(g_free_yaw - step) < 0.002f) {  // close enough: finish the turn
        step = g_free_yaw;
        g_free_turning = false;
    }
    turn_free_look(player, step);
}

// CameraController::getLookAtTransform(out, eye, target, up): the controller has just written its
// eye/target/up for this frame; orbit them around the player by the free-look yaw.
float g_cam[9] = {};  // eye, target, up of the gameplay camera as last computed
u32 g_cam_ms = 0;
void record_camera(cpu::Ctx& c) {
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) g_cam[i * 3 + k] = f32(c.reg(1 + i) + u32(k) * 4);
    g_cam_ms = SDL_GetTicks();
}
void on_look_at(cpu::Ctx& c) {
    u32 player = g_player;
    u32 lr = c.lr();
    if (std::find(std::begin(g_lookat_sites), std::end(g_lookat_sites), lr) == std::end(g_lookat_sites)) return;
    record_camera(c);
    if (!player_owns_free_look(player)) {
        reset_free_look();
        return;
    }
    // only while that player is alive and updating (not during level loads)
    if (g_free_yaw == 0 || !player || g_frames_without_player > 2) return;
    u32 body = mem::r32(player + 0x58);  // btRigidBody: basis rows at +4, origin at +0x34
    if (!body) return;
    objs::Vec3 pivot{f32(body + 0x34), f32(body + 0x38), f32(body + 0x3c)};
    camera::YawRotation rotation(objs::up(player), g_free_yaw);
    for (u32 v : {c.reg(1), c.reg(2)}) {
        auto point = rotation.orbit({f32(v), f32(v + 4), f32(v + 8)}, pivot);
        wf32(v, point.x);
        wf32(v + 4, point.y);
        wf32(v + 8, point.z);
    }
    // the up vector tilts with the camera pitch; it must turn too or the view rolls
    u32 up = c.reg(3);
    auto direction = rotation.rotate({f32(up), f32(up + 4), f32(up + 8)});
    wf32(up, direction.x);
    wf32(up + 4, direction.y);
    wf32(up + 8, direction.z);
    record_camera(c);
}

// ---- grabs
// A necromorph that grabs the player starts a struggle the game drives with touch gestures
// (GameObjectPlayable::GrappleState at +0x37c): slasher_swipe_a = first arrow, lurker_tap = tap
// repeatedly, swipe_b = second arrow. Swarms that jump on the player (8 slots of 12 bytes from
// +0x3f4) are tapped off one by one. With a keyboard one key does all of it: each press makes the
// move the current phase is waiting for. The game has this for gamepads (emulateGrappleGestureEvent);
// taps are sent as the pointer events its handlers expect.
int g_grab_state = kGrabStateNone;  // active GrappleState last seen, or kGrabStateSwarmAttached
bool struggle(u32 player) {
    static u32 fn_emulate = elf::find("_ZN18GameObjectPlayable26emulateGrappleGestureEventEa"),
               fn_grapple_ev = elf::find("_ZN18GameObjectPlayable14onGrappleEventERKN2im5EventE"),
               fn_swarm_ev = elf::find("_ZN18GameObjectPlayable19onGrappleSwarmEventERKN2im5EventE");
    static u32 ev = 0;
    if (!ev) {
        ev = mem::data_alloc(64);
        std::memset(mem::host(ev), 0, 64);
    }
    if (!fn_emulate || !fn_grapple_ev || !fn_swarm_ev) return false;
    mem::w32(ev + 4, u32(NativeEventType::pointer_press));
    const int gs = s32(mem::r32(player + kGrappleStateOffset));
    if (gs == int(GrappleState::slasher_swipe_a)) return cpu::call(fn_emulate, {player, kGrappleGestureSwipeA}), true;
    if (gs == int(GrappleState::swipe_b)) return cpu::call(fn_emulate, {player, kGrappleGestureSwipeB}), true;
    if (gs == int(GrappleState::lurker_tap)) return cpu::call(fn_grapple_ev, {player, ev}), true;
    if (grapple_phase_active(gs)) return true;  // between phases: the key does nothing else
    for (u32 slot = 0; slot < kGrappleSwarmSlotCount; slot++) {
        u32 sw = mem::r32(player + kGrappleSwarmSlotsOffset + slot * kGrappleSwarmSlotStride);
        if (sw < 0x10000 || mem::r32(sw) < 0x10000) continue;
        if (!(cpu::call(mem::r32(mem::r32(sw) + kVtableIsAliveOffset), {sw}) & 0xff) ||
            (mem::r32(sw + kObjFlagsOffset) & 1)) continue;
        float sx = 0, sy = 0;
        if (!objs::to_screen(g_world, objs::pos(sw), sx, sy)) continue;
        mem::w32(ev + 8, u32(s32(sx)));
        mem::w32(ev + 0xc, u32(s32(sy)));
        cpu::call(fn_swarm_ev, {player, ev});
        return true;
    }
    return false;
}
int grab_state(u32 player) {
    const int gs = s32(mem::r32(player + kGrappleStateOffset));
    if (grapple_phase_active(gs)) return gs;
    for (u32 slot = 0; slot < kGrappleSwarmSlotCount; slot++) {
        u32 sw = mem::r32(player + kGrappleSwarmSlotsOffset + slot * kGrappleSwarmSlotStride);
        if (sw >= 0x10000 && mem::r32(sw) >= 0x10000 && !(mem::r32(sw + kObjFlagsOffset) & 1))
            return kGrabStateSwarmAttached;
    }
    return kGrabStateNone;
}

bool tracked_cinematic_active() {
    return recent_cinematic(g_cinematic != 0, SDL_GetTicks(), g_cinematic_ms);
}

bool noninteractive_sequence(u32 player) {
    const bool cinematic = tracked_cinematic_active();
    if (!player) return cinematic;  // the opening fly-by can precede the player
    const int state = s32(mem::r32(player + kPlayerStateOffset));
    const u32 freeze = mem::r32(player + 0x1b4);
    if (!cinematic && !scripted_player_sequence(state, freeze)) return false;
    const u32 hud = player == g_player ? g_hud.load() : 0;
    const int route = hud ? s32(mem::r32(hud + 0x2a4)) : -1;
    return noninteractive_scripted_input(cinematic, state, route, grab_state(player) != kGrabStateNone, freeze);
}

bool player_is_alive(u32 player) {
    return player && fn_is_alive && (cpu::call(fn_is_alive, {player}) & 0xff);
}

bool dialog_open();

bool player_owns_input(u32 player) {
    u32 hud = g_hud;
    if (!player || !hud) return false;
    // Match Hud::onEvent's native route instead of bypassing objectGetInput /
    // hudHide with direct player events. Hidden-softly still permits gameplay.
    if (!scripted_input_allowed(int(mem::r32(hud + 0x2a4)), mem::r8(hud + 0x2a8) != 0,
                                int(mem::r32(player + kPlayerStateOffset)), mem::r32(player + 0x1b4))) return false;
    bool paused = (cpu::call(fn_is_paused, {hud}) & 0xff) || (cpu::call(fn_in_rig, {hud}) & 0xff) ||
                  (cpu::call(fn_in_pause_menu, {hud}) & 0xff);
    return gameplay_input_allowed(true, player_is_alive(player), paused, noninteractive_sequence(player), dialog_open());
}

struct LocatorHud {
    u32 player, hud;

    bool current() const {
        return player && hud && player == g_player && hud == g_hud && g_frames_without_player < 10;
    }
    bool owns_gameplay() const { return current() && player_owns_input(player); }
    bool owns_rig() const {
        if (!current() || !player_is_alive(player) || dialog_open()) return false;
        // isInRig also recognises pause menus. Only HUD state 1 / player route 0
        // is the actual weapons/locator panel accepted by native canUseLocator.
        return mem::r32(hud + 0x298) == 1 && mem::r32(hud + 0x2a4) == 0 &&
               !interactive_scripted_input(false, s32(mem::r32(player + kPlayerStateOffset)), 0,
                                           grab_state(player) != kGrabStateNone) &&
               !noninteractive_sequence(player);
    }
    void rig_button() const { hud_button(hud, "BTN_RIG"); }
    void marker_button() const { hud_button(hud, "BTN_MARKER"); }
};

bool activate_locator(bool rig_only = false) {
    LocatorHud hud{g_player, g_hud};
    if (rig_only && !hud.owns_rig()) return false;
    return request_locator(hud);
}

void release_port_movement(u32 player, const char* reason) {
    if (!g_movement_handoff.active(player)) return;
    const u32 hud = g_hud;
    const int state = player == g_player ? s32(mem::r32(player + kPlayerStateOffset)) : -1;
    const int route = hud ? s32(mem::r32(hud + 0x2a4)) : -1;
    const bool current = player == g_player;
    const bool eligible = current && movement_release_allowed(true, player_is_alive(player),
                          fn_can_change_position && (cpu::call(fn_can_change_position, {player}) & 0xff),
                          state, route, grab_state(player) != kGrabStateNone);
    // This is a release of our already-delivered intent, not permission for new
    // gameplay through a menu. Frozen/grapple states keep native motion; never
    // write physics velocity or player fields to defeat their native checks.
    const bool released = g_movement_handoff.release(player, eligible, [&] {
        // A handoff can happen inside an action using g_evbuf. Do not overwrite
        // that in-flight native event while sending its movement cancellation.
        if (!g_movement_release_event) g_movement_release_event = mem::data_alloc(32);
        return send_vector2(player, Vector2Action::move, 0, 0, 0, g_movement_release_event);
    });
    if (released) g_free_moving = false;
    if (g_trace)
        LOGI("[input] movement handoff %s player=%08x state=%d route=%d eligible=%d released=%d",
             reason, player, state, route, eligible, released);
}

void on_hud_state_transition(cpu::Ctx& c) {
    // Native state 1 opens RIG. Stop before the transition, including mouse/pad
    // entry points, not just the port's Tab binding.
    if (c.reg(0) == g_hud && c.reg(1) == 1 && mem::r32(c.reg(0) + 0x298) != 1)
        release_port_movement(g_player, "before RIG");
}

void on_object_get_input(cpu::Ctx& c) {
    // Power-node confirmations, bench/store and other object-owned UI. This
    // entry precedes the route write/reset, and leaves the original body intact.
    if (c.reg(0) == g_hud) release_port_movement(g_player, "before object input");
}

void on_input_reset(cpu::Ctx& c) {
    u32 hud = g_hud;
    if (!hud || c.reg(0) != hud + 0x10) return;
    release_port_movement(g_player, "native input reset");
    // The native scheme forgets its held gestures on ownership changes. Do the
    // same for direct port input, including events already in a local drain.
    std::lock_guard lk(g_lock);
    g_input_epoch++;
    g_queue.clear();
    reset_free_look();
    if (g_trace) LOGI("[input] native scheme reset: epoch=%u route=%u", g_input_epoch.load(), mem::r32(hud + 0x2a4));
}

movement::FloorSnapRecovery g_floor_snap_recovery;

// A floor ray can keep pinning the body to the lower ramp face while its leading edge
// collides with the next one. Use the game's existing sphere-sweep snap so support is
// sampled across the supplied radius, not just directly beneath the body's origin.
// Keep its distance, radius, collision filtering and orientation interpolation intact.
// Only use it briefly after a stall; retain the original floor ray between attempts.
void on_floor_snap(cpu::Ctx& c) {
    u32 player = c.reg(0);
    if (!player || player != g_player || c.reg(3) != 0 || !g_floor_snap_recovery.active()) return;
    // PlayableState::normal is ordinary locomotion. Leave jumping, grapples, death and floor
    // acquisition after flight on the original path, as well as all other objects.
    if (s32(mem::r32(player + kPlayerStateOffset)) != int(PlayableState::normal) ||
        !(mem::r32(player + kObjFlagsOffset) & 0x40000)) return;
    c.set_reg(3, 1);  // snapToFloor(distance, radius, useSphere)
}

void update_floor_snap_recovery(u32 player, int dt_ms) {
    static u32 fn_alive = elf::find("_ZNK18GameObjectPlayable7isAliveEv"),
               fn_zero_g = elf::find("_ZNK10GameObject20isInZeroGEnvironmentEv");
    bool eligible = !g_paused && s32(mem::r32(player + kPlayerStateOffset)) == int(PlayableState::normal) &&
                    (mem::r32(player + kObjFlagsOffset) & 0x40000) &&
                    fn_alive && fn_zero_g && (cpu::call(fn_alive, {player}) & 0xff) &&
                    (cpu::call(fn_zero_g, {player}) & 0xff);
    float x = f32(player + 0x1bc), z = f32(player + 0x1c4);
    g_floor_snap_recovery.update(eligible, std::sqrt(x * x + z * z), objs::pos(player), dt_ms);
}

GrappleStartRecovery g_grapple_start_recovery;

bool anim_player_playing(u32 obj, bool& valid) {
    valid = false;
    if (obj < 0x10000 || !mem::range_mapped(obj, kObjModelOffset + 4)) return false;
    u32 model = mem::r32(obj + kObjModelOffset);
    if (model < 0x10000 || !mem::range_mapped(model, kModelAnimPlayerOffset + 4)) return false;
    u32 anim = mem::r32(model + kModelAnimPlayerOffset);
    if (anim < 0x10000 || !mem::range_mapped(anim, kAnimFlagsOffset + 4)) return false;
    valid = true;
    return (mem::r32(anim + kAnimFlagsOffset) & kAnimFlagAnimating) != 0;
}

void update_grapple_start_recovery(u32 player, int dt_ms) {
    static u32 fn_state_transition_grapple = elf::find("_ZN18GameObjectPlayable22stateTransitionGrappleENS_12GrappleStateE"),
               fn_face_towards = elf::find("_ZN10GameObject13aiFaceTowardsERK9btVector3");
    if (!fn_state_transition_grapple) return;
    const bool in_start = !g_paused && player_is_alive(player) &&
                          s32(mem::r32(player + kPlayerStateOffset)) == int(PlayableState::grapple) &&
                          s32(mem::r32(player + kGrappleStateOffset)) == int(GrappleState::slasher_intro);
    u32 necro = in_start ? mem::r32(player + kGrappleNecromorphOffset) : 0;
    bool player_anim_valid = false, necro_anim_valid = false;
    const bool player_playing = in_start && anim_player_playing(player, player_anim_valid);
    const bool necro_playing = in_start && anim_player_playing(necro, necro_anim_valid);
    const bool eligible = in_start && player_anim_valid && necro_anim_valid;
    if (!g_grapple_start_recovery.update(eligible, player_playing, necro_playing, dt_ms)) return;

    const int native_ms = s32(mem::r32(player + kGrappleStateTimeMsOffset));
    const float pitch = f32(player + kPlayerPitchOffset);
    LOGW("input: grapple start stalled in slasher_intro after intro anims (native_ms=%d pitch=%.4f); advancing to slasher_swipe_a",
         native_ms, pitch);
    if (pitch != 0.0f) wf32(player + kPlayerPitchOffset, 0.0f);
    if (fn_face_towards && mem::range_mapped(necro, 4)) {
        u32 vt = mem::r32(necro);
        if (vt >= 0x10000 && mem::range_mapped(vt + kVtableGetPosOffset, 4)) {
            u32 pos = cpu::call(mem::r32(vt + kVtableGetPosOffset), {necro});
            if (pos >= 0x10000 && mem::range_mapped(pos, 12)) cpu::call(fn_face_towards, {player, pos});
        }
    }
    cpu::call(fn_state_transition_grapple, {player, u32(GrappleState::slasher_swipe_a)});
}

void on_player_update(cpu::Ctx& c) {
    u32 player = c.reg(0);
    int dt_ms = int(c.reg(1));
    if (g_trace && g_player_tick == 100) LOGI("[input] player update dt=%d", dt_ms);
    if (g_player != player) {
        g_movement_handoff.set_player(player);
        g_floor_snap_recovery.reset();
        g_grapple_start_recovery.reset();
        LOGI("input: player object %08x", player);
        if (g_give_weapons) {
            cpu::call(elf::find("_ZN18GameObjectPlayable19debugGiveAllWeaponsEv"), {player});
            LOGI("input: debug - all weapons given");
        }
    }
    g_player = player;
    g_hud = cpu::call(fn_get_hud, {player});
    g_player_tick++;
    if (++g_ticks_this_player == 600 && !g_teleport_class.empty() && g_world) debug_teleport(player, g_world);
    g_aiming = mem::r8(player + 0x1ed) != 0;
    {
        // health as the RIG shows it, for the controller's light bar
        static u32 fn_health_max = elf::find("_ZNK18GameObjectPlayable12getHealthMaxEv");
        float hp = f32(player + 0x25c), mx = 0;
        if (fn_health_max) {
            u32 v = cpu::call(fn_health_max, {player});
            std::memcpy(&mx, &v, 4);
        }
        g_health_frac = mx > 0 ? std::clamp(hp / mx, 0.0f, 1.0f) : 1.0f;
    }
    u32 hud = g_hud;
    if (hud) {
        bool paused = (cpu::call(fn_is_paused, {hud}) & 0xff) || (cpu::call(fn_in_rig, {hud}) & 0xff) ||
                      (cpu::call(fn_in_pause_menu, {hud}) & 0xff);
        g_paused = paused;
    }
    update_grapple_start_recovery(player, dt_ms);
    g_state = s32(mem::r32(player + kPlayerStateOffset));
    {
        int gs = grab_state(player);
        if (gs != g_grab_state) LOGI("input: grab state %d -> %d", g_grab_state, gs);
        g_grab_state = gs;
    }
    if (!g_evbuf) g_evbuf = mem::data_alloc(64);
    if (g_frames_without_cine < 10 || !free_look_enabled()) {
        g_free_yaw = 0;
        g_free_turning = false;
    }

    std::deque<Event> q;
    std::vector<std::function<void(unsigned)>> jobs;
    {
        std::lock_guard lk(g_lock);
        q.swap(g_queue);
        jobs.swap(g_jobs);
    }
    for (auto& j : jobs) j(player);
    // A live, updating player need not own input (script, store exit, death UI).
    // Diagnostic jobs still run, but gameplay events must not bypass that owner.
    if (!player_owns_input(player) || !g_mouse_captured) {
        release_port_movement(player, "gameplay ownership lost");
        reset_free_look();
        g_floor_snap_recovery.reset();
        return;
    }
    for (auto& e : q) {
        // Interact/HUD/actions can hand input away midway through this drain.
        if (!queued_gameplay_input_allowed(player_owns_input(player), e.epoch, g_input_epoch)) {
            if (!player_owns_input(player)) release_port_movement(player, "ownership changed in event batch");
            continue;
        }
        switch (e.kind) {
        case EV_MOVE: {
            const bool moving = e.x != 0 || e.y != 0;
            g_free_moving = moving;
            if (g_free_moving) snap_free_look(player);
            const bool accepted = send_vector2(player, Vector2Action::move, e.x, e.y, e.flags);
            g_movement_handoff.delivered(player, moving, accepted);
            break;
        }
        case EV_LOOK: {
            if (!player_owns_free_look(player)) {
                reset_free_look();
                break;
            }
            // e.x/e.y are mouse counts (already scaled by the port sensitivity); the game turns
            // look pixels into yaw at Tweaks+0x54 radians per pixel (pitch uses its own matching rate)
            static u32 tweaks = 0;
            if (!tweaks) {
                tweaks = cpu::call(elf::find("_ZN6Tweaks3getEv"), {});
                if (g_trace) LOGI("[input] look tweaks yaw=%g rad/px pitch=%g/px", f32(tweaks + 0x54), f32(tweaks + 0x58));
            }
            float yaw_rate = tweaks ? f32(tweaks + 0x54) : 0.0f;
            float px = yaw_rate > 0 ? kLookRadPerCount / yaw_rate : 1.0f;
            e.x *= px;
            e.y *= px;
            if (free_look_enabled() && !g_free_moving && !g_aiming && g_state == int(PlayableState::normal)) {
                // standing still: orbit the camera instead of turning the player (pitch stays his)
                static u32 fn_settings = elf::find("_ZN8Settings11getInstanceEv"),
                           fn_sens = elf::find("_ZNK8Settings14getSensitivityEv");
                u32 sv = cpu::call(fn_sens, {cpu::call(fn_settings, {})});
                float sens;
                std::memcpy(&sens, &sv, 4);
                g_free_yaw = std::remainder(g_free_yaw - yaw_rate * e.x * sens, 6.2831853f);
                g_free_turning = false;
                e.x = 0;
                if (e.y == 0) break;
            }
            send_vector2(player, Vector2Action::look_aim, e.x, e.y, 0);
            send_vector2(player, Vector2Action::look_normal, e.x, e.y, 0);
            break;
        }
        case EV_ACTION: {
            const auto act = static_cast<ActionEventId>(e.a);
            if ((act == ActionEventId::tap_fire || act == ActionEventId::slash) && struggle(player))
                break;  // fire / melee during a grab: break free
            if (act == ActionEventId::alt_fire &&
                s32(mem::r32(player + kPlayerStateOffset)) == int(PlayableState::telekinesis))
                break;  // never switch fire mode while carrying
            snap_free_look(player);
            send_action(fn_player_event, player, act);
            break;
        }
        case EV_RAISE_AIM:
            // Raise weapon only if still lowered in normal locomotion; never fire a shot
            // or throw a held kinesis object if state changed while queued.
            if (s32(mem::r32(player + kPlayerStateOffset)) == int(PlayableState::normal) &&
                mem::r8(player + 0x1ed) == 0) {
                snap_free_look(player);
                send_action(fn_player_event, player, ActionEventId::tap_fire);
            }
            break;
        case EV_THROW_KINESIS:
            // Only throw if still in telekinesis state on the game thread so a race after release/throw
            // can never accidentally raise the weapon or fire a shot.
            if (s32(mem::r32(player + kPlayerStateOffset)) != int(PlayableState::telekinesis)) break;
            snap_free_look(player);
            send_action(fn_player_event, player, ActionEventId::tap_fire);
            break;
        case EV_INTERACT: {
            const bool combined = g_preset.load() == ControlPreset::classic;
            float look = g_free_yaw;  // where the camera looks, before the player turns to it
            if (e.a == 1) {           // F9: report only
                std::string r = interact::preview(player, g_world, look, combined);
                LOGI("[interact] %s", r.c_str());
                if (dev::active()) dev::out(r);
                break;
            }
            if (struggle(player)) break;  // during a grab the key breaks free
            snap_free_look(player);
            interact::use(player, g_world, look, g_trace || dev::active(), combined);
            break;
        }
        case EV_KINESIS: {
            float look = g_free_yaw;
            if (grab_state(player) != kGrabStateNone) break;  // struggle/swarm owns input
            snap_free_look(player);
            interact::kinesis(player, g_world, look, g_trace || dev::active());
            break;
        }
        case EV_HUD:
            if (hud) hud_button(hud, e.id);
            break;
        case EV_LOCATOR:
            activate_locator();
            break;
        case EV_WEAPON: {
            u32 slot = mem::r32(player + 0x2d4 + 4 * u32(e.a));  // owned weapons
            if (slot && (cpu::call(fn_can_change_weapon, {player}) & 0xff))
                cpu::call(fn_change_weapon, {player, u32(e.a)});
            break;
        }
        case EV_WEAPON_CYCLE: {
            const int cur = int(mem::r32(player + 0x2e8));
            std::array<bool, 4> owned{};
            for (u32 w = 0; w < 4; ++w) owned[w] = mem::r32(player + 0x2d4 + 4 * w) != 0;
            const int next = cycle_owned_weapon(cur, owned, e.a);
            if (next >= 0 && (cpu::call(fn_can_change_weapon, {player}) & 0xff))
                cpu::call(fn_change_weapon, {player, u32(next)});
            break;
        }
        }
    }
    if (!player_owns_input(player)) {
        release_port_movement(player, "ownership changed after event batch");
        reset_free_look();
        g_floor_snap_recovery.reset();
        return;
    }
    if (g_interact_debug && !g_paused)
        interact::draw_debug(player, g_world, g_free_yaw, g_preset.load() == ControlPreset::classic);
    if (!g_paused) debugview::draw(player, g_world);
    if (g_player_tick % 30 == 0) interact::repair_objective_panel(g_world);
    if (g_player_tick % kLimbSweepEveryTicks == kLimbSweepPhase) limb_cleanup::sweep(g_world, player);
    if (g_state != int(PlayableState::normal) && g_free_yaw != 0) {
        turn_free_look(player, g_free_yaw);
        g_free_turning = false;
    }
    if (g_aiming) snap_free_look(player);
    tick_free_look(player, dt_ms);
    update_floor_snap_recovery(player, dt_ms);
}

std::atomic<u32> g_hud_vtable{0};

bool hud_live() {
    u32 h = g_hud;
    if (!h || !mem::range_mapped(h, 4)) return false;
    u32 vt = g_hud_vtable.load(std::memory_order_relaxed);
    return !vt || mem::r32(h) == vt;
}

void on_hud_event(cpu::Ctx& c) {
    u32 h = c.reg(0);
    g_hud = h;
    if (h && mem::range_mapped(h, 4)) g_hud_vtable.store(mem::r32(h), std::memory_order_relaxed);
    if (!g_trace) return;
    u32 ev = c.reg(1);
    u32 type = mem::r32(ev + 4);
    if (type == 10 || type == 2 || type == 1000) return;
    std::string id;
    if (type == u32(NativeEventType::string_id))  // StringIdEvent: wstring at +8
        for (u32 p = mem::r32(ev + 8), e = mem::r32(ev + 12); p && p < e && id.size() < 64; p += 2) id += char(mem::r16(p));
    LOGI("[input] Hud::onEvent ev=%s type=%u sub=%d %s", cpu::symbolize(mem::r32(ev)).c_str(), type,
         s32(mem::r32(ev + 8)), id.c_str());
}

void on_player_event(cpu::Ctx& c) {
    u32 ev = c.reg(1);
    if (!ev) return;
    u32 type = mem::r32(ev + 4);
    if (type == u32(NativeEventType::vector2) && mem::r32(ev + 8) == u32(Vector2Action::move) &&
        ev != g_evbuf && ev != g_movement_release_event)
        g_movement_handoff.native_movement(c.reg(0));
    // Native onEvent plays the melee sound before startSlash checks permission.
    // Cover native/touch input too, not just actions queued by the port. Do not
    // filter grapple gestures, ordinary combat states or scripted animation events.
    if (type == u32(NativeEventType::action) && mem::r32(ev + 8) == u32(ActionEventId::slash) &&
        noninteractive_sequence(c.reg(0))) {
        if (g_trace) LOGI("[input] melee discarded during noninteractive scripted sequence");
        cpu::skip_function(c, 1);  // recognized/consumed, as native ActionEventId::slash returns
        return;
    }
    if (!g_trace) return;
    if (type == 10 || type == 1000) return;
    LOGI("[input] player event %s type=%u sub=%d %.2f %.2f %x", cpu::symbolize(mem::r32(ev)).c_str(), type,
         s32(mem::r32(ev + 8)), f32(ev + 12), f32(ev + 16), mem::r32(ev + 20));
}

void on_scheme_init(cpu::Ctx& c) { g_world = c.reg(1); }

void on_hud_destroyed(cpu::Ctx& c) {
    if (c.reg(0) != g_hud) return;
    g_hud = 0;
    g_hud_vtable.store(0, std::memory_order_relaxed);
}

// GameObjectPlayable destructor (level change, death reload): forget everything about that player
void on_player_destroyed(cpu::Ctx& c) {
    if (c.reg(0) != g_player) return;
    g_movement_handoff.set_player(0);
    g_floor_snap_recovery.reset();
    g_grapple_start_recovery.reset();
    g_player = 0;
    g_world = 0;
    g_hud = 0;
    g_hud_vtable.store(0, std::memory_order_relaxed);
    g_paused = true;
    reset_free_look();
    g_frames_without_player = 1000;
    std::lock_guard lk(g_lock);
    g_input_epoch++;
    g_queue.clear();  // actions queued for the old player must not reach a respawn
    g_jobs.clear();
}

// GameObjectPlayable::revertPitch(rate, target) eases the camera pitch back to level. Walking or
// running calls it from updateFacing, which pulls mouse aim back to the horizon; that call gets
// a zero rate. Other callers (grapples, scripted states) keep it.
u32 g_revert_from_walk = 0;  // return address of the updateFacing call
void on_revert_pitch(cpu::Ctx& c) {
    if (c.lr() == g_revert_from_walk) c.set_reg(1, 0);
}

// A power node lock's dialog ("Use a Power Node?" / "you have none"): while it is up (state at +0x264),
// the game is not taking gameplay input, so the mouse is freed and the menu keys / controller work on its
// buttons.
std::atomic<u32> g_dialog_ms{0};
void on_lock_update(cpu::Ctx& c) {
    if (mem::r32(c.reg(0) + 0x264) != 0) g_dialog_ms = SDL_GetTicks() | 1;
}
// The bench (state at +0x224: 3..9 from the moment it is used until its screen has closed) and the
// store (+0x1e4: 1..5) are full-screen menus over the game: the same applies, and the camera stays put.
void on_bench_update(cpu::Ctx& c) {
    u32 st = mem::r32(c.reg(0) + 0x224);
    if (st >= 3 && st <= 9) g_dialog_ms = SDL_GetTicks() | 1;
}
void on_store_update(cpu::Ctx& c) {
    u32 st = mem::r32(c.reg(0) + 0x1e4);
    if (st >= 1 && st <= 5) g_dialog_ms = SDL_GetTicks() | 1;
}
bool dialog_open() { return g_dialog_ms && SDL_GetTicks() - g_dialog_ms < 200; }

void on_cinematic_update(cpu::Ctx& c) {
    u32 cine = c.reg(0);
    s32 state = s32(mem::r32(cine + 0x174));
    if (state != 1 && state != 2) {
        if (g_cinematic == cine) g_cinematic = 0;
        return;
    }
    g_cinematic_ms = SDL_GetTicks();
    g_cinematic = cine;
    g_cinematic_tick++;
    if (g_cine_skip && fn_cine_transition) {
        g_cine_skip = false;
        LOGI("input: cinematic %08x ended by skip (was in state %d)", cine, state);
        // (state 2 is the cinematic's last stretch, in which the HUD and the objective come up: it is
        // entered first, as the game does, then the end)
        if (state == 1) cpu::call(fn_cine_transition, {cine, 2});
        cpu::call(fn_cine_transition, {cine, 3});
    }
}

// ---------------------------------------------------------------- main thread
void back_key() {
    static int module = -1;
    if (module < 0)
        module = jni::call_native("com/ea/blast/ModuleCatalog", "NativeGetModuleTypeIdPhysicalKeyboard", "()I",
                                  jni::class_object("com/ea/blast/ModuleCatalog"), {}).i();
    auto kb = jni::make("com/ea/blast/PhysicalKeyboardAndroid");
    for (const char* m : {"NativeOnKeyDown", "NativeOnKeyUp"})
        jni::call_native("com/ea/blast/KeyboardAndroid", m, "(III)V", kb,
                         {jni::JValue::I(module), jni::JValue::I(4), jni::JValue::I(0)});
}

bool cinematic_playing() { return g_frames_without_cine < 10; }

bool gameplay_active() {
    u32 player = g_player;
    bool current = player && g_frames_without_player < 10;
    // Query live ownership, not the preceding frame's pause/health snapshot.
    return current && player_owns_input(player);
}

bool block_scripted_pointer() {
    u32 player = g_player, hud = g_hud;
    if (!player || !hud || g_frames_without_player >= 10 || !player_is_alive(player) || dialog_open()) return false;
    if ((cpu::call(fn_is_paused, {hud}) & 0xff) || (cpu::call(fn_in_rig, {hud}) & 0xff) ||
        (cpu::call(fn_in_pause_menu, {hud}) & 0xff)) return false;
    return noninteractive_sequence(player) ||
           scripted_pointer_blocked(int(mem::r32(hud + 0x2a4)), int(mem::r32(player + kPlayerStateOffset)),
                                    mem::r32(player + 0x1b4));
}

void clear_pending_gameplay_input() {
    g_look_dx = g_look_dy = 0;
    std::memset(g_smooth_x, 0, sizeof g_smooth_x);
    std::memset(g_smooth_y, 0, sizeof g_smooth_y);
    g_rmb = g_lmb = false;
    g_pending_fire = 0;
    g_run_toggle = false;
}

void sync_native_input_reset() {
    // Main-thread-only state must also reset when ownership changes twice
    // between host frames (and capture therefore appears unchanged).
    static u32 seen = 0;
    u32 epoch = g_input_epoch;
    if (seen == epoch) return;
    seen = epoch;
    clear_pending_gameplay_input();
}

void set_gameplay_capture(bool want) {
    if (want == g_mouse_captured) return;
    if (!g_test) {
        const int result = SDL_SetRelativeMouseMode(want ? SDL_TRUE : SDL_FALSE);
        host_diagnostics::mouse_capture(want, result, result < 0 ? SDL_GetError() : nullptr);
    }
    LOGD("input: gameplay controls %s", want ? "active (mouse capture requested)" : "released");
    u32 player = g_player, hud = g_hud;
    if (player && hud)
        LOGD("input: native ownership route=%u passthrough=%u player-state=%u freeze=%08x epoch=%u",
             mem::r32(hud + 0x2a4), mem::r8(hud + 0x2a8), mem::r32(player + kPlayerStateOffset),
             mem::r32(player + 0x1b4), g_input_epoch.load());
    g_mouse_captured = want;
    SDL_ShowCursor(want || g_pad_active ? SDL_DISABLE : SDL_ENABLE);
    if (!want) {
        // The old queued stop was rejected once a menu owned input. Cancellation
        // now uses game-thread delivery state independently of this queue. Also
        // retire old commands so focus/Alt release cannot replay them afterwards.
        std::lock_guard lk(g_lock);
        g_input_epoch++;
        g_queue.clear();
        g_moving = false;
    }
    clear_pending_gameplay_input();
}

float mouse_scale() { return std::max(1, settings::get_int("mouse_sensitivity", 100)) / 100.0f; }
bool mouse_smoothing() { return settings::get_int("mouse_smoothing", 0) != 0; }

}  // namespace

void set_trace(bool on) { g_trace = on; }

ControlPreset preset() { return g_preset.load(); }
void set_preset(ControlPreset p) {
    g_preset = p;
    g_run_toggle = false;
    g_pending_fire = 0;
    g_rmb = false;
    g_lmb = false;
    settings::erase_prefix("bind_");
    settings::erase_prefix("padbind_");
    settings::set_string("control_preset", preset_setting_name(p));
    {
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < B_COUNT; i++) {
            g_bind_custom[i] = false;
            g_bind[i] = kb_default_code(p, i);
        }
        const PadFamily fam = g_pad_family.load();
        const bool tp = g_pad_has_touchpad.load();
        for (int i = 0; i < P_COUNT; i++) {
            g_padbind_custom[i] = false;
            g_padbind[i] = pad_default_code(p, i, fam, tp);
        }
    }
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
    LOGI("input: switched control preset to %s", preset_setting_name(p));
}

int binding_count() { return B_COUNT; }
int pad_binding_count() { return P_COUNT; }
bool using_pad() { return g_pad_active; }
PadFamily pad_family() { return g_pad_family; }
unsigned binding_generation() { return g_binding_gen.load(std::memory_order_relaxed); }
const Binding& binding(int i) { return i >= kPadBindBase ? kPad[i - kPadBindBase].b : kBindings[i]; }
int binding_code(int i) { return i >= kPadBindBase ? active_pad_code(i - kPadBindBase) : g_bind[i]; }
void reset_pad_bindings() {
    settings::erase_prefix("padbind_");
    const ControlPreset p = g_preset.load();
    const PadFamily fam = g_pad_family.load();
    const bool tp = g_pad_has_touchpad.load();
    {
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < P_COUNT; i++) {
            g_padbind_custom[i] = false;
            g_padbind[i] = pad_default_code(p, i, fam, tp);
        }
    }
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
}
std::string action_label_for(const std::string& key, bool pad, PadFamily family, ControlPreset p) {
    if (pad) {
        if (key.rfind("move_", 0) == 0) return "Left Stick";
        const std::string lookup = (p == ControlPreset::classic && key == "melee") ? "fire" : key;
        const bool has_tp = (family == PadFamily::playstation) &&
                            ((g_pad && g_pad_family.load() == PadFamily::playstation) ? g_pad_has_touchpad.load() : true);
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < P_COUNT; i++) {
            if (lookup != kPad[i].b.key) continue;
            int code = (p == g_preset.load() && g_padbind_custom[i])
                           ? g_padbind[i]
                           : pad_default_code(p, i, family, has_tp);
            if (i == P_RIG) code = effective_pad_code(code, kPadBack, kPadTouchpad, has_tp);
            return display_code_name(code, family);
        }
        return "?";
    }
    std::lock_guard lk(g_bind_lock);
    for (int i = 0; i < B_COUNT; i++) {
        if (key != kBindings[i].key) continue;
        int code = (p == g_preset.load() && g_bind_custom[i]) ? g_bind[i] : kb_default_code(p, i);
        return display_code_name(code, family);
    }
    return "?";
}
std::string action_label(const std::string& key, bool pad) {
    return action_label_for(key, pad, g_pad_family.load(), g_preset.load());
}
void set_binding(int i, int code) {
    if (i >= kPadBindBase) {  // controller: buttons may be shared (the action taken depends on aiming)
        const int idx = i - kPadBindBase;
        if (idx >= P_COUNT) return;
        {
            std::lock_guard lk(g_bind_lock);
            g_padbind[idx] = code;
            g_padbind_custom[idx] = true;
        }
        settings::set_string(std::string("padbind_") + kPad[idx].b.key, code_name(code));
        g_binding_gen.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (i < 0 || i >= B_COUNT || code == int(SDL_SCANCODE_LALT)) return;
    std::vector<std::pair<std::string, std::string>> to_save;
    {
        std::lock_guard lk(g_bind_lock);
        for (int k = 0; k < B_COUNT; k++)
            if (k != i && code > 0 && g_bind[k] == code) {
                g_bind[k] = g_bind[i];
                g_bind_custom[k] = true;
                to_save.emplace_back(std::string("bind_") + kBindings[k].key, code_name(g_bind[k]));
            }
        g_bind[i] = code;
        g_bind_custom[i] = true;
        to_save.emplace_back(std::string("bind_") + kBindings[i].key, code_name(code));
    }
    for (const auto& [k, v] : to_save) settings::set_string(k, v);
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
}
void reset_bindings() {
    settings::erase_prefix("bind_");
    const ControlPreset p = g_preset.load();
    {
        std::lock_guard lk(g_bind_lock);
        for (int i = 0; i < B_COUNT; i++) {
            g_bind_custom[i] = false;
            g_bind[i] = kb_default_code(p, i);
        }
    }
    g_binding_gen.fetch_add(1, std::memory_order_relaxed);
}
std::string code_name(int code) {
    if (code <= 0) return "-";
    if (code >= kPadCode) {
        const char* p = pad_name(code);
        return p ? p : "Button ?";
    }
    if (code >= kMouseCode) {
        const char* m = mouse_name(code - kMouseCode);
        return m ? m : "Mouse ?";
    }
    const char* n = SDL_GetScancodeName(SDL_Scancode(code));
    return n && *n ? n : "?";
}
std::string display_code_name(int code, PadFamily family) {
    if (code <= 0) return "-";
    if (code >= kPadCode) {
        const char* p = pad_display_name(code - kPadCode, family);
        return p ? p : code_name(code);
    }
    return code_name(code);
}
const std::vector<int>& bindable_codes() {
    static std::vector<int> v = [] {
        std::vector<int> r;
        for (int sc = 1; sc < SDL_NUM_SCANCODES; sc++) {
            const char* n = SDL_GetScancodeName(SDL_Scancode(sc));
            if (n && *n) r.push_back(sc);
        }
        for (int b = 1; b < 8; b++)
            if (mouse_name(b)) r.push_back(kMouseCode + b);
        for (int c = kPadCode; c < kPadCode + 128; c++)
            if (pad_name(c)) r.push_back(c);
        return r;
    }();
    return v;
}
void run_on_game_thread(std::function<void(unsigned)> fn) {
    std::lock_guard lk(g_lock);
    g_jobs.push_back(std::move(fn));
}
unsigned world() { return g_world; }
int grab() { return g_grab_state; }
unsigned player() { return g_frames_without_player > 2 ? 0u : unsigned(g_player); }
unsigned context_epoch() { return g_input_epoch; }
bool debug_mutation_allowed(unsigned player) {
    return player && player == g_player && player_owns_input(player) && grab_state(player) == kGrabStateNone;
}
bool camera(float eye[3], float target[3], float up[3]) {
    if (SDL_GetTicks() - g_cam_ms > 100) return false;
    std::memcpy(eye, g_cam, 12);
    std::memcpy(target, g_cam + 3, 12);
    std::memcpy(up, g_cam + 6, 12);
    return true;
}
float free_look_yaw() { return g_free_yaw; }
void set_interact_debug(bool on) { g_interact_debug = on; }
bool interact_debug() { return g_interact_debug; }
bool controls_active() { return g_mouse_captured; }
bool blocks_gameplay_pointer() { return block_scripted_pointer() && noninteractive_sequence(g_player); }
void press_back() { back_key(); }
void begin_capture(int i) { g_capture = i; }
bool capturing() { return g_capture >= 0; }
bool fast_forwarding() { return g_fast_forward; }
void set_test_mode(bool on) { g_test = on; }
void set_give_weapons(bool on) { g_give_weapons = on; }
void set_teleport(const std::string& cls, float x, float y, float z) {
    g_teleport_class = cls;
    g_teleport_off[0] = x;
    g_teleport_off[1] = y;
    g_teleport_off[2] = z;
}

void install() {
    load_bindings();
    fn_player_event = elf::find("_ZN18GameObjectPlayable7onEventERKN2im5EventE");
    fn_hud_event = elf::find("_ZN3Hud7onEventERKN2im5EventE");
    fn_is_paused = elf::find("_ZNK3Hud8isPausedEv");
    fn_in_rig = elf::find("_ZNK3Hud7isInRigEv");
    fn_in_pause_menu = elf::find("_ZNK3Hud13isInPauseMenuEv");
    fn_is_alive = elf::find("_ZNK18GameObjectPlayable7isAliveEv");
    fn_get_hud = elf::find("_ZN10GameObject6getHudEv");
    fn_can_change_facing = elf::find("_ZNK18GameObjectPlayable15canChangeFacingEv");
    fn_can_change_position = elf::find("_ZNK18GameObjectPlayable17canChangePositionEv");
    fn_change_weapon = elf::find("_ZN18GameObjectPlayable12changeWeaponENS_11WeaponIndexE");
    fn_can_change_weapon = elf::find("_ZNK18GameObjectPlayable15canChangeWeaponEv");
    fn_cine_transition = elf::find("_ZN19GameObjectCinematic15stateTransitionENS_5StateE");
    vt_vector2 = elf::find("_ZTV12Vector2Event") + 8;
    vt_action = elf::find("_ZTV11ActionEvent") + 8;
    if (!fn_player_event || !fn_hud_event || !fn_is_paused || !fn_in_rig || !fn_in_pause_menu || !fn_is_alive ||
        !fn_get_hud || !fn_can_change_facing || !fn_can_change_position || vt_vector2 == 8 ||
        vt_action == 8) {
        LOGE("input: game functions not found; keyboard/mouse gameplay controls disabled");
        return;
    }
    struct Hook {
        const char* sym;
        const char* name;
        cpu::HleFn fn;
    };
    const Hook hooks[] = {
        {"_ZN10GameObject11snapToFloorEffa", "GameObject::snapToFloor", on_floor_snap},
        {"_ZN18GameObjectPlayable8onUpdateEi", "GameObjectPlayable::onUpdate", on_player_update},
        {"_ZN3Hud7onEventERKN2im5EventE", "Hud::onEvent", on_hud_event},
        {"_ZN3Hud15stateTransitionENS_5StateE", "Hud::stateTransition", on_hud_state_transition},
        {"_ZN3Hud14objectGetInputEP10GameObject", "Hud::objectGetInput", on_object_get_input},
        {"_ZN18GameObjectPlayable7onEventERKN2im5EventE", "GameObjectPlayable::onEvent", on_player_event},
        {"_ZN16InputSchemeBasic4initEP9GameWorld", "InputSchemeBasic::init", on_scheme_init},
        {"_ZN11InputScheme5resetEv", "InputScheme::reset", on_input_reset},
        {"_ZN18GameObjectPlayableD0Ev", "GameObjectPlayable::~GameObjectPlayable (deleting)", on_player_destroyed},
        {"_ZN18GameObjectPlayableD1Ev", "GameObjectPlayable::~GameObjectPlayable (complete)", on_player_destroyed},
        {"_ZN3HudD0Ev", "Hud::~Hud (deleting)", on_hud_destroyed},
        {"_ZN3HudD1Ev", "Hud::~Hud (complete)", on_hud_destroyed},
        {"_ZN18GameObjectPlayable11revertPitchEff", "GameObjectPlayable::revertPitch", on_revert_pitch},
        {"_ZN19GameObjectCinematic8onUpdateEi", "GameObjectCinematic::onUpdate", on_cinematic_update},
        {"_ZN23GameObjectPowerNodeLock8onUpdateEi", "GameObjectPowerNodeLock::onUpdate", on_lock_update},
        {"_ZN5Bench8onUpdateEi", "Bench::onUpdate", on_bench_update},
        {"_ZN5Store8onUpdateEi", "Store::onUpdate", on_store_update},
        {"_ZN16CameraController18getLookAtTransformERN3m3g9TransformERK9btVector3S5_S5_",
         "CameraController::getLookAtTransform", on_look_at},
    };
    // CameraController's own getLookAtTransform calls (eye/target are its fields, rewritten each frame)
    const struct {
        const char* sym;
        u32 ret;
    } sites[] = {{"_ZN16CameraController17applyCameraSourceEPK12CameraSource", 0x5c},
                 {"_ZN16CameraController18applyCameraSourcesEPK12CameraSourceS2_f", 0xfc},
                 {"_ZN16CameraController6updateEi", 0x1f4},
                 {"_ZN16CameraController6updateEi", 0x2ac}};
    for (int i = 0; i < 4; i++)
        if (u32 f = elf::find(sites[i].sym)) g_lookat_sites[i] = f + sites[i].ret;
    if (u32 f = elf::find("_ZN18GameObjectPlayable12updateFacingERK9btVector3i")) g_revert_from_walk = f + 0xd4;
    for (auto& h : hooks) {
        u32 a = elf::find(h.sym);
        if (!a || !cpu::hook_entry(a, h.name, h.fn)) LOGW("input: cannot hook %s", h.name);
    }
}

ActionState current_action_state() {
    return {g_aiming.load(), g_rmb, g_state.load() == int(PlayableState::telekinesis)};
}

void emit_dispatch(DispatchResult r) {
    switch (r) {
    case DispatchResult::none: break;
    case DispatchResult::fire: action(ActionEventId::tap_fire); break;
    case DispatchResult::throw_kinesis:
        g_pending_fire = 0;
        push({EV_THROW_KINESIS});
        break;
    case DispatchResult::pending_fire: g_pending_fire = 30; break;
    case DispatchResult::melee: action(ActionEventId::slash); break;
    case DispatchResult::stomp: action(ActionEventId::stomp); break;
    case DispatchResult::alt_fire: action(ActionEventId::alt_fire); break;
    }
}

// Press / release of a bound input during gameplay.
void press_action(int b) {
    const ActionState st = current_action_state();
    const ControlPreset p = g_preset.load();
    switch (b) {
    case B_RUN_TOGGLE:
        g_run_toggle = !g_run_toggle;
        break;
    case B_AIM:
        g_rmb = true;
        // drop to walking first: GameObjectPlayable::setRunning ignores changes while aiming
        if (g_moving) {
            float mx = float(bind_down(B_RIGHT)) - float(bind_down(B_LEFT));
            float my = float(bind_down(B_BACK)) - float(bind_down(B_FORWARD));
            float len = std::sqrt(mx * mx + my * my);
            if (len > 0) push({EV_MOVE, 0, mx / len, my / len, 0});
        }
        if (!st.weapon_raised && !st.holding_kinesis) push({EV_RAISE_AIM});  // raise weapon (never fires/throws)
        break;
    case B_FIRE:
        g_lmb = true;
        emit_dispatch(resolve_keyboard_fire(st));
        break;
    case B_INTERACT: push({EV_INTERACT}); break;
    case B_KINESIS:
        g_pending_fire = 0;
        push({EV_KINESIS});
        break;
    case B_RELOAD: action(ActionEventId::reload); break;
    case B_STASIS: action(ActionEventId::stasis); break;
    case B_QUICK_TURN:
        g_pending_fire = 0;
        action(ActionEventId::quick_turn);
        break;
    case B_MELEE: emit_dispatch(resolve_keyboard_melee(st, p)); break;
    case B_STOMP: emit_dispatch(resolve_keyboard_stomp(st, p)); break;
    case B_ALT_FIRE: emit_dispatch(resolve_mode_switch(st, p)); break;  // switch fire mode (raised only in Modern)
    case B_JUMP: action(ActionEventId::zero_g_jump); break;            // zero-G jump
    case B_RIG: push({EV_HUD, 0, 0, 0, 0, "BTN_RIG"}); break;
    case B_LOCATOR: push({EV_LOCATOR}); break;
    default: break;  // movement and run are polled each frame
    }
}
void release_action(int b) {
    if (b == B_AIM) {
        g_rmb = false;
        g_pending_fire = 0;
        action(ActionEventId::lower_weapon);
    } else if (b == B_FIRE) {
        g_lmb = false;
    }
}
// Returns true if the code did something.
bool press_code(int code) {
    if (code == SDL_SCANCODE_F9) {  // interaction report (see interact.cpp)
        push({EV_INTERACT, 1});
        return true;
    }
    if (code == SDL_SCANCODE_F5) {  // painted vertex lighting: normal / hidden / alone
        render::set_vertex_color_debug((render::vertex_color_debug() + 1) % 3);
        LOGI("vertex lighting debug mode %d", render::vertex_color_debug());
        return true;
    }
    if (code == SDL_SCANCODE_F6) {  // light placement view
        debugview::set_lights(!debugview::lights());
        LOGI("light debug view %s", debugview::lights() ? "on" : "off");
        return true;
    }
    if (code == SDL_SCANCODE_F7) {  // hitbox view
        debugview::set_hitboxes(!debugview::hitboxes());
        LOGI("hitbox debug view %s", debugview::hitboxes() ? "on" : "off");
        return true;
    }
    if (code == SDL_SCANCODE_F10) {  // interaction debug view
        g_interact_debug = !g_interact_debug;
        LOGI("interaction debug view %s", g_interact_debug ? "on" : "off");
        return true;
    }
    bool any = false;
    for (int i = 0; i < B_COUNT; i++)
        if (g_bind[i] == code) {
            press_action(i);
            any = true;
        }
    if (any) return true;
    // fixed extras, used only while not bound to something else
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_4) {  // the four guns (slot 5 is the stasis module)
        push({EV_WEAPON, code - SDL_SCANCODE_1});
        return true;
    }
    if (code == kMouseCode + SDL_BUTTON_X1) {
        press_action(B_MELEE);
        return true;
    }
    if (code == kMouseCode + SDL_BUTTON_MIDDLE) {
        press_action(B_ALT_FIRE);
        return true;
    }
    return false;
}
void release_code(int code) {
    for (int i = 0; i < B_COUNT; i++)
        if (g_bind[i] == code) release_action(i);
}

void release_all() {
    for (int i = 0; i < B_COUNT; i++)
        if (code_down(g_bind[i])) release_action(i);
    if (g_rmb) release_action(B_AIM);
    if (g_lmb) release_action(B_FIRE);
    g_run_toggle = false;
    g_pending_fire = 0;
    std::memset(g_keys, 0, sizeof g_keys);
    std::memset(g_mouse_btn, 0, sizeof g_mouse_btn);
}

// ---- controller input
constexpr Uint32 kSynth = 0x50414453;  // marks key events made from controller input (menus)
void synth_key(SDL_Scancode sc, SDL_Keycode sym) {
    SDL_Event e{};
    e.type = SDL_KEYDOWN;
    e.key.state = SDL_PRESSED;
    e.key.keysym.scancode = sc;
    e.key.keysym.sym = sym;
    e.key.keysym.unused = kSynth;
    SDL_PushEvent(&e);
    e.type = SDL_KEYUP;
    e.key.state = SDL_RELEASED;
    SDL_PushEvent(&e);
}

void pad_button(int code, bool down) {
    if (code < kPadCode || code >= kPadCode + 128) return;
    g_pad_down[code - kPadCode] = down;
    const int b = code - kPadCode;
    if (!g_mouse_captured) {
        // menus, cinematics, loading screens: the D-pad moves the highlight, A confirms, B / Start go back
        if (!down) {
            if (code == active_pad_code(P_AIM) && g_rmb) {
                g_rmb = false;
                g_pending_fire = 0;
            }
            if (code == active_pad_code(P_FIRE)) g_lmb = false;
            return;
        }
        bool in_rig = hud_live() && fn_in_rig && (cpu::call(fn_in_rig, {g_hud}) & 0xff);
        switch (b) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: synth_key(SDL_SCANCODE_UP, SDLK_UP); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: synth_key(SDL_SCANCODE_DOWN, SDLK_DOWN); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: synth_key(SDL_SCANCODE_LEFT, SDLK_LEFT); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: synth_key(SDL_SCANCODE_RIGHT, SDLK_RIGHT); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: synth_key(SDL_SCANCODE_PAGEUP, SDLK_PAGEUP); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: synth_key(SDL_SCANCODE_PAGEDOWN, SDLK_PAGEDOWN); break;
        case SDL_CONTROLLER_BUTTON_A: synth_key(SDL_SCANCODE_RETURN, SDLK_RETURN); break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_START:
            if (in_rig) hud_button(g_hud, "BTN_RIG");  // (the back key would open the pause menu over it)
            else back_key();
            break;
        default:
            if (in_rig && code == active_pad_code(P_RIG)) hud_button(g_hud, "BTN_RIG");
            else if (code == active_pad_code(P_LOCATOR)) activate_locator(true);
            break;
        }
        return;
    }
    if (b == SDL_CONTROLLER_BUTTON_START) {
        if (down) back_key();  // pause
        return;
    }
    const ActionState st = current_action_state();
    const ControlPreset preset_now = g_preset.load();
    PadCombatFlags combat{};
    bool bound = false;
    for (int p = 0; p < P_COUNT; p++) {
        if (active_pad_code(p) != code) continue;
        bound = true;
        const Bind act = kPad[p].act;
        if (!down) {
            if (act == B_AIM || act == B_FIRE) release_action(act);
            continue;
        }
        if (p == P_RUN_TOGGLE) {
            g_run_toggle = !g_run_toggle;
            continue;
        }
        if (p == P_WEAPON_PREV) {
            push({EV_WEAPON_CYCLE, -1});
            continue;
        }
        if (p == P_WEAPON_NEXT) {
            push({EV_WEAPON_CYCLE, 1});
            continue;
        }
        if (act == B_RUN) continue;
        if (act == B_QUICK_TURN && !pad_quick_turn_allowed(st.aiming(), preset_now)) continue;
        if (act == B_JUMP && !pad_jump_allowed(st.aiming(), preset_now)) continue;
        if (act == B_FIRE) {
            g_lmb = true;
            combat.fire = true;
            continue;
        }
        if (act == B_STOMP) {
            combat.stomp = true;
            continue;
        }
        if (act == B_MELEE) {
            combat.melee = true;
            continue;
        }
        if (act == B_ALT_FIRE) {
            combat.alt_fire = true;
            continue;
        }
        press_action(act);
    }
    if (down) emit_dispatch(resolve_pad_combat(combat, st, preset_now, g_grab_state != kGrabStateNone));
    if (bound || !down || preset_now != ControlPreset::classic) return;
    // Classic Port D-pad fallback: the four weapons when D-pad is unbound
    int w = b == SDL_CONTROLLER_BUTTON_DPAD_UP ? 0 : b == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1
            : b == SDL_CONTROLLER_BUTTON_DPAD_DOWN ? 2 : b == SDL_CONTROLLER_BUTTON_DPAD_LEFT ? 3 : -1;
    if (w >= 0) push({EV_WEAPON, w});
}

void open_fallback_controller(SDL_JoystickID exclude_id) {
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        if (SDL_JoystickGetDeviceInstanceID(i) == exclude_id) continue;
        if (SDL_GameController* next = SDL_GameControllerOpen(i)) {
            g_pad = next;
            LOGI("input: switched to remaining controller: %s", SDL_GameControllerName(g_pad));
            return;
        }
    }
}

// Controller events; true if `e` was one.
bool pad_event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_CONTROLLERDEVICEADDED:
        if (!g_pad) {
            g_pad = SDL_GameControllerOpen(e.cdevice.which);
            LOGI("input: controller connected: %s", g_pad ? SDL_GameControllerName(g_pad) : SDL_GetError());
            if (g_pad) {
                g_pad_active = true;
                refresh_pad_capabilities();
            }
        }
        return true;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (g_pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad)) == e.cdevice.which) {
            SDL_GameControllerClose(g_pad);
            g_pad = nullptr;
            g_pad_active = false;
            g_run_toggle = false;
            for (int c = 0; c < 128; c++)
                if (g_pad_down[c]) pad_button(kPadCode + c, false);
            if (g_rmb) release_action(B_AIM);
            if (g_lmb) release_action(B_FIRE);
            std::memset(g_axis, 0, sizeof g_axis);
            open_fallback_controller(e.cdevice.which);
            refresh_pad_capabilities();
            LOGI("input: controller disconnected");
            if (!g_mouse_captured) SDL_ShowCursor(SDL_ENABLE);
        }
        return true;
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP: {
        bool down = e.type == SDL_CONTROLLERBUTTONDOWN;
        int code = kPadCode + e.cbutton.button;
        if (down) g_pad_active = true;
        if (int cap = g_capture; cap >= kPadBindBase && down) {  // Options: waiting for a button to bind
            if (e.cbutton.button != SDL_CONTROLLER_BUTTON_START && pad_name(code)) {
                set_binding(cap, code);
                LOGI("input: controller %s bound to %s", kPad[cap - kPadBindBase].b.label, code_name(code).c_str());
            }
            g_capture = -1;
            return true;
        }
        pad_button(code, down);
        return true;
    }
    case SDL_CONTROLLERAXISMOTION: {
        int a = e.caxis.axis;
        if (a < 0 || a >= 8) return true;
        float v = std::clamp(float(e.caxis.value) / 32767.0f, -1.0f, 1.0f);
        g_axis[a] = v;
        if (std::fabs(v) > 0.5f) g_pad_active = true;
        if (a == SDL_CONTROLLER_AXIS_TRIGGERLEFT || a == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
            int code = a == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? kLT : kRT;
            bool was = g_pad_down[code - kPadCode], now = v > (was ? 0.25f : 0.45f);
            if (now != was) {
                if (int cap = g_capture; cap >= kPadBindBase && now) {
                    set_binding(cap, code);
                    g_capture = -1;
                    g_pad_down[code - kPadCode] = true;
                } else {
                    pad_button(code, now);
                }
            }
        }
        return true;
    }
    default: return false;
    }
}

bool event(const SDL_Event& e, SDL_Window* win) {
    sync_native_input_reset();
    // Events are polled before frame(). Hand ownership back immediately when a
    // death/menu transition occurred in the preceding guest frame, so its first
    // click is not swallowed as fire/look input by stale capture state.
    if (g_mouse_captured && !gameplay_active()) set_gameplay_capture(false);
    if (e.type == SDL_WINDOWEVENT) {
        if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST || e.window.event == SDL_WINDOWEVENT_MINIMIZED) {
            release_all();
        } else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
            g_keys[SDL_SCANCODE_LALT] = (SDL_GetModState() & KMOD_LALT) != 0;
        }
        return false;
    }
    if (pad_event(e)) return true;
    // keyboard or mouse in use again: prompts go back to keys
    if ((e.type == SDL_KEYDOWN && e.key.keysym.unused != kSynth) || e.type == SDL_MOUSEBUTTONDOWN ||
        (e.type == SDL_MOUSEMOTION && std::abs(e.motion.xrel) + std::abs(e.motion.yrel) > 6)) {
        g_pad_active = false;
        // In menus, mouse input makes the cursor visible again.
        if (!g_mouse_captured && (e.type == SDL_MOUSEBUTTONDOWN ||
            (e.type == SDL_MOUSEMOTION && std::abs(e.motion.xrel) + std::abs(e.motion.yrel) > 6)))
            SDL_ShowCursor(SDL_ENABLE);
    }
    if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
        SDL_Scancode sc = e.key.keysym.scancode;
        if (sc > 0 && sc < SDL_NUM_SCANCODES) g_keys[sc] = e.type == SDL_KEYDOWN;
    }
    if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) && e.button.button < 8)
        g_mouse_btn[e.button.button] = e.type == SDL_MOUSEBUTTONDOWN;
    // Options menu waiting for a key to bind: the next key / mouse button press is taken
    // (releases still pass, so the click that opened the prompt finishes normally)
    if (int cap = g_capture; cap >= kPadBindBase) {
        if (e.type == SDL_KEYDOWN && e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
            g_capture = -1;
            return true;
        }
    } else if (cap >= 0) {
        int code = 0;
        if (e.type == SDL_KEYDOWN && !e.key.repeat) {
            if (e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
                g_capture = -1;
                return true;
            }
            if (e.key.keysym.scancode != SDL_SCANCODE_LALT)
                code = int(e.key.keysym.scancode);
        } else if (e.type == SDL_MOUSEBUTTONDOWN && mouse_name(e.button.button)) {
            code = kMouseCode + e.button.button;
        }
        if (code) {
            set_binding(cap, code);
            LOGI("input: %s bound to %s", kBindings[cap].label, code_name(code).c_str());
            g_capture = -1;
            return true;
        }
        if (e.type == SDL_KEYDOWN) return true;
    }
    // skip a playing cinematic
    const u32 current_player = g_frames_without_player < 10 ? g_player.load() : 0;
    if (cinematic_playing() && fn_cine_transition &&
        cinematic_skip_allowed(tracked_cinematic_active(), noninteractive_sequence(current_player)) &&
        ((e.type == SDL_KEYDOWN && !e.key.repeat &&
          (e.key.keysym.sym == SDLK_SPACE || e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER)) ||
         (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT))) {
        if (!g_fast_forward && !g_cine_skip_frames) {
            g_cine_skip = true;
            g_cine_skip_frames = 1;
        }
        return true;
    }
    // A locator binding may also activate the native marker in an already-open
    // RIG. Other menus/dialogs stay outside this narrow native-menu shortcut.
    if (e.type == SDL_KEYDOWN && !e.key.repeat && int(e.key.keysym.scancode) == g_bind[B_LOCATOR] &&
        activate_locator(true)) return true;
    // the RIG key closes the RIG menu (it is a menu: gameplay keys are not handled while it is open)
    if (e.type == SDL_KEYDOWN && !e.key.repeat && int(e.key.keysym.scancode) == g_bind[B_RIG] && hud_live() &&
        fn_in_rig && (cpu::call(fn_in_rig, {g_hud}) & 0xff)) {
        hud_button(g_hud, "BTN_RIG");  // same as tapping the RIG icon again
        return true;
    }
    // Esc always maps to the Android back button (pause in game, back in menus)
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE && !e.key.repeat) {
        back_key();
        return true;
    }
    if (!g_mouse_captured) {
        if ((e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
             e.type == SDL_MOUSEWHEEL) && block_scripted_pointer()) return true;
        return false;
    }
    switch (e.type) {
    case SDL_MOUSEMOTION:
        g_look_dx += float(e.motion.xrel);
        g_look_dy += float(e.motion.yrel);
        return true;
    case SDL_MOUSEBUTTONDOWN:
        press_code(kMouseCode + e.button.button);
        return true;
    case SDL_MOUSEBUTTONUP:
        release_code(kMouseCode + e.button.button);
        return true;
    case SDL_MOUSEWHEEL: {
        if (e.wheel.y != 0) push({EV_WEAPON_CYCLE, e.wheel.y > 0 ? -1 : 1});
        return true;
    }
    case SDL_KEYDOWN:
        if (e.key.repeat) return true;
        return press_code(int(e.key.keysym.scancode));
    case SDL_KEYUP:
        release_code(int(e.key.keysym.scancode));
        return false;
    default: return false;
    }
    (void)win;
}

// Light bar (DualSense, DualShock 4, any controller with an RGB light): the colour of the RIG's health
// bar, by the game's own thresholds: blue above half health, yellow down to a quarter, red below and when
// dead. Outside gameplay it is the healthy blue.
void update_light_bar() {
    static SDL_GameController* lit = nullptr;
    static int shown = -1;
    if (g_pad != lit) lit = g_pad, shown = -1;
    if (!g_pad || !SDL_GameControllerHasLED(g_pad)) return;
    float hf = g_frames_without_player > 2 ? 1.0f : g_health_frac.load();
    int level = hf <= 0.25f ? 2 : hf <= 0.5f ? 1 : 0;
    if (level == shown) return;
    static const Uint8 rgb[3][3] = {{0, 150, 255}, {255, 170, 0}, {255, 0, 0}};
    if (SDL_GameControllerSetLED(g_pad, rgb[level][0], rgb[level][1], rgb[level][2]) == 0) {
        if (shown < 0) LOGI("input: controller light bar follows the player's health");
        shown = level;
    }
}

bool frame(SDL_Window* win) {
    sync_native_input_reset();
    update_light_bar();
    u32 ctick = g_cinematic_tick;
    if (ctick != g_cine_tick_seen && g_cinematic) {
        g_frames_without_cine = 0;
        g_cine_tick_seen = ctick;
    } else if (g_frames_without_cine < 1000) {
        g_frames_without_cine++;
    }
    if (g_cine_skip_frames) {
        if (!cinematic_playing()) {
            g_cine_skip_frames = 0, g_cine_skip = false;
        } else if (++g_cine_skip_frames > 30 && !g_fast_forward) {  // it did not end: fast-forward through it
            LOGI("input: cinematic still playing after the skip: fast-forwarding");
            g_cine_skip = false;
            g_fast_forward = true;
            timing::set_time_scale(kSkipSpeed);
        }
    }
    if (g_fast_forward && !cinematic_playing()) {
        g_fast_forward = false;
        timing::set_time_scale(1.0);
        LOGI("input: cinematic finished");
    }
    u32 tick = g_player_tick;
    if (tick != g_last_tick_seen) {
        g_frames_without_player = 0;
        g_last_tick_seen = tick;
    } else if (g_frames_without_player < 1000) {
        g_frames_without_player++;
    }
    const bool* ks = g_keys;
    // holding Left Alt frees the cursor so it can be used as a touch pointer
    bool want = should_capture_gameplay(gameplay_active(), ks[SDL_SCANCODE_LALT],
                                       (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0, g_test);
    set_gameplay_capture(want);
    // Cursor visibility: always hidden during gameplay; in menus hidden when a controller is active,
    // visible only when the mouse was last used (SDL_ShowCursor is called from event() on mouse input).
    if (g_mouse_captured) {
        SDL_ShowCursor(SDL_DISABLE);
    } else if (g_pad_active) {
        SDL_ShowCursor(SDL_DISABLE);
    }
    if (!g_mouse_captured) {
        // menus: the left stick moves the highlight like the D-pad (with repeat)
        static int held = 0;
        static u32 next = 0;
        int dir = !g_pad_active ? 0 : g_axis[1] < -0.6f ? 1 : g_axis[1] > 0.6f ? 2 : g_axis[0] < -0.6f ? 3 : g_axis[0] > 0.6f ? 4 : 0;
        u32 now = SDL_GetTicks();
        if (dir && (dir != held || now >= next)) {
            static const SDL_Scancode sc[5] = {SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT};
            static const SDL_Keycode ky[5] = {0, SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT};
            synth_key(sc[dir], ky[dir]);
            next = now + (dir != held ? 400u : 160u);
        }
        held = dir;
        return false;
    }

    // movement: keys, or the left stick (how far it is pushed sets the pace up to a walk)
    float mx = float(bind_down(B_RIGHT)) - float(bind_down(B_LEFT));
    float my = float(bind_down(B_BACK)) - float(bind_down(B_FORWARD));
    float pace = 1.0f;
    bool pad_run = false;
    if (mx == 0 && my == 0) {
        float sm = std::hypot(g_axis[0], g_axis[1]);
        if (sm > 0.24f) {
            mx = g_axis[0], my = g_axis[1];
            pace = std::clamp((sm - 0.24f) / 0.5f, 0.3f, 1.0f);
            pad_run = pad_code_down(active_pad_code(P_RUN));
        }
    }
    const bool moving = mx != 0 || my != 0;
    g_run_toggle = update_run_toggle(g_run_toggle, moving, g_rmb);
    if (moving) {
        float len = std::sqrt(mx * mx + my * my) / pace;
        bool hold_run = pad_run || bind_down(B_RUN) || (!code_bound(SDL_SCANCODE_RSHIFT) && ks[SDL_SCANCODE_RSHIFT]);
        int run = resolve_run_requested(hold_run, g_run_toggle, my < 0, g_rmb) ? 1 : 0;  // holding aim stops sprinting
        push({EV_MOVE, 0, mx / len, my / len, run});
        g_moving = true;
    } else if (g_moving) {
        push({EV_MOVE});
        g_moving = false;
    }

    // look
    {
        float lx = g_look_dx, ly = g_look_dy;
        g_look_dx = g_look_dy = 0;
        if (mouse_smoothing()) {
            g_smooth_x[g_smooth_i] = lx;
            g_smooth_y[g_smooth_i] = ly;
            g_smooth_i = (g_smooth_i + 1) % kSmoothFrames;
            lx = ly = 0;
            for (int i = 0; i < kSmoothFrames; i++) {
                lx += g_smooth_x[i] / kSmoothFrames;
                ly += g_smooth_y[i] / kSmoothFrames;
            }
        }
        // right stick: a turning speed (full deflection = 200 degrees a second at 100%; slower while aiming),
        // in the same units as mouse counts (0.05 degrees each)
        float px = 0, py = 0;
        {
            static u32 last = 0;
            u32 now = SDL_GetTicks();
            float dt = last && now - last < 100 ? float(now - last) / 1000.0f : 0.016f;
            last = now;
            auto curve = [](float v) {
                float a = std::fabs(v);
                if (a < 0.18f) return 0.0f;
                a = (a - 0.18f) / 0.82f;
                return (v < 0 ? -1.0f : 1.0f) * a * (0.35f + 0.65f * a);
            };
            float k = float(std::clamp(settings::get_int("pad_sensitivity", 100), 10, 300)) / 100.0f * (g_aiming ? 0.55f : 1.0f) * dt;
            px = curve(g_axis[2]) * 4000.0f * k;
            py = curve(g_axis[3]) * 2400.0f * k;
        }
        if (lx != 0 || ly != 0 || px != 0 || py != 0) {
            float s = mouse_scale();
            push({EV_LOOK, 0, lx * s + px, ly * s + py});
        }
    }

    // aim held: re-raise the weapon automatically once back in normal locomotion (e.g. after a
    // 180 quick turn or kinesis release) if the user kept holding RMB / LT. Uses EV_RAISE_AIM so
    // it can never fire an accidental shot.
    static int raise_retry = 0;
    if (should_raise_aim(g_rmb, g_aiming, g_state)) {
        if (raise_retry++ % 6 == 0) push({EV_RAISE_AIM});
    } else {
        raise_retry = 0;
    }

    // aim released: the game ignores "lower" while a shot is still playing, so keep asking until
    // the weapon is down (not while holding a kinesis object)
    static int lower_retry = 0;
    if (should_lower_aim(g_rmb, g_aiming, g_pending_fire > 0, g_state)) {
        if (++lower_retry % 6 == 0) action(ActionEventId::lower_weapon);
    } else {
        lower_retry = 0;
    }

    // left click / RT while the weapon was still being raised: fire once it is up
    // (never fire a stale pending shot during or after kinesis, or after aim is released)
    if (g_pending_fire > 0) {
        if (g_state == int(PlayableState::telekinesis) || !g_rmb) {
            g_pending_fire = 0;
        } else if (g_aiming) {
            action(ActionEventId::tap_fire);
            g_pending_fire = 0;
        } else {
            g_pending_fire--;
        }
    }
    return true;
}

}  // namespace input
