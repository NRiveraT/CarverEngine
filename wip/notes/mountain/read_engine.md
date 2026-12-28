# Mountain work: how the engine reads land today, and what a finer height layer would change

**Not done:** I did not run or build the engine, so there are no build, erosion or frame times of my own. I changed nothing in C:/Dev/CarverEngine. Paths below are relative to C:/Dev/CarverEngine/src unless stated.

- **Read** means seen in the code.
- **Measured** means run by a script.
- **Estimate** means my judgement.

## 0. Short answer
- **Smallest step:** `MountainField` is already a grid with an origin, a spacing and a `Sample()` call. Make it an immutable shared grid that can come from a file. The shape stores only the grid's content hash.
- **Cost today (read):** any change to any landmass or path recompiles all of them, including every mountain's erosion (`carver/Sdf.cpp:265-294`).
- **Storage:** do not put heights into the level JSON. Undo, the file limit and recovery all work on the whole text.
- **The real ceiling is not the height grid.** It is 4096 chunks and 96 MiB of rock mesh (`carver/CaveMesh.h:42-43`).
- **Real levels are small (measured):** the largest is 213 x 212 m. A 1024 grid at 0.5 m covers 512 m.

## 1. Everything that reads a landmass's height or shape (read)

`Form::Top(q)` (`carver/Terrain.cpp:321`) is the one height function. It is the cap height, plus noise, plus `mountain.Sample`.

| Reader | Where | What breaks with one shared, finer layer |
|---|---|---|
| Rock field | `Form::Rock` `Terrain.cpp:341`, `Land` `:383` | Lands are joined by "highest value wins", and every point asks every land (`:387`). If two lands read the same heights, ownership ties and the first in order gets the material. |
| Bounds | `Terrain.cpp:279`, `Layout.h:304` | Top of bounds is cap + `ReliefHeight()`. It must come from the grid's real min and max, or peaks are clipped. A river bed cut below the lowest edge also needs the depth rule at `:239` checked against the grid minimum. |
| Chunk scheduling | `TerrainColumn::MeasureRect` `TerrainColumns.h:49-78`, used `CaveMesh.cpp:901` | It samples heights only at voxel or half-voxel points. A finer grid has peaks and gullies between samples, so chunks can be missed and leave holes. It needs a min/max pyramid of the grid. |
| Fine detail mask | `AdaptiveTerrain.h` `AddTerrain` | Same sampling problem (it uses `MeasureRect`). |
| "Near lists" | only in the test code `docs/superpowers/specs/carver-tools/prototype/rock/rock.patch` (`NearBox`) | Not in the engine yet. They pick lands by bounds, so wrong bounds means a land is silently skipped. |
| Relative paths | `Terrain.cpp:226`, `ReferenceHeight` `:371` | Path points follow the land's height. That is intended, but they will move when a mountain is edited. |
| Grading | `Grade` `Terrain.cpp:551`, path key `:305-308` | The path's key mixes in the keys of the supporting lands. A grid change must reach the land key. |
| Sculpt | `SculptRead` `Sdf.cpp:1025`, added on top of `Rock` | Strokes stay put while the ground moves under them unless reprojected. |
| Sculpt reprojection | `SculptProjection.cpp:14-25, 117-135` | `ElevationChanged` compares only relief, noise, frequency and seed, so a grid change would not trigger it. `Surface()` compiles one shape alone and would not see the grid. |
| Picking, ray | `Sdf.cpp:1472` (steps by land bounds), `:1531` `ElementAt` | Follows the bounds. |
| Picking, selection boxes | `live/LevelSelection.h:165-182` | Uses `ReliefHeight()` and `ReferenceHeight`. |
| Sculpt gain | `Sdf.cpp:975-999` | Assumes a land's field is vertical metres. This stays true. |
| Collision | `carver_ui/CarverEditor.cpp:590-600` | Made from chunk meshes and reused per chunk by hash. Nothing to change. |
| Scatter | `carver/TerrainScatter.h:69` | Reads chunk triangles, so it follows the new ground. |
| Far copies | `engine/gpu/TerrainProxy.h`, cluster LOD at `CarverEditor.cpp:435-480`, cooked regions `carver/RegionCook.cpp` | All made from chunk meshes. Nothing to change. |
| Cover test code | `.../prototype/cover/cover.cpp:112, 207, 231` | Calls `form->Top` directly, so it follows. Line 207 joins neighbouring lands if tops differ by under 0.45 m, which a shared layer helps. |
| Sun cover | `Sdf.cpp:682-733` | Returns early for levels with landmasses (`hybrid_`). Not affected. |
| Level checks | `carver/WorldCheck.cpp:194` | Path slope and width only. |

