# 35O. Offline CPU light bake

The [roadmap](ROADMAP.md) tracks the bake and runtime lighting work.

## Pick one surface lighting result

Choose **World Settings → Indirect Lighting → Method**, then save the level.

| Method | During edits | On reopen |
|---|---|---|
| Approximate | Updates automatically. Turn off surface lighting under the preview settings to use probes alone. | Restarts the preview. Leaves saved path lighting untouched. |
| Path Traced | **In use** describes the current lighting. Editing **Next bake** keeps the current result until a replacement succeeds. Static edits can invalidate it. | Checks the saved lighting against the level and settings. Uses probes while loading or when the data is missing or stale. No automatic path tracing. |

Both methods can use probes for moving objects, ambient sky and gaps. Switching never deletes a file. Old levels with surface lighting enabled and a complete bake header recover the saved settings provisionally. Rendering still requires a matching cache and checksum. Other legacy levels start on Approximate. Saving an explicit choice ends this migration.

## Bake once and reopen

1. Save the level. Choose **Path Traced**.
2. Set **Spacing** in centimetres. Smaller values put lighting points closer together. **Check memory** tests the spacing against the current static geometry.
3. Increase **Samples** to reduce noise. **Bounces** controls how many diffuse reflections to follow. **Smoothing** reduces noise at the cost of some detail.
4. Choose **Bake lighting**. Save the level to retain the selected method and settings. **Restore current settings** discards pending changes to the controls.
5. Check **In use** after the bake or on reopening. **Diagnostics** shows memory use, overlapping samples and how many samples were recovered from a checkpoint.

Old completed bakes can still load. Reconstruction weights update on load. Run **Bake lighting** once for the new sample placement and smoothing. Old partial checkpoints cannot resume against a different sample layout. Sky probe visibility now retains faint values using an unused channel in the existing texture. The sky cache refreshes once. It has a separate version from path lighting.

## Why the interactive preview has a ceiling

[SurfelSolver.cpp](src/carver/SurfelSolver.cpp) casts 16 hemisphere rays per sample per pass. Each hit looks up a nearby donor on the hit batch. A failed lookup or second visibility test drops the contribution. Two energy-limited exchanges approximate indirect lighting, with filtering between exchanges. Additional passes reduce sampling variation while retaining that approximation.

[Surfels.cpp](src/carver/Surfels.cpp) shares a 200,000-sample budget across the world. At 5 cm spacing, 500 square metres of single-sided surface already require about 200,000 samples before rounding and per-owner reservations. [SurfacePages.cpp](src/carver/SurfacePages.cpp) derives its base cell size from achieved density and can increase spacing by 20 percent per packing retry. A converged solve can still lose contact detail at publication.

## 35O.0. Fit the scene before tracing

[WorldLighting](src/carver/WorldLighting.cpp) collects a bounded list of source ranges from the scene, including final CSG, paint, eligible components and model slots. Candidate ranges are counted before freezing triangle data. One copy of each local mesh range serves all placements. Materials, transforms, world-space normals and owner identities remain per placement. Sky, reflections, preview and path lighting share the same intersection code. The renderer never supplies camera LOD or collision proxies to the baker.

[BakePages](src/carver/BakePages.cpp) budgets 64 MiB for geometry and metadata, with at most 512 MiB of temporary disk. Pages hold up to 512 triangles. An immutable resident snapshot allows parallel sky reads. A larger snapshot uses a serialized, checksummed cache with delete-on-close storage. A missing page, disk error or excessive cache churn aborts the job. The tree walks have fixed stacks. A separate work ceiling covers eight million placed triangles, 32,768 owner ranges and 65,536 material entries. Existing import, placement, collision and GPU safeguards remain in effect.

**Bake geometry and memory** reports source counts, unique and placed triangles, masks, materials, texture pages, acceleration data, resident bytes and scratch disk. The peak estimate includes a conservative working allowance for previous and new lighting data. It does not measure whole-process memory or VRAM.

**35M regression case.** At 0.5 m voxel spacing, the saved Battlefield initially counted 495,484 terrain triangles and 40,516 triangles from fixed primitives. After simplifying planar interiors per material, the same check counts 319,230 + 40,516 = 359,746 triangles and 208,451 vertices. This verifies admission only. Final CSG joins the snapshot later. The newer 35O snapshot includes 156 final CSG triangles, for 359,902 placed and 320,486 unique triangles. The separate repeated-instance case has 575,052 placed and 972 unique triangles. A one-page test compares evicted geometry with fully resident results.

To repeat the count, run the CPU test `35L saved terrain range and placement audit` with `CARVER_CHECK_TERRAIN_RANGES=1` from the project directory. Set CARVER_CHECK_BATTLEFIELD_PATHS=1 as well to trace and sample the packed lighting on the CPU.

