# Texture Packs and Modding Guide

The port supports external texture replacements in both the **Legacy** and **Native** renderers, using either **PNG packs** (recommended for custom mods and upscales) or **Reanimated-compatible HD KTX1 packs**.

> **Asset sharing note:** Never distribute stock textures dumped from your APK. Share only your own newly created or transformed replacement textures.

---

## Installing and Enabling Texture Packs

1. Place each pack in its own folder under `mods/textures/<pack-name>/` beside the executable.
   - Subfolders inside a pack (for example `mods/textures/my-pack/suit/` or `chapter01/`) are scanned recursively.
   - Top-level folders starting with `_` (such as `mods/textures/_dump/`) are ignored.
   - Reanimated APK imports also stage bundled HD KTX1 files automatically into `gamedata/texture_hd/` (see [APK_IMPORT.md](APK_IMPORT.md)).
2. Enable **Options > Graphics > Texture Packs (Restart)** (or set `texture_packs = 1` in `userdata/port_settings.ini`) and restart the game.

### Load Order and Precedence

Packs in `mods/textures/` are scanned in alphabetical folder-name order (later folders override earlier ones). At runtime, replacement priority is:

1. Custom **PNG** (`<8-hex>.png`) in `mods/textures/<pack>/`
2. Custom **HD KTX1** (`<16-hex>.ktx`) in `mods/textures/<pack>/` (overrides `gamedata/texture_hd/` for the same hash)
3. Imported **HD KTX1** (`<16-hex>.ktx`) in `gamedata/texture_hd/`
4. Stock texture from the imported APK

---

## Creating a PNG Texture Pack (Recommended for Modders)

Unpacking the APK into `gamedata/assets/` does **not** produce loose PNGs — the game stores its textures as individual M3G (`JSR-184` / `IM-M3G`) files containing compressed ETC1/ATC or raw payloads. Instead, use the port's built-in runtime dumper to export decoded PNGs directly with their exact replacement IDs.

### 1. Dump the Game's Textures as PNGs

Launch the game with `--dump-textures-png` (or set `texture_dump = 1` in `userdata/port_settings.ini`):

```powershell
.\deadspace.exe --dump-textures-png
```

```sh
./deadspace --dump-textures-png
```

Play through the menus, character scenes, or chapters you want to enhance. Every texture `8x8` or larger that the game uploads is decoded and saved once as an 8-bit RGBA PNG at:

```text
mods/textures/_dump/<8-hex-id>.png
```