**Two design traps**
- **Frames.** A mountain is sampled in the land's own source frame (`Terrain.cpp:323, 336-337`), which moves and scales with the land. A world XZ layer would not. The approved design also says a land will calculate in its own frame at any angle (spec section 6). So a grid needs its own origin and rotation, and only lands that share that frame should share it.
- **Built things.** Chambers, passages, CSG shapes, buildings and placed actors are stored at fixed positions, so they stay. Nothing lifts an actor when the ground moves. Relative paths and top-side sculpt strokes move on purpose.

## 2. What is rebuilt, and what a fine layer means

### Today (read)
1. The cache key is the JSON of all terrain shapes (`Sdf.cpp:272-289`). If it differs, the whole `TerrainField` is rebuilt. There is no per-mountain cache.
2. Each form gets a key from its JSON and points (`Terrain.cpp:300-308`).
3. Changed boxes are found by comparing keys. The old and new full bounds of a changed form become dirty (`CaveMesh.cpp:776-813`). So one slider on a mountain rebuilds every chunk in its box.
4. Then the candidate columns of all elements are measured again (`CaveMesh.cpp:906-936`), and only chunks touching a dirty box are kept.

### What must change for tiles
- Cut the grid into tiles, for example 64 x 64 samples (32 m at 0.5 m), each with a hash. Dirty boxes come from changed tiles with their height range.
- The engine already does exactly this for the outside ground: `TerrainGrid::Diff` (`carver/Exterior.cpp:179-207`), used at `CaveMesh.cpp:850-865`.
- The tile boxes must be added **before** `CaveMesh.cpp:814`. Otherwise `reuseSource` stays true and new peaks are not scheduled.
- The land's overall key must then not dirty its whole box for a heights-only change.

### Undo, autosave, recovery, level file (read)
- **Undo** dumps the whole level to one JSON string per step and stores one changed span (`live/History.h:28-80`, `live/LiveEditor.cpp:2863`). It has a 64 MiB budget and 256 steps.
- **Level file:** two JSON files, each at most 32 MiB (`carver/LevelFiles.cpp:53, 60`). Saving also keeps `.recovery-a/b` backups.
- **Autosave** copies the scene and layout and dumps them on a worker (`LiveEditor.cpp:2935-2940`, `engine/Recovery.cpp:169-188`).
- The layout is also copied and compared as `recordedLayout_`, `savedLayout_`, `builtLayout_` and per build job.
- **Conclusion:** `Layout` should hold `shared_ptr<const Grid>` entries that are never changed in place. JSON holds only hashes.

### Sizes

| Grid | float | 16-bit | 16-bit, packed | Cover at 0.5 m |
|---|---|---|---|---|
| 1024² | 4 MiB | 2 MiB | about 1.0 MiB | 512 m |
| 2048² | 16 MiB | 8 MiB | about 4.0 MiB | 1024 m |

- **Packed sizes are measured on synthetic fractal noise, not a real level.** Method: predict each value from its neighbours, split high and low bytes, then zlib. Plain zlib without prediction got only 1.9 MiB and 7.7 MiB. 16 bits over 100 m gives 1.5 mm steps.
- **Inline JSON would not work (estimate):** 4.2 million numbers is about 35-75 MB of text, over the 32 MiB limit.
- **Erosion working memory (read, arithmetic):** `Incise` holds about 20 bytes per sample, so about 20 MiB at 1024² and 80 MiB at 2048². More maps add to that.
- **Undo (estimate):** a brush stroke touching 10 tiles is about 40 KiB. A full re-erosion of 2048² is about 4 MiB, so 64 MiB holds about 16 such steps.

