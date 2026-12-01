# macOS Apple Silicon Playtest Guide (Experimental)

> **Experimental, Legacy-only playtest build.**
> This build is published for Apple Silicon community testing before full macOS support is finalized.
> The maintainer does not have a Mac to test builds locally — feedback and `deadspace.log` reports are
> very welcome.

## Requirements

- **Apple Silicon Mac** (M1 / M2 / M3 / M4, native `arm64`) running **macOS 15 (Sequoia) or newer**.
- **Intel (x86-64) Macs are not supported**, and running under Rosetta 2 is not supported.
- **Your own Android Dead Space (2011 mobile) APK** (original, legacy, or Reanimated ARM32 APK). No game data is included.
- **Homebrew is not required** to run the packaged build — SDL2 is bundled inside `lib/` next to `deadspace`.

## First-run setup (Gatekeeper & APK import)

Because this playtest build is ad-hoc signed rather than Apple Developer notarized, macOS Gatekeeper will
block it until you clear the download quarantine attribute.

1. Unzip the portable archive into a writable folder (for example `~/Games/deadspace`).
2. Open **Terminal** in that folder and clear Gatekeeper quarantine + ensure execute permission:
   ```sh
   xattr -dr com.apple.quarantine .
   chmod +x deadspace
   ```
3. Import your own APK on first run (either drop the `.apk` file in the same folder as `deadspace`, or pass it explicitly):
   ```sh
   ./deadspace --apk /path/to/DeadSpace.apk
   ```
4. On later launches, start directly from that folder:
   ```sh
   ./deadspace
   ```
   Optional flags: `./deadspace --fullscreen`, `./deadspace --width 1280 --height 720`, `./deadspace --msaa 0`, `./deadspace --no-save`. Run `./deadspace --help` for the full list.

## Built-in playtest guardrails & limitations

- **Legacy renderer only:** macOS caps OpenGL Compatibility contexts at OpenGL 2.1, so the **Native** renderer
  (bloom, ambient occlusion, dynamic lights, shadows) is intentionally locked off in this build (`F8`,
  **Options > Graphics**, and `renderer = native` in `port_settings.ini` stay in **Legacy** mode).
  Full resolution, MSAA, HD texture packs, Modern controls, and audio remain available.
  A future release will add an OpenGL Core Profile backend to unlock the Native renderer on macOS.
- **Verbose logging is ON by default:** `deadspace.log` (written beside `deadspace`) automatically includes
  verbose startup, macOS version/page-size, Retina drawable size, OpenGL limits, input, audio, and save/load
  diagnostics so testers do not need to pass `--verbose`.
- **Saves and settings** live in `userdata/` beside `deadspace`. Use `--no-save` if you want a disposable
  test session that leaves `userdata/` untouched.

## What to test

If you are helping playtest this build, the most valuable checks are:

1. **Launch & APK import:** Does `./deadspace` start cleanly on a Mac without Homebrew? Does APK import complete without error?
2. **Display & Retina scaling:** Does the window size, mouse click position in menus, `--fullscreen`, and `Cmd+Tab` focus switching behave properly on a Retina display?
3. **Mouse & keyboard:** Does mouse look capture smoothly in gameplay, release cleanly in menus / on `Esc` / while holding `Left Alt`, and match the [online player guide](https://dafioram.github.io/dead-space-mobile-pc/#controls)?
4. **Controllers:** Do Xbox / DualSense / DualShock 4 controllers work over USB and Bluetooth (including PlayStation labels and light bar)?
5. **Audio:** Do music, sound effects, and dialogue play cleanly without crackling or dropouts?
6. **Saves & reloads:** Do automatic checkpoints, manual save stations, quitting, and reloading work across restarts?
7. **Performance & MSAA:** Does 60 FPS hold at default resolution? Does changing MSAA in **Options > Graphics** work cleanly?

## Reporting results

Open a [GitHub issue](https://github.com/dafioram/dead-space-mobile-pc/issues) with:

- Your **macOS version** and **Apple Silicon chip** (e.g., macOS 15.2, M2)
- What worked and what broke (menu, gameplay, input, audio, crash, etc.)
- Your `deadspace.log` file (and the macOS Crash Report from Console.app if it crashed)

> **Privacy & asset rules:** Review `deadspace.log` before uploading — it may contain local directory paths.
> **Never** attach APKs, extracted game assets (`gamedata/`), or save files (`userdata/`) to public issues.
