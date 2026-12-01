# Dead Space (2011 mobile) — native PC port

An unofficial, fan-made port of EA / IronMonkey's 2011 Android game *Dead Space* (set between *Dead Space*
and *Dead Space 2*) for Windows (x86-64) and Linux (x86-64 and ARM64). This project is a high-level
emulation (HLE) binary loader (often called an Android `.so` loader or compatibility wrapper), paired with
the **dynarmic** CPU JIT and a custom PC enhancement layer built on SDL2 and desktop OpenGL — no full
Android emulator needed. It runs the game's original 32-bit ARM code directly and includes patches to fix
problems in the original engine.

**No game data is included.** You need your own copy of the Android game as an APK file, and no link to
one is provided. This project is not affiliated with or endorsed by Electronic Arts; Dead Space is a
trademark of Electronic Arts Inc.

This README describes current `main`. Downloaded releases contain the code from their tagged commit,
which may be older; check the release notes and the included `BUILD_INFO.txt`.

## Highlights

- A real PC experience, not a touch interface mapped to a mouse
- Full keyboard + mouse and controller support
- Game is complete
- Surround sound audio
- New Game+
- Checkpoint save system, and works with original saved games
- Runs smoothly on low-end desktops
- Windows (x86-64) and Linux (x86-64 / ARM64) support
- Optional Native renderer: dynamic lights, shadows, ambient occlusion, bloom, anti-aliasing, texture packs (PNG and Reanimated HD KTX1)
- Higher frame rates, skippable cutscenes, Quit button, extended Options menu
- In-game dev options (god mode, spawn enemies, level select, ...)
- Many bug fixes and enhancements over the original

## Install

**Windows:** download `deadspace-TAG-windows-x86_64-portable.zip` from [Releases](../../releases), extract
it into a writable folder, and either put your APK next to `deadspace.exe` or run:

```powershell
.\deadspace.exe --apk "D:\Games\game.apk"   # first run only
.\deadspace.exe
```

**Linux (x86-64 / ARM64):** download `deadspace-TAG-linux-x86_64-portable.zip` or
`deadspace-TAG-linux-aarch64-portable.zip` from [Releases](../../releases), extract it, install the host
libraries (`sudo apt install libsdl2-2.0-0 libgl1 zlib1g libstdc++6` on Debian/Ubuntu) and run:

```sh
chmod +x deadspace
./deadspace --apk "$HOME/Games/game.apk"   # first run only
./deadspace
```

The Windows binaries are not code-signed, so Windows or your antivirus may warn about an unknown
publisher or report a false positive.

**APK support:** original-layout ARM32 APKs (A–D) and Reanimated nested ARM32 APKs (including optional
HD KTX1 texture packs, controlled by Options > Graphics > Texture Packs) are supported; ARM64-only APKs
without an ARM32 game core are refused. See [APK support](docs/APK_IMPORT.md).

More detail (updating, uninstalling, portable mode, isolated APK testing, Linux notes):
[docs/INSTALL.md](docs/INSTALL.md).

## System requirements (theoretical minimum)

| Component | Legacy mode (minimum) | Native renderer (optional) |
| --- | --- | --- |
| **OS** | Windows 10/11 (64-bit) or Linux x86-64 / ARM64 (Debian 12 / `glibc 2.36+`; 4/16/64 KiB ARM64 pages) | Same |
| **CPU** | Dual-core 64-bit x86-64 (~2.0 GHz+; SSE4.1/4.2 helpful for JIT) or ARM64 (ARMv8-A) | Same (quad-core recommended for high frame rates / HD texture decoding) |
| **RAM** | 2 GB minimum (4 GB recommended; ~300–500 MB committed in practice, 4 GiB virtual address space reserved) | 4 GB recommended (more with HD texture packs) |
| **GPU** | OpenGL 2.1 Compatibility Profile with FBO support (e.g. Intel HD 2000/3000, GeForce 8-series, Radeon HD 2000+, or software Mesa `llvmpipe` at lower resolution) | OpenGL 3.0+ Compatibility Profile (OpenGL 3.3–4.6 unlocks all Native effects) |
| **Storage** | ~400 MB for imported stock assets (~750 MB with Reanimated HD pack), plus temporary space during APK import | Same |
| **Controller** | Optional (any SDL-supported gamepad) | Optional |

## Player guide

