# Development

Building the port, how it is put together, and the tools for testing it. Players only need the
[README](../README.md). The lighting and the renderer have [their own page](RENDERING.md).

- [Building](#building)
- [Making a release](#making-a-release)
- [Source layout](#source-layout)
- [The APK](#the-apk)
- [How the E key picks](#how-the-e-key-picks)
- [Debug views](#debug-views)
- [Command line](#command-line)
- [Settings file](#settings-file)
- [Dev mode](#dev-mode)

## Building

dynarmic is a git submodule and has submodules of its own; six of those are needed:

```
git clone https://github.com/UndeadObvlivion/dead-space-mobile-pc
cd dead-space-mobile-pc
git submodule update --init external/dynarmic
cd external/dynarmic
git submodule update --init externals/fmt externals/mcl externals/robin-map externals/xbyak externals/zycore externals/zydis
cd ../..
```

### Windows (MSYS2 MINGW64)

```
pacman -S mingw-w64-x86_64-{gcc,cmake,ninja,SDL2,boost,zlib}
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja -C build
```

The Windows build is linked statically: `deadspace.exe` needs no extra DLLs.

### Linux (x86-64)

```
sudo apt install build-essential cmake ninja-build libsdl2-dev libboost-dev zlib1g-dev libgl-dev
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
ninja -C build
```

The author has no Linux machine to test on. There is no installer and no update check on Linux.

## Making a release

1. Set the version in `src/version.h` (both lines). The game, the installer and the update check all use it.
   In `CHANGELOG.md`, rename `Unreleased` to that version and its date (the game's main menu shows the file).
2. Build, then make the installer: `bash tools/mkinstaller.sh` writes
   `release/DeadSpaceMobilePCPort-Setup.exe`, and `release/DeadSpaceMobilePCPort.zip` with the same program
   for people who don't want an installer.
3. Publish a GitHub release whose tag is `v` + that version, with both files attached **under those
   names**. Installed copies look for exactly that installer, and check the download against the SHA-256 GitHub
   publishes for it.

The installer (`installer/installer.cpp`) is a small Win32 program with the stripped `deadspace.exe`
embedded as a resource; it uses `src/apk.cpp` for the import. For tests, `setup.exe /silent <folder> <apk>`
installs without a window (exit code 0 on success). The game itself starts `setup.exe /update <pid> <folder> [options]`
to update: it waits for the game to close, swaps the program and starts it again.

To test the update check, run the game with `--dev DIR --update-url URL`, where URL is a copy of GitHub's
answer for a release, with the installer served from the same place.

## Source layout

- `src/main.cpp`: start-up, window, main loop
- `src/cpu.*`: dynarmic wrapper, guest threads, host <-> guest calls (SVC stubs)
- `src/memory.*`: 4 GiB guest address space, heap, mmap regions
- `src/elf_loader.*`: loads and relocates the ARM shared library, symbolizes addresses
- `src/hle/`: bionic libc, stdio, printf/scanf, pthreads, liblog, GLES 1.1 to OpenGL, timing
- `src/jni/`: JNIEnv/JavaVM tables and host versions of the Java classes the game calls
- `src/apk.*`: APK (zip) import
- `src/render/native.*`, `src/lights.*`: the native renderer: lighting, shadow maps, post-processing
- `src/texpack.*`: texture packs
- `src/input.*`, `src/menu_nav.*`: keyboard, mouse and controller; menu navigation
- `src/menu_screens.*`: the port's own menus (Changelog, Chapter Select, the update prompt), shown on screens of the
  game's main menu; `CHANGELOG.md` is the Changelog's text, built in by CMake
- `src/new_game.*`: Hard and Nightmare from the start, the difficulty of a New Game+, starting a chapter
- `src/pad_icons.*`: controller buttons as letters of the game's font. `tools/make_pad_icons.py` makes the picture sheet
- `src/kinesis.*`, `src/ripper.*`: holding objects and steering the blade
- `src/guard.*`: `--guard-heap`, see *Dev mode*
- `src/game_fixes.*`: fixes for bugs of the original game, as patches of its code
- `src/physics_fixes.*`: movement, zero-G jumps and dropped items at high frame rates; gaps in floor meshes
- `src/interact.*`, `src/objects.*`: what the E key picks; access to the game's objects
- `src/texture_codec.*`: decoders for the compressed texture formats (ATC, ETC, DXT, PVRTC)
- `src/app_icon.*`: makes the window's and the shortcuts' icon out of pictures in the player's own game data.
  `src/deadspace.ico` (drawn by `tools/mkicon.py`) is the port's own one, for the exe files
- `src/sound.*`: frees up the game's sound effect slots and adds spare voices
- `src/sound_links.*`: puts back missing links between voice lines, so that dialogue is not cut short
- `src/safe_file.*`: saves are written to a new file that then replaces the old one, with a `.bak` to fall back on
- `src/deadspace.manifest`: makes Windows use UTF-8 paths, for folders with accented letters
- `src/sbin.*`, `src/game_patches.*`: patches the game's menu data (SBIN databases): the extra Options
  pages, keyboard and controller wording, the main menu's Quit button
- `src/updater.*`, `src/version.h`: update check and version number
- `src/settings.*`: port settings (`userdata/port_settings.ini`)
- `src/console.*`, `src/debugview.*`, `src/devmode.*`: console, debug views, dev mode
- `installer/`: the Windows installer and uninstaller
- `tools/`: test scripts, dex and ARM disassembly helpers, texture and screenshot utilities

## The APK

The "fan-fixed" APK re-encoded the textures as ETC2 while the game still labels them ATC, and keeps the
original ARM library under `assets/guest_libs`. An unmodified APK (library under `lib/armeabi*`) has real ATC
textures. Players mix APKs and data folders, so the port looks at each texture itself: it reads a sample with
both decoders and keeps the smoother one. A texture too plain to tell follows the ones before it, and the very
first ones follow the note the importer leaves for an unmodified APK (`gamedata/atc_textures`).
`--atc-textures` forces ATC.

The game also takes DXT and PVRTC textures, the formats of other phone GPUs; `src/texture_codec.*` decodes those too.

The "Reanimated" APK has the game as a folder in its own assets (`assets/game/libDeadSpace32.so`, `assets/game/assets/`)
and larger textures in `assets/texture_hd/`. The importer takes those out as `gamedata/texture_hd/`; `src/texpack.*`
matches them by a hash of the data the game uploads. Tested only with a stand-in made in that layout.

The Play Store version downloaded its data separately, so its APK has none inside. The installer says so, and
the game names the missing folders at the start (`apk::missing_data`) where it used to crash.

## How the E key picks

A box in front of Vandal (1.8 m deep, 1.4 m wide, floor to above head height) points where the
camera looks. Every usable object has a zone: its 3D bounding box, padded to at least 0.5 m; objects
without a physical body (control panels, stores, power node locks, O2 stations) get a zone built
around the spot where the game shows their tap icon. E uses the one object whose zone overlaps the
box nearest your line of sight, and nothing else. With nothing in reach, E grabs a kinesis target
under the crosshair (as far as the game itself allows), or within ~9 m straight ahead. Plain shoot switches are not used with E (shoot them); covered ones are opened with E.

## Debug views
Four overlays, each toggled by a key or a console command (`/debug_off` turns all of them off):
- **Vertex lighting** (F5, `/debug_vertexlight`, cycles): *hidden* draws the level's opaque,
  vertex-coloured meshes without their vertex colours (textures and added lights only); *alone* draws
  them with the vertex colours but no texture. Meshes without vertex colours are unaffected: where
  nothing changes, the lighting is painted into the textures.
- **Lights** (F6, `/debug_lights`): a cross at every light the port adds, within 30 m, in the light's
  colour, with its kind (strip light, alarm spot, RIG health, stasis module, visor, saw, nav line,
  projectile, flash), radius, and shadow map number if it has one. Lit lights get a ring showing their
  radius; alarm spotlights show their axis and cone edges. Dim crosses are strip lights that exist in
  the level but are not lit right now (out of view).
- **Hitboxes** (F7, `/debug_hitboxes`): the bounding box the game reports for each object within 18 m
  (GameObject::getBounds): green player, red enemies, pink severed limbs, orange projectiles, yellow
  everything else, named when close. These are whole-object boxes, not per-limb hit volumes.
- **Interaction** (F10, `/debug_interact`): cyan = the area in front of the player that E checks,
  white = usable objects' zones, orange = kinesis targets, green = what E would pick.

F9 writes what E would use, and every usable object nearby, to `deadspace.log`.

## Command line

| Option | What it does |
|---|---|
| `--apk FILE` | import the game data from this APK |
| `--atc-textures` | decode the textures as ATC (see *The APK*) |
| `--data DIR` | use another folder for saves and settings |
| `--width W --height H` | resolution the game renders at (default: the desktop's) |
| `--fullscreen` | start in borderless fullscreen |
| `--msaa N` | anti-aliasing for this run |
| `--fps N` | frame limit for this run (0 = off) |
| `--dump-textures-png` | write every texture the game loads to `mods/textures/_dump` |
| `--log FILE`, `--verbose` | another log file; log more |

`src/main.cpp` has the rest, which are for debugging.

## Settings file

The options are saved in `userdata/port_settings.ini`, one `name = value` per line:

- **Graphics:** `renderer` (`legacy` / `native`), `msaa`, `anisotropy`, `reversed_depth`, `bloom`, `sharpen`,
  `ambient_occlusion`, `dynamic_lights`, `specular`, `shadows`, `light_shadows`, `light_contrast`, `vignette`,
  `vsync`, `fps_limit`, `show_fps`, `texture_packs`, `texture_dump`, `check_updates`
- **Controls:** `mouse_sensitivity`, `mouse_smoothing`, `free_look`, `pad_sensitivity`, `bind_<action>`,
  `padbind_<action>` (key names as SDL spells them, e.g. `Left Shift`)

At 100% sensitivity each mouse count turns the camera 0.05 degrees, with no acceleration. The game's own Look
Sensitivity multiplies on top. Mouse Smoothing averages the last 3 frames.

## Dev mode

`deadspace.exe --dev DIR` reads commands from `DIR/cmd.txt` while running; `tools/dev.py` drives
it (`start`, `send "cmd; cmd"`, `stop`). Commands are listed at the top of `src/devmode.cpp`
(teleport, go to an object, press keys, screenshots, `look`, `audit`, `god`...). It plays no sound and does
not take the keyboard focus.

Dev command `perf 1` logs slow frames with where the renderer's own CPU time went (lamp search, lamp
facing, shadow-map drawing, still-scene upload). The lamp search is capped at about 2.5 ms per frame and
skips texture areas with nothing bright in them (a 16 x 16 mask per texture).

`--guard-heap` gives every block of the game's heap pages of its own and makes freed ones unreadable, so that a use
after free stops the program at once (slow, and good for a few levels). `saveinfo` shows the save slot in use.
`fakepad VENDOR PRODUCT` plugs in a pretend controller (SDL's button numbers), `usingpad FAMILY` only shows its icons.

The main menu is `LayerMainMenu`, a state machine (+0x4c, `stateTransition`). With `--verbose` the log has every change
of state. A screen change takes about 1.1 s: a button tapped before that does nothing, so wait about 120 frames.
Buttons added to a screen have to be added to its animator too (`on_animator_done` in `src/new_game.cpp`).

Lighting survey: `tools/survey.sh LEVEL [COUNT]` stands in front of COUNT doors looking down the corridor
and prints, per stop, brightness / clipped / near-black share with the added lighting off and on and the
lights in use; shots go to `survey/`. `tools/surveysum.py FILES` averages per level. `DS_DEV=name` in
front of any dev script runs it as a separate instance (own command folder `name/`, own profile
`name_data/`), so several levels can be surveyed at once. Do not put MSYS2 on the PATH before calling
the scripts: MSYS2's bash started from Git Bash drops environment variables (the scripts call each other
with `"$BASH"` for the same reason).

`tools/tomenu.sh` starts a fresh profile and stops at the main menu (a fresh profile only has one after a
game exists: it starts one, skips the intro, pauses and quits to the menu; about 40 s).

Faster test loops:

- **Quick start**: `tools/devfresh.sh [--level MAP] [--at "X Y Z"] [--renderer native|legacy]` reaches
  gameplay on a fresh profile in about 6-10 s. It runs the game unthrottled (`turbo 6`: six extra game
  frames per displayed frame, no frame limit) and keeps pressing "continue" until the player has control,
  then turns turbo off. Waits are by state, not by frame count: `waitfor play|menu|loading|notloading|button NAME [MAXMS]`,
  and `tapbtn NAME` taps a menu button by name.
- **Shader hot-reload**: `shaders` recompiles the six post-processing shaders (bloom, AO, final lighting
  pass) from the raw strings in `src/render/native.cpp` on disk, in under a second, with no rebuild or
  restart. A shader that does not compile is reported with the driver's message and the old one stays.
  The per-draw shader (`kVS` / `kFS`) still needs a rebuild.
- **Text instead of pictures**: `report` prints the state (gameplay / menu, highlighted button, usable
  buttons), what the last frame was drawn with (lights by kind, shadow tiles, fog draws, world tint,
  lockdown) and the player's position; `stat [X0 Y0 X1 Y1]` gives mean colour, luma, saturation, clipped
  and near-black share of a screen region (fractions of the screen).
- **Bursts**: `burst NAME [N] [STEP] [DIV]` records N frames STEP frames apart into one filmstrip PNG
  (four per row), for motion and flicker.

Dev command `rich [CREDITS] [NODES]` fills the wallet (default 9999999 credits, 99 power nodes) for store
and bench tests; level 01_gov_03 has both next to each other (`goto Store 0`, `goto Bench 0`, `press e`).

`tools/starttest.py N SECONDS [-- game args]` starts the dev build N times on a throwaway profile and
reports any start that exits by itself, with its exit code. Access violations outside guest memory are
logged at first chance (`access violation (first chance)` plus a host stack).

`tools/dev.py status` says whether the dev instance is running and, if it has exited, shows the crash
report from its log. `send` and `status` exit with code 3 as soon as the game is not running.
`tools/grabtest.sh ENEMY DIST` runs a grab test (slasher, lurker, swarm).
