#include "control_dispatch.h"
#include "control_prompts.h"

#include <array>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {

using input::ActionState;
using input::DispatchResult;
using input::PadCombatFlags;

void require(bool okay, const char* why) {
    if (!okay) throw std::runtime_error(why);
}

void test_keyboard_dispatch() {
    // LMB: fire while raised, pending_fire while raising, melee when lowered, throw when carrying.
    require(input::resolve_keyboard_fire({false, false, false}) == DispatchResult::melee,
            "LMB with weapon lowered performs melee");
    require(input::resolve_keyboard_fire({false, true, false}) == DispatchResult::pending_fire,
            "LMB while aim is raising queues pending fire");
    require(input::resolve_keyboard_fire({true, true, false}) == DispatchResult::fire,
            "LMB while raised fires");
    require(input::resolve_keyboard_fire({true, false, false}) == DispatchResult::fire,
            "LMB while weapon still raised fires");

    // V / Mouse 4: dedicated melee including while aiming; throws while carrying.
    require(input::resolve_keyboard_melee({false, false, false}) == DispatchResult::melee,
            "V/Mouse 4 lowered performs melee");
    require(input::resolve_keyboard_melee({false, true, false}) == DispatchResult::melee,
            "V/Mouse 4 while raising performs melee");
    require(input::resolve_keyboard_melee({true, true, false}) == DispatchResult::melee,
            "V/Mouse 4 while aiming performs melee");

    // Space: stomp only with weapon lowered; no-op while aiming; not an invented throw while carrying.
    require(input::resolve_keyboard_stomp({false, false, false}) == DispatchResult::stomp,
            "Space with weapon lowered stomps");
    require(input::resolve_keyboard_stomp({false, true, false}) == DispatchResult::none,
            "Space while aim held does nothing");
    require(input::resolve_keyboard_stomp({true, false, false}) == DispatchResult::none,
            "Space while weapon raised does nothing");
    require(input::resolve_keyboard_stomp({true, true, false}) == DispatchResult::none,
            "Space while aiming does nothing");
    require(input::resolve_keyboard_stomp({false, false, true}) == DispatchResult::stomp,
            "Space while carrying remains subject to native stomp eligibility, not an invented throw");

    // X / Middle Mouse: switch firing mode only when raised with aim held; never when lowered or carrying.
    require(input::resolve_mode_switch({true, true, false}) == DispatchResult::alt_fire,
            "mode switch works when weapon is raised with aim held");
    require(input::resolve_mode_switch({false, false, false}) == DispatchResult::none,
            "mode switch does nothing with weapon lowered");
    require(input::resolve_mode_switch({false, true, false}) == DispatchResult::none,
            "mode switch waits until weapon is raised");
    require(input::resolve_mode_switch({true, false, false}) == DispatchResult::none,
            "mode switch requires aim held");

    // Held-object priority across every aiming/raised combination.
    for (bool raised : {false, true}) {
        for (bool aim_held : {false, true}) {
            const ActionState carrying{raised, aim_held, true};
            require(input::resolve_keyboard_fire(carrying) == DispatchResult::throw_kinesis,
                    "LMB throws while carrying regardless of aiming");
            require(input::resolve_keyboard_melee(carrying) == DispatchResult::throw_kinesis,
                    "V/Mouse 4 throws while carrying regardless of aiming");
            require(input::resolve_mode_switch(carrying) == DispatchResult::none,
                    "X/Middle Mouse does nothing while carrying");
        }
    }
}

