# Carver local commands

From the engine checkout run `Carver.cmd brief`. Use `python -B tools/workflow/carver.py` with the same arguments if another launcher has that name. Requires Python 3.12+, Git and a trusted checkout. There is no model call, scheduler, account or additional Python package. Use one writer. Commands return JSON on stdout. Help is available with `--help`.

## Starting and ending a task

1. Read the current task and live Git state with `brief`. Check actual files with Git before editing. Scope the work to one queue item.
2. Use the smallest command below. Only paste the compact result and a relevant failure into chat. Reports, logs and the last 20 failure lines are local in `build/Workflow/runs/<run>`. A report identifies its checkout and commit. A dirty working tree can differ from its commit.
3. Record the branch, changed files, check result and next action in STATUS.md. Save only your work to the assigned branch when authorized. Advance TASKS.md at the acceptance point. A second assistant reviews evidence at a milestone or a specific blocker.

## Examples

```powershell
.\Carver.cmd brief
.\Carver.cmd compare HEAD carver-next
.\Carver.cmd compare HEAD
.\Carver.cmd limits C02 C49 C67 C69
.\Carver.cmd inspect-level MiningPlazaV3
.\Carver.cmd list-objects MiningPlazaV3 --match "East gate"
.\Carver.cmd inspect-level MiningPlazaV3 --id shape:3
.\Carver.cmd self-test
.\Carver.cmd build checks
.\Carver.cmd run-tests
.\Carver.cmd build runtime
.\Carver.cmd grounding
.\Carver.cmd validate-assets PlatformSmoke
.\Carver.cmd undo-smoke PlatformSmoke --id object:1
.\Carver.cmd capture-view PlatformSmoke --size 960x540
.\Carver.cmd benchmark PlatformSmoke --frames 90
.\Carver.cmd bindings
.\Carver.cmd build runtime
.\Carver.cmd cook PlatformSmoke --profile runtime
.\Carver.cmd package PlatformSmoke
```

- Exit 0 means that specific check completed. Exit 1 means a measured failure or source drift. Exit 2 means invalid input, missing evidence or setup trouble. Read the report before drawing conclusions.
- Compare with one ref includes local tracked and untracked paths. Two refs compare commits. Full path lists stay in report.json. Limits compares the 522 recorded source excerpts including the Jolt dependency and the carver-next Peaks sources. It cannot detect every new limit or establish that a cap is acceptable.
- Inspection reads the saved scene and Carver pair. IDs are scoped by project, level and kind. A hidden guide or locked layer remains readable. List pages default to 12. Use --offset or --limit 0. Native checks accept --revision to reject a stale pair and --project for an explicit trusted legacy folder.
- Builds use MSVC, CMake, Ninja, Vulkan SDK and the pinned dependencies configured in build/Release. The editor and checks targets share build/Workflow/editor. Runtime is separate with tools off. Use --jobs to set parallelism. Run-tests defaults to the checks build. Use --profile release to check an existing compatible Release tree. The audited runner compiles a temporary helper and verifies source move hashes. Never run the unsandboxed move tests on authored files.
- Native checks use private copies of the selected pair, related files, assets, binaries and local preferences. They require trusted engine binaries, project data and build configuration. Validation uses the actual world, actor and model checks for one level. It does not certify every file or import format. Undo-smoke runs an editor duplicate and undo with selection, count and history assertions on the disposable copy. No change is published back to an authored level.
- Capture and benchmark request Vulkan, balanced quality and an explicit 48 MiB pool. Use --quality, --texture-mib, --camera, --play and --size for a comparable run. Native automation guards remain in force. Benchmark requires CPU and GPU samples. A missing frame or failed guard is inconclusive.
- Grounding stages the tools-off runtime in a temporary project. It checks that the player stands on a visible Carver floor first without a package and then with streamed regions. The empty level and a legacy scene without a layout must draw no terrain and leave the player airborne. No authored levels or assets are copied into this test.
- Cook writes a verified region file under its run. Package is a local smoke build. It copies the selected level and loose asset tree, includes a legacy root marker and uses a tools-off runtime. Do not distribute this output. It may include unused content and authoring inputs. Dependency pruning, licensing, new project formats and production packaging remain separate.
- Bindings calls the existing sibling GameEngine generator externally on its fixture or --source directory. Use --reference for a different checkout. Output stays under the run. This checks the generator only. It does not expose new methods, modify engine sources or connect the future registry.

The command adapter is deliberately separate from the shipping binary. Logs, example builds and generated code stay under the ignored build folder. No automatic Git writes, deletions of existing files or background workers.