On the saved Battlefield, a 50 cm target hit the receiver cap and the continuous preview needed 3.06 m cells. A manual 320 cm bake with 64 paths and four bounces completed at 6,920 receivers in 2,869 pages. This checks the static diffuse solve and CPU lookup. It does not validate hardware display, probe captures or fine detail below cell size.

## 35O.1. Establish a reference

[PathTracer](src/carver/PathTracer.cpp) traces deterministic cosine-weighted paths in linear HDR with double-precision accumulation. At actual hit positions it evaluates material UVs, masks, albedo, sidedness and emission. It evaluates the sun and up to four static local lights directly. For longer local lists it samples one light with probability correction. Sky is sampled by cosine escape only. Area-sampled emitters and cosine hits use multiple importance sampling. Above 131,072 emissive triangles it uses cosine hits alone. Direct receiver lighting remains separate for capture, and the runtime applies receiver albedo once. The first channel carries the first bounce, the second carries higher bounces.

The fixed-tile job shares one immutable resident scene among at most eight workers, including the worker that launched the job. It reserves two logical CPUs when possible. Each worker completes a whole lighting point in deterministic sample order. Small batches use fewer workers and disk-backed geometry has one reader. It keeps the raw mean and variance, then optionally applies the same visibility-aware smoothing used by the preview. It never blends its path history with the donor cache. Publication requires matching scene and lighting revisions and a complete packed result. Hardware appearance and laptop performance are unverified.

CPU regression cases live in [test_bake_pages.cpp](tests/test_bake_pages.cpp). They cover flat and accelerated intersection, mirrored scale, disk eviction, material response, a shared-edge hole, a thin barrier, a sealed room, movable geometry, an independent numerical emitter integral and a deeper bounce reference.

## 35O.2. Fixed surface tiles

[LightTiles.cpp](src/carver/LightTiles.cpp) rasterizes frozen, covered triangles onto a world-space grid. Each chart belongs to an object, a signed geometric axis and a depth band. Carver uses one owner across chunk borders. Material UVs and render meshes stay intact. The GPU chooses the chart from the triangle plane before normal mapping. Near ties the CPU also rasterizes adjacent orientations. This keeps the mapping independent of cluster IDs and camera LOD.

Each 8 by 8 tile has a one-texel gutter. The planner copies indices from adjacent tiles and overlaps bands for the bilinear footprint and the 15 cm simplification tolerance. Fine grids use narrower depth bands. Coarse grids can spend unused pages on a second depth layer. For complex charts the shader reconstructs four taps using the geometric triangle plane. It rejects mismatched depths before interpolation. On a miss it checks a bounded table of traced points on small surfaces in the remaining atlas space. Lookups require a matching object and spatial cell, similar normal and close plane. Those points do not feed the reflection donor solve. Filtering checks surface orientation, displacement from the local plane, variance and visibility. Insufficient support falls back to probes. Thin slats, steep steps, dense overlapping detail and large spacings can still expose gaps. This is a projected atlas with a hard capacity. There is no unlimited disk-to-GPU streaming.

### Curved Carver surfaces

At coarse spacing a strict plane test can reject a valid tap on an adjacent triangle. New bakes mark single-layer Carver pages in bit 15 of the page ID. IDs are capped at 8,640. On flagged pages, four bits store accessibility and one marks local support. The baker checks signed orientation, chord error, nearby steps and overlapping projections. Qualified taps allow a quadratic increase in plane error up to 0.16 sample spacings. Independent surfaces, ambiguous layers and unsupported taps keep the strict test. CPU and shader use the same tolerance function. This is a local approximation, so tight folds can still fall back to probes.

The previous Main cache used 64 cm spacing, 128 samples and four bounces. It remains readable. New bakes use the same atlas and disk limits.

## 35P. Bake reconstruction

Open **Lit → Indirect Lighting → Bake Reconstruction** with a path traced bake loaded. Green means the main surface samples cover the pixel. Yellow indicates partial coverage. Cyan and violet show contributions from fine samples in the current cell and an adjacent cell. Red means the depth check discarded the available samples. Magenta means no sample matched. Gray marks surfaces without a bake.

The CPU and GPU now fade the contribution of a sample near its depth limit. Weak coverage blends with nearby fine samples when the object, surface direction and depth agree. A valid dark sample still counts as lighting. If no sample fits, the receiver falls back to probes. This avoids blindly filling across walls. Tight folds can still show gaps.

**Next bake → Smoothing** filters primary and fine lighting using raw path measurements. The fine pass checks local surface alignment, distance, variance and line of sight. A strength of zero keeps the original measurements. Smoothing changes can reuse a matching path checkpoint. The new placement order requires a fresh bake the first time. Earlier completed files keep their original sample positions and filtered colors.

