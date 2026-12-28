# Carver Engineering Standard

Use these rules when designing, implementing or reviewing a change. They apply to people and assistants. They describe the intended behavior of new work. [Architecture](ARCHITECTURE.md) describes the existing implementation and its target.

## 1. Vocabulary and identity

Use established game engine terms in code, tools and documentation. Keep Carver's public names. Match each new name to the existing subsystem and define any genuinely new concept once.

| Term | Meaning in Carver |
|---|---|
| Project | The game's source of truth for content, game code, settings and build inputs. Confirm its resolved root before writing. |
| Level | An authored environment. A saved scene and its Carver layout form a pair. Include associated land data when applicable. |
| World | The live simulation of a loaded environment. Play state belongs to that session. |
| Actor asset, actor instance, component | A reusable definition, a placement in a scene, and a unit of behavior or data. Keep their identities distinct. |
| CSG, brush, Landmass | Constructive solid geometry, an input shape, and Carver's finite terrain solid. Report the shape type separately from the fill or carve operation. |
| Logic Board | Carver's visual scripting graph. A node's available operations follow the target's permissions. |
| Reflection | Qualify as **type reflection** for C++ metadata or **surface reflections** for rendering. |
| Collision proxy | A collision representation of geometry. Identify the source revision, shape and accuracy tradeoff. |
| Import, cook, package | Bring external source into a project, generate runtime data, then assemble a runnable distribution. Test each step independently. |

Use the project's stable IDs in stored references. A level may contain both `object:3` and `shape:3`. Resolve them in the right level and project. Use the expected revision to reject stale edits. Names, vector positions and memory addresses are unsuitable persistent keys.

## 2. Architecture and decisions

- Find the existing owner before adding a service, singleton, registry, dependency or framework. Extend the smallest interface that serves the demonstrated use case. Keep one authoritative representation of mutable state.
- Keep game rules, authored content and project defaults in the game. Reusable services belong in the engine. Runtime code must work without editor modules. Keep imports, derived caches and builds separate from authored originals.
- Prefer established patterns already supported by the code. For a consequential departure, record the constraint, conventional alternative, evidence, tradeoff and reversal plan in [DECISIONS.md](DECISIONS.md). An ordinary local fix needs only a clear explanation and test.
- Review origin, licence, changes and distribution obligations before adopting third-party or GameEngine code. Keep experiments isolated until the corresponding acceptance test passes.

## 3. C++ and resource ownership

Follow the surrounding module and target C++20. Use descriptive names. In new Carver C++ code follow the common `LevelKey`, `FindProjectRoot`, `playerStart` pattern for types, functions and values. Preserve existing namespaces, public symbols and saved names. Avoid unrelated formatting or renaming.

- Prefer value semantics. Manage resources through RAII. Use exclusive ownership by default and shared ownership when multiple lifetimes require it. Make borrowed views and pointer lifetimes explicit. Avoid retaining references across container growth, scene replacement or asynchronous work.
- Initialize state, use const where appropriate and check conversions, byte counts and arithmetic before allocation. Document units and coordinate spaces at boundaries, including degrees versus radians and local versus world transforms.
- Identify the owning thread. Pass immutable inputs or stable handles to jobs. Verify revision and lifetime before publishing results. Define cancellation and teardown. Release GPU resources only after the last referencing submission completes.
- Keep repeated parsing, blocking file access and avoidable allocation out of frame-critical paths. Measure CPU time, GPU time and peak memory on comparable workloads before claiming an improvement.

## 4. Authoring, persistence and runtime behavior

- Route human and assistant edits through the same validation, permissions and undo transaction. Protected items expose their type and details. Selection and preview must leave the source bytes unchanged.
- Validate a load before replacing live state or its save target. Keep related scene, terrain and recovery data in the same generation. Preserve the last good save on failure. Reject unsupported destructive round trips. Test migration with an old file and a fresh reopen.
- Keep persistence, inspector visibility, editing and board read, write and call permissions independent. Verify both permitted and denied operations. Test startup after target creation, once per Play session.
- Check collision and movement against the surface the player uses. Test passage clearance, slopes and grounding for changes that affect traversal. Verify both ordinary and streamed launches when runtime loading changes.

## 5. Capacity and scalability

Classify a limit before changing it. A resource budget needs a unit, owner, default, override and observable behavior when exceeded.

| Limit | Required behavior |
|---|---|
| Quality or residency policy | Use project defaults, device capabilities and user scalability settings. Report requested and effective values, measured use and fallback. |
| Authoring or workload size | Prefer indexing, paging, batching, instancing or streaming. Preserve all authored data. If the operation cannot complete, report what failed and keep the previous state. |
| File format, arithmetic, device or safety constraint | Validate before use. Retain the guard, document its basis, and give a diagnostic with the supported range. |
| Automated test envelope | Keep watchdogs and process guards. Record the exact profile. Compare equivalent runs. |

Test below, at and above a changed threshold. For actor discovery, check creation and reload of definition 257. For repeated meshes, measure unique geometry separately from per-instance collision cost and test the sixth colliding 90,000-triangle placement. Preserve gameplay and collision as graphics quality changes.

## 6. Evidence

Reproduce defects before fixing them where feasible. Check the success path and the relevant failure or rollback path. A screenshot establishes what rendered. A gameplay assertion establishes what the simulation did. Record the exact revision, local changes, configuration, expected result, observation and evidence location. Report missing coverage explicitly.

These are Carver's conventions. The resource lifetime rules draw on the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rr-raii). The quality policy follows the principle of exposing meaningful tradeoffs to the player described in [Epic's scalability guidance](https://dev.epicgames.com/documentation/en-us/unreal-engine/scalability-and-the-developer-for-unreal-engine).