void test_controller_dispatch() {
    // RT / R2 carries both fire (aiming) and melee (not aiming), and throws while carrying.
    const PadCombatFlags rt{true, false, true, false};
    require(input::resolve_pad_combat(rt, {false, false, false}) == DispatchResult::melee,
            "RT with weapon lowered swings melee");
    require(input::resolve_pad_combat(rt, {false, true, false}) == DispatchResult::pending_fire,
            "RT while aim is raising queues pending fire");
    require(input::resolve_pad_combat(rt, {true, true, false}) == DispatchResult::fire,
            "RT while aiming fires");

    // RB / R1 carries stomp (not aiming) and alt_fire (aiming).
    const PadCombatFlags rb{false, true, false, true};
    require(input::resolve_pad_combat(rb, {false, false, false}) == DispatchResult::stomp,
            "RB with weapon lowered stomps");
    require(input::resolve_pad_combat(rb, {false, true, false}) == DispatchResult::none,
            "RB while weapon is still raising does not stomp or switch mode prematurely");
    require(input::resolve_pad_combat(rb, {true, true, false}) == DispatchResult::alt_fire,
            "RB while raised with aim held switches firing mode");

    // Held-object priority on RT across every aiming/raised combination; RB stomps when lowered and no-ops when aiming.
    for (bool raised : {false, true}) {
        for (bool aim_held : {false, true}) {
            const ActionState carrying{raised, aim_held, true};
            require(input::resolve_pad_combat(rt, carrying) == DispatchResult::throw_kinesis,
                    "RT throws while carrying regardless of aim");
            const DispatchResult rb_expected = (raised || aim_held) ? DispatchResult::none : DispatchResult::stomp;
            require(input::resolve_pad_combat(rb, carrying) == rb_expected,
                    "RB while carrying does not invent a throw");
        }
    }

    // Standalone rebound buttons keep their own semantics without inventing throws.
    const PadCombatFlags stomp_only{false, true, false, false};
    require(input::resolve_pad_combat(stomp_only, {false, false, true}) == DispatchResult::stomp,
            "separate stomp button while carrying does not invent a throw");
    const PadCombatFlags melee_only{false, false, true, false};
    require(input::resolve_pad_combat(melee_only, {false, false, true}) == DispatchResult::throw_kinesis,
            "separate melee button throws while carrying");
    const PadCombatFlags alt_only{false, false, false, true};
    require(input::resolve_pad_combat(alt_only, {true, true, true}) == DispatchResult::none,
            "separate mode-switch button does nothing while carrying");

    // During a grab/struggle, RT/R2 (fire+melee) and standalone melee advance the struggle;
    // RB/R1 (stomp+alt) and standalone stomp do not masquerade as fire during a grab.
    require(input::resolve_pad_combat(rt, {false, false, false}, true) == DispatchResult::fire,
            "RT advances a grab");
    require(input::resolve_pad_combat(melee_only, {false, false, false}, true) == DispatchResult::fire,
            "standalone melee button advances a grab");
    require(input::resolve_pad_combat(rb, {false, false, false}, true) == DispatchResult::stomp,
            "RB does not masquerade as fire during a grab");
    require(input::resolve_pad_combat(stomp_only, {false, false, false}, true) == DispatchResult::stomp,
            "standalone stomp-only button does not masquerade as fire during a grab");
}