In 35P the GPU culled baked static receiver clusters at the original triangle resolution. The 35Q update below allows verified terrain to simplify. This avoids changing the surface plane under the bake when the camera moves. Frustum and depth culling stay active. Rendering more triangles at a distance is the tradeoff. Other draws keep their existing LOD rules.

In Main, both the archived and fresh caches were evaluated with the new reconstruction. At 64 cm, 128 paths and four bounces, area-weighted coverage of non-flat surfaces rose from 95.777% to 99.300%. In one matched 1920 by 1080 view, pixels marked red fell from 67,773 to 4,647. This measures rejected samples in that view. It does not measure brightness accuracy. A few flecks remain.

The comparison with smoothing off and on reused all 68,092 raw measurements and variances. Smoothing changed 44,623 of 52,428 fine samples. Both files use 5,179,128 bytes and 3,024 atlas pages. The guarded desktop capture used GPU camera culling and the depth pyramid with 537 cluster records and no overflow on a GeForce RTX 4070 SUPER. Laptop performance remains unverified.

For local regression checks, run the Main Carver receiver test with `CARVER_WALL_CHECK` set to `saved` for a read-only check, `raw` for zero smoothing, or `full` to evaluate the saved settings at 64 cm, 128 samples and four bounces. The last two use the same isolated `build/Release/MainQ.lighttiles` path. Use `authored` for the settings in the scene and the separate `build/Release/MainQAuthored.lighttiles` file. The offscreen `--tile-check 12` displays reconstruction. Add `--tile-clusters` to require a GPU camera pass and depth pyramid. This test leaves user preferences untouched.

## 35Q. Baked terrain and cluster LODs

Open **Lit → Indirect Lighting → Bake Reconstruction**. Blue marks lighting interpolated from terrain vertices. Green marks full coverage from the surface texture. In **Lit → Geometry → Cluster LOD**, switch to the level colors to see which simplified triangles the GPU actually selected. The two views answer different questions.

The terrain mapping is part of the version 25 bake. Older completed files can still open. Bake once to add the mapping. Static geometry changes still invalidate the bake. A change to vertex order alone invalidates the mapping, even if all the triangles are identical. The file can still supply projected lighting while the renderer keeps full detail.

- The CPU measures support on each incident triangle of the original mesh. Vertices in weak areas receive dedicated paths. The others use the best supported projected sample. Both indirect bands share the existing atlas. An explicit validity value distinguishes an unlit receiver from an empty one.
- Repairs use a single pass over actual edges. Endpoints must agree in orientation and depth, lie within one sample spacing and pass a visibility ray. Repaired values cannot spread to another ring. Compatible duplicate border vertices share one value. Masked terrain stays on the projected path.
- The near surface keeps its projected lighting where coverage is strong. When coverage drops, the shader blends in the lighting of the triangle's original vertices. Coarse triangles reuse those vertex indices and interpolate directly. They never search for a nearby wall.
- Each chunk needs valid vertex data and a comparison against reliable projected triangle centroids in both encoded bounce bands. The RMS limit is 0.05 and the peak limit is 0.24. A failed check keeps the original triangles. The GPU still culls them. Shadow passes always keep the original detail.
- The renderer uses a vertex texture load from the existing atlas, with no new texture or storage buffer. A visible multi-draw can split into a leaf and a parent submission. Both consume the same indirect commands as the prepass. This adds CPU submissions even when the GPU ultimately selects no parents.
- Up to 52,428 terrain vertices can be mapped, in whole chunks. Extra vertex paths and detail paths share the 52,428 supplemental receiver limit. The atlas, path count, 96 MiB tile scratch and 128 MiB disk guards remain in force. If the mapping does not fit, remaining chunks keep projected lighting and full detail.

### Main validation

The 32 cm check used the saved scene settings of 128 paths, four bounces and full smoothing. It mapped 31,613 vertices, traced 30,239 of them, repaired four and allowed 117 of 126 chunks to simplify. On reopening, the mapping and eligibility returned without tracing. The atlas used 5,529,600 bytes, up from 5,184,000 bytes. The 64 cm comparison allowed 118 of 126 chunks and reused all 68,092 paths in a checkpoint test.

At 1920 by 1080 on an RTX 4070 SUPER, the near camera was `9.5,1.9,-16.6,0,4`. For the rear wall rectangle x = [440,1270), y = [255,570), the old 32 cm bake had 477 magenta pixels and the new bake had zero. Dark outliers fell from 758 to three. The test counts pixels over 10 brightness levels below the median of eight neighbors six pixels away. This is a local contrast check. The chrome sphere still had missing samples elsewhere in the frame. The near reconstruction image was byte-identical under direct and GPU-driven submission.

Use `--tile-clusters` with `--tile-check 13` for the level colors or `--tile-check 12` for reconstruction. At `9.5,60,18,0,-56` the level colors showed 223,073 parent pixels. Of those, 222,023 matched the exact blue vertex color in the normal multi-draw reconstruction pass. The depth hierarchy was active for 537 records with no overflow. These desktop checks leave laptop performance and moving transitions open.

