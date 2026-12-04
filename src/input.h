// Keyboard / mouse controls for gameplay. The game was built for touch; these drive the
// player through the same events its touch input produces (see input.cpp).
#pragma once
#include <SDL.h>

#include <functional>
#include <string>
#include <vector>

#include "control_dispatch.h"

namespace input {

void install();          // hooks into the game (call after the library is loaded)
void set_trace(bool on);  // debug: log game input events
void set_test_mode(bool on);  // debug: scripted input, capture without window focus
void set_give_weapons(bool on);                                         // debug
void set_teleport(const std::string& cls, float x, float y, float z);  // debug
// Per frame on the render thread, before the game's frame. Returns true when gameplay is
// active (mouse captured) so the caller can stop forwarding the mouse as touch.
bool frame(SDL_Window* win);
// True while a skipped cinematic is being fast-forwarded (frame cap should be lifted).
bool fast_forwarding();
// Raw SDL events; returns true if consumed.
bool event(const SDL_Event& e, SDL_Window* win);

// Runs fn on the game thread during the player's next update (fn gets the player object).
void run_on_game_thread(std::function<void(unsigned player)> fn);
unsigned world();
int grab();  // kGrabStateNone = free; active GrappleState (1..9); kGrabStateSwarmAttached = swarms attached
unsigned player();  // the live player object, or 0
unsigned context_epoch();  // invalidates queued debug requests across native input/player resets
// Game-thread only: current living player owns ordinary input, with no grapple/swarm takeover.
bool debug_mutation_allowed(unsigned player);
// Eye, target and up of the gameplay camera (physics/render space); false when it has not been
// computed in the last 100 ms (cinematics, menus).
bool camera(float eye[3], float target[3], float up[3]);  // current GameWorld (0 before gameplay)
float free_look_yaw();  // camera orbit relative to the player (game thread)
void set_interact_debug(bool on);  // F10 view
bool interact_debug();
// Treats every key and mouse button as released (e.g. while a console takes the keyboard).
void release_all();
// True while gameplay controls are active (mouse captured; not in a menu).
void press_back();  // the Android back key: goes back in menus; on the main menu, asks whether to exit
bool controls_active();
// Native mouse-as-touch gestures must not span a noninteractive scripted sequence.
// Menus and interactive grapple/swarm sequences are excluded.
bool blocks_gameplay_pointer();

// ---- control presets & rebindable controls (used by the Options menu)
ControlPreset preset();
void set_preset(ControlPreset p);  // explicit user switch: persists control_preset and applies preset defaults

// An input code is 0 (unbound), an SDL scancode (1..511), or kMouseCode + SDL mouse button.
constexpr int kMouseCode = 1000;
struct Binding {
    const char* key;    // port_settings.ini key (bind_<key>) and menu id suffix
    const char* label;  // English menu label
    int def;            // default code (Modern preset)
};
int binding_count();
const Binding& binding(int i);
int binding_code(int i);
// Assigns a code; an action already using it takes this action's old code (swap).
void set_binding(int i, int code);
void reset_bindings();
std::string code_name(int code);  // canonical name for port_settings.ini: "W", "Left Shift", "A", "Touchpad"...
std::string display_code_name(int code, PadFamily family);  // family-aware display name: "Cross", "R1", "View"...
// Every code that can be bound (for building the menu's string table).
const std::vector<int>& bindable_codes();
// ---- controller
// Controller codes: kPadCode + SDL_GameControllerButton; kPadCode + 100 / 101 = left / right trigger.
// Controller bindings are binding indices kPadBindBase .. kPadBindBase + pad_binding_count() - 1 in
// binding(), binding_code(), set_binding() and begin_capture().
constexpr int kPadCode = 2000, kPadBindBase = 100;
int pad_binding_count();
void reset_pad_bindings();
bool using_pad();  // the controller was the last device used (prompts follow it)
PadFamily pad_family();  // active controller family (Xbox / PS4-PS5 / PS3)
// What to press for an action ("interact", "fire", "melee"...): display name for the active preset/family.
std::string action_label(const std::string& key, bool pad);
// Display label for a specific preset and controller family (for pre-built prompt string tables).
std::string action_label_for(const std::string& key, bool pad, PadFamily family, ControlPreset p);
// Monotonic counter incremented whenever bindings, preset, or controller capabilities change.
unsigned binding_generation();
// Waits for the next key / mouse button press and binds it to action i (Esc cancels).
void begin_capture(int i);
bool capturing();

}  // namespace input
