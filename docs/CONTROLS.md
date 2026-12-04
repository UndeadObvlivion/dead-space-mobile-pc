# Controls configuration and input internals

For the default **Modern** keyboard, mouse and controller bindings, see the
[online player guide](https://dafioram.github.io/dead-space-mobile-pc/#controls)
([source](player-guide/index.html)).

This document covers `userdata/port_settings.ini` options, the **Classic Port** preset differences
and upgrade migration, mouse/controller technical behaviour, input state-machine rules and how
interaction targeting picks objects.

## Control presets and Classic Port differences

Two control presets are available in **Options -> Controls** and **Options -> Controller**
(**Control Preset**, saved as `control_preset = modern` or `classic`):

- **Modern** (default on fresh installs with no existing `userdata/port_settings.ini`):
  splits nearby interaction from kinesis grab/release, adds a run toggle, allows stasis and zero-G
  jump without holding aim, cycles owned weapons on `D-pad Left / Right`, and enables PlayStation
  button labels and physical Touchpad click for RIG on PS4/PS5.
- **Classic Port** (preserved automatically when an existing `userdata/port_settings.ini` has no
  `control_preset` key): keeps the original port bindings for users upgrading from older builds.

Existing custom `bind_*` / `padbind_*` entries in `userdata/port_settings.ini` are never reset on
startup or controller hotplug. Switching **Control Preset** explicitly in Options applies the
chosen preset's defaults and clears old binding overrides.

### Classic Port keyboard differences (vs. Modern)

| Action | Classic Port default |
|---|---|
| Interact | `E` (nearby interact, plus distant kinesis grab fallback and release when carrying) |
| Kinesis | unbound (`-`) |
| Run (toggle) | unbound (`-`) |
| Stasis | `F` |
| Stomp | `C` |
| Zero-G Jump | `Space` |

### Classic Port controller differences (vs. Modern)

| Action | Classic Port default |
|---|---|
| Fire (aiming) / Melee (lowered) | `RT` / `R2` |
| Alt fire (aiming) / Stomp (lowered) | `RB` / `R1` |
| Interact + kinesis fallback | `A` / `Cross` |
| Quick turn (lowered) / Zero-G jump (aiming) | `B` / `Circle` |
| Direct weapon slots 1–4 | `D-pad` |
| Navigation line | `R3` |
| RIG | `View` / `Back` / `Share` / `Select` |

## Options menu and `port_settings.ini`

The **Options menu** (title screen or pause menu) has six pages, named in its header; the arrows
beside `//Options` turn pages, and turning a page with the keyboard highlights its first row. The
last three pages are added by the port and scroll vertically (mouse wheel, drag, or moving past the
last visible row; a bar on the right shows scroll position):

- **General**, **Game**, **Camera**: the game's own options.
- **Graphics**: **Anti-Aliasing** (MSAA Off/2x/4x/8x), **Renderer** (Legacy / Native), Native
  renderer options (**Texture Filtering**, **Bloom**, **Sharpening**, **Ambient Occlusion**,
  **Dynamic Lights**, **Specular Highlights**, **Shadows**, **Light Shadows**, **Light Contrast**,
  **Vignette** — see [RENDERING.md](RENDERING.md)), **Texture Packs (Restart)** (No/Yes, enables
  external PNG/HD KTX1 texture overrides on next start — see [TEXTURE_PACKS.md](TEXTURE_PACKS.md)), **V-Sync** (No/Yes, on by default; caps to monitor refresh rate),
  **Frame Rate Limit** (60 / 120 / 144 / 240 / Unlimited, default 60; rates above 60 are untested
  beyond walking speed) and **Show FPS** (No/Yes, off by default).
- **Controls**: **Control Preset**, **Mouse Sensitivity** (10–300%), **Mouse Smoothing**,
  **Free Look (Standing)**, remappable keyboard/mouse rows (`Esc` cancels; picking a key already in
  use swaps bindings) and **Reset Controls**.
- **Controller**: **Control Preset**, **Stick Sensitivity** (10–300%), remappable controller rows
  (`Start`/`Options`/`Menu` cannot be bound; actions may share a button when split by aiming) and
  **Reset Controller**.

Technical details:

- **MSAA driver validation:** available MSAA choices depend on the GPU driver. The menu and saved
  setting reflect the accepted sample count; if a change cannot produce a complete framebuffer, the
  previous working target is retained.
- **Fixed extra bindings:** `1–4` / mouse wheel (weapons), `Mouse 4` (melee) and middle mouse
  (alt-fire) are fixed extras outside the remappable table.
- **Reserved keys:** holding `Left Alt` (`SDL_SCANCODE_LALT`) always releases gameplay mouse
  capture so left-click / drag acts as a single-finger touch pointer (pausing PC gameplay keys
  while held), so `Left Alt` cannot be bound in **Options -> Controls** or via `port_settings.ini`
  (`Right Alt` remains bindable). `Esc`, `F8`, `F11` and `F12` are also reserved for pause/back,
  renderer toggle, fullscreen and screenshots.
- **Mouse look math:** linear with no acceleration — at 100%, each mouse count turns the camera
  0.05 degrees. **Mouse Smoothing** averages the last 3 frames of movement (same total turn, less
  jitter). **Free Look (Standing)** orbits the camera around Vandal while standing still; moving,
  aiming or any action turns Vandal to face the camera. The game's own **Look Sensitivity** (Camera
  page) multiplies on top (1.0x at default).