## 35R. Low-light precision and curved surfaces

Open **Lit > Indirect Lighting**. Use **Bake Reconstruction** for missing coverage. Blue means lighting comes from the original mesh vertices. Magenta means there is no matching sample. **Bake Precision** shows the amount of stored indirect light before exposure. Blue indicates very faint light. **Bake Loss** compares each filtered sample with its two stored bands. Green retains at least 90% of the summed RGB. Red lost all of it. Black has zero in the filtered reference and gray has no comparison. The colors interpolate across the surface. These views measure the bake, so a dark image in Lit can still have good coverage.

Version 26 uses a 22-stop logarithmic curve in the same two RGBA8 bands. Old completed bakes retain their original decoding. Bake again to use the new precision. A change to the sampling sequence invalidates the raw checkpoint. A filter adjustment can reuse the rays. Each receiver gets a digitally shifted Sobol pair for the first cosine sample. Further bounces and light choices retain independent dimensions. The variance is a noise estimate for filtering.

Version 27 prioritizes curved interiors when the combined vertex budget fills up. The selection samples the original exterior field and mesh curvature, favors adjacent chunks and breaks ties by grid coordinate. Imports still reserve their share first. Unselected chunks continue to use projected lighting. The original ordering remains available when opening older caches. Bake once to apply the new selection.

On a bend, adjacent triangles interpolate lighting traced at their common endpoints. Flat areas with reliable support retain projected detail. Both vertex shaders decode the blend weight separately from validity before interpolation. The existing textures carry this flag. Fine tiles use their actual four-cell depth bands during planning and check depth at conflicting surfaces.

The terrain filter takes one pass over connected edges in linear light. It checks the normals, distance, surface plane and visibility between the endpoints. A true zero stays black. Verified terrain leaves fade to vertex lighting as sample spacing drops from 32 to 16 pixels. Parent selection waits for the end of this transition. Shadow cuts are unchanged.

For compact, curved, opaque static imports the baker can trace every original vertex. The mesh must fit within eight sample intervals on each axis and each edge must fit within one interval. A maximum of 128 placements and 4,096 vertices share the existing 52,428-vertex limit with terrain. The exact number reserved can leave fewer terrain chunks eligible for vertex lighting. Incomplete ranges fall back to projected lighting. Each placement checks its owner, transform, revision and vertex count. These meshes retain full-detail triangles with cluster culling. Masked, translucent, moving and skinned meshes are excluded from this mapping.

In Main, a four-metre radius around Chamber 23's center covered 489 upward-facing floor samples at 32 cm, 512 paths and eight bounces. The earlier texture rounded every one to zero. The new bake retained all 489, at the same 5,529,600 atlas bytes. Median peak channel intensity was about 0.000011, still near black at the saved exposure. The filtering and precision checks use --tile-check 14 for Precision and 15 for Loss. Use 12 for Reconstruction and 13 with --tile-clusters for LOD.

In Test, the blue passage into the second chamber reproduced the black seams with a 64 cm bake, 128 paths and three bounces. The original mesh had no open edges. Its 71,510 vertices exceeded the shared budget. At 1920 by 1080, camera (25.2, 1, -40.5), yaw 111 and pitch 4, the reconstruction view went from 3,167 rejected and 30 missing pixels to zero of both. All 1,133 interior vertices checked around the entrance belonged to mapped ranges at both 48 cm and 64 cm. This result is specific to the tested views. Under budget pressure the exterior shell can have less detailed coverage.

### Curved brushes and reflections

Version 28 adds compact curved CSG surfaces to the same shared vertex budget. Open earlier bakes normally and bake once to include these brushes. The baker traces the final Boolean result. Smooth corners share a sample through matching edges. Cuts, sharp edges, changes of owner or material, and point contacts stay separate. The renderer keeps the original mesh normals. Flat or oversized brushes and masked surfaces retain projected lighting.

Automatic probes prefer clear space over a floor, including open courtyards. Small props get placement candidates even if the exterior shell dominates the scene. Manual probes get first use of the 12 slots. The CPU checks up to 192 candidate locations. Path Traced captures read detailed bounce lighting and integrate visible sky separately, with up to 256,000 sky rays shared across all donors. A probe move can reuse that lighting without retracing the bake.

Use **Lit → Reflections → Probe Coverage** to check influence, then **Probes Only** to inspect the captured light without screen reflections. The guarded offscreen check uses --tile-check 16 with --tile-clusters for coverage after the GPU has the captures.

### Imported mesh visibility

Open **Lit → Geometry → Cluster LOD** to see active regions. In **Performance → GPU submission**, switch **Static mesh clusters** off for original material slots. With clusters on, disable **Cluster LOD** to keep full-detail leaves. The current-frame depth hierarchy runs up to 1920 × 1080. Freeze culling to inspect frustum cuts with occlusion paused.

