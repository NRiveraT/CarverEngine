# Carver handoff

## Current task

- Task 0B · ready, no writer claimed
- Goal — verify preservation of the primary checkout and unique ignored inputs before consolidation.
- Start — run `Carver.cmd brief`. Review existing safety manifests and compare by hash. Reuse verified copies. Keep any unique originals until recovery is proven.
- Stop — record uncovered paths and the recovery check. Do not merge, clean, delete or switch branches during this task.
- Candidate — carver-next at 2a0baed. The primary was on vulkan-backend at 016e408 with substantial uncommitted work. Confirm live state every time.

## Evidence

- 27 December 2026 · Codex added the [shared animation procedure](.agents/skills/carver-animation/SKILL.md) and source clip checks on workflow/phase-0a. Use `.\Carver.cmd self-test` for the probe controls. Gameplay and task 0B remain open.
- 27 December 2026 · Codex added the [engineering standard](ENGINEERING.md), [contributor guide](CONTRIBUTING.md) and shared review and handoff procedures on the same workflow branch. The preservation task stays open.
- 27 December 2026 · Setup owner Codex · Dirty primary vulkan-backend at 016e408. Candidate carver-next was not built. Only workflow tools and documents were added. The isolated local handoff branch is workflow/phase-0a.
- Both independent Release builds succeeded. Local reports under build/Workflow/runs are 20261227T042033Z-build-a465daa6 (runtime) and 20261227T042359Z-build-2d3b0cc7 (checks).
- The fresh checks build reproduced all six regressions, with zero invalid controls and 90 original move files unchanged. See 20261227T043040Z-run-tests-353fe3f2/probes.log. Do not mark Stage 1 complete.
- Workflow tests passed. PlatformSmoke passed world check, capture and editor duplicate/undo on a private copy. All 522 reviewed limit excerpts matched. Binding generation passed in the external GameEngine fixture only.
- A small HillAndHouse fixture produced benchmark samples and a 160-region local smoke package. Both runtime launch paths rendered. Grounding and production packaging remain unverified.
- The linked-work safety review covered 24 dirty checkouts. It excluded the primary and ignored scratch. The earlier six-defect baseline is in docs/Review/carver-decision/acceptance/baseline.log.
- Keep both observed actor revisions. Fourteen actor files gained water defaults. The fifteenth also changed model, board and movement. Intent remains unresolved.
- No consolidation or engine fixes have been performed by this setup.

Replace the current task block at each handoff. Include the owner, branch, base, files, check, result and next action. Keep this file short.