void test_weapon_cycling() {
    // Zero owned guns -> no-op.
    const std::array<bool, 4> none{false, false, false, false};
    require(input::cycle_owned_weapon(0, none, 1) == -1 && input::cycle_owned_weapon(0, none, -1) == -1,
            "cycling with no owned guns is a no-op");

    // Single owned gun in any slot -> no-op in both directions (never re-selects current).
    for (int slot = 0; slot < 4; ++slot) {
        std::array<bool, 4> one{false, false, false, false};
        one[std::size_t(slot)] = true;
        require(input::cycle_owned_weapon(slot, one, 1) == -1, "single owned gun next is a no-op");
        require(input::cycle_owned_weapon(slot, one, -1) == -1, "single owned gun prev is a no-op");
    }

    // Two sparse guns (slots 0 and 2): skips unowned 1 and 3 and wraps both ways.
    const std::array<bool, 4> two{true, false, true, false};
    require(input::cycle_owned_weapon(0, two, 1) == 2 && input::cycle_owned_weapon(2, two, 1) == 0,
            "two owned guns wrap forward");
    require(input::cycle_owned_weapon(0, two, -1) == 2 && input::cycle_owned_weapon(2, two, -1) == 0,
            "two owned guns wrap backward");

    // Three guns (slots 0, 1, 3): skips unowned slot 2 in both directions.
    const std::array<bool, 4> three{true, true, false, true};
    require(input::cycle_owned_weapon(0, three, 1) == 1 &&
                input::cycle_owned_weapon(1, three, 1) == 3 &&
                input::cycle_owned_weapon(3, three, 1) == 0,
            "three owned guns cycle forward skipping unowned slot 2");
    require(input::cycle_owned_weapon(0, three, -1) == 3 &&
                input::cycle_owned_weapon(3, three, -1) == 1 &&
                input::cycle_owned_weapon(1, three, -1) == 0,
            "three owned guns cycle backward skipping unowned slot 2");

    // All four guns.
    const std::array<bool, 4> all{true, true, true, true};
    require(input::cycle_owned_weapon(3, all, 1) == 0 && input::cycle_owned_weapon(0, all, -1) == 3,
            "four owned guns wrap across slot boundaries");
    require(input::cycle_owned_weapon(0, all, 0) == -1, "zero direction is a no-op");

    // Out-of-range current slot (e.g. stasis slot 4 or -1) picks a valid owned gun in 0..3.
    require(input::cycle_owned_weapon(4, two, 1) == 0 && input::cycle_owned_weapon(4, two, -1) == 2,
            "invalid/stasis current slot recovers to an owned gun slot in 0..3");
}

void test_aim_hold_sync() {
    // Quick turn (state 2) lowers the weapon; while turning, do not re-raise yet.
    require(!input::should_raise_aim(true, false, 2), "do not interrupt 180 quick turn while still turning");
    // Once quick turn finishes (state 0), holding RMB/LT immediately re-raises the weapon.
    require(input::should_raise_aim(true, false, 0), "holding aim after quick turn re-raises weapon");
    // Once weapon is already raised, stop requesting raise.
    require(!input::should_raise_aim(true, true, 0), "already-raised weapon must not request raise again");
    // If RMB/LT was released during the turn, stay lowered.
    require(!input::should_raise_aim(false, false, 0), "released aim must not re-raise weapon");
    // Never request raise during kinesis (0x12), reload (6), stasis (5), grapple (9), etc.
    for (int busy_state : {2, 3, 4, 5, 6, 9, 10, 11, 0x12}) {
        require(!input::should_raise_aim(true, false, busy_state),
                "busy/non-locomotion states must wait until returning to state 0 before re-raising");
    }

    // Lowering symmetry.
    require(input::should_lower_aim(false, true, false, 0), "released aim lowers a raised weapon");
    require(!input::should_lower_aim(true, true, false, 0), "held aim does not lower");
    require(!input::should_lower_aim(false, true, true, 0), "pending fire delays lowering until shot fires");
    require(!input::should_lower_aim(false, true, false, 0x12), "do not send lower during kinesis state");
}