Each eligible material slot has spatial leaves of up to 128 triangles and up to two simplified parent levels. Opaque static placements share the model's private index suffix. Small slots, slots above 131,072 triangles, masks, glass and moving or skinned draws retain their original ranges. The baker, editor and collision system always read the source mesh. Camera depth and color share the selected cut. Each shadow view uses its own frustum and full detail. A partial near-plane crossing stays visible. The shared GPU scene table still holds at most 4,096 records. Optional imported indices are capped at 4 MiB across resident models, with a separate 4 MiB terrain cap. Upload planning checks both transfer and final storage. If the budget is tight, whole slots fall back.

The Sponza CPU check uses the actual level, model, materials and a 1080p projection. It verified 20 clustered opaque slots, three material exclusions and two remaining small opaque slots, 1,781 leaves, 269 parents and 4,136,520 extra index bytes. An interior view selected 133,301 of 262,266 source triangles with frustum culling and LOD. A distant view selected 196,892 triangles. These CPU counts exclude depth occlusion and do not measure frame time. Set `CARVER_CHECK_SPONZA_CLUSTERS=1` when running the `Sponza imported*` test to repeat the checks.

### Storage limits

The existing 120 by 120 by 128 RGBA8 binding uses eight header slices and 60 slices for each bounce band. Each slice holds 144 padded pages, giving 8,640 tiles and at most 552,960 projected texels. The two alpha channels carry coverage and accessibility. Both color bands use the log encoding shared with the preview. The planner checks page count, coordinates, triangle raster work and the 16-probe hash bound before tracing. It never increases the requested spacing.

The CPU traces at most 16,384 receivers per batch. The separate tile scratch ceiling is 96 MiB, alongside the existing geometry and renderer guards. Final, resume and replacement files together must fit the 128 MiB per-level tile disk budget. The preview and reflection donor budgets still apply separately. A full atlas and one upload copy are each at most 7.04 MiB.

### Saving, cancellation and recovery

- `<level>.scene.json.lighttiles` holds the packed result plus comparison data. The editor checks once per settled revision in Path Traced mode. Geometry, owner, material, texture, emitter and environment changes invalidate the cache. Saved path settings belong to the result. Moving a movable actor leaves it valid.
- `.lighttiles.resume` keeps an independently checksummed prefix. A manual bake resumes a matching prefix. The key excludes smoothing so a new filter strength can reuse paths. The checkpoint stays on disk for this purpose. A corrupt or outdated cache never starts a new path trace by itself.
- `.lighting` is the independent sky and movable receiver probe cache. Reflection captures run separately if enabled. A saved tile hit skips the CPU path tracer. Geometry generation, cache validation and GPU uploads still take time.
- The editor writes temporary files before replacement and checks revisions before publication. An invalid cache falls back to probes. The level keeps its selected method. The files are local and ignored by Git. Copy both completed files with the matching scene to move the result to another machine.

## 35O.3. Inspecting the result

Open **Lit > Indirect Lighting > Surfel Lighting** and change **Display**. Keep Gain fixed. Raw paths and Filtered paths use separate 16-bit log comparisons, displayed through the existing two slabs. Packed bounces decodes the two final RGB8 bands before artistic gain. Displayed bounce includes the bounce controls and sun-bounce probe fallback. These views isolate indirect light, excluding direct sun, ambient sky, reflections and fog. Density shows the projected sampling grid. Variance shows high estimated uncertainty in red. Magenta marks missing tile coverage in the isolated views. Switching to Lit restores the regular packed result.

The CPU regression fixtures cover aperture visibility, emissive transport, sheet sides, shared tile borders, moving objects, capture refresh, resuming from saved paths, corrupt files, stale lighting and the static geometry limits.

### Main and Sponza CPU checks, 20 December 2026

The original Main and Sponza checks live in `build/Release/LightingChecks`. Drag either `.scene.json` file onto `build/Release/bin/CarverEngine.exe`. Keep the matching `.carver.json`, `.scene.json.lighttiles` and `.scene.json.lighting` together. These are temporary build outputs and are separate from authored levels. Both files for each level passed cache-only validation.

| Level | Spacing | Samples | Bounces | Active points | Atlas usage | CPU seconds |
|---|---:|---:|---:|---:|---:|---:|
| Main | 25 cm | 64 | 4 | 121,448 | 8,622 of 8,640 pages | 22.99 |
| Sponza | 85 cm | 64 | 4 | 229,385 | 8,064 of 8,640 pages | 180.52 |

These desktop runs include tile planning, tracing, filtering and saving. They exclude the sky solve, reflection capture and editor startup. The Sponza atlas grew from 4.50 MiB to 6.59 MiB within the existing 7.04 MiB cap. More points increase CPU work. For the static mesh CPU comparison at two samples, one worker took 52.40 seconds and eight took 14.68 seconds. Both produced byte-identical atlas data.

