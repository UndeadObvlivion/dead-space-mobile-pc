# Dead Space Mobile: PC Port

![Vandal firing at a necromorph in the PC port](docs/images/fight.jpg)

[![Latest release](https://img.shields.io/github/v/release/UndeadObvlivion/dead-space-mobile-pc?label=latest%20release)](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/UndeadObvlivion/dead-space-mobile-pc/total)](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases)

An unofficial, fan-made port of the 2011 Android game *Dead Space* (EA / IronMonkey) that runs natively on
Windows. No Android emulator needed.

- **Mouse and keyboard, or a controller**, all rebindable, with menus that work on both
- **A new renderer** with real-time lights, shadows, ambient occlusion and bloom, or the original look
- **Any resolution**, anti-aliasing, and frame rates above the original's cap
- **Texture packs**, skippable cutscenes, Chapter Select and a much bigger Options menu
- **Updates itself** when a new version comes out, and keeps your saves

**[Download the latest version](https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/latest)** ·
[What the port adds](#what-the-port-adds) · [Installing](#installing) · [Controls](#controls) ·
[Graphics options](#graphics-options) · [Known problems](#known-problems) · [For developers](#for-developers)

> [!IMPORTANT]
> **No game data is included.** You need your own copy of the Android game as an APK file.

**Like the port?** You can [send a tip on Ko-fi](https://ko-fi.com/dillweedle). Tips are optional, and the port is free.

## Old and new renderer

| Legacy (the original look) | Native |
|---|---|
| ![A storage room in the legacy renderer](docs/images/legacy.jpg) | ![The same room in the native renderer](docs/images/native.jpg) |

The game starts with the **Legacy** renderer. For the new one, set **Options > Graphics > Renderer** to
**Native**, or press F8 while playing to compare the two. The picture on the right uses high settings.

## What the port adds

The full history, version by version, is in the [changelog](CHANGELOG.md), which you can also read from the main menu.

**Playing**

- **Chapter Select** (on the Select Profile screen) replays any chapter you have reached, with the gear of that save
  slot. Your story save stays as it is.
- **Hard and Nightmare** can be chosen from the start. Nightmare is a mode the original game had hidden: like Hard,
  but health never refills by itself.
- **New Game+** asks for the difficulty.
- **Skippable cutscenes**, and loading screens that continue with any key.
- **Better kinesis:** it holds objects steadily, puts them down gently or launches them, and can have a key of its own.
- **A smoother Ripper**, whose blade moves and turns without jerks.
- **Vandal's double** in the hallucinations copies you like a mirror. In the original it moves opposite to you in every
  direction. This is our own change; the scenes still trigger and end as before in the two levels checked.
- **A [console](#console)** with cheats: god mode, infinite ammo, all weapons, enemies, levels, credits and more.

**Keyboard, mouse and controllers**

- **Real mouse look**, with sensitivity, optional smoothing, and Free Look to swing the camera around Vandal.
- **Every action can be rebound**, on the keyboard and on the controller.
- **Xbox, PlayStation, Switch and Steam controllers.** You can switch between controller and keyboard at any time.
- **Hints that match what you're using**, with pictures of your controller's buttons and tutorials rewritten for PC.
- **Every menu works with mouse, keyboard and controller:** also the store, the bench and the power node locks.
- **Enemy grabs** are fought off with a key or button instead of swipes, with a prompt that says which.
- **The light bar** of a DualSense or DualShock 4 shows Vandal's health.

**Picture**

- **The Native renderer:** dynamic lights with real shadows, contact shadows, ambient occlusion, bloom, sharpening,
  specular highlights, light contrast and a vignette, each with its own setting.
- **Any resolution**, ultrawide included, with up to 8x anti-aliasing and 16x texture filtering.
- **Frame rates** from 30 FPS to unlimited, V-Sync and an FPS counter.
- **Borderless fullscreen or a window**, and screenshots with F12.
- **[Texture packs](#texture-packs)**, with a tool to make your own, and the HD textures of the "Reanimated" version.

**Menus and extras**

- **Three new pages in Options** (Graphics, Controls and Controller), and a volume slider for the voices.
- **A Help page for PC**, a Changelog and a Quit button on the main menu, all in the game's own style.
- **Automatic updates**, with a backup of your saves first.
- **Safer saves:** a crash or a power cut while saving can't destroy one.
- **An installer** that imports your APK, or a zip if you'd rather not install anything.
- **The game's icon** on the window, the taskbar and the shortcuts, made from your own game files.

**Fixed bugs of the original game and the fan-fixed APK**

- Stretched limbs on enemies, items falling through the floor, and only four items of a pile being collectable
- Rooms vanishing at the edges of wide screens, and the store's floor flashing red
- Movement, lifts, grabs and zero-G jumps that went wrong at high frame rates
- Weapon sounds going silent, dialogue cut short in chapters 1, 8 and 11, and a false "Health low" when loading
- The camera and walking off ledges in zero-G
- Several crashes and hangs, such as one when a Pregnant or an Exploder stopped at the wrong distance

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
supported too, but data from the Play Store version hasn't been tested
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

From version 1.1.0 on, the game checks for a new release when it starts and asks if you want it. Say
yes and it downloads the update, backs up your saves, installs it and starts again. Your saves,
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
| `gamedata/` | the game files from your APK, and the icon made from them |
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
| Interact | E | A |
| Kinesis | E (can have a key of its own) | A |
| Reload | R | X |
| Stasis | F | Y |
| Quick turn | Q | B |
| Zero-G jump | Space | B while aiming |
| Choose a weapon | 1-4 or mouse wheel | D-pad |
| RIG | Tab | Back |
| Navigation line | B | R3 |
| Pause / back | Esc | Start (B in menus) |

**Good to know**

- **Kinesis:** put the crosshair on an object and press Interact. Fire launches it; Interact again puts it down.
- **When something grabs you,** press Melee, Interact or Fire as the prompt asks.
- **In menus,** use the mouse, or W A S D / arrow keys and Enter, or the D-pad and A.
- **Skip most cutscenes** with Space, Enter or a click.
- **Hold Left Alt** to free the mouse cursor while playing.
- **On a DualSense or DualShock 4,** the light bar shows Vandal's health.
- The on-screen hints show keys or controller buttons, depending on what you last used (English only). The pictures
  follow your controller: Xbox, PlayStation, Switch or Steam.
- **Steam Controller:** the 2015 one works without Steam. If Steam is running, it can send its own key presses as
  well; add the game to Steam or close Steam if buttons do two things. The 2026 one needs Steam Input.

**Other keys**

| Key | What it does |
|---|---|
| F11 or Alt+Enter | switch between borderless fullscreen (the default) and a window |
| F12 | screenshot, saved in `shots/` |
| F8 | switch between the Legacy and Native renderer |
| <kbd>~</kbd> (the key under Esc) | opens the [console](#console) |

## Graphics options

<img src="docs/images/options.jpg" alt="The Graphics page of the Options menu" width="560">

Options has six pages. General (where the port adds the volume of the voices), Game and Camera are the game's own.
Graphics, Controls and Controller belong to the port, and scroll with the mouse wheel. Turn the page with the arrows
at the top, Page Up / Page Down or LB / RB. Esc or Back undoes your changes.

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
| Frame Rate Limit | 30, **60**, 72, 90, 120, 144, 240, Unlimited | |
| Show FPS | **No**, Yes | |
| Check for Updates | No, **Yes** | |

Defaults are in bold. Options that need Native are greyed out while Legacy is on.

What each effect does, and how, is in [docs/RENDERING.md](docs/RENDERING.md).

The Controls page also has Mouse Sensitivity (10-300%), Mouse Smoothing and Free Look, which lets you swing the
camera around Vandal while standing still. The Controller page has its own Stick Sensitivity.

## Texture packs

Put a pack in a folder of its own inside `mods/textures/` and restart the game.

**HD textures of the "Reanimated" Android version:** import its APK, or put its `.ktx` files in a pack folder. They only
match game data with the original textures, not the "fan-fixed" APK's. This is new and has not been tested with the
real pack yet.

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
| `/credits_5000`, `/nodes_3` | give credits or power nodes (a minus takes them away) |
| `/restore` | full health, stasis and air |
| `/kill` | kill Vandal |
| `/help`, `/clear` | list the commands, clear the console |

> [!WARNING]
> `/level_` also moves your current save to that level.

## Known problems

- Data from the original Play Store version hasn't been tested. If files are missing, the game says which
  ([#2](https://github.com/UndeadObvlivion/dead-space-mobile-pc/issues/2)).
- Subtitles can run late, and a lift used from outside it can leave you stuck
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
- **[Kenney](https://kenney.nl/assets/input-prompts)**, for the controller button pictures (CC0)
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
