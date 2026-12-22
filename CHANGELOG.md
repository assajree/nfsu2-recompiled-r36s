# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

### Improved

### Fixed

## [1.1.0] - 2026-12-22

### Added
- Configurable Player Car LOD (`NFSU2_PLAYER_LOD_PX`) and AI Car LOD clamping (`NFSU2_AI_LOD_PX`), plus direct model-part caps (`NFSU2_AI_MAX_MODELS`, `NFSU2_TRAFFIC_MAX_MODELS`) and non-player car detail reduction (`NFSU2_AI_CAR_DETAIL`, `NFSU2_TRAFFIC_DETAIL`).
- In-game `Select+X` combined LOD hotkey with OSD toast feedback.
- Handheld TUI tools package (`NFSU2_Graphics.sh`, `NFSU2_Thai.sh`, `NFSU2_Controls.sh`) and modular Python patchers.

### Improved
- Linked Potato Mode building LOD to fog distance with smoother dynamic auto-scaling.
- Updated `hud_half`, `sdl_gamepad`, launcher (`NFSU2.sh`), and `nfsu2.cfg` defaults for R36S/R36H.

### Fixed
- Filled culled horizon gaps using the active fog color on `Clear`.
- Fixed missing player headlight cones and broken or streaky road reflections on R36S/R36H.
- Kept trees, foliage, headlight cones, and road reflections sharp in Potato Mode (32px/8px texture settings).

## [1.0.0] - 2026-12-11

### Added
- Native Thai language support (v1.0) and a configurable subtitle toggle.
- Fast Boot option to skip opening logos and intro videos, plus a Title Screen attract mode toggle.
- Multi-level Potato Mode, dynamic draw distance scaling, and optional toggles for car reflections, headlights, crowds, and particles.
- Configurable half-rate car reflections and distant AI throttling to trade visual detail for higher frame rates.
- Flexible frame rate cap support (starting from 15 FPS) while keeping cutscene video playback smooth.

### Improved
- Significant rendering, scenery, and material setup optimizations for smoother gameplay on R36S/R36H.
- Faster and smoother cutscene and FMV video playback on handheld hardware.

### Fixed
- Restored car vinyls and custom rims that could fail to appear after texture updates.
- Enabled a gamepad button to activate GPS directly on the World Map.