- **`userdata/port_settings.ini`:** created lazily when a setting, preset or binding is changed.
  Recognised keys: `control_preset`, `msaa`, `mouse_sensitivity`, `mouse_smoothing`, `free_look`,
  `renderer`, `anisotropy`, `reversed_depth`, `bloom`, `sharpen`, `ambient_occlusion`,
  `dynamic_lights`, `specular`, `shadows`, `light_shadows`, `light_contrast`, `vignette`,
  `texture_packs`, `vsync`, `show_fps`, `fps_limit`, `pad_sensitivity`, `bind_<control>` (SDL key
  names, e.g. `Left Shift`, `CapsLock`) and `padbind_<action>` (canonical button names such as `A`,
  `RB`, `Touchpad`, displayed using the active controller family's labels).

For command-line flags, debug hotkeys and in-game console commands, run `deadspace --help` or see
[debug_menu.md](debug_menu.md).

## Controller family detection and capability fallback

Any controller SDL recognises works and can be plugged in or swapped at any time:

- **Family detection:** DualShock 4, DualSense (PS5) and DualShock 3 controllers are identified via
  SDL controller type and display PlayStation button names (`Cross`, `Circle`, `Square`, `Triangle`,
  `L1`/`R1`, `L2`/`R2`, `Touchpad`, `Share`/`Options` on PS4/PS5, `Select`/`Start` on PS3) in both
  the Options menu and on-screen prompts.
- **Physical Touchpad click:** on PS4/PS5 controllers whose physical touchpad button is exposed by
  SDL (`SDL_CONTROLLER_BUTTON_TOUCHPAD`), the Modern preset defaults **RIG** to Touchpad click
  (never touch, swipe or finger movement).
- **Safe fallback:** if Steam Input, an adapter or a PS3/Xbox controller hides or lacks the touchpad
  button, **RIG** automatically falls back to `Back`/`View`/`Share`/`Select` so it is never
  inaccessible. Explicit custom `padbind_*` settings are preserved across connect/hotplug.
- **Light bar:** on controllers exposing an RGB LED (DualSense, DualShock 4), the LED reflects RIG
  health: blue above 50%, yellow from 25–50%, red below 25% or when dead, and blue outside gameplay.

## Input state machine and port behaviour

- **Kinesis release and throw priority:** releasing a held object calls
  `GameObjectPlayable::abortTelekinesis()` so it drops cleanly without an added launch impulse or
  immediate re-grab. Launching a held object takes priority over fire/stomp/melee/alt-fire and
  clears stale pending shots so one press never both throws and fires/swings.
- **Aim hold across transitions:** holding aim through a 180° quick turn or kinesis release
  automatically re-raises the weapon once normal locomotion resumes.
- **Run toggle latch:** hold-run OR run-toggle requests running while moving forward and not aiming.
  Stopping movement, raising aim, opening menus, losing window focus or disconnecting a controller
  clears the toggle.
- **Owned-weapon cycling:** mouse wheel and Modern `D-pad Left / Right` share the same traversal,
  skipping unowned slots, never selecting the stasis slot and doing nothing if only one gun is owned.
- **Cinematic skip path:** skipping ends the cinematic immediately through the game's own
  end-of-animation path (state 2, then 3) so control, HUD, objective and tutorial resume naturally.
  If one is still playing 0.5 s later, the game clock is fast-forwarded through it instead.
- **Dynamic prompts:** touch instructions are reworded for keyboard/mouse and controllers (English
  only; non-English prompt strings are left untouched) and tutorial touch graphics (arrows, hand,
  device pictures) are hidden. Prompts, loading hints, open tutorial boxes and grab prompts switch
  live across keyboard/mouse, Xbox, PS4/PS5, PS3 and presets.
- **Menus, power-node locks, bench, store and quitting:** while any of these is open, the mouse is
  freed (moving it hides the keyboard highlight) and menu navigation keys / controller buttons drive
  its widgets. **Quit** is appended to the main menu's bottom bar and triggers the game's own exit
  confirmation dialog.
- **Fog banks and light shafts:** the original engine fades these over a ~2 m distance band; the
  port smooths opacity transitions over ~1.4 s (`src/lights.cpp`, `smooth_fades`).
- **Idle locator:** the game's automatic idle navigation line is patched out; the line only appears
  on demand.

## How interaction picks targets

A box in front of Vandal (1.8 m deep, 1.4 m wide, floor to above head height) points where the
camera looks. Every usable object has a zone: its 3D bounding box, padded to at least 0.5 m; objects
without a physical body (control panels, stores, power node locks, O2 stations) get a zone built
around the spot where the game shows their tap icon.

- In **Modern**, `E` / `A` / `Cross` uses only the nearest overlapping nearby-usable object (doors,
  pickups, lockers, terminals, benches, stores, covered switches) and never grabs kinesis objects;
  `F` / `B` / `Circle` targets only kinesis objects (grab within ~9 m straight ahead, or release when
  already carrying).
- In **Classic Port**, `E` / `A` / `Cross` uses the nearest overlapping nearby-usable object and,
  with nothing nearby in reach, falls back to grabbing a kinesis target within ~9 m straight ahead
  (or releasing if already carrying).

Plain shoot switches are not used with Interact (shoot them); covered ones are opened with Interact.
The nearby-object search measures distance to the interaction zone, not the object's origin, so
controls on large objects (such as a gondola) work at the object's edge even when the origin is far
away. The `F10` interaction overlay uses the same zone-based check (see
[Debug views](debug_menu.md#debug-views)).

## See also

- [Scripted camera/input ownership](SCRIPTED_INPUT_OWNERSHIP.md)
- [Debug views, console and CLI](debug_menu.md)
