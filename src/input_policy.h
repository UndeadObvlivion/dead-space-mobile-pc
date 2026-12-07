// Port input must respect the native HUD route and scripted player sequences.
#pragma once

#include <cstdint>

namespace input {

inline bool gameplay_input_allowed(bool current_player, bool alive, bool paused, bool cinematic, bool dialog) {
    return current_player && alive && !paused && !cinematic && !dialog;
}

// Names describe the recovered behaviour, not original enum spellings.
enum class HudInputRoute { player = 0, grapple = 1, object = 2, hidden = 3 };

// Mirrors native GameObjectPlayable::State (player + 0x210).
// Names describe the recovered behaviour, not original enum spellings.
enum class PlayableState : int {
    normal = 0,
    idle_frozen = 1,          // doIdleFrozen (boss camera handoff)
    grapple = 9,              // startGrapple
    grapple_swarm = 10,       // onGrappleSwarmEvent
    dementia_shake_off = 12,  // doDementiaShakeOff
    telekinesis = 18,         // 0x12 (carrying object)
    bench_store_first = 19,   // enterBench / enterStore
    bench_store_last = 24,    // exitRigUpgrade (animation callbacks advance 20..23)
    climb_onto_tram = 27,     // doClimbOntoTram
    generic_anim = 29,        // doGenericAnim
    weapon_collect = 30,      // doWeaponCollect
};

// Mirrors native GameObjectPlayable::GrappleState (player + 0x37c).
// Names describe the recovered behaviour, not original enum spellings.
enum class GrappleState : int {
    none = -1,
    slasher_intro = 0,       // align + intro anims before swipe prompt
    slasher_swipe_a = 1,     // first swipe prompt (emulateGrappleGestureEvent(1))
    slasher_fail = 2,
    slasher_break_free = 3,
    lurker_intro = 4,
    lurker_tap = 5,          // tap struggle (onGrappleEvent pointer press)
    lurker_fail = 6,
    swipe_b = 7,             // second swipe prompt (emulateGrappleGestureEvent(0))
    fail_b = 8,
    break_free_b = 9,
    count = 10,              // active prompt/transition phases satisfy > slasher_intro && < count
};

// Port-side return codes for input::grab(): 0 = free, 1..9 = active GrappleState,
// kGrabStateSwarmAttached = swarms attached when no grapple phase is active.
constexpr int kGrabStateNone = 0;
constexpr int kGrabStateSwarmAttached = 100;

inline bool grapple_phase_active(int grapple_state) {
    return grapple_state > int(GrappleState::slasher_intro) &&
           grapple_state < int(GrappleState::count);
}

// Native im::Event type IDs written to event + 4.
// Names describe the recovered behaviour, not original enum spellings.
enum class NativeEventType : std::uint32_t {
    pointer_press = 1001,
    vector2 = 1006,
    action = 1008,
    string_id = 1009,
};

// Native Vector2Event sub-IDs written to event + 8.
// Names describe the recovered behaviour, not original enum spellings.
enum class Vector2Action : int {
    move = 1,
    look_normal = 3,
    look_aim = 5,
};

// Native ActionEvent action IDs written to event + 8.
// Names describe the recovered behaviour, not original enum spellings.
enum class ActionEventId : int {
    tap_fire = 6,      // raise weapon / fire / launch kinesis object
    alt_fire = 7,      // switch fire mode
    quick_turn = 8,
    lower_weapon = 9,
    reload = 10,
    stasis = 11,
    zero_g_jump = 12,
    stomp = 13,
    slash = 14,
    interact = 16,     // interactive object tap (InputForwarderTapToAction)
};

inline bool recent_cinematic(bool present, std::uint32_t now, std::uint32_t updated) {
    return present && now - updated < 200;
}

inline bool hud_routes_player_input(int route, bool hidden_passthrough) {
    return route == int(HudInputRoute::player) || route == int(HudInputRoute::grapple) ||
           (route == int(HudInputRoute::hidden) && hidden_passthrough);
}

inline bool bench_store_sequence(int player_state) {
    // enterBench/enterStore -> 19; exitBenchOrStore -> 21; upgradeRig -> 22;
    // exitRigUpgrade -> 24. Animation callbacks advance through 20 and 23.
    return player_state >= int(PlayableState::bench_store_first) &&
           player_state <= int(PlayableState::bench_store_last);
}

inline bool full_player_freeze(unsigned freeze_flags) {
    constexpr unsigned freeze_facing_and_position = 3;
    return (freeze_flags & freeze_facing_and_position) == freeze_facing_and_position;
}

inline bool interactive_scripted_input(bool cinematic, int player_state, int hud_route, bool grabbed) {
    // isGrappling(false) recognises grapple/grapple_swarm, including handoff frames before
    // a gesture phase is recorded. doDementiaShakeOff selects interactive dementia_shake_off.
    // An object-owned UI must keep its pointer despite a frozen player body.
    // Cinematics also use objectGetInput: route 2 alone is not an exemption for
    // a live movie or an explicit tram/generic/collection animation. Bench/store
    // UI remains interactive independently of a recent camera observation.
    const bool object_input = hud_route == int(HudInputRoute::object) &&
                              (bench_store_sequence(player_state) ||
                               (!cinematic &&
                                player_state != int(PlayableState::climb_onto_tram) &&
                                player_state != int(PlayableState::generic_anim) &&
                                player_state != int(PlayableState::weapon_collect)));
    return grabbed || hud_route == int(HudInputRoute::grapple) ||
           player_state == int(PlayableState::grapple) ||
           player_state == int(PlayableState::grapple_swarm) ||
           player_state == int(PlayableState::dementia_shake_off) || object_input;
}

inline bool scripted_player_sequence(int player_state, unsigned freeze_flags) {
    // Recovered native entry points: doIdleFrozen -> idle_frozen (boss camera handoff),
    // doClimbOntoTram -> climb_onto_tram, doGenericAnim -> generic_anim,
    // doWeaponCollect -> weapon_collect.
    // Do not infer a movie from every temporary combat animation or camera mode.
    return player_state == int(PlayableState::idle_frozen) || bench_store_sequence(player_state) ||
           player_state == int(PlayableState::climb_onto_tram) ||
           player_state == int(PlayableState::generic_anim) ||
           player_state == int(PlayableState::weapon_collect) || full_player_freeze(freeze_flags);
}

inline bool noninteractive_scripted_input(bool cinematic, int player_state, int hud_route,
                                         bool grabbed, unsigned freeze_flags) {
    return !interactive_scripted_input(cinematic, player_state, hud_route, grabbed) &&
           (cinematic || scripted_player_sequence(player_state, freeze_flags));
}

inline bool cinematic_skip_allowed(bool tracked_cinematic, bool noninteractive) {
    // Recognising a scripted lock must not make boss/tram/collection animations skippable.
    return tracked_cinematic && noninteractive;
}

inline bool scripted_input_allowed(int route, bool hidden_passthrough, int player_state, unsigned freeze_flags) {
    return hud_routes_player_input(route, hidden_passthrough) && !bench_store_sequence(player_state) &&
           !full_player_freeze(freeze_flags);
}

inline bool scripted_pointer_blocked(int route, int player_state, unsigned freeze_flags) {
    // Object-owned menus still need pointer clicks. Once they release input,
    // a locked player must not receive those same clicks as mobile touch input.
    return route != int(HudInputRoute::object) && (bench_store_sequence(player_state) || full_player_freeze(freeze_flags));
}

inline bool queued_gameplay_input_allowed(bool owned, std::uint32_t queued_epoch, std::uint32_t current_epoch) {
    return owned && queued_epoch == current_epoch;
}

inline bool movement_release_allowed(bool current_player, bool alive, bool can_change_position,
                                     int player_state, int hud_route, bool grabbed) {
    // Menu/object ownership denies new movement, not cancellation of our old
    // movement. Grapple/swarm/shake-off and native freezes still own their motion.
    return current_player && alive && can_change_position && !grabbed &&
           hud_route != int(HudInputRoute::grapple) &&
           player_state != int(PlayableState::grapple) &&
           player_state != int(PlayableState::grapple_swarm) &&
           player_state != int(PlayableState::dementia_shake_off);
}

inline bool free_look_input_allowed(bool owned, bool can_change_facing) {
    return owned && can_change_facing;
}

inline bool should_capture_gameplay(bool gameplay, bool free_cursor, bool focused, bool scripted) {
    return gameplay && !free_cursor && (focused || scripted);
}

// Emits a single zero EV_MOVE stop on an idle gameplay tick when movement just ended
// or when gameplay ownership resumed after a scripted freeze/cutscene that prevented
// releasing our pre-cutscene movement vector during the lock.
inline bool should_send_idle_move_stop(bool moving_now, bool was_moving, bool need_resume_sync) {
    return !moving_now && (was_moving || need_resume_sync);
}

}  // namespace input
