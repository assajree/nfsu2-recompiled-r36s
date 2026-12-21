# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [Unreleased]

### Added

### Improved

### Fixed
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