void test_initial_controls_and_migration() {
    // Fresh install (no INI on disk) -> separate Interact and Kinesis by default, no migration write.
    const auto fresh = input::resolve_initial_controls(false, "", "");
    require(!fresh.combine_kinesis && !fresh.migrated_from_classic && !fresh.persist_migration,
            "fresh install defaults to separate Interact/Kinesis without eager write");

    // Existing v1.3 Modern INI -> stays separate and cleans up legacy control_preset key.
    const auto from_modern = input::resolve_initial_controls(true, "modern", "");
    require(!from_modern.combine_kinesis && !from_modern.migrated_from_classic && from_modern.persist_migration,
            "v1.3 Modern INI keeps separate Interact/Kinesis and retires control_preset");

    // Existing v1.3 Classic INI -> one-time migration sets combine_kinesis=true.
    const auto from_classic = input::resolve_initial_controls(true, "classic", "");
    require(from_classic.combine_kinesis && from_classic.migrated_from_classic && from_classic.persist_migration,
            "v1.3 Classic Port INI migrates once to combine_kinesis=true");

    // Pre-v1.3 INI (no control_preset, no combine_kinesis) -> one-time migration sets combine_kinesis=true.
    const auto from_legacy = input::resolve_initial_controls(true, "", "");
    require(from_legacy.combine_kinesis && from_legacy.migrated_from_classic && from_legacy.persist_migration,
            "pre-v1.3 INI without control_preset migrates once to combine_kinesis=true");

    // Explicit combine_kinesis always wins (and never re-triggers Classic migration).
    const auto explicit_off = input::resolve_initial_controls(true, "", "0");
    require(!explicit_off.combine_kinesis && !explicit_off.migrated_from_classic && !explicit_off.persist_migration,
            "explicit combine_kinesis=0 keeps separate buttons");
    const auto explicit_on = input::resolve_initial_controls(true, "", "1");
    require(explicit_on.combine_kinesis && !explicit_on.migrated_from_classic && !explicit_on.persist_migration,
            "explicit combine_kinesis=1 keeps combined buttons");
    const auto explicit_off_stale_preset = input::resolve_initial_controls(true, "classic", "0");
    require(!explicit_off_stale_preset.combine_kinesis && !explicit_off_stale_preset.migrated_from_classic &&
                explicit_off_stale_preset.persist_migration,
            "explicit combine_kinesis=0 overrides stale control_preset and retires it");

    // Persisted binding loading preserves explicit unbound ("-") across restarts.
    const auto unbound = input::resolve_loaded_binding("-", 0, 9);
    require(unbound.code == 0 && unbound.custom, "saved '-' stays intentionally unbound instead of reverting to default");
    const auto custom = input::resolve_loaded_binding("G", 10, 9);
    require(custom.code == 10 && custom.custom, "saved valid key loads as custom");
    const auto absent = input::resolve_loaded_binding("", 0, 9);
    require(absent.code == 9 && !absent.custom, "absent key uses default");
    const auto malformed = input::resolve_loaded_binding("NotARealKey", 0, 9);
    require(malformed.code == 9 && !malformed.custom, "unrecognized key falls back to default");
}

