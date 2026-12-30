# Dead Space Mobile: PC Port

![Isaac firing at a necromorph in the PC port](docs/images/fight.jpg)

[![Latest release](https://img.shields.io/github/v/release/UndeadObvlivion/dead-space-mobile-pc?label=latest%20release)](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/UndeadObvlivion/dead-space-mobile-pc/total)](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases)

An unofficial, fan-made port of the 2011 Android game *Dead Space* (EA / IronMonkey) that runs natively on
Windows. No Android emulator needed.

- **Mouse and keyboard, or a controller**, all rebindable, with menus that work on both
- **A new renderer** with real-time lights, shadows, ambient occlusion and bloom, or the original look
- **Any resolution**, anti-aliasing, and frame rates above the original's cap
- **Texture packs**, skippable cutscenes, a Quit button and a much bigger Options menu
- **Updates itself** when a new version comes out, and keeps your saves

**[Download the latest version](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest)** ·
[Installing](#installing) · [Controls](#controls) · [Graphics options](#graphics-options) ·
[Known problems](#known-problems) · [For developers](#for-developers)

> [!IMPORTANT]
> **No game data is included.** You need your own copy of the Android game as an APK file.

**Like the port?** You can [send a tip on Ko-fi](https://ko-fi.com/dillweedle). Tips are optional, and the port is free.

## Old and new renderer

| Legacy (the original look) | Native |
|---|---|
| ![A storage room in the legacy renderer](docs/images/legacy.jpg) | ![The same room in the native renderer](docs/images/native.jpg) |

The game starts with the **Legacy** renderer. For the new one, set **Options > Graphics > Renderer** to
**Native**, or press F8 while playing to compare the two. The picture on the right uses high settings.

## Installing

1. Download `DeadSpaceMobilePCPort-Setup.exe` from the
   [latest release](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest) and run it.
2. Choose a folder and pick **your Dead Space APK** when asked. The installer copies the game's data out of it.
3. Start the game from the Start menu or the desktop shortcut.

**You need:** Windows 10 or 11 (64-bit), a graphics card and driver with OpenGL 3.0 or newer, and about
400 MB of disk space. You don't need administrator rights.

**Windows or your antivirus may warn you.** The installer isn't code-signed, and some antivirus programs flag
it. The full source is here if you would rather [build it yourself](docs/DEVELOPMENT.md#building).

**Which APK?** The "fan-fixed" one is the one the port is tested with. The original, unmodified APK is
supported too, but data from the Play Store version can crash at the start
([#2](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues/2)).

<details>
<summary><b>Without the installer</b></summary>

Download `DeadSpaceMobilePCPort.zip` from the [latest release](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest)
and unpack it. `deadspace.exe` is a single program with nothing else to install. Put your APK next to it (it is
imported at the first start), or run:

```
deadspace --apk <path to Dead Space APK>
```

</details>

### Updating

From version 1.1.0 on, the game checks for a new release when it starts and asks if you want it. Choose
**Update now** and it downloads the update, backs up your saves, installs it and starts again. Your saves,
settings and texture packs are kept. You can turn the check off in **Options > Graphics > Check for Updates**.

**From 1.0.0**, or if your antivirus blocks an update: run the new installer, choose the folder the game is in
and leave the APK field empty.

### Your files

Everything is inside the install folder:

| File or folder | What it is |
|---|---|
| `userdata/` | your saves, and the port's settings in `port_settings.ini` |
| `userdata_backup/` | copies of your saves from before each update |
| `mods/textures/` | texture packs |
| `gamedata/` | the game files from your APK |
| `deadspace.log` | what happened in the last run; attach it when you report a bug |

To uninstall, use **Settings > Apps > Installed apps**, or `uninstall.exe` in the install folder. It asks before
deleting your saves and leaves your texture packs alone.

## Controls

These are the defaults. Change them in **Options > Controls** and **Options > Controller**.

| Action | Keyboard and mouse | Controller (Xbox names) |
|---|---|---|
| Move | W A S D | Left stick |
| Look / aim | Mouse | Right stick |
| Run | Hold Left Shift | Hold LB, or click L3 |
| Raise weapon | Hold right mouse | Hold LT |
| Fire (while aiming) | Left mouse | RT |
| Alt fire | X or middle mouse | RB (while aiming) |
| Melee | V, Mouse 4, or left mouse when not aiming | RT when not aiming |
| Stomp | C | RB when not aiming |
| Interact / kinesis | E | A |
| Reload | R | X |
| Stasis | F | Y |
| Quick turn | Q | B |
| Zero-G jump | Space | B while aiming |
| Choose a weapon | 1-4 or mouse wheel | D-pad |
| RIG | Tab | Back |
| Navigation line | B | R3 |
| Pause / back | Esc | Start (B in menus) |

**Good to know**

- **Kinesis:** put the crosshair on an object and press Interact. Fire launches it.
- **When something grabs you,** press Melee, Interact or Fire as the prompt asks.
- **In menus,** use the mouse, or W A S D / arrow keys and Enter, or the D-pad and A.
- **Skip most cutscenes** with Space, Enter or a click.
- **Hold Left Alt** to free the mouse cursor while playing.
- **On a DualSense or DualShock 4,** the light bar shows Isaac's health.
- The on-screen hints name keys or controller buttons, depending on what you last used (English only).

**Other keys**

| Key | What it does |
|---|---|
| F11 or Alt+Enter | fullscreen on / off |
| F12 | screenshot, saved in `shots/` |
| F8 | switch between the Legacy and Native renderer |
| <kbd>~</kbd> (the key under Esc) | opens the [console](#console) |

## Graphics options

<img src="docs/images/options.jpg" alt="The Graphics page of the Options menu" width="560">

Options has six pages. General, Game and Camera are the game's own. Graphics, Controls and Controller belong to
the port, and scroll with the mouse wheel. Turn the page with the arrows at the top.

| Option | Choices | Needs Native |
|---|---|:---:|
| Anti-Aliasing | Off, 2x, **4x**, 8x | |
| Renderer | **Legacy**, Native | |
| Texture Filtering | Off to **16x** | yes |
| Bloom, Sharpening, Ambient Occlusion | Off, **Low**, Medium, High | yes |
| Dynamic Lights, Specular Highlights, Shadows | Off, Low, **Medium**, High | yes |
| Light Shadows | No, **Yes** | yes |
| Light Contrast | Off, Low, **Medium**, High | yes |
| Texture Packs (after a restart) | No, **Yes** | |
| Vignette | No, **Yes** | yes |
| V-Sync | No, **Yes** | |
| Frame Rate Limit | **60**, 120, 144, 240, Unlimited | |
| Show FPS | **No**, Yes | |
| Check for Updates | No, **Yes** | |

Defaults are in bold. **If an option does nothing, check that Renderer is set to Native.** The game was made for
lower frame rates, and going above 60 has had little testing.

What each effect does, and how, is in [docs/RENDERING.md](docs/RENDERING.md).

The Controls page also has Mouse Sensitivity (10-300%), Mouse Smoothing and Free Look, which lets you swing the
camera around Isaac while standing still. The Controller page has its own Stick Sensitivity.

## Texture packs

Put a pack in a folder of its own inside `mods/textures/` and restart the game.

**Making one:** run `deadspace --dump-textures-png` and play for a bit. Every texture the game loads is saved to
`mods/textures/_dump/`. Edit the ones you want and put them in your pack's folder under the same file names.
They can be any size. The `README.txt` in `mods/textures/` has the details.

## Console

Press <kbd>~</kbd> (the key under Esc) to open it, and type `/` to see the commands. Tab completes them.

| Command | What it does |
|---|---|
| `/god` | no damage |
| `/bandana` | infinite ammo |
| `/give_all` | every weapon |
| `/spawn_slasher_4` | put enemies in front of you: `slasher`, `lurker`, `brute`, `exploder`, `pregnant`, `swarm` or `boss`, up to 20 |
| `/level_03_water_01` | go to a level; type `/level_` to see them all |
| `/kill` | kill Isaac |
| `/help`, `/clear` | list the commands, clear the console |

> [!WARNING]
> `/level_` also moves your current save to that level.

## Known problems

- Data from the original Play Store version can crash at the start
  ([#2](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues/2)).
- Some enemies can show stretched models, subtitles can run late, and voice lines can cut each other off
  ([#11](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues/11)).
- Some antivirus programs flag the installer
  ([#17](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues/17)).
- Linux can be built from source, but I have no Linux machine to test it on.

**Found something else?** [Open an issue](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues). Say
which version you have, where in the game it happens and what you did just before, and attach `deadspace.log`.

## For developers

The game's own 32-bit ARM code (`libDeadSpace.so`) runs on the [dynarmic](https://github.com/azahar-emu/dynarmic)
JIT. Everything it expects from Android (libc, threads, OpenGL ES 1.1, Java, audio, assets) is rebuilt on the PC
side with SDL2 and desktop OpenGL.

- **[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md):** building on Windows and Linux, source layout, command line,
  debug views and test tools
- **[docs/RENDERING.md](docs/RENDERING.md):** the native renderer, lighting and shadow maps

## Thanks

- **jfgomez21**, for detailed bug reports and pull requests
- **dafioram**, whose [fork](https://github.com/dafioram/dead-space-mobile-pc) helped track down several bugs
- Everyone who reported a problem or sent a save

## License

Copyright (C) 2026 UndeadObvlivion. The port's own code is free software under the
[GNU General Public License, version 3](LICENSE): you may use, change and share it, and if you share a changed
version, its code has to be open under the same license. It comes without any warranty.

The license does not cover the game: its code, art, sound and name belong to Electronic Arts, and so does the game
art in the screenshots. The libraries the port uses, such as `external/dynarmic`, are under their own licenses.

## Legal

This is a fan project for people who own the game. It is not affiliated with or endorsed by Electronic Arts.
Dead Space is a trademark of Electronic Arts Inc.

The repository and the installer contain none of the game's code or data; those are read from your own APK on
your own PC. The screenshots on this page show the game running in the port.
