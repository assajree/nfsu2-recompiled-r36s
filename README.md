# Need for Speed: Underground 2 — R36S / R36H ARM64 Fork

[![Platform](https://img.shields.io/badge/Platform-R36S%20%7C%20R36H%20%7C%20playOS%20%7C%20ArkOS-blue.svg)](docs/R36S_PORT.md)
[![Architecture](https://img.shields.io/badge/Arch-Linux%20aarch64%20(RK3326)-orange.svg)](docs/R36S_PORT.md)
[![Graphics](https://img.shields.io/badge/Graphics-OpenGL%20ES%202.0%20(Mali--G31)-green.svg)](docs/R36S_PORT.md)
[![Latest Release](https://img.shields.io/github/v/release/assajree/nfsu2-recompiled-r36s?label=Release)](https://github.com/assajree/nfsu2-recompiled-r36s/releases)

A performance- and localization-focused fork of [`manuelpllull/nfsu2-recompiled-r36s`](https://github.com/manuelpllull/nfsu2-recompiled-r36s) for **R36S / R36H** (RK3326) Linux handhelds running **playOS**, **ArkOS**, **dArkOS**, **AmberELEC**, or **ROCKNIX** via **PortMaster**.

> [!IMPORTANT]
> **Legal Notice:** This repository and its releases contain **no copyrighted game assets** (`SPEED2.EXE`, `Thailand.bin`, `LanguageTextures.bin`, `gamedata/`) and **no full recompiled game binary**. To run the port, apply the provided `xdelta3` patch to the upstream `v1.1.0` binary or compile directly from your own legally obtained `SPEED2.EXE` using `build.py`.

---

## Highlights & Enhancements

- **Multi-Level Potato Mode & Dynamic Draw Distance**: Configurable `NFSU2_POTATO` (levels 1–3), `NFSU2_DRAW_DIST`, and `NFSU2_DRAW_BUDGET` auto-scaling with building LOD linked to fog distance.
- **Horizon Fog Fill & Sharp Foliage**: Fills culled horizon gaps using the active fog color while keeping trees, foliage, headlight cones, and road reflections sharp in Potato Mode.
- **AI / Traffic / Player Car LOD Controls**:
  - Direct pixel-size LOD clamping (`NFSU2_AI_LOD_PX`, `NFSU2_PLAYER_LOD_PX`).
  - Model-part caps (`NFSU2_AI_MAX_MODELS`, `NFSU2_TRAFFIC_MAX_MODELS`) and detail reduction (`NFSU2_AI_CAR_DETAIL`, `NFSU2_TRAFFIC_DETAIL`).
  - In-game **`Select+X`** combined LOD hotkey with OSD toast feedback.
- **Rendering & Video Optimizations**:
  - Half-rate / static car reflection updates (`NFSU2_HALF_REFLECT`), crowd/particle toggles, and distant AI throttling.
  - Native C/NEON On2 VP6 cutscene decoding and async texture upload.
  - Flexible FPS cap (`NFSU2_FPS`, starting from 15 FPS).
- **Native Thai Language & Universal Subtitles**: Built-in Thai localization table support for v1.0 (`NFSU2_LANG=Thai`) and configurable subtitles (`NFSU2_SUBTITLES`).
- **Fast Boot & Attract Mode Control**: Skip opening intros at runtime without renaming files (`NFSU2_SKIP_INTRO=1`) and control Title Screen attract mode (`NFSU2_ATTRACT_MODE`).
- **Joypad GPS & Controller Fixes**: World Map GPS button support and updated `GO-Super Gamepad` mappings.
- **Handheld TUI Tools**: Standalone configuration wizards (`NFSU2_Graphics.sh`, `NFSU2_Thai.sh`, `NFSU2_Controls.sh`) distributed separately in `nfsu2-tools-*.zip`.

---

## Quick Start (Recommended: `xdelta3` Patch)

1. Download the upstream `v1.1.0` package (`NFSU2-R36S.zip`) from [manuelpllull/nfsu2-recompiled-r36s v1.1.0](https://github.com/manuelpllull/nfsu2-recompiled-r36s/releases/tag/v1.1.0) and extract `nfsu2/nfsu2.aarch64.v10`.
2. Download `nfsu2-r36s-v1.1.0-patch.zip` from the [Latest Release](https://github.com/assajree/nfsu2-recompiled-r36s/releases/latest).
3. Install `xdelta3` (on Debian/Ubuntu/playOS/ArkOS: `sudo apt install xdelta3`).
4. Extract the patch archive and run:
   ```bash
   chmod +x apply_patch.sh
   ./apply_patch.sh /path/to/upstream/nfsu2.aarch64.v10 ./nfsu2.aarch64.v10
   ```
   The script verifies both source and target SHA256 checksums automatically.
5. Copy the files to your SD card:
   - `nfsu2.aarch64.v10` → `/roms/ports/nfsu2/nfsu2.aarch64.v10`
   - `NFSU2.sh` → `/roms/ports/NFSU2.sh` (`chmod +x`)
   - `nfsu2.cfg` → `/roms/ports/nfsu2/nfsu2.cfg`
   - `nfsu2.gptk` → `/roms/ports/nfsu2/nfsu2.gptk`
6. Copy your PC game data into `/roms/ports/nfsu2/gamedata/` (must include `CARS/`, `GLOBAL/`, `SOUND/`, `TRACKS/`, `LANGUAGES/`, and your v1.0 `SPEED2.EXE`).
7. Launch **Need for Speed: Underground 2** from the **Ports** menu.

### Optional Handheld TUI Tools

Download `nfsu2-tools-v1.1.0.zip` from the [Latest Release](https://github.com/assajree/nfsu2-recompiled-r36s/releases/latest) and copy `NFSU2_Graphics.sh`, `NFSU2_Thai.sh`, `NFSU2_Controls.sh`, and `images/` into `/roms/tools/`.

It also includes modular Python patchers in `patchers/` (`patch_thai.py`, `patch_subtitles.py`, `patch_video.py`, `patch_thailand_bin.py`, `patch_gps.py`, `patch_attract.py`).

> **Note:** For Thai localization in-game, you must supply your own `Thailand.bin` and `LanguageTextures.bin` files from a legitimate Thai PC release.

---

## Build From Source (`build.py`)

To compile `nfsu2.aarch64` directly from your own unpacked `SPEED2.EXE` (Windows, macOS, or Linux via Docker, or `--native` on Ubuntu 22.04 / Debian 12):

```bash
git clone --branch v1.1.0 https://github.com/assajree/nfsu2-recompiled-r36s.git
cd nfsu2-recompiled-r36s
python3 build.py /path/to/SPEED2.EXE
```

#### Estimated Build Time (12-core PC)

| Stage | Approximate Time |
| :--- | :--- |
| Fetch `pcrecomp` lifter & setup | `< 1 min` |
| Lift `SPEED2.EXE` to C (27,742 functions) & x87 analysis | `~10 min` |
| Compile lifted C for Cortex-A35 (GCC 11 `-O2`) | `~14 min` |
| Compile runtime (D3D9→GLES2, input, audio) & link | `< 1 min` |
| **Total first build** | **`~30 min`** *(up to `~90 min` on slower laptops)* |
| **Rebuild / fast relink** (runtime changes only, cached guest `.o`) | **`~20 s – 1 min`** |

See [**BUILD.md**](BUILD.md) for prerequisites, Docker setup, and troubleshooting.

---

## Configuration (`nfsu2.cfg`)

Key environment options read by `NFSU2.sh` at launch:

| Variable | Description | Example / Values |
| :--- | :--- | :--- |
| `NFSU2_GRAPHICS` | Graphics preset | `potato_1`, `potato_2`, `potato_3`, `performance`, `balanced`, `quality` |
| `NFSU2_FPS` | Frame rate cap | `15`–`240` (`0` = uncapped) |
| `NFSU2_LANG` | In-game language | `Thai`, `English`, `Spanish`, `French`, `German`, `Italian` |
| `NFSU2_SUBTITLES` | Subtitle override (v10) | `1` (on), `0` (off), empty (auto) |
| `NFSU2_POTATO` | Potato Mode level | `0` (off), `1` (low LOD), `2` (PS1 32px), `3` (clay 8px) |
| `NFSU2_DRAW_DIST` | Draw distance in metres | `0` (game default) or e.g. `150`–`250` |
| `NFSU2_DRAW_BUDGET` | Dynamic scenery item budget | `0` (off) or e.g. `260`–`420` |
| `NFSU2_HALF_REFLECT` | Car reflection update rate | `0` (full), `2` (half), `static` |
| `NFSU2_AI_LOD_PX` | AI car LOD clamp | `0` (off), `15`, `30`, `60` |
| `NFSU2_PLAYER_LOD_PX` | Player car LOD clamp | `0` (off), `15`, `30`, `60` |
| `NFSU2_AI_MAX_MODELS` | AI racer model-part cap | `0` (off), `5`–`22` |
| `NFSU2_TRAFFIC_MAX_MODELS` | Traffic model-part cap | `0` (off), `1`–`6` |
| `NFSU2_SKIP_INTRO` | Fast Boot (skip intro videos) | `1` (on), `0` (off) |
| `NFSU2_ATTRACT_MODE` | Title Screen 30s attract mode | `auto`, `0`, `1` |

---

## Known Issues

- Rare silent exit when rapidly toggling graphics settings that trigger repeated D3D9 `Reset` calls (under investigation).

---

## Documentation

- [**BUILD.md**](BUILD.md) — Building `nfsu2.aarch64` from your own `SPEED2.EXE`
- [**CHANGELOG.md**](CHANGELOG.md) — Release history and changes
- [**docs/R36S_PORT.md**](docs/R36S_PORT.md) — R36S port architecture, controls, and benchmarks

---

## Credits & Upstream Projects

- [**manuelpllull/nfsu2-recompiled-r36s**](https://github.com/manuelpllull/nfsu2-recompiled-r36s) — Original R36S / PortMaster ARM64 port
- [**codepdbh/nfsu2-recompiled**](https://github.com/codepdbh/nfsu2-recompiled) — Upstream static recompilation project (Windows & Android)
- [**sp00nznet/pcrecomp**](https://github.com/sp00nznet/pcrecomp) — Static x86-to-C recompilation toolkit