Read the [online player guide](https://dafioram.github.io/dead-space-mobile-pc/) for controls,
saving, upgrades, weapons and enemies. The guide is a work in progress.
Hosting and editing instructions: [docs/PLAYER_GUIDE.md](docs/PLAYER_GUIDE.md).

## Saves

Saves and settings live in `userdata/` beside the executable. Close the game and back up the whole
folder before updating or trying developer commands. `--no-save` plays on a temporary copy and discards
progress on exit. Details: [save/load reliability](docs/SAVE_LOAD_RELIABILITY.md).

## Controls

Mouse and keyboard, or any controller SDL recognises (Xbox, PlayStation with PS4/PS5 health-reactive light
bar, and PS3 prompts). Includes **Modern** (default on fresh installs) and **Classic Port** control
presets, with main bindings configurable in Options > Controls / Controller.

See the [online player guide](https://dafioram.github.io/dead-space-mobile-pc/#controls) for full
keyboard, mouse and controller bindings, or [docs/CONTROLS.md](docs/CONTROLS.md) for
`port_settings.ini` options, Classic Port differences and input internals.

## Common options

`--apk FILE`, `--game-dir DIR`, `--fullscreen`, `--width W --height H`, `--fps N`, `--msaa N`,
`--data DIR`, `--no-save`, `--unlock-hard`, `--log FILE`, `--verbose`. Run `deadspace --help` for the
full list.

## Troubleshooting

- **Slow frame rate:** try Legacy in Options > Graphics (or press F8), turn anti-aliasing off (`--msaa 0`),
  lower render resolution (e.g. `--width 960 --height 540`), and update your GPU driver.
- **Import refused:** read the log and confirm the APK layout is supported.
- **Crash or bug:** open an [issue](../../issues) and include your `deadspace.log` (and `crash.dmp` on
  Windows). Logs can contain personal paths; never attach APKs, game assets, saves or dumps to a public issue.

## Status and roadmap

Play-tested start to finish on a low-end Windows PC with no major issues, and no known way to crash it
through normal play. Linux has had much less testing. There are a few minor graphical and audio glitches
that are infrequent and don't affect gameplay. New Game+ works but is not extensively tested.
Linux tested with X11 on Linux Mint 22.3, Wayland on Ubuntu 26.04, and ARM64 Debian (including software
Mesa `llvmpipe` on Android).

Rough order, not firm:

1. Address graphical and audio glitches
2. Polish the Linux (x86-64 and ARM64) versions
3. Mac ARM builds
4. More New Game+ testing
5. Fully understand the save game structure
6. More save content
7. iOS version
8. Mods and enhancements

## More documentation

- [Installation, saves and uninstalling](docs/INSTALL.md)
- [Controls configuration, Classic Port preset and input internals](docs/CONTROLS.md)
- [Rendering: renderers, performance and Native effects](docs/RENDERING.md), [Native preparation](docs/NATIVE_PREPARATION.md)
- [Debug views, console, command line and developer interface](docs/debug_menu.md)
- [APK import and isolated tests](docs/APK_IMPORT.md), [APK inventory](docs/ANDROID_ASSET_SUPPORT.md)
- [Save/load reliability](docs/SAVE_LOAD_RELIABILITY.md), [save file format](docs/SAVE_FORMAT.md)
- [Audio and subtitles](docs/AUDIO_SUBTITLES.md)
- [Building from source, tests, CI and source layout](docs/DEVELOPMENT.md), [Releasing](docs/RELEASING.md)
- Design notes for individual fixes: [Quit button](docs/MAIN_MENU_QUIT.md),
  [navigation line](docs/DIRECT_LOCATOR.md), [menu movement handoff](docs/MENU_MOVEMENT_HANDOFF.md),
  [cinematic input](docs/NONINTERACTIVE_CINEMATICS.md), [death menu input](docs/DEATH_MENU_INPUT.md),
  [RIG credits](docs/RIG_CREDITS.md), [debug console tools](docs/DEBUG_CONSOLE_TOOLS.md),
  [scripted input ownership](docs/SCRIPTED_INPUT_OWNERSHIP.md), [store list lifetime](docs/STORE_LIST_LIFETIME.md),
  [scene cache lifetime](docs/SCENE_CACHE_LIFETIME.md), [zero-G camera](docs/ZERO_G_CAMERA.md) and
  [traversal](docs/ZERO_G_TRAVERSAL.md), [menu widget safety](docs/MENU_WIDGET_SAFETY.md),
  [MSAA playtest](docs/MSAA_PLAYTEST.md), [runtime hardening playtest](docs/RUNTIME_HARDENING_PLAYTEST.md)

Pull requests are welcome. Read the [development and private-data rules](docs/DEVELOPMENT.md) first. Never attach APKs, assets, saves or dumps.

## Credits

See [CREDITS.md](CREDITS.md) for contributors and acknowledgments.

## Legal

This is a fan project for people who own the game. The repository and release packages contain none of the
game's code, data or assets; they are read from the user's own APK on the user's machine. Dead Space is a
trademark of Electronic Arts Inc. The port's own source is in this repository; `external/dynarmic` is
under its own licence.