### Where to store it (recommendation)
- **Files:** `<level>.terrain/<hash>` tiles, written before the JSON that names them. They never change, so the two-file save transaction stays as it is.
- **Cleanup:** on save, keep tiles named by the level, its `.recovery-a/b` backups, the recovery copies and the undo steps.
- **Recovery:** write missing tiles by hash next to the recovery copy.
- **Source of truth:** curves and settings stay in JSON, and brush strokes are stored as mask tiles. The eroded result is also stored, not recomputed on load. GPU erosion would not give identical results on every machine.
- **No compression library** such as zlib is listed in `CMakeLists.txt`. meshoptimizer is there. I did not test whether its encoder suits heights.

## 3. Limits (read)

| Limit | Where | What it protects | Verdict |
|---|---|---|---|
| 1,048,576 height samples per level | `MountainField.h:17, 42` | memory and erosion time | Replace with a shown memory cost. Real use is at most 202,908 (measured). |
| 16-256 intervals, so 257 points per mountain | `:38-39` | erosion time | Remove. Above 128 m the spacing silently gets coarser than 0.5 m. |
| Mountain extent 1024 m | `:34-36` | integer overflow | Keep a finite check only. |
| Form extent 1024 m per axis | `Terrain.cpp:290` | chunk count | Remove. The chunk budget already decides. |
| Height 256, scale 512, strata 16, seed range | `MountainField.h:26-31`, UI `carver_ui/CarverTerrain.cpp:365-378` | nothing beyond finite values | Loosen. |
| Noise octaves kept above 6 samples per wavelength, at most 5 | `MountainField.h:75-84` | aliasing | Keep the 6-sample rule. The 5 cap can go. |
| 3 erosion steps | `:128-131` | time | Becomes a setting. |
| Noise 16, frequency 4, depth 256, taper 64, rounding 16 | `Terrain.cpp:209-212` | little | Loosen. |
| 64 forms, 128 points each, 1024 in total | `carver/Terrain.h:74-76` | the slow loop over all forms | The design already removes the form limit. Curves for crests and rivers will need far more than 128 points. |
| 4096 chunks, 96 MiB mesh | `CaveMesh.h:42-43` | real memory | Keep. This is the next wall. |
| Fine detail (`refine`) over budget | `CaveMesh.cpp:356, 408, 454, 699-716` | chunk memory | The whole level silently retries without any fine detail. |
| 4096 sculpt blocks | `Layout.h:83` | memory | Not a mountain problem. |

**Estimate for big land:** 512 x 512 m is about 1000 chunk columns, so roughly 2000-4000 chunks with relief. That is at the limit. 1 km² at 0.5 m voxels will not fit without coarser voxels for distant land.

## 4. Materials, and letting maps choose them

### Today (read)
- **Automatic layers:** base rock, cliff by slope, and snow by height and slope, decided per pixel (`engine/scene/Material.h:87-116`, `shaders/mesh.hlsl:900-965`). Layers blend by surface relief.
- **Per-land material:** the owner land of a point decides (`CaveSdf::TerrainMaterial`, `Sdf.cpp:1578`).
- **Borders:** a 9-tap filter of width `materialTransition` writes up to 2 named weights per chunk into the vertex texcoord (`CaveMesh.cpp:221-300`). A chunk with more falls back to hard edges (`:203-219`). Paint sits on top.
- **Wet look:** `damp` exists per material but only by height (`mesh.hlsl:838-850`).

### Smallest way to add maps (estimate)
1. One RGBA8 texture in level XZ: flow, deposit, wear, wet. Add its origin and scale to the frame data.
2. In `ReadSurface`:
   - wear raises the cliff weight;
   - deposit adds one automatic "soil/scree" layer, built like snow;
   - wet and flow darken and smooth the surface.