**Tip:** Pair `--dump-textures-png` with `--level <map>` (see [debug_menu.md](debug_menu.md) and the chapter table in the [online player guide](https://dafioram.github.io/dead-space-mobile-pc/)) to jump directly to specific chapters without replaying from the start.

*(The game also writes a quick-reference `mods/textures/README.txt` on first run.)*

### 2. Edit or Upscale the Textures

1. Create a pack folder: `mods/textures/<my-pack>/` (you may organize files into subfolders inside it).
2. Copy the dumped PNGs you want to modify into your pack folder and **keep the exact 8-character hex filename** (case-insensitive, e.g. `1a2b3c4d.png`).
3. Edit or upscale them while preserving the original UV layout:
   - **Format:** 8-bit per channel, **non-interlaced** PNG (greyscale, RGB, RGBA, or palette). Interlaced or 16-bit PNGs are skipped with a log warning.
   - **Resolution:** Any size from `1x1` up to `8192x8192` (clamped by your GPU's `GL_MAX_TEXTURE_SIZE`).
   - **Alpha channel:** Keep alpha intact — the game uses alpha for UI, decals, transparency, and emissive masks.
   - **Derived material maps:** Not supported (colour replacement only).
4. Turn on **Options > Graphics > Texture Packs (Restart)**, remove `--dump-textures-png`, and restart. Check `deadspace.log` for `texture pack: ... replaces a WxH texture` lines to confirm your replacements loaded.

> **Memory note:** Loaded PNG replacements stay cached in CPU RAM for the session (`src/texpack.cpp`). Very large (e.g. 4K) full-game PNG packs can significantly increase RAM usage compared to KTX1 packs.

---

## HD KTX1 Texture Packs (Reanimated-Compatible / Advanced)

The port also loads **KTX1** (`.ktx`) packs matched by **16-hex-digit 64-bit FNV-1a raw upload hash** (computed over little-endian `width`, `height`, `gl_format`, and packed level-0 upload bytes — see `src/ktx_texture.h`).

- **Supported container/formats:** Little-endian KTX1 (`ETC1_RGB8`, `ETC2_RGB8`, `ETC2_RGBA8`, `ATC_RGB`, `ATC_RGBA_EXPLICIT`, `ATC_RGBA_INTERP`), up to `8192x8192`, up to 14 mip levels, max 128 MiB per file.
- **Locations:** `mods/textures/<pack>/<16-hex>.ktx` or `gamedata/texture_hd/<16-hex>.ktx`.
- **Runtime behavior:** Decoded on demand to RGBA, clamped to `GL_MAX_TEXTURE_SIZE`, and freed from CPU RAM immediately after GPU upload. When no PNG pack or `--dump-textures-png` dump is active, matching compressed stock textures skip CPU decode completely.
- **Current tooling limitation:** `--dump-textures-png` only writes 8-character decoded-pixel PNG hashes, not 16-character raw upload hashes. (`--dump-textures DIR` dumps raw level-0 compressed payloads as `.bin` files for debugging.)

---

## Recommended Third-Party Tools

- **Browsing dumped PNGs:**
  - **XnView MP** or **IrfanView** — fast thumbnail browsing across hundreds of hashed PNGs in `mods/textures/_dump/` (XnView MP also previews `.ktx` files).
- **Editing, touch-ups & alpha channels:**
  - **GIMP**, **Krita**, **Paint.NET** (Windows), or **Photoshop** — export as 8-bit non-interlaced PNG.
- **Batch AI upscaling:**
  - **chaiNNer** *(recommended for game textures)* — free node-based batch upscaler that preserves filenames and subfolder layouts, processes alpha channels separately to avoid edge bleeding, and supports ESRGAN / Real-ESRGAN / compression-deblocking models.
  - **Upscayl** — simpler free GUI for quick batch PNG upscaling.
- **KTX1 inspection & encoding (advanced):**
  - **Imagination PVRTexTool** (GUI + CLI) or **Khronos KTX-Software (`toktx`)**.

---

## Stock Texture Layout & Planned Offline Tooling

After APK import, stock textures are already stored as individually named M3G (`JSR-184` / `IM-M3G`) files across four folders under `gamedata/assets/published/`:

- **`textures/` (~151 files):** named by category — monsters (`texture_slasher*.m3g`, `texture_brute*.m3g`, `texture_lurker*.m3g`, `texture_exploder*.m3g`, `texture_pregnant*.m3g`, `texture_swarm.m3g`, `texture_boss_*.m3g`), weapons (`texture_plasmacutter.m3g`, `texture_plasmasaw*.m3g`, `texture_linegun.m3g`, `texture_ripper.m3g`, `texture_corer.m3g`), suits/characters (`texture_isaac_suit_*.m3g`, `texture_isaac_rig_health_*.m3g`, `texture_carrie_*.m3g`), environments (`texture_env_<area>_*.m3g`), and FX/holograms (`texture_FX_*`, `texture_fx_*`).
- **`textures_uncompressed/` (~14 files):** door holograms, HUD pickup/O2/stasis/reload icons, dementia battery.
- **`texturepacks_ui/` (~36 files):** `ui_frontend.m3g`, `ui_ingame.m3g`, achievements, checkpoints, lens flares, splash screens.
- **`ParticleBaseTextures/` (~16 files):** smoke, bursts, mist, blood spatter, sunbeams.

**Planned modder tooling (not yet implemented):** Because these files are already cleanly categorized on disk and the port already contains the exact ATC/ETC2 decoders and both hashers (`src/tex_decode.h`, `src/texpack.cpp`, `src/ktx_texture.h`), a future offline CLI mode could:
- **List** all textures by category (`monsters`, `weapons`, `player`, `env`, `fx`, `ui`, `particles`) with source `.m3g` name, dimensions/format, **8-hex PNG ID**, and **16-hex HD KTX1 ID** without launching the game.
- **Extract** selected categories or filename filters directly to decoded PNGs in ready-to-use `mods/textures/` subfolders alongside a human-name-to-hash manifest (also checking whether any textures are embedded in `models/*.m3g` or `fonts/`).
