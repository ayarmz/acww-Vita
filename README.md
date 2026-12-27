# Animal Crossing: Wild World — PS Vita Port (v0.9)

A native **PlayStation Vita** port of *Animal Crossing: Wild World* (Nintendo DS), built on top of [`7ucina/acww-decomp`](https://github.com/7ucina/acww-decomp).

This is **not an emulator**. The decompiled game code is compiled natively for the PS Vita's ARM Cortex-A9 CPU and renders 3D scenes directly on the Vita GPU via `vitaGL`.

> **Note:** This port is largely **vibecoded** (built with heavy AI assistance). It is playable and actively improving, though rough edges or quirks may remain — bug reports and contributions via [GitHub Issues](https://github.com/ayarmz/acww-Vita/issues) are very welcome.

> **Disclaimer:** No ROM, firmware, or extracted game files are included in this repository or in the VPK release. You must provide your own legally dumped copy of *Animal Crossing: Wild World*. *Animal Crossing* and *Nintendo DS* are trademarks of Nintendo.

## Features

- **Native ARMv7-A / NEON execution** with 16:9 widescreen 3D rendering (`960×544`) via **vitaGL** (optional 2× / 4× MSAA).
- **60 FPS interpolation** over the original 20 FPS game logic.
- **Sharp-bilinear 2D compositing** with dynamic single-screen, PiP, and side-by-side layout modes, plus anchored title/HUD elements.
- **Multi-language support** (English, French, German, Italian, Spanish) via a PAL (`ADMP`) ROM or dual-ROM mode (US `ADME` + `lang.nds`).
- **Auto-detected first-run language** for both the in-game firmware language and the Vita options menu (from your PS Vita system language).
- **New Leaf–style Vita controls** (default) and **Classic DS** mapping, right-stick camera control, and front touchscreen support.
- **Dedicated Vita Options Menu** (`SELECT` or `L + R + START`) with Standard, QoL, Look Changer, and Time & Date tabs.
- **Optional Quality-of-Life features** (toggleable in the Vita Options Menu; inspired by `acww-plus` / `acww-port`): tool tree-shaking, Nookington's solo unlock, Blathers bulk donations, museum donation badge/hints, slingshot sky view, monkey villagers, Bell bag stacking, transparent pattern ground alpha, bedroom telephone face/tan changer, Design Editor zoom/controls, optional Skip Mr. Resetti, and **3D Outdoor Furniture *(experimental, off by default)***.
- **Safe asynchronous saving** with automatic rolling backups (`bak1`–`bak3`).
- **Clean release defaults**: debug/perf logging (`boot.log` / `perf.log`) is disabled by default to avoid SD card wear.

## Requirements

- A hacked **PlayStation Vita** or **PS TV** (HENkaku / Enso).
- **[CapUnlocker](https://github.com/GrapheneCt/CapUnlocker)** kernel plugin (**required** — unlocks the 4th CPU core / system capabilities needed by this port).
- Your own legally dumped copy of *Animal Crossing: Wild World* (USA Rev 1 `ADME` or EUR/PAL `ADMP`).

## Installation & ROM Setup

1. Download and install **`acww_vita.vpk`** from [Releases](https://github.com/ayarmz/acww-Vita/releases) on your PS Vita using **VitaShell**.
2. Copy your legally dumped *Animal Crossing: Wild World* ROM to:
   ```text
   ux0:data/acww/acww.nds
   ```
   Supported versions:
   - **USA (Rev 1)** — Game Code `ADME`
   - **EUR / PAL** — Game Code `ADMP` (includes EN / FR / DE / IT / ES)
   *(A silent fallback to `ux0:data/acww/rom.nds` is kept if `acww.nds` is not present.)*
3. *(Optional Dual-ROM Language Mode)* If you run a **USA (`ADME`)** ROM as `acww.nds`, you can additionally place a **PAL (`ADMP`)** ROM at:
   ```text
   ux0:data/acww/lang.nds
   ```
   to unlock multi-language text/assets while keeping the US base ROM.
4. Launch the bubble from LiveArea. If no valid ROM is found, a dialog prompts you for `ux0:data/acww/acww.nds`.

Configuration is stored in `ux0:data/acww/config.ini`.

## Save Files & Migration

| File | Purpose |
| --- | --- |
| `ux0:data/acww/acww.sav` | Main game save file (derived automatically from `acww.nds`) |
| `ux0:data/acww/acww.sav.oftr` | Sidecar state file for outdoor furniture switches / gyroid beats |
| `ux0:data/acww/backups/acww.sav.bak1`..`bak3` | Automatic rolling backups |

**Migrating from older `rom.nds` builds:**  
Simply rename `rom.sav` to `acww.sav` and `rom.sav.oftr` to `acww.sav.oftr` inside `ux0:data/acww/`. Both formats are 100% compatible.

## Controls

| Action | New Leaf (Default) | Classic DS |
| --- | --- | --- |
| Move | Left Stick | D-Pad / Left Stick |
| Camera / Sky Peek | Right Stick / D-Pad Up | Right Stick |
| Interact / Confirm (`A`) | Cross (`×`) | Circle (`○`) |
| Run / Cancel (`B`) | Circle (`○`) / `L` (in gameplay) | Cross (`×`) |
| Pockets (`Y`) | Triangle (`△`) | Square (`□`) |
| Pickup / Action | Square (`□`) (gameplay) | Triangle (`△` = `X`) |
| Map / `R` | `R` Trigger | `R` Trigger |
| Tool Cycle / Unequip | D-Pad Left / Right / Down | — |
| Pause / Save (`Start`) | `START` | `START` |
| Touch Screen | Front Touchscreen | Front Touchscreen |
| **Vita Options Menu** | **`SELECT`** or **`L + R + START`** | **`SELECT`** or **`L + R + START`** |

*At the bedroom telephone (when Look Changer is enabled), press Square (`□`) during the call to preview and change face/tan live.*

## Vita Options Menu

Press **`SELECT`** (or `L + R + START`) to switch tabs with **`L` / `R`**:

- **Standard:** Display layout (Single 600×450 / Full 724×544 / PiP / Side-by-Side), control scheme, sky pivot lift, invert camera Y, 60 FPS interpolation, MSAA (Off / 2× / 4×, restart required), FPS overlay, menu language (DE / EN), DS firmware language (ENG / FRN / GER / ITA / SPN, restart required).
- **QoL:** Toggle Design Editor zoom/controls, Outdoor Furniture (3D, experimental), Slingshot sky view, Museum donation badge, Tool tree-shaking, Nookington's solo unlock, Museum bulk donations, Skip Mr. Resetti, Bell bag stacking, Monkey villagers, Transparent patterns.
- **Look:** Live face and tan changer.
- **Time & Date:** Persistent RTC offset (editable on the title screen; restarts to apply).

## Known Issues & Bug Reports

- Minor texture bug in front of the **Town Hall window**.
- **3D Outdoor Furniture** is **experimental** (disabled by default) and may have visual or placement quirks.
- **Reporting bugs:** Please open an issue on [GitHub Issues](https://github.com/ayarmz/acww-Vita/issues) and **include the language you are playing in** (along with your ROM region: `ADME`, `ADMP`, or Dual-ROM), as some bugs may be language-specific.

## Planned Features

- Multiplayer support
- Additional Quality-of-Life (QoL) features and refinements

## Building with Docker

Requires the VitaSDK + `vitaGL` Docker build image (`vita-dev-img:latest`).

Configure (release defaults — perf & boot logging `OFF`):
```bash
docker run --rm -v "c:/ww port:/work" vita-dev-img:latest \
  cmake -S /work/acww-decomp -B /work/vita-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DACWW_VITAGL_RENDER=ON
```

Build the VPK:
```bash
docker run --rm -v "c:/ww port:/work" vita-dev-img:latest \
  cmake --build /work/vita-build --target acww_vita.vpk-vpk -j12
```

Optional CMake flags for development:
- `-DACWW_VITA_PERF_LOG=ON` — enables RAM-ring performance logging to `ux0:data/acww/perf.log`.
- `-DACWW_VITA_BOOT_LOG=ON` — enables verbose boot logging to `ux0:data/acww/boot.log` (fatal crashes still write a single line when `OFF`).
- `-DACWW_PROF=ON` — enables sampling profiler instrumentation.

The output package is written to `/work/vita-build/acww_vita.vpk`.

## Credits

- **PS Vita Port:** [ayarmz](https://github.com/ayarmz/acww-Vita)
- **[7ucina/acww-decomp](https://github.com/7ucina/acww-decomp)** (MIT) — Decompilation & native host runtime
- **[toomium/acww-port](https://github.com/toomium/acww-3ds)** (GPL-3.0) — Outdoor furniture, multi-language architecture & QoL port references
- **[migueliranzo/acww-plus](https://github.com/migueliranzo/acww-plus)** (MIT) — QoL feature design & research
- **[vitaGL](https://github.com/Rinnegatamante/vitaGL)** (LGPL-3.0) — Hardware OpenGL/GXM renderer
- **[VitaSDK](https://vitasdk.org/)**, **vitashark**, **SceShaccCgExt**, **taiHEN**, **math-neon**
- **Howard Hinnant** — Civil calendar conversion algorithms (`plat_vita.c`)

## License

This port's original code, build files, and documentation are licensed under the **GNU General Public License v3.0** — see [`LICENSE`](LICENSE) and [`NOTICE.md`](NOTICE.md) for full details and upstream MIT notices.