Sponza coverage estimates use one lookup per non-degenerate triangle at its center. Area-weighted coverage rose from 67.81% to 92.27%. Counting every triangle equally, 149,761 of 262,266 centers found data, up from 145,882. This includes geometry within masked material ranges and gives tiny triangles the same weight as large floors. Main had valid data for 195,360 of 195,883 independently generated terrain samples. These checks measure availability. They cannot prove correct radiance, shadow quality or frame time. Final visual checks on the relief, trim and colored lights remain open.

### Battlefield, 20 December 2026

A 65 cm bake at 64 paths and four diffuse bounces finished in 49.43 s on the CPU. It used 152,630 receivers, 8,069 tiles, 484 projection conflicts and 6.70 MiB of GPU atlas data. 50 cm exceeded the page cap. The atlas covered 103,152 of 104,438 independent surface samples (98.77%). A warm read on an existing geometry snapshot took 28.5 ms, including checksums and comparison data. A second sky load reused 396,508 cells with zero retraced. This excludes editor startup, meshing and GPU initialization.

At 1920 by 1080 on the desktop RTX 4070 SUPER the two runs per case gave the following results. Each used a new offscreen process, identical camera at (5, 32, 90) with yaw 4 and pitch −22, the saved sky field, 340,136 submitted triangles, 55 total frames and 40 measured frames. The 30 fps cap, 15 s watchdog and memory gates remained active. Timings cover render preparation through GPU idle. They exclude frame pacing, startup, eight warm-up frames after loading, and the last frame with readback. They include CPU submission time. They are short synchronized measurements, not uncapped game frame times or laptop results.

| Configuration | Median ms, runs 1 / 2 | Maximum ms, runs 1 / 2 | Sampled peak local / shared MiB |
|---|---:|---:|---:|
| Sky probes alone | 2.791 / 2.836 | 5.646 / 3.856 | 259.1 / 57.9 |
| Sky and tiles | 3.102 / 2.931 | 4.989 / 3.277 | 259.1 / 64.6 |

Both Lit captures with tiles matched pixel for pixel. Across the 1080p image the mean absolute difference between the filtered and packed comparisons was 0.237 code values per color channel. The isolated tile view marked 32,282 pixels magenta. The displayed view used the probe fallback there. In this scene the bridge boards have shadow casting disabled, so they take the existing probe-only path. Railings and sharp terrain transitions also show fallback. Residual path noise is visible in isolation. The finite atlas has no guarantee that every small object will get dedicated texels.

To repeat from the repository root, build Release and set CARVER_CHECK_TERRAIN_RANGES=1, CARVER_TILE_BATTLEFIELD=65 and CARVER_TILE_PATHS=64 for the test named `35L saved terrain range and placement audit`. It seeds the isolated light and sky files in build/Release. A zero path count only tests fit. Run the guarded executable on the Battlefield with `--offscreen --hide-ui --frames 55 --tile-check 1 --camera 5,32,90,4,-22 --carver-debug nooverlay --screenshot <temporary.bmp>`. Use 0 for sky alone, 6 through 11 for the six tile diagnostics. A timing text file accompanies the screenshot. The test loads both caches read-only, excludes reflection capture work and fails closed if either cache does not match.

## 35S. Surface coverage and probe placement

The version 30 bake uses a surface's geometry to choose where to trace. The test levels exercise the policy. Their names, camera positions and object IDs have no role in the solver.

* The existing terrain, brush and compact model allocations keep priority. At most 12,000 additional vertex addresses fit under the shared 52,428 limit and 128 placement limit. Visit spare candidates by decreasing world surface area, breaking ties by owner ID. If an entire placement cannot fit, skip it and continue. The accepted ranges and their masks enter the signature. A mesh with 65,535 or more vertices or components is ineligible. Every index is checked before conversion. The reserved 16-bit value 65,535 denotes projection.
* Within a placement, every triangle in an index-connected component takes the same path. Select a curved component only when every edge measures at most two sample intervals in world space. Flat components keep the projected texture. Protect large imported draws from losing their cluster simplification. Exclude moving, masked, skinned and ambiguous multi-material candidates. Seam joins require paired opposite edges and compatible normals. Collapse a zero-length edge only within its own generated mesh.
* Allocate the complete draw range. Trace only selected roots. Projected vertices carry zero weights and no receiver ID. Validate both states on restore. The file key includes stable shape or asset identity, transform-dependent positions, normals, topology, mask and the sampling policy. Memory addresses are only for runtime matching.
* A covered endpoint can move on its own edge only after an exit hit from inside a different solid. Limit the move to one quarter of a sample interval and 5 cm, with a 1 mm outward ray offset. Keep the original vertex address and fail closed on ambiguity. The trace key includes the relocation parameters. Radiance alone never determines whether a point is inside geometry.
* Versions through 29 keep their original layout rules. The version field rejects newer files in older readers. New keys invalidate both draft version 30 checkpoints and completed tiles before lookup.