3. Apply only to upward surfaces close to the mapped height. Keep a height channel or texture for that test, or caves, tunnels and floors under a mountain get painted too.
4. This needs no rock rebuild when only a map changes.
5. **Not checked:** free texture slots in the SDL GPU path. Baked bounce light takes material colour elsewhere (`carver/WorldLighting.cpp:293-300`), so it would not see the maps.

### Plants and water
- **Plants** (`scratchpad/wt/foliage/src/engine/gpu/PlantField.h:107-114`): growth is already computed per ground sample from coats, `TerrainWeights` and slope. Sample the same CPU map right there and scale `share` by deposit, wet and wear. Add a map revision to the "same as before" test (`Plants.inl:191`), or the field will not refresh.
- **Water** (`scratchpad/wt/water`): water is flat rectangles with waves (`src/engine/scene/Water.h:17-30`).
  - It already draws its own top-down ground map, 256 m across with 768 texels (`WaterPass.inl:421`, `Renderer.h:546-549`), so shores follow new ground.
  - Flow maps can place lakes at sinks and drive wet rock and foam.
  - Sloping streams need new geometry. The current water cannot draw them.

## 5. Sizes of land in the real levels (measured from the level files)

| Level | Land extent | Height range | Lands / paths | Mountain samples | One grid over it at 0.5 m |
|---|---|---|---|---|---|
| AlpineStudy | 116 x 107 m | -6 to 31 m | 7 / 1 | 44,210 | 233 x 215 |
| BobOmbBattlefield | 213 x 212 m | -6 to 30 m | 25 / 7 | 0 | 427 x 426 |
| MiningPlaza, V2, V3 | 169 x 215 m | -24 to 46 m | 62-64 / 0 | about 203,000 | 339 x 431 |
| Sculpter | 60 x 60 m | -16 to 13 m | 2 / 1 | 16,361 | 121 x 122 |
| Torvus | 29 x 49 m | -9 to 4 m | 2 / 1 | 0 | 60 x 99 |

- **AlpineStudy's six mountains** are 34-62 m wide with 1-30 m of relief and noise.
- **The largest single mountain** is 70 x 99 m (MiningPlaza).
- **One grid over any current level** is at most 182,000 samples, under 1 MiB.
- **The other levels** have no landmasses.
- **The extent ignores landmass tilt and skirt.** Only yaw is applied.

## 6. Smallest change: heights from a stored layer of any size
1. **`HeightGrid`:** origin, inverse step, width, height, samples and a min/max pyramid, with `Sample()` and `Range(rect)`. This is `MountainField` with its generator split off. The generator becomes one producer of it.
2. **`TerrainSettings`:** add `std::string heights`, the content hash (`Layout.h:286-312`). `Layout` holds the grids by hash, outside the described JSON fields. The hash is in the shape JSON, so the cache key (`Sdf.cpp:283-287`), form key (`Terrain.cpp:300`), undo and change detection see edits with no extra code.
3. **`TerrainField`** (`Terrain.cpp:278-279`): use the stored grid if named, otherwise `mountain.Build`. Take bounds from the grid's range.
4. **`Form::Top`** (`:337`): one `Sample` call, as now.
5. **`MeasureRect`:** widen low and high with `grid.Range` over the column.
6. **Sculpt reprojection:** add `heights` to `ElevationChanged` and pass the grid into `Surface()`.
7. **Files:** write and load the tiles as in section 2.

**Keeps old levels identical:** a land without `heights` takes the old code path.

**Comes later:**
- tile-sized dirty boxes (section 2). Without them, each stroke rebuilds the whole land, which is too slow for brushes;
- per-mountain caching;
- smoother than bilinear reading;
- one grid across several lands. Recommended meaning: heights in the grid's frame replace the cap where the grid covers it, so neighbouring lands meet without steps.

**Not possible with any height grid:** overhangs and hard and soft layers. They belong inside `Form::Rock` (`Terrain.cpp:341`), as a 3D change to the wall and cap distance. The grid and the bounds then need a margin for it.

## Files
The two measuring scripts print only names and numbers:
- C:/carver-scratch/wt/work/mountain/engine/measure.py
- C:/carver-scratch/wt/work/mountain/engine/pack.py