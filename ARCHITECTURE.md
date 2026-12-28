# Carver architecture

## Current boundaries

| Area | Where to start | Responsibility |
|---|---|---|
| Startup and paths | src/main.cpp, src/engine/Paths.cpp | Launch modes, project lookup and preferences |
| Editor | src/live, src/carver_ui | Outliner, Details, tools, history and protected inspection |
| World | src/carver, src/land | CSG, terrain, level pairs, recovery, cooking and collision |
| Runtime | src/engine, src/runtime | App, rendering, simulation and streamed regions |
| Gameplay | src/game | Actors, components, Logic Boards and model dependencies |
| Automation | Carver.cmd, tools/workflow | Local checks, structured output and disposable projects |

The primary tree still builds game sources into the engine. Its legacy resolver can select Preview when a CMake marker and levels folder coexist. Check the resolved path before authoring. The CLI reads saved documents and uses the engine for native checks. An offscreen capture is evidence of a frame, not gameplay correctness.

## Target boundaries

One shared engine and independent game repositories. Example game root `C:\Dev\Games\Outpost\` with its own descriptor, Source, Content, Config, caches, recovery and builds. A game owns gameplay code and authored data. A static game library registers types explicitly with the host. Project roots, game-only compilation and reflection integration are future gates.

Keep editor and AI actions on the same engine commands, validators, undo and permission checks. Use a project, level, revision and typed object ID together. Inspect before proposing changes. Keep validation, cook verification, playable grounding and release approval separate.