For CSG, subdivision eligibility follows the edges of the final Boolean output. A long edge needs a unique reversed mate within the same material. Broad triangles, unmatched rims and ambiguous edges stay projected. New vertices interpolate normals in canonical endpoint order. A split must preserve the original geometric winding. Earlier caches retain their original eligibility rules.

The projected lookup uses the same tie break on the CPU and GPU. A receiver on a diagonal can try another tied direction if the first has no support. A failed depth check stops the search. The contact filter checks the geometry, visibility and sheet agreement of taps that can be interpolated together. An exposed dark measurement remains valid. The Carver filter combines the contributions from both sides of a compatible chunk edge before normalization. It never uses a repaired result to fill another gap.

### Checking the bake

**Lit → Indirect Lighting → Bake Reconstruction** shows which samples reach the screen. Check it alongside Lit. A valid sample can still have incorrect energy. An intentionally dark surface may be correct. Changing the number of paths affects noise and cannot supply a missing receiver.

Run the Release tests matching `35S*` for independent checks of rotated geometry, overlapping solids, closed rooms, placement order, mismatched scales, UV seams, curved and flat components in one draw and adjoining chunks. The staged test requires a copy of the level and layout under `build/Release/LightingChecks/<level>35S.*` and `CARVER_CHECK_35S` set to the level name. It bakes or restores a staged cache, reloads it and compares the packed data. The scene files are read only.

### Inspecting probes

**Lit → Reflections → Probe Placement** shows the capture points, influence spheres and boxes, area labels, clearance failures and counts of covered surfaces. Choose a probe to isolate its outline. Gold indicates a placed probe, cyan a room, purple a passage and white open air. Use **Probes Only** to inspect the capture without screen reflections.

Placed probes have priority. The worker checks at most 192 candidate samples and fits each face using the median of five distances. A support check around the floor rejects narrow ledges. The visibility graph estimates connected areas. Greedy selection rewards previously uncovered visible surfaces, especially smooth or metallic ones. The current placement and storage budgets are described below. Coverage is estimated from sampled points. Thin openings and regions with no candidates can still be missed.

### Release checks

The 1080p offscreen checks used a desktop RTX 4070 SUPER. Culling remained enabled and the GPU reported zero cluster overflows. These checks exercise individual cameras. They do not establish laptop frame rates or error-free coverage of a level.

| Level | Spacing, paths, bounces | Terrain faces with weak projected coverage | Terrain chunks passing the LOD test |
| --- | --- | --- | --- |
| Main | 32 cm, 512, 3 | 3,196 of 46,797 | 122 of 126 |
| Test | 64 cm, 512, 3 | 566 of 73,711 | 91 of 105 |
| Beacon Crag | 78 cm, 64, 3 | 231 of 11,108 | 8 of 22 |

Weak coverage checks the projected lookup at the triangle center. The displayed surface can still have a valid vertex sample. The Main chamber and Test passage captures showed no missing or rejected pixels in Bake Reconstruction. The Test bore capture had zero missing pixels and 231 depth rejections at the far left, outside the bore. Keep that rejection visible until a compatible surface can be established. Filling it indiscriminately risks light leaks.

All twelve tree crowns received vertex coverage in Beacon Crag. The diagonal panel at camera (-3, 1.52, 4), yaw 0 and pitch -6, exhibited unstable projection. Three 26 by 26 pixel patches centered at (1100, 322), (970, 661) and (979, 610) changed from 1,025 missing samples to zero. The earlier and later captures used different bounce counts, so this compares lookup validity only. The test used the same 78 cm spacing. The saved tile reload checks compare all packed bytes for each level.

The current system combines projected pages with bounded vertex sampling. Complex folds and multiple surfaces sharing a projection can still exceed the available layers. Testing a continuous surface parameterization, padding, visibility across chart boundaries and LOD correspondence is the next step for those cases.


## 35W and 35X. UV-free indirect lighting

Carver uses projected world-space samples and values at the vertices of the original surface. Both store indirect light separately from material color. No mesh unwrap or second UV set is needed. A different LOD can reuse the bake while it meets the lighting error test.

