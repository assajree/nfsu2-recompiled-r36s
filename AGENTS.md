# AGENTS.md — Need for Speed: Underground 2 (Recompiled, R36S/R36H)

Concise operational guide for AI agents and developers working in this repository.

## Version Single Source of Truth

- The canonical project version lives in [`VERSION`](./VERSION) at the repository root (currently `1.1.0-dev`).
- Do **not** duplicate the version string in other files unless a build/packaging step explicitly reads it from `VERSION`.

## Changelog & Version Maintenance Rules

1. **When finishing a player-facing change** (feature, bug fix, or performance improvement):
   - Add a concise, player-friendly English bullet under `## [Unreleased]` in [`CHANGELOG.md`](./CHANGELOG.md) under the appropriate section (`Added`, `Improved`, or `Fixed`).
   - Avoid internal function names, memory addresses, or low-level code jargon. Group related changes together.
2. **Before tagging a release**:
   - Review `## [Unreleased]` against `git log <last-tag>..HEAD` to make sure no player-facing changes are missing.
   - Move the unreleased items under a new dated heading: `## [<version>] - <YYYY-MM-DD>`.
   - Remove the `-dev` suffix from [`VERSION`](./VERSION) (e.g., `1.1.0-dev` -> `1.1.0`).
3. **Immediately after tagging/publishing a release**:
   - Bump [`VERSION`](./VERSION) to the next minor version with `-dev` (e.g., `1.1.0` -> `1.2.0-dev`).
   - No rebuild is required solely for this post-release version bump.