void test_playstation_support_and_capabilities() {
    using input::PadFamily;
    constexpr int kBack = 2004;
    constexpr int kTouchpad = 2020;

    // Family classification from SDL_GameControllerType constants.
    require(input::classify_pad_family(3) == PadFamily::ps3, "SDL PS3 type classifies as ps3");
    require(input::classify_pad_family(4) == PadFamily::playstation, "SDL PS4 type classifies as playstation");
    require(input::classify_pad_family(7) == PadFamily::playstation, "SDL PS5 type classifies as playstation");
    require(input::classify_pad_family(1) == PadFamily::xbox, "Xbox 360 classifies as xbox");
    require(input::classify_pad_family(2) == PadFamily::xbox, "Xbox One classifies as xbox");
    require(input::classify_pad_family(0) == PadFamily::xbox, "Unknown/generic controller classifies as xbox");

    // Default RIG mapping respects controller family and exposed touchpad capability.
    require(input::default_rig_pad_code(PadFamily::playstation, true, kBack, kTouchpad) == kTouchpad,
            "PS4/PS5 with exposed touchpad defaults RIG to physical Touchpad click");
    require(input::default_rig_pad_code(PadFamily::playstation, false, kBack, kTouchpad) == kBack,
            "PS4/PS5 without exposed touchpad falls back to Back/Share so RIG stays accessible");
    require(input::default_rig_pad_code(PadFamily::ps3, false, kBack, kTouchpad) == kBack,
            "PS3 defaults RIG to Select");
    require(input::default_rig_pad_code(PadFamily::xbox, false, kBack, kTouchpad) == kBack,
            "Xbox defaults RIG to View/Back");

    // Runtime effective code fallback for saved Touchpad binding on a controller without touchpad.
    require(input::effective_pad_code(kTouchpad, kBack, kTouchpad, true) == kTouchpad,
            "saved Touchpad binding remains Touchpad when controller exposes it");
    require(input::effective_pad_code(kTouchpad, kBack, kTouchpad, false) == kBack,
            "saved Touchpad binding falls back to Back when controller lacks touchpad");
    require(input::effective_pad_code(2002, kBack, kTouchpad, false) == 2002,
            "non-Touchpad custom binding is preserved untouched");

    // Family-aware button display labels.
    require(std::string(input::pad_display_name(0, PadFamily::xbox)) == "A" &&
                std::string(input::pad_display_name(1, PadFamily::xbox)) == "B" &&
                std::string(input::pad_display_name(4, PadFamily::xbox)) == "View" &&
                std::string(input::pad_display_name(6, PadFamily::xbox)) == "Menu" &&
                std::string(input::pad_display_name(9, PadFamily::xbox)) == "LB" &&
                std::string(input::pad_display_name(10, PadFamily::xbox)) == "RB" &&
                std::string(input::pad_display_name(100, PadFamily::xbox)) == "LT" &&
                std::string(input::pad_display_name(101, PadFamily::xbox)) == "RT",
            "Xbox labels match expected conventions");
    require(std::string(input::pad_display_name(0, PadFamily::playstation)) == "Cross" &&
                std::string(input::pad_display_name(1, PadFamily::playstation)) == "Circle" &&
                std::string(input::pad_display_name(2, PadFamily::playstation)) == "Square" &&
                std::string(input::pad_display_name(3, PadFamily::playstation)) == "Triangle" &&
                std::string(input::pad_display_name(4, PadFamily::playstation)) == "Share" &&
                std::string(input::pad_display_name(6, PadFamily::playstation)) == "Options" &&
                std::string(input::pad_display_name(9, PadFamily::playstation)) == "L1" &&
                std::string(input::pad_display_name(10, PadFamily::playstation)) == "R1" &&
                std::string(input::pad_display_name(20, PadFamily::playstation)) == "Touchpad" &&
                std::string(input::pad_display_name(100, PadFamily::playstation)) == "L2" &&
                std::string(input::pad_display_name(101, PadFamily::playstation)) == "R2",
            "PS4/PS5 labels match PlayStation conventions");
    require(std::string(input::pad_display_name(0, PadFamily::ps3)) == "Cross" &&
                std::string(input::pad_display_name(4, PadFamily::ps3)) == "Select" &&
                std::string(input::pad_display_name(6, PadFamily::ps3)) == "Start",
            "PS3 uses Cross/Select/Start labels");
}

void test_run_toggle_policy() {
    // Toggle stays latched while moving without aiming, clears when stopping or aiming.
    require(input::update_run_toggle(true, true, false), "run toggle stays latched while moving");
    require(!input::update_run_toggle(true, false, false), "stopping movement clears run toggle");
    require(!input::update_run_toggle(true, true, true), "raising aim clears run toggle");
    require(!input::update_run_toggle(false, true, false), "off toggle stays off");

    // Hold-run OR run-toggle requests sprinting, subject to forward movement and not aiming.
    require(input::resolve_run_requested(true, false, true, false), "hold-run sprints while moving forward");
    require(input::resolve_run_requested(false, true, true, false), "run-toggle sprints while moving forward");
    require(input::resolve_run_requested(true, true, true, false), "both hold and toggle sprint");
    require(!input::resolve_run_requested(true, true, false, false), "sprinting requires forward movement");
    require(!input::resolve_run_requested(true, true, true, true), "aiming prevents sprinting");
    require(!input::resolve_run_requested(false, false, true, false), "neither hold nor toggle walks");
}

