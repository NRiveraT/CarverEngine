# Carver regression handoff

The [recorded run](baseline.log) on 27 December 2026 reproduced **all six** failures with zero invalid controls. These files do not patch either engine. They test existing Carver Release binaries in a temporary project on Windows.

## Run

Use an x64 Visual Studio 2022 developer PowerShell with Python 3.9 or later. Use a trusted local, matching Carver source and build tree. The current runner expects the layout of the reviewed MSVC, Ninja, Release, `CAVE_TOOLS=ON`, tests-enabled build, including `compile_commands.json`, the test object for `tests/test_moves.cpp`, all linked libraries, SDL3.dll and the project's move and medic assets. Tested on this machine with the default `build/Release` directory.

From this folder run the following command. Substitute the integrator's snapshot path when checking a fix.

```powershell
python .\run.py C:\Dev\CarverEngine
```

For a separately located build of the same source tree, add `--build C:\path\to\Release`. Rebuild the matching test target after a source change. From a configured isolated snapshot you can use `cmake --build build/Release --target CarverEngineTests`. Building this target and executing the full test suite are separate steps. Keep the suite away from authored data until the move tests are isolated.

The runner reads the existing compile and link settings and compiles only [check.cpp](check.cpp). It reads the configured source directory and checks key source timestamps against the test object and libraries. It prints SHA-256 fingerprints of those three binaries. A new clean build is still needed to rule out stale transitive inputs. This helper targets the audited build layout and may need adaptation for a changed CMake graph, quoted dependency paths, explicit project selection or renamed tests.

## Safety and interpretation

- Each invocation creates a fresh temporary project outside the source tree, copies move and medic data, supplies a random marker, redirects local preference folders and links a separate probe. The program refuses to run unless the marker, current directory and engine-resolved project root match. The move test separately checks the resolved move folder. The original move inventory is compared before and after. Use only trusted builds. These checks isolate the audited fixtures and cannot sandbox arbitrary code.
- Each check runs in a separate process. Do not put `check.cpp` in a tests glob or launch the underlying move doctest directly on a working project. If the move test is renamed or replaced, update the filter and keep the seeded-file assertions.
- **Exit 0** means all six targeted checks passed and controls were valid. **Exit 1** means one or more regressions were present. **Exit 2** means setup or a control was invalid. Inspect the names rather than treating any failure as a reproduced bug.
- `root` is a diagnostic. `previewMarkerWins=1` records the current directory search rule with a nested Preview marker. Test the future explicit project launcher separately. `guard` verifies a known actor loads and a synthetic unavailable component cannot cause an overwrite. If the loader adopts a lossless alternative, review that control before updating it.
- The six checks cover narrow cases. They do not exercise the complete UI, every save sequence, the tools-off application, a board invoking a new C++ method, or all changes promised in the [decision](../README.md).

| Check | Expected outcome after repair |
|---|---|
| `moves` | The selected doctest runs and passes. All move file names and contents, including a seeded collision and the catalog, remain unchanged. |
| `player` | The failed request reports an error to the application, explicit retry loads repaired B and A is unchanged. For a transactional scene-switch solution, also test that rejection and subsequent re-selection happen at the scene boundary. Manually confirm Save and Save All cannot hit A by mistake. |
| `recovery` | A good current generation reads as 64. After deliberate primary corruption the restored scene and mountain both contain 17. |
| `door` | A fresh package opens. Moving the subtractive cut changes the field and revision. The old package is rejected. |
| `mountain` | Cooking without an existing solved map either fails with an explanation and no output or publishes the same region payloads and collision fingerprints as an independent solved control. Both packages are read back if available. Cache presence alone is diagnostic. |
| `begin` | A valid placed Begin Play graph teleports to X = 8 and stays there for two updates. Tick is the positive control. This position check alone cannot prove an event runs exactly once. |

The first repair should move the destructive fixtures into per-test project data, including catalog writes and early test exits. Promote these cases into the engine's own regression suite on the integration branch as each bug is fixed. Keep the recorded baseline as evidence of the original failures.
