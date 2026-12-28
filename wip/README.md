# Work in progress

Safety copy of notes and tools from 24 December 2026. Nothing here belongs to the engine.

| Folder | What |
|---|---|
| `notes/editor` | Build plan for the new editor screen (`step1-plan.md`) and six reports about today's code |
| `notes/mountain` | How the engine reads land heights, and published methods for mountains and erosion |
| `notes/nvidia` | What NVIDIA's open papers and samples offer for plants, near rock and ray tracing |
| `mountain` | The erosion program behind the mountain levels, with the licences of the ported code. `landC` and `landD` are improved versions |
| `tools/rock` | Small programs that check rock meshes: cracks, edits, time per chunk, field reads |
| `tools/rock/shard` | The trial that repairs torn sculpted rock, and the program that compares drawn rock with exact rock (`view.cpp`) |
| `tools` | Scripts that build a private copy, run its tests and take pictures |
| `patches/rock-repair-trial.patch` | The repair of torn sculpted rock as a trial, with debug switches. Works in the small programs, never ran in the engine |
| `patches/cliff-blocks.patch` | Broken rock for cliffs, not merged |

Known and not solved: in the level Roost, smooth rock lies a few centimetres beside its exact place with the new rock edges.

Paths were changed to `C:/carver-scratch`. The scripts need their real places before they run again.