void test_dynamic_control_prompts() {
    using input::PromptBindings;
    using input::SwipePromptContext;

    auto make_bindings = [](bool combine_kinesis, bool pad, std::string confirm,
                            std::map<std::string, std::string> labels) {
        return PromptBindings{
            combine_kinesis,
            pad,
            std::move(confirm),
            [m = std::move(labels)](const char* action) -> std::string {
                auto it = m.find(action);
                return it == m.end() ? "?" : it->second;
            },
        };
    };

    const std::map<std::string, std::string> kb_map = {
        {"move_forward", "W"}, {"move_back", "S"}, {"move_left", "A"}, {"move_right", "D"},
        {"run", "Left Shift"}, {"run_toggle", "CapsLock"}, {"aim", "RMB"}, {"fire", "LMB"},
        {"interact", "E"}, {"kinesis", "F"}, {"reload", "R"}, {"stasis", "C"},
        {"quick_turn", "Q"}, {"melee", "V"}, {"stomp", "Space"}, {"alt_fire", "X"},
        {"jump", "Space"}, {"rig", "Tab"}, {"locator", "B"},
    };
    const auto kb_split = make_bindings(false, false, "A", kb_map);

    std::string out;
    // Context-aware SWIPE: stomp vs. slash vs. grapple struggle on keyboard.
    require(input::format_prompt("SWIPE", kb_split, SwipePromptContext::stomp, out) && out == "Press Space",
            "KB stomp arrow uses Space");
    require(input::format_prompt("SWIPE", kb_split, SwipePromptContext::slash, out) && out == "Press V",
            "KB slash arrow uses Melee (V)");
    require(input::format_prompt("SWIPE", kb_split, SwipePromptContext::struggle, out) && out == "Press V",
            "KB grapple struggle arrow uses Melee (V)");
    require(input::format_prompt("TAP", kb_split, SwipePromptContext::struggle, out) && out == "Tap V",
            "KB tap prompt uses Melee (V)");

    // Context-aware SWIPE on PlayStation controller: Stomp=R1, Slash=R2, Struggle=Cross.
    const std::map<std::string, std::string> ps_map = {
        {"move_forward", "Left Stick"}, {"move_back", "Left Stick"}, {"move_left", "Left Stick"},
        {"move_right", "Left Stick"}, {"run", "L3"}, {"run_toggle", "L3"}, {"aim", "L2"}, {"fire", "R2"},
        {"interact", "Cross"}, {"kinesis", "Circle"}, {"reload", "Square"}, {"stasis", "Triangle"},
        {"quick_turn", "D-pad Down"}, {"melee", "R2"}, {"stomp", "R1"}, {"alt_fire", "R1"},
        {"jump", "R3"}, {"weapon_prev", "D-pad Left"}, {"weapon_next", "D-pad Right"},
        {"rig", "Touchpad"}, {"locator", "D-pad Up"},
    };
    const auto ps_split = make_bindings(false, true, "Cross", ps_map);
    require(input::format_prompt("SWIPE", ps_split, SwipePromptContext::stomp, out) && out == "Press R1",
            "PS stomp arrow uses R1");
    require(input::format_prompt("SWIPE", ps_split, SwipePromptContext::slash, out) && out == "Press R2",
            "PS slash arrow uses R2");
    require(input::format_prompt("SWIPE", ps_split, SwipePromptContext::struggle, out) && out == "Press Cross",
            "PS grapple struggle arrow uses Cross");
    require(input::format_prompt("TAP", ps_split, SwipePromptContext::struggle, out) && out == "Tap Cross",
            "PS tap prompt uses Cross");
    require(input::format_prompt("TAP_TO_CONTINUE", ps_split, SwipePromptContext::struggle, out) &&
                out == "Press Cross to continue",
            "PS continue prompt uses Cross");

    // Live custom user rebinds immediately reflect in SWIPE and tutorial prompts.
    auto kb_custom_map = kb_map;
    kb_custom_map["stomp"] = "Mouse 4";
    kb_custom_map["melee"] = "G";
    kb_custom_map["move_forward"] = "E";
    kb_custom_map["move_left"] = "S";
    kb_custom_map["move_back"] = "D";
    kb_custom_map["move_right"] = "F";
    kb_custom_map["run_toggle"] = "-";
    const auto kb_custom = make_bindings(false, false, "A", kb_custom_map);
    require(input::format_prompt("SWIPE", kb_custom, SwipePromptContext::stomp, out) && out == "Press Mouse 4",
            "Custom Stomp rebind appears on stomp arrow");
    require(input::format_prompt("SWIPE", kb_custom, SwipePromptContext::slash, out) && out == "Press G",
            "Custom Melee rebind appears on slash arrow");
    require(input::format_prompt("TUTORIAL_STOMP_TEXT", kb_custom, SwipePromptContext::struggle, out) &&
                out.find("press Mouse 4") != std::string::npos,
            "Custom Stomp rebind appears in stomp tutorial");
    require(input::format_prompt("TUTORIAL_MOVE_TEXT", kb_custom, SwipePromptContext::struggle, out) &&
                out.find("ESDF") != std::string::npos && out.find("or press") == std::string::npos,
            "Custom ESDF movement and unbound run toggle format cleanly");

    // Separate vs. combined Kinesis/Interact prompts.
    require(input::format_prompt("TUTORIAL_KINESIS_TEXT", kb_split, SwipePromptContext::struggle, out) &&
                out.find("Press F to grab") != std::string::npos,
            "Separate Kinesis prompt uses Kinesis binding (F)");
    const auto kb_combined = make_bindings(true, false, "A", kb_map);
    require(input::format_prompt("TUTORIAL_KINESIS_TEXT", kb_combined, SwipePromptContext::struggle, out) &&
                out.find("Press E to grab") != std::string::npos,
            "Combined Kinesis/Interact prompt uses Interact binding (E)");
    const auto ps_combined = make_bindings(true, true, "Cross", ps_map);
    require(input::format_prompt("LOADING_TIP_07", ps_combined, SwipePromptContext::struggle, out) &&
                out.find("Press Cross to grab") != std::string::npos,
            "Combined PS Kinesis loading tip uses Interact binding (Cross)");

    // Every registered prompt ID formats non-empty; non-prompt IDs are rejected.
    require(!input::is_prompt_id("SUBTITLE_01") && !input::format_prompt("SUBTITLE_01", kb_split, SwipePromptContext::struggle, out),
            "Non-prompt string IDs are untouched");
    for (std::string_view id : input::kPromptIds) {
        out.clear();
        require(input::format_prompt(id, kb_split, SwipePromptContext::struggle, out) && !out.empty(),
                "Every known prompt ID formats for keyboard");
        out.clear();
        require(input::format_prompt(id, ps_split, SwipePromptContext::stomp, out) && !out.empty(),
                "Every known prompt ID formats for controller");
    }

    // UTF-8 -> UTF-16 BMP decoding (ASCII, accented keys, truncation, malformed bytes).
    std::vector<uint16_t> u16;
    input::utf8_to_utf16("Press \xC3\x84", u16, 64);  // "Press Ä"
    require(u16.size() == 7 && u16[0] == 'P' && u16[6] == 0x00C4, "UTF-8 accented key name decodes to UTF-16");
    input::utf8_to_utf16("abcdef", u16, 4);
    require(u16.size() == 4 && u16[3] == 'd', "UTF-16 conversion respects max unit cap");
    input::utf8_to_utf16("a\xFF" "b", u16, 16);
    require(u16.size() == 3 && u16[1] == '?', "Malformed UTF-8 byte becomes '?'");
}

}  // namespace

int main() {
    try {
        test_keyboard_dispatch();
        test_controller_dispatch();
        test_weapon_cycling();
        test_aim_hold_sync();
        test_initial_controls_and_migration();
        test_playstation_support_and_capabilities();
        test_run_toggle_policy();
        test_dynamic_control_prompts();
        std::cout << "Control dispatch, prompts, migration, PlayStation, run toggle and weapon cycling tests passed; no game executed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
