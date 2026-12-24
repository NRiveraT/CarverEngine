# Prototypes behind the Carver tools design

Test code from 2026-12-24. It answered questions for the design and is not meant to be merged. Each folder holds what is needed to repeat the measurement in a copy of the engine, never in the project itself.

## rock: straight edges and more than 64 landmasses

`rock.patch` changes `CaveMesh.cpp`, `Terrain.cpp` and `Terrain.h` in a copy of the source. Two environment variables switch the parts on:

- `CL_SHARP=1`, for a level whose mesher is `DualContouring`: finds the exact surface on each cell edge, chooses the triangle split that lies on the surface, and gives each side of an edge its own normal.
- `CL_NEAR=1`: each rock tile asks only the landmasses near it.

`mtime.cpp` measures build time and triangle count of a level. `same.cpp` prints one hash per level over every rock triangle; with and without `CL_NEAR=1` it gave the same hash for all 20 levels. `tile.py` repeats a level's landmasses side by side, for tests with 64 to 512 of them.

Results on the desktop, whole level built from nothing:

| Level | Today | Near lists | Near lists and straight edges |
|---|---|---|---|
| BobOmb | 0.78 s, 321,416 triangles | 0.56 s, same triangles | 0.95 s, 314,674 triangles |
| MiningPlazaV3 | 10.2 s, 885,994 triangles | 7.6 s, same triangles | 19.9 s, 867,180 triangles |
| 64 landmasses, no sculpting | 2.2 s | 1.5 s | not measured |
| 128 landmasses | 6.1 s | 3.0 s | not measured |
| 256 landmasses | 18.7 s | 6.0 s | not measured |

Known faults: a few small light corners remain where an edge falls between two grid points. Straight edges double the build time of a heavily sculpted level because every surface point is solved up to four times; each result has to be shared between its neighbours.

## cover: a top cover with its own edge

`cover.cpp` reads a level, finds the walkable top of a landmass in the finished rock field, and builds a cover for it from a profile curve. `place.py` puts the result into a copy of the level as a plain object. `stand.py` and `shots.sh` take the pictures.

    cover.exe level.carver.json <landmass id | "=material,material"> <grass | snow | paving | slime | sand> <output folder>

Known faults: it builds everything again on each run (about 3 s for all grass in BobOmb), and it is not solid for the player.

## side: rock, ground and plants from one generation

Four programs, each reading only what the ones before it wrote:

- `side.cpp` breaks the outside of a land into pieces. It reads the land twice, once as drawn and once with its walls set back, and fills the space between: layers, upright joints (Voronoi cells inside each layer), a front of its own for every piece, broken corners and worn edges. It drops whatever does not touch the wall. With `ONE=1` every stone either ends below the lowest ground around it or stands clearly out with its foot in the ground.
- `one.cpp` puts the ground on the finished rock. It measures upright lines every 12.5 cm, joins neighbouring tops that differ by less than the step height (0.35 m), and writes a mesh, the list of places for plants, and the border of the plateau. It also counts the stones that end half way in a cover.
- `plants.cpp` grows blades, bushes, ferns, creepers and flowers from that list, for one camera.
- `top.patch` turns `cover/cover.cpp` into `top.cpp`, which sweeps the drawn edge. With `SHARED=<border file>` it uses the border that `one.cpp` found instead of one of its own.

`build.bat side` builds one of them, likewise `one`, `plants` and `top`. `level.py` without arguments writes the test cliff. After that:

    one.sh <name> <x,y,z,yaw,pitch> <width> <height> <natural | drawn | dry> [most plant triangles]

makes all layers, puts them into a copy of the level as plain objects and takes the picture. The cameras used in the design are `2,6.5,22,0,2` and `-12,12.2,11,4,-11`. `full.sh` makes the earlier version with two separate generators. `tm.sh` measures the drawing time and `sheet.py` puts pictures side by side.

Drawing time on the desktop (RTX 4070 SUPER) at 1080p, camera `2,6.5,22,0,2`, mean of two runs or more: plain land 1.41 ms, with rock 1.65 ms, with ground 1.69 ms, with plants 1.94 ms.

Known faults: cuts, openings, roads and buildings are not handled. Nothing is solid. Everything is built again on each run. A few narrow ledges get pointed flaps of ground, and the drawn edge has kinks where the border turns sharply. The plants exist only for the camera they were made for and do not move. The automatic runs stop at 768 MiB of memory, which leaves room for about 160,000 plant triangles, so the meadow has 45 to 71 % of its grass. `side.exe` also knows a `crystals` preset; it looks stuck on and is not proposed.

## culling: what the depth test really drops

`audit.patch` counts on the CPU what the GPU kept and compares both. `full.py` rewrites the culling shader so that it tests every box, at any size and at the screen edge.
