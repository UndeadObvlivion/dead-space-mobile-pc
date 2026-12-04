# Installation, saves and requirements

Detailed install notes. The short version is in the [README](../README.md). Building from source is in [DEVELOPMENT.md](DEVELOPMENT.md#building-from-source).

## Installing (Windows)

Download and extract the Windows portable ZIP (`deadspace-TAG-windows-x86_64-portable.zip`) from the
[Releases](../../../releases) page into a new writable folder, keeping its documentation and dependency
notices. `deadspace.exe` is statically linked and needs no separate SDL2 or MinGW runtime DLLs. Allow
about 400 MB for the imported stock game (or ~750 MB with a Reanimated HD texture pack), plus extra free
space for staged extraction.

Place your Dead Space APK next to `deadspace.exe` (it is imported automatically on first start), or run
in PowerShell:

```powershell
.\deadspace.exe --apk "D:\Games\game.apk"  # first run: imports into gamedata/
.\deadspace.exe                            # afterwards
```

Windows may warn that `deadspace.exe` is from an unknown publisher: it is not code-signed.

- **Updating**: back up the complete `userdata` folder first, with the game closed, then replace
  `deadspace.exe` (and updated docs/notices) in your folder. Your `gamedata/`, `userdata/`, and
  `mods/textures/` are preserved.
- **Which APK**: original-layout ARM32 APKs (A–D) and Reanimated nested ARM32 APKs (including optional
  HD KTX1 texture packs staged into `gamedata/texture_hd/` and toggled via Options > Graphics > Texture
  Packs) are supported. ARM64-only APKs without a supported ARM32 game core are refused before extraction.
  See [APK import and isolated tests](APK_IMPORT.md) and the [exact-copy inventory](ANDROID_ASSET_SUPPORT.md).
- **Where things are** (all inside the extracted folder): `userdata/` saves and `port_settings.ini`,
  `gamedata/` the imported game files (and `gamedata/texture_hd/` when imported from a Reanimated APK),
  `mods/textures/` custom PNG/KTX texture packs (see [Texture packs and modding guide](TEXTURE_PACKS.md)),
  `deadspace.log` the last run's log.
- **Testing multiple APKs**: to keep game data and saves separate, use `--import-only`, `--game-dir` and
  `--data` as described in [APK import and isolated tests](APK_IMPORT.md). Those test folders contain game
  assets: never distribute them.

### Legacy Windows installer (older releases)

Older releases also included `DeadSpaceMobilePCPort-TAG-Setup.exe`. If you installed an earlier release
with that installer, you can either uninstall via Settings > Apps > Installed apps > *Dead Space Mobile PC
Port* (choosing to keep your saves) or copy your `userdata/` folder into a fresh portable extraction.

### Requirements

Windows 10 or 11, 64-bit; a graphics card and driver with OpenGL 3.0 or newer for the Native renderer
(Legacy is available in Options > Graphics). Use a driver providing desktop OpenGL compatibility support;
some Native enhancements require additional capabilities. Allow about 400 MB for the imported stock game
(or ~750 MB with an HD pack), plus space for your APK, staged imports, saves and any texture packs. A
controller is optional: any pad SDL recognises works, with the Dead Space remake's layout by default.

## Installing (Linux)

Linux **x86-64** and **ARM64 (`aarch64`)** portable builds are available on the
[Releases](../../../releases) page; you do not need Wine or the Windows executable. Both Linux archives
are built on Debian 12 (`glibc 2.36+`); the ARM64 build supports 4 KiB, 16 KiB and 64 KiB host page sizes.

1. Download `deadspace-TAG-linux-x86_64-portable.zip` (x86-64) or `deadspace-TAG-linux-aarch64-portable.zip`
   (ARM64) and extract it into a writable folder.
2. Install the host SDL2, desktop OpenGL, zlib and C++ runtime libraries. For example, on
   Debian/Ubuntu:

   ```sh
   sudo apt install libsdl2-2.0-0 libgl1 zlib1g libstdc++6
   ```

3. Open a terminal in the extracted folder and run:

   ```sh
   chmod +x deadspace
   ./deadspace --apk "$HOME/Games/game.apk"  # first run: supply your own APK
   ./deadspace                               # subsequent runs
   ```

The Linux ZIP is not an AppImage or a fully static binary; it needs compatible host libraries
and a working desktop OpenGL driver. If your distribution's runtime is older than Debian 12 (`glibc 2.36`),
see [Building from source](DEVELOPMENT.md#building-from-source) to build against your system's libraries.
Controls and game-data/profile options are the same as on Windows. By default, `gamedata/`,
`userdata/` and mods live beside the extracted executable.

## Saves and backups

By default, saves and port settings live in `userdata/` beside the executable. `--data DIR` selects
another **whole userdata root**, including `port_settings.ini`; it does not select game assets. A fresh
portable folder does not migrate an existing profile.

- Close the game before backing up or copying the **entire** userdata folder. Keep a separate copy
  before updating, changing APKs or trying developer commands; do not mix individual checkpoint,
  level or `.bak` files from different snapshots.
- Normal saving uses checked per-file atomic replacement and previous-file `.bak` backups. Backups are
  not a coordinated whole-profile backup and are not restored automatically.
- `--no-save` plays on a temporary copy and discards progress on exit. **Omit it when you want to keep
  progress.** See [Debug controls and save protection](debug_menu.md).
- Do not run multiple builds against the same profile, including older builds that do not respect
  the profile lock.

Guarantees, log lines (`[save-io]` / `[save-load]`) and recovery cautions are in
[save/load reliability](SAVE_LOAD_RELIABILITY.md).