1. Decode each tap into linear light before interpolating. Interpolating log values exaggerated dark corners when a black endpoint sat next to a bright one.
2. On new CPU path bakes, sample reflected sun on up to three bounces alongside cosine directions. Use the same shortlist at subsequent vertices, rebuilding the sampling cones and testing actual visibility each time. Weight competing estimates together. Sky, local lights and emission retain their own estimators. A guided path can cost extra rays. A missed opening remains accessible to ordinary sampling.
3. Filter uncertain Carver vertex lighting along compatible mesh edges. Share seam endpoints. Check visibility and protect contacts, distinct sheets and sealed rooms. A black sample alone is insufficient evidence of an error.
4. Use the same traced endpoints on bends at every LOD. Flat, well-supported fine surfaces can use the projected field. At incompatible depth layers, seams, contacts and coarse geometry, the shared vertex lighting provides continuity. A copied tap must pass checks on both sides of a depth-band or tile boundary.
5. Match the projected-to-vertex transition on both direct and clustered draws. For every dropped Carver vertex, compare each original light band and accessibility against the replacement triangle. Carry the largest error to coarser parents. The GPU delays or rejects a cut when that replacement would change the light too much. The original geometry stays available for shadows. These CPU checks and the extra indices share the existing 4 MiB limit.
6. Run the Release tests matching `35W*,35X*` for interpolation, convergence, a small opening and its sealed control, curved geometry, thin barriers, adjoining depth bands and reflection coverage. For Main, compare the same camera and lighting with cluster rendering enabled and disabled. **Lit → Bake Reconstruction** distinguishes vertex shading from projected lighting.

Existing compatible bakes can be opened. Select **Indirect Lighting → Path Traced → Bake lighting** once for the updated sampling and filtering. A previously saved bake keeps its old lighting until replaced. The new bake uses a distinct cache revision. Layout, path settings and sampler changes invalidate checkpoints. Filtering adjustments can reuse compatible raw samples. The tile planner retains its 96 MiB working limit, including the guide.

### Automatic reflections

Carver tests a 6 m world grid near surfaces. Sites need air, clearance and a visible surface. Nearby sites can share a capture. The spherical influence radius is 9 m. Placed probes and fitted passage or room volumes can use boxes. All shapes still sample 32-pixel cubemap faces with filtered roughness levels and hit depths.

**Lit → Reflections → Probe Placement** reports spacing, reach and actual capture storage. A reached chunk has a visible sample. That does not guarantee that every part of the chunk can see the same capture. Check **Probes Only** at the surface in question.

The current 16 MiB field budget fits up to 127 captures including a spatial index. The GPU allocates according to actual count. Above eight captures a 16³ grid selects possible influences. The shader checks visibility for up to four automatic candidates and blends up to two captures, with placed probes taking priority. Occlusion, exhausted memory or an empty candidate set can still leave a surface using the fallback. Existing memory headroom checks apply during upload.

### Checking reflections on dark passages

A baked surface can be correct in **Lit → Indirect Lighting** and still pick up light from a reflection probe around a corner. **Probe Coverage** shows the amount of influence. Two different captures can both have full influence. Compare the complete Lit frame with a second frame that omits captures to isolate this problem.

Carver uses the smooth surface normal to rank automatic probes before testing their depths. The visibility test ends at the receiver. A broad reflection on a baked surface uses local indirect brightness to limit light from brighter automatic captures. Each capture stores its mean luminance in the unused alpha of the coarsest +X texel. Mirror depths, authored priorities, the GGX colours, the 16 MiB cap and the GI cache format stay unchanged. Existing lighting can be loaded directly.

For the Main regression, copy `levels/main.scene.json` and `levels/main.carver.json` to `build/Release/LightingChecks/MainPassage.scene.json` and `build/Release/LightingChecks/MainPassage.carver.json`. The offscreen checker looks one directory higher for the caches. Copy the matching `levels/main.scene.json.lighting` and `levels/main.scene.json.lighttiles` to `build/Release/MainPassage.lighting` and `build/Release/MainPassage.lighttiles` respectively. The reference scene has a chrome sphere beside the mannequin. The first camera sees the passage from outside the cave shell. The second is inside the bend. The test expects the original framing at 1080p. Use identical settings for both members of each pair. Check 17 waits for the captures to become resident and renders Lit. Check 16 remains the coverage view.

```powershell
$exe = 'build/Release/bin/CarverEngine.exe'
$scene = 'build/Release/LightingChecks/MainPassage.scene.json'
foreach ($mode in 1,17) {
    & $exe $scene --offscreen --hide-ui --tile-clusters --frames 60 --tile-check $mode --camera '9.1,7.3,-0.4,-2.5,-22' --carver-debug nooverlay --screenshot "build/Release/outside$mode.bmp"
    if ($LASTEXITCODE) { throw 'Outside check failed' }
    & $exe $scene --offscreen --hide-ui --tile-clusters --frames 60 --tile-check $mode --camera '11.4,1.9,-8,-20,0' --carver-debug nooverlay --screenshot "build/Release/inside$mode.bmp"
    if ($LASTEXITCODE) { throw 'Inside check failed' }
}
python scripts/check_passage_probes.py build/Release/outside1.bmp build/Release/outside17.bmp build/Release/inside1.bmp build/Release/inside17.bmp
```
