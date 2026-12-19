# Actor and Logic Board architecture review

18 December 2026 · CarverEngine · Fable static review with Codex source checks and implementation recommendations

## Decision

Keep the component model, typed graph, field masks, topological ordering, per-instance state and event subscriptions. Pause expansion of the node palette until saving is safe, bindings are scoped correctly, and failures can be traced to their authoring location. No graph rewrite is required.

Fable reviewed the asset, board, world, editor, physics integration and tests by reading source. Coverage was partial for Inspector.h, ContentBrowser.inl, non-actor parts of LiveEditor.cpp and the bodies of test_player_logic.cpp. The scenarios below are code-review findings and regression test proposals. They have not all been reproduced. No renderer run or performance measurements were involved.

## First release gate

### 1. Protect authored files and preserve migrations

[App.cpp](src/engine/App.cpp#L84) uses the same fallback for an absent player and a player that cannot be parsed. [PlayerEditor.cpp](src/live/PlayerEditor.cpp#L214) marks that fallback unsaved. Save All can then write the default over the existing file at [line 1085](src/live/PlayerEditor.cpp#L1085). Atomic writes still permit the wrong content to replace good data.

- Separate missing, loaded, migrated, failed and unsupported states. Only a genuinely missing file may be created at its original path from defaults. Keep a failed original intact, display the path and error, and allow recovery into a new file.
- Version actor JSON. Preserve unknown component records and fields or refuse destructive round trips. [ActorAsset.cpp](src/game/ActorAsset.cpp#L179) currently skips unknown variants. [Reflect.h](src/engine/reflect/Reflect.h#L56) leaves unknown enum strings unresolved and accepts arbitrary numeric casts. Reject invalid action and operation values before execution.
- Persist generated component IDs on successful migration. The current dirty baseline can be captured after IDs have already been generated in memory. Saving a reference in another asset may leave that reference pointing at a transient ID.
- Test a corrupt player followed by Save All with byte-for-byte comparison of the original. Round-trip a future component, reject an invalid action, and reload a legacy asset twice with stable IDs. Preserve 64-bit IDs without conversion through floating point.

### 2. Separate reusable actor definitions from level bindings

[BehaviorNode and BoardVariable](src/game/ActorAsset.h#L304) can hold instance IDs in a shared actor file. [Scene](src/engine/scene/Scene.h#L57) allocates IDs locally. [Trigger resolution](src/game/Tween.inl#L104) matches class name and ID, and [static transform lookup](src/game/Gameplay.cpp#L709) matches only an object ID. Two copies of Plate #7 in different scenes can therefore satisfy the same shared Door binding.

- Door declares a typed Trigger input with a stable slot ID and expected capabilities. Each placed door stores its assignment in its own scene. A binding identifies the level, instance and optional component. Keep Self and Player explicit.
- The board edits the slot contract. The level Details panel offers a picker or eyedropper for the actual plate. Show missing or incompatible assignments inline and in Checks.
- Validate on open, compile, play, delete and undo. Migrate old hardwired IDs only with reliable scene provenance. Mark ambiguous assignments unresolved instead of guessing.
- Test two doors using different plates, two levels with colliding instance IDs, deleting and undoing a plate, and replacing a component with a same-name component.

### 3. Make failures visible before Play

[Initialize](src/game/Gameplay.cpp#L776) skips invalid behavior graphs. A failed behavior input can clear the execution order. [ActorWorld::Begin](src/game/Gameplay.cpp#L883) skips missing or incompatible classes. Return structured diagnostics carrying severity, asset ID, placed actor ID, behavior, node, port and cause. Feed the same reports into Compile, Checks, Simulate and Play. Make a click focus the offending node. Report skipped actors, collision shapes, overlap participants and capacity limits once per cause. Test invalid links and missing assets without suppressing healthy sibling graphs.

## Second release gate

| Priority | Finding and evidence | Change and acceptance test |
|---|---|---|
| 4 | Functions and behavior links rely on labels. [Gameplay.cpp](src/game/Gameplay.cpp#L798) joins behavior name and output name. The word static also identifies a special target. | Give classes, operations, behaviors, ports and fields stable keys. Treat display names as editable. Rename a behavior and output, reload, and confirm old wires still resolve. |
| 5 | Operation definitions are spread across [ActorAsset.h](src/game/ActorAsset.h#L286), [Gameplay.cpp](src/game/Gameplay.cpp#L197), [BoardRegistry.inl](src/game/BoardRegistry.inl) and [BehaviorCanvas.inl](src/live/BehaviorCanvas.inl). | Define one descriptor for key, typed ports, component requirements, defaults, validation, execution and editor metadata. Test one entry per operation and one Set Intensity entry for four lights. |
| 6 | Invalid graphs and cross-behavior sources are currently resolved per instance. [Initialize](src/game/Gameplay.cpp#L763) copies a whole asset and resolves graph inputs again. | Compile one immutable program per asset revision. Keep mutable component values, variables, sensors and tween state per instance. Verify 256 instances share one program while retaining independent state. |
| 7 | [ActorWorld::Step](src/game/Gameplay.cpp#L1020) snapshots poses and overlaps, while external field access uses live components. | Define same-actor writes as immediate. Read external state from a step snapshot and queue external writes with documented conflict ordering. Reverse placement order and check that a third actor reads the same light intensity. |
| 8 | [ActorState::Pose](src/game/Gameplay.cpp#L73) adds Euler angles. Local travel is rotated by the placed orientation and ignores placed scale. | Compose rotations using quaternions or matrices. Define scaled local offsets versus world-distance travel explicitly. Test a pitched door with local yaw, nonuniform scale and attached collision. |
| 9 | Runtime references cache vector positions. The existing fixed roster makes this primarily a future hazard. | Before dynamic spawn or destruction, introduce generation-checked handles and deferred removal. Test stale references after slot reuse, and distinguish null, self and player. |
| 10 | [History.h](src/live/History.h#L16) retains up to 256 whole-document strings. PlayerEditor constructs snapshots across actor files. | Track per-asset revisions and bounded per-asset undo. Verify one light edit leaves unrelated assets untouched. Avoid broad-phase optimization until measured, but keep sensor queries separate from event delivery. |

## Correctness backlog

| Finding | Regression to add |
|---|---|
| 11. End Play context differs for player and objects. [Gameplay.cpp](src/game/Gameplay.cpp#L910) and [PlayerLogic::End](src/game/Gameplay.cpp#L1063) | Dispatch teardown before invalidating targets. Verify an external cleanup event reaches its recipient and its diagnostics survive. |
| 12. Overlap payloads may persist across dispatches. [Gameplay.cpp](src/game/Gameplay.cpp#L520) | Reject reading an event payload from Tick without an explicit variable. Confirm an authored cache survives the event. |
| 13. Input shortcuts, legacy rules and graph logic can compete. [Advance](src/game/Gameplay.cpp#L968) | Press Interact next to one of two identical actors. Only the focused actor should respond unless the binding is explicitly global. |
| 14. Tween chaining depends on traversal order. [Tween.inl](src/game/Tween.inl#L50) | Swap the order of chained tweens and cross a leg boundary in one step. Specify start, update, loop and finish ordering and prevent duplicate additive movement. |
| 15. Child transforms and references can break on component deletion. [PlayerEditor.cpp](src/live/PlayerEditor.cpp#L690) | Show affected nodes, preserve world pose when reparenting and restore all IDs and links on undo. |
| 16. Camera parenting can disagree with preview transforms. [Gameplay.cpp](src/game/Gameplay.cpp#L107) | Attach a flashlight to a generic actor camera and compare authored, preview and runtime poses. |
| 17. Undoing a saved new actor can leave its file on disk. [PlayerEditor.cpp](src/live/PlayerEditor.cpp#L1051) | Save, undo, save and reload. Require explicit file disposition and avoid silently deleting user data. |
| 18. Simulate lacks full level context. [ActorBoard.cpp](src/live/ActorBoard.cpp#L478) | Preview a door bound to an external plate with isolated scene copies, including Interact and missing-reference reporting. |
| 19. HUD and gameplay can read different player copies. [Player.cpp](src/game/Player.cpp#L127) | Change maximum stamina through a board and verify HUD scale and movement consume the same runtime value. |
| 20. Moving collision uses updated boxes after character movement. [App.cpp](src/engine/App.cpp#L530) and [Physics.cpp](src/engine/physics/Physics.cpp) | Test a closing door and moving platform at fixed simulation steps. Specify sweep, carry and obstruction behavior before exposing those guarantees. |

## Scope and ordering

The first two issues are data-integrity risks. Prioritize them over new gameplay features. Diagnostics come next, followed by stable keys and a single operation registry. Then introduce a shared compiled program, deterministic dispatch and transform composition. Gate dynamic spawn on safe handles. Introduce migration aliases before retiring legacy rules. Preserve current content and undo semantics throughout.

Fable also identified missing branch logic, limited variable scope, separate player input handling, and the absence of inheritance and tags. These are design choices to revisit after the first gate. They are not prerequisites for fixing the existing board.
