# Building an alpine level

[Production roadmap](ROADMAP.md#37--carver-and-csg-production-tools) · [Reference photograph](docs/references/alpine-mountain.png)

AlpineStudy is an editable terrain study with local refinement, procedural stone, scree, snow and moving clouds. The photographic comparison, fortress and full traversal route remain open.

## Start at the valley

Open **AlpineStudy** in the editor. Use **File → Save level as** to keep a separate working copy. The scene and its Carver layout must stay together. For the same framing on each launch use the following arguments with the built executable.

```powershell
CarverEngine.exe levels/AlpineStudy.scene.json --camera 0,1.75,24,0,10
```

1. In **Window → Terrain Layers**, select **High summit**. In Details, expand the terrain controls and enable **Mountain relief** on any new landmass. Set **Peak height** for the silhouette, then rotate **Ridge direction** and narrow **Ridge width**. Adjust the **Western snow ridge** independently. Use the same **Mountain seed** to compare profiles.
2. Set **Rock scale** before increasing **Fractures**. **Rock layer spacing** terraces exposed faces. **Drainage erosion** cuts drainage channels and settles steep slopes within that landmass. A spacing smaller than the voxel size can disappear. Use the major forms for the skyline and model undercuts with subtractive strokes.
3. Select **Approach trail**. Its control points follow **Basin floor**. **Follow land at control points → Follow** selects a specific support or the highest landmass. Heights become offsets from that support. Keep **Build solid tread** off to grade existing ground. Enable it for a self-supporting segment with an underside. Edit points directly, use **Bezier handles** to shape a bend, and set the profile and banking. Muting the named support suspends the path.
4. In **World Settings → Terrain materials**, change **Snow line**, transition and slope to leave steep cliffs exposed. A blank snow material uses plain snow. Use **Lit → Materials** to inspect **Snow Coverage**, **World Normals**, **Roughness** and **Detail Pages**. The last view displays resolved texture pages. A plain material may have no texture maps. Explicit surface material assignments take precedence over the automatic rock and snow blend.
5. In **World Settings → Terrain scatter**, edit the existing rule or choose **Add scatter rule**. Start with a small radius. Set the seed, slope and altitude range, spacing, density, scale and path margin. Choose a static mesh or use the built-in rocks. Paint include and exclusion circles to keep the route clear. The highest eligible surface receives each decoration. These are visual instances with no collision, shadow casting or contribution to baked lighting.

## Where the mountains come from

**Peak height** and **Ridge direction** control the large shape. The earlier generator let fine fractures grow with the height of the entire mountain and concentrated sediment at drainage sinks. Both could produce pinnacles. This revision changes the surface produced by existing mountain seeds. Save a copy before modifying an older study.

- The broad profile, ridge bend and masks are Carver authoring controls. Spurs use [FastNoiseLite 1.1.1's ridged fractal](https://github.com/Auburn/FastNoiseLite/blob/v1.1.1/Cpp/FastNoiseLite.h). Their amplitude is bounded by the rock wavelength and peak height. Further octaves require at least six source samples per wavelength. Strata fade out as the source grid loses resolution.
- Water follows the steepest downhill neighbor of eight. Each cell collects upstream area. Incision uses the linear slope case of [Braun and Willett's implicit stream-power method](https://doi.org/10.1016/j.geomorph.2012.10.008), also described by [Fastscapelib](https://fastscapelib.readthedocs.io/en/latest/api_cpp/eroder.html). Solve downstream cells first. Each new height is a weighted average of its old height and the updated downstream height. Outlets and local sinks stay fixed during incision. Incised material exits the model.
- A separate pass moves loose rock when slopes exceed a repose threshold. This bounded adaptation of [thermal erosion](https://diglib.eg.org/items/0a286bee-1fc3-4e22-a717-81a5301a7e9b) applies equal and opposite changes to each neighboring pair simultaneously. Three short passes recompute runoff and settle the slopes. The erosion slider sets artistic strength. Drainage stays inside a single landmass. This model omits water depth, river sediment deposition, glacier simulation and geologic time.

[Fastscapelib](https://fastscapelib.readthedocs.io/en/latest/api_cpp/flow.html) offers configurable routing and depression handling. This editor implements only the small per-form model above. Direct integration would introduce [native dependencies](https://github.com/fastscape-lem/fastscapelib/blob/main/CMakeLists.txt) and require a [GPL distribution review](https://github.com/fastscape-lem/fastscapelib/blob/main/LICENSE). A useful comparison is to export the same elevation raster and outlet mask to a separate offline solver, then compare runoff, slope profiles and peak memory. No speed or numerical parity claim has been established.

## Detail, rock and atmosphere

- **Fine detail (half voxel)** is enabled on **High summit** and **Approach trail**. AlpineStudy uses 50 cm base cells and 25 cm extraction near selected surfaces. Source relief still has its own grid of up to 257 × 257 samples per form. Fine sculpt strokes allow local 12.5 cm cells on the same level. Use material maps for finer surface texture. **Cave Stats** reports refinement or a return to base spacing when the build exceeds its budget. Surface extraction follows authored settings. Camera distance drives runtime detail selection.
- Under **Materials → Texture maps → Geology** choose **Granite**, **Strata** or **Scree**. These generate color, normal and packed surface maps. Supply individual maps to replace those channels. Projection follows the [world-space triplanar technique in GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-i-geometry/chapter-1-generating-complex-procedural-terrains-using-gpu). **World Settings → Terrain materials → Cliff faces** controls the slope transition. Inspect **Lit → Materials → Cliff Coverage**. These textures add surface detail without changing collision or the silhouette. Resident 128 px maps remain available when the optional 512 px pages are evicted.
- Use **World Settings → Sun & Sky → Atmospheric clouds** in perspective Lit view. The study places one moving layer from 9.5 to 18.5 m above world zero. Its density noise and depth integration draw on [Nubis](https://www.guerrilla-games.com/read/nubis-authoring-real-time-volumetric-cloudscapes-with-the-decima-engine) and [Frostbite's sky and clouds notes](https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/s2016_pbs_frostbite_sky_clouds.pdf#page=39). Cloud quality controls sample count and resolution. The pass clips against terrain, uses at most 4 MiB of texture data and can pause for memory pressure or unsupported formats. Its moving shadows are excluded from static probe bakes.

### Blend terrain materials

- In **World Settings → Terrain materials**, **Material transition** sets the width in metres across assigned forms. Zero restores the hard triangle assignments. **Height contrast** lets raised rock break through scree and snow collect in cracks. Zero follows the coverage mask. Both controls apply to existing levels with defaults of 0.75 m and 0.75.
- Generated stone stores relative height in the alpha channel of the packed occlusion, roughness and metallic map. Enable **ORM height** on imported materials only if the map includes that channel. White is high. Flat or missing height preserves the mask when both materials are flat. The blend combines normal slopes and squared roughness. It does not displace geometry.
- Enable **Paint Carver surfaces** in **World Settings**. Select a material and drag. Press `[` or `]` to resize, including while painting a scatter mask. Release to keep a paint stroke or press **Escape** during the drag to cancel. Small stamps can fall between vertices. Choose a radius of several terrain cells for a visible falloff.
- Each chunk supports two assigned or painted materials over the rock, cliff and snow stack. Chunks with more assignments fall back to hard material ranges. The panel reports their count. Reducing the number of distinct materials on that chunk restores blending.
- Rebuild lighting after changing the surface. **File → Cook terrain regions** writes version 5 with the same coverage on coarse and detailed terrain. Recook older packages.

## Work the cliff face

Open **Window → Sculpt terrain**, choose a brush and click **Start sculpting**. Press or hold `[` and `]` to resize, including while dragging. Release to commit a single undo step. Escape cancels the current drag.

- **Object** edits the selected Carver item. With no single Carver selection, the first hit locks the target until release. Moving, rotating, duplicating or scaling the item carries its edits. Stretching X, Y or Z changes existing strokes along that axis. On a single primitive, dragging one face anchors the opposite face. Hold Alt to resize about the center. New strokes use the current brush radius in metres. Passage edits use the frame at the beginning of the path. Bending the path can move its surface away from a stroke.
- **World** edits the combined surface and can cross object boundaries. The edits stay in the same place when source objects move. Use this for joins and the final pass over a group of forms.
- **Apply edits** switches the current target's detail on or off. **Clear edits** removes that detail after confirmation and returns its storage. Select the object to manage a specific local layer.
- **Raise** and **Lower** follow world height. **Inflate** and **Deflate** follow the surface normal. **Flatten** targets an elevation, **Plane** uses a pinned workplane or the first contact, **Terrace** uses elevation steps and **Noise** uses the brush seed.
- **Shift-drag** smooths the current surface. Retrace the ridge during the drag for another pass. The brush runs mean-curvature flow on connected, front-facing samples. Choose **Smooth** to set its own strength, pass count, shape preservation and peak or valley restriction. Keep a few local cells across the radius. A very thin wall can be smaller than the sampling interval.
- **Fill** and **Cut** create explicit volume shapes and require Outliner order. Check overlaps before switching a legacy level. Existing primitive strokes and legacy Smooth layers keep their previous behavior.

### Keeping detail when the surface changes

Use **Object** for detail that should follow a generated form. Finish the edit to see the transfer. The shape change and its strokes share one undo step. The saved layout contains the original signed samples and their mapping.

- On an upright landmass, changing the mountain seed, relief or elevation noise moves top detail vertically by the height difference at each sampled X and Z. The side and underside keep their original offsets. A summit that migrates sideways can leave the mark on a different ridge.
- On a compound, move, rotate or resize one part at a time. Detail on the exposed part follows it, including a subtractive cutter. Other parts retain their own detail. Keep the primitive order and Boolean operations unchanged.
- A shared blend, a buried stroke, a change in topology or a transfer over budget can prevent a safe match. The editor keeps the original layer in its old coordinates and warns you. Undo the reshape to see the old surface again. World strokes always stay in place.

### Local detail and limits

The brush picks against its current draft. The preview remeshes affected chunks in the background. Collision updates with the committed mesh. Rebuild any static lighting and recook runtime regions after finishing terrain changes.

New fields start at one quarter of the base cell size. Small brushes use this fine spacing. Broad brushes sample coarser bands to bound work per dab. The mesher adds half-size cells around edited blocks and quarter-size cells around fine edits, with a transition between tiers. Older edits retain their spacing when the level resolution changes.

The level shares 4,096 sparse blocks of 64 signed samples each, or 512 KiB of sample data plus bookkeeping. Mountain reprojection adds at most one 4 by 4 height table per occupied block column, up to 256 KiB of float values plus indexing. New marks can share the same position on a separate grid. A block shared by moving and stationary samples may split within the same level budget. A dab that exceeds the budget is rejected as a unit. The separate volume limits remain 1,024 shapes and 4,096 primitives. Terrain keeps the 4,096-chunk and 96 MiB mesh limits. Preview staging is limited to 16 MiB within that budget. A preview can pause under pressure. A committed build can fall back to the base grid, which can hide fine detail.

### AlpineStudy visual check

1. Select **High summit**, choose **Object** and use **Inflate** at a 0.5 m radius. The target spacing is 12.5 cm on the 50 cm base grid. Shift-drag back across the mark. Check the silhouette and toggle **Apply edits** to compare.
2. Stretch **High summit** along X, then compress Z and raise Y. Check that the stroke stays on the same ridge and a new brush still has a round footprint. Move or duplicate the summit and check that the edits travel with it. Undo the move. Choose **World** and stroke across the join with **East saddle**. Move one source again to check that the world edit stays put.
3. On **High summit**, change **Mountain seed**, release, and compare the mark at the same horizontal position. Undo and redo, then save a copy and reopen it. Change the seed back. Check the mark at the original elevation and confirm the world join has stayed fixed.
4. Check a stroke on **Basin floor** across a chunk edge. Cancel one drag, undo a committed stroke, then save a copy and reopen it. Compare collision in Play, the mesh in wireframe and visible detail at 1080p.

## Fit architecture to terrain

Use the viewport **Precision → Pick a face** command to pin the workplane. The magnet menu targets grid, vertex, edge, midpoint, face center or surface. Hold **Ctrl** to invert snapping. Use **Distance, height and slope** to check the approach, or pick three points to measure an angle. Choose **Top**, **Front** or **Side** in the camera menu for an orthographic view and enable **Section** to inspect the interior. Use **Place at coordinates** or the viewport **Size (m)** fields for exact dimensions.

1. Start with an additive CSG box. Select **CSG profile** in Details for a wedge, roof, extrusion, sweep or revolution. Use **Draw new** and close the outline. Drag a control, double-click an edge to insert a point, or right-click a point to remove it. Set the wall thickness, inset and clip where supported. Profile points live inside the box. Transform scale sets its overall dimensions.
2. Place a subtractive doorway after its host. Select both in the Outliner and choose **Arrange → Local CSG → New cut group**. Only brushes in that scope participate. Copying the complete scope makes a new one. A copied cutter alone stays with its host. Folders, selection groups and parenting are independent.
3. Choose **Arrange → Build stairs** to create editable straight, curved or spiral steps. For posts, select a source and use **Repeat selection → Along path**. The array creates a snapshot of the path. Move the road later and regenerate the posts if needed. The source remains in place.
4. Use **Arrange → Linked copies** to reuse a selection in this level. Change a source property to propagate it to copies that still match the previous value. Placement, references and local material edits stay with the copy. A value set back to the source value can inherit again. Use **Select source** to inspect it and **Detach copies** to make it independent. Inspect the report after deleting a source. Instances retain their last geometry.

## Check and save

Use **Checks → Check world** after changes settle. Click **Focus** on a result. This is a snapshot. Rerun it after an edit. Live cave checks and actor checks are separate in the same panel. Start clearance checks use the player capsule against static collision triangles and check closed brush interiors. A scene can still have an unreachable route or an invalid moving platform.

Two separate CPU commands are available for saved levels.

```powershell
CarverEngine.exe levels/AlpineStudy.scene.json --check-world
CarverEngine.exe levels/AlpineStudy.scene.json --cook-regions
```

The first command prints errors and warnings and returns a nonzero exit code on failure. The report is limited to 256 findings and marks an incomplete report as an error. The second builds the saved layout and writes a verified **.scene.json.regions** package with terrain, collision, paint assignments and lighting signatures. A level with a mountain is cooked from the finished land of that mountain. While the land is not made, or its **.land** file belongs to another text, nothing is written, the package of before stays and the message names the mountain.

## Run with streamed terrain

1. Reopen the study with the updated editor. An older executable can strip new fields when saving. Wait for terrain generation to finish and use **File → Save all**. The study uses Static Probes with automatic baking off. Bake once for the new terrain and materials if you want indirect lighting.
2. Use **File → Cook terrain regions** to reuse the completed terrain instead of running the second command above. Cook again after changes to the terrain, paint or terrain materials, after changing a cut of a building that reaches the rock, such as a door, and after a mountain was made anew. Keep the scene, layout, region package, the **.land** files of its mountains and any saved lighting files together.
3. Start standalone Play with the command below. **F3** shows residency, evictions, failures, memory and saved lighting status. **Escape** exits. Ordinary **F1** Play in the editor keeps the editable mesh.

```powershell
CarverEngine.exe levels/AlpineStudy.scene.json --stream-regions
```

The runtime keeps a coarse surface for each region. It prioritizes the player's feet before nearby camera detail, then loads up to four regions and 4 MiB of mesh data per batch. The target radius here is 32 m with extra retention for regions already loaded. At most 192 detailed regions share the 96 MiB mesh budget with the coarse cover. Cluster data has a separate 4 MiB limit. Render and collision switch together. If a detail page is damaged or cannot fit, its coarse surface remains. A stale package, a damaged base or a mountain without its finished land prevents launch.

The layout, model dependencies, coarse cover and lighting remain level-wide. Scatter uses the coarse surface for stable placement. Check ground contact across detail changes. Streamed Play reads matching saved GI, sky and reflection data without starting a bake. Missing or stale caches are reported in F3. Lighting uses the full cooked terrain signature even when only the coarse surface is loaded. Use Static Probes or simple ambient lighting for streaming. Surface bakes and local fog zones still require ordinary Play.

## Recovery

Saving stages and validates both documents and keeps two rotating recovery slots. Recovery files and cooked regions stay local. Each JSON document is limited to 32 MiB. Level undo retains reversible deltas under a 64 MiB history budget. Very large edits may discard older history. Saves are synchronous.

## Laptop acceptance

After building, compare the valley, a cliff at grazing angle and the ground at walking height at 1920 × 1080. Record frame times and memory with the same view and lighting. The target is 30 fps, or 33.3 ms per frame. Inspect terrain joins, snow boundaries, collisions, undo, redo and reopening before marking a roadmap item complete.
