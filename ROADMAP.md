# Carver Engine roadmap

## Current integration order

Start at [STATUS.md](STATUS.md) and [TASKS.md](TASKS.md). Run `Carver.cmd brief` for live checkout and test context.

1. Set up the shared workflow, verify recovery and consolidate with a single integrator.
2. Reproduce and fix the six regressions. Check old levels before Landmass and Water land separately.
3. Establish explicit game roots and pass two-project Grass and GLB import. Address authoring limits individually.
4. Prove the static game target, then one end-to-end component with Logic Board permissions.
5. Review evidence before expanding the registry, packaging formats or runtime migrations.

The older milestones below remain as the development record. See [DECISIONS.md](DECISIONS.md) for current scope.

## 38 — Davy Jones’ Locker surface detail

[Locker setup and checks](assets/textures/locker/README.md#checking-38a-and-38b). Source changes are ready for build and visual validation.

- **38A** — Screen-space adaptive subdivision with displacement bounds, shared edge samples, transition triangles and GPU displacement for the visible terrain. Check the Hub 1 seam regression, grazing views of the Salt drift entrance, motion across detail thresholds, GPU submission and direct fallback.
- **38B** — Higher-resolution streaming for small terrain material sets and continuous rock variation. Confirm complete residency and unchanged silhouettes as pages arrive. Compare Scene and Laptop at 1920 × 1080. Check peak memory and the 33.3 ms laptop target.

- **38C** — [Displaced shadows](assets/textures/locker/README.md#checking-38c). Validate the receiver plane, height-field self-shadowing, nearby casters, shadow cache updates and the 1080p laptop frame budget. Build and playtest pending.

## 37 — Carver and CSG production tools

**Current status** — The first implementation spans all twelve rows. Everything below remains open until built and verified. Use the [editing guide and AlpineStudy walkthrough](PRODUCTION_TOOLS.md) to try the controls. Follow this order for remaining work. Keep the [terrain contract](TERRAIN.md) for existing levels. Phase 36 stays paused.

| Order | Phase | Milestone | First implementation awaiting validation | Remaining work includes |
| --- | --- | --- | --- | --- |
| 1 | [37A](#37a-precision-editing) | Build to exact dimensions | Geometry snapping, workplanes, section views, measures, sizing, pivots and Arrange | Cross-tool gesture and picking checks, large-mesh snap cost |
| 2 | [37L](#37l-reliable-editing-and-recovery) | Recover one consistent level | Staged file pair, two backup slots, bounded undo deltas | Background saving, failed-build recovery and fault testing |
| 3 | [37B](#37b-csg-architecture) | Revise a gatehouse with local cutters | Outline editor, extrude, wedge, roof, revolve, sweep, wall, clip, cut groups, stairs and arrays | Face bridging, persistent generated assemblies, face identity through topology changes |
| 4 | [37D](#37d-ordered-terrain-layers) | Compose independent mountain layers | Ordered layers, explicit support, bounded ridged relief and height bounds | Sparse source pages, dependency masks and incremental tile reuse |
| 5 | [37C](#37c-volumetric-sculpting) | Sculpt cliffs and caves | Object and world fields, live stroke preview, bracket sizing, curvature smoothing, workplane leveling, strata, implicit stream-power incision and talus transport | Pinch, relax, reusable stamps, topology changes and drainage across forms |
| 6 | [37E](#37e-shared-splines) | Drive a road and its details | Shared sampling, Bézier offsets, section and bank controls, path arrays and scatter exclusion | Branches, junctions, linked retaining walls and bridge transitions |
| 7 | [37G](#37g-materials-and-alpine-lighting) | Blend rock, snow and ice | Triplanar granite, strata, scree, cliff and snow masks, height blending, drag painting, Lit diagnostics and one volumetric cloud layer | Photographic material review, additional biomes, layered weather and lighting checks |
| 8 | [37F](#37f-local-resolution-and-mesh-quality) | Refine silhouettes locally | Sparse columns, half-size terrain and path detail, local half and quarter cells for sculpting, mixed-resolution transitions and base fallback | Verify topology, collision, fallback and edit cost in both meshers |
| 9 | [37I](#37i-reusable-assemblies) | Reuse and link fortress parts | Level-local linked copies, remapping, inherited properties, override preservation and detach | External definitions, relationship constraints and explicit override conflicts |
| 10 | [37H](#37h-procedural-dressing) | Dress the valley | Seeded scree and static meshes, painted masks, exclusions and standalone scatter from coarse regions | Ground contact across LODs, cell-local regeneration, exceptions and collision and shadow policies |
| 11 | [37J](#37j-world-validation) | Locate construction problems | Focusable reports and CPU validation of starts, paths, assets, links and brushes | Combined navigation, entrance and stair traversal, lighting and residency reports |
| 12 | [37K](#37k-regions-streaming-and-cooking) | Traverse a large mountain | Editor and CLI cook, standalone coarse cover, asynchronous detail and collision, eviction and saved static probes | Long traversal, memory pressure, dependency streaming, proxy editing and regional lighting |

**First scene** — [AlpineStudy](levels/AlpineStudy.scene.json) and [its Carver layout](levels/AlpineStudy.carver.json) use local refinement on the summit and approach trail, procedural cliff materials and moving clouds. See the [terrain methods](PRODUCTION_TOOLS.md#where-the-mountains-come-from) and [streaming instructions](PRODUCTION_TOOLS.md#run-with-streamed-terrain). The full fortress route and photograph comparison below remain acceptance criteria.

### Acceptance scene

Build **one editable mountain and fortress**. A winding road crosses a forest and a ravine bridge, reaches the gatehouse, then connects the interior to underground chambers and a cliff exit. Change the ridge and move the gatehouse after dressing the level. Foundations, openings, passage, road grading, trims, exclusion masks and collision must follow their explicit links. Keep Carver volumes and CSG solids independently editable.

[Alpine photograph supplied as the visual target](docs/references/alpine-mountain.png) · Reference only. Keep a clean valley sightline clear of the fortress. Save the camera poses, field of view, time of day, exposure and seed with the scene. Capture native 1920 × 1080 Lit views without overlays.

- [ ] **Valley panorama.** Match the distant layered summit, snow shelves, blue shadowed gullies, warm bare foreground and receding ridges. Keep snow detail in sunlight and legible rock in shade. Check clouds passing in front of and behind peaks, atmospheric depth and stable distant shadows.
- [ ] **Cliff traverse.** Move sideways past a broken skyline, stratified ledges, fissures, snow pockets and an undercut. Check parallax, real silhouettes and contact shadows from both directions, also in grazing light. No projected reference photo or single-view backdrop.
- [ ] **Boot height.** Walk from individual stones and gravel to exposed fractured rock, ice and the cave threshold. Check scale, roughness, normal detail, surface contact and repetition. Enter the cave and look back outdoors.
- [ ] **Playable route.** Traverse the full road, bridge, interior and cave in both directions, fly back to the summit, teleport, edit, undo, save and reload. Compare the same views across detail changes, cold loads, warm runs and forced allocation failures.

### Laptop and memory contract

- Target **1920 × 1080 at 30 fps** (33.3 ms per frame). Record laptop model, quality, median, p95 and p99 frame times, CPU/GPU breakdown, edit-to-preview delay, cold-load hitches, peak memory, evictions and fallback counts. Report measured results separately from targets.
- Preserve existing guards. Terrain currently allows **4,096 chunks / 96 MiB retained mesh**, cluster detail has **4,096 records / 4 MiB index budget**, static GI has **4 MiB / 40 reads** per gather, and GPU allocation checks keep **10% headroom** and a **256 MiB single-request ceiling**. Account for scratch, workers, staging, undo, backups and overlapping replacements. Keep the CPU fallback and the last complete render and collision state on failure.
- GPU cluster LOD saves work after extraction. A 512 × 512 × 128 m box at 25 cm with 32-cell chunks would enumerate 65,536 chunks before margins. Introduce sparse source tiles and conservative height bounds in 37D, transitions in 37F and residency in 37K. Never increase the global grid density to obtain a detail shot.
- Use geometry for ridgelines, ledges and large fractures, instancing for detached rock, and scale-aware materials for grain. Check cost with the actual lighting, fog, shadows and reflections enabled.

### 37A Precision editing

- [ ] Share vertex, edge, midpoint, face, surface and grid snapping across placement, gizmos and face handles. Show the target and pinned face. Ctrl temporarily inverts snapping.
- [ ] Set a temporary work plane on any face. Add top, front and side orthographic views, numeric viewport dimensions and measurements for distance, angle, elevation and slope.
- [ ] Align, distribute, mirror and repeat duplicates. Choose transform origin and custom pivot. Support isolate, hide, lock and section planes with matching picking.
- [ ] Keep W/E/R, Alt-drag, Shift/Ctrl multi-selection, Escape cancellation and one undo per gesture consistent. **Check** by fitting a stair and doorway against a sloping cliff, aligning mixed objects, resizing one face and inspecting the interior in section.

### 37L Reliable editing and recovery

- [ ] Commit matching scene and Carver files as one recoverable revision. Stage, validate and keep bounded backups in the background. Recover after interrupted writes without mixing generations.
- [ ] Use incremental undo with a byte cap across mixed edits. Keep the last good mesh, collision and authored data on rejected or failed builds. Show why an edit failed.
- [ ] **Check** a mixed edit, undo and redo, failed second write, interruption between replacements, corrupt newest backup, budget exhaustion and restart. Verify the previous complete pair or the complete new pair loads.

### 37B CSG architecture

- [ ] Draw an arbitrary polygon, extrude, inset, clip at an angle, hollow to a specified wall thickness, shell, bridge faces, sweep a profile and revolve it. Include wedges and roof slopes.
- [ ] Generate straight, curved and spiral stairs plus linear, radial and spline arrays with bounded output. Preserve face identities, selected bevels and material edits on regeneration.
- [ ] Add ordered local Boolean groups independent of Outliner folders, selection groups and runtime parents. **Check** overlapping rooms. A gatehouse door cutter affects only its own group after reorder, move, duplication, reload and undo. Check picking, collision and lighting against the result.

### 37D Ordered terrain layers

- [ ] Support an ordered stack of landmass, western ridge, summit plateau, erosion, sculpt, mountain road, cave network, entrance cuts, cliff detail and materials. Chambers remain optional. Preserve legacy order on load.
- [ ] Give layers stable IDs, explicit dependencies, enable, visibility, lock, strength, masks, falloff, duplicate and reorder. Rebuild only affected bounds, borders and dependent outputs.
- [ ] Separate field definition from extraction stride. Index world-aligned elevation tiles with min/max bounds and sparse volumetric overrides. Give each surface one owner. **Check** moving the ridge updates the linked pad and tunnel without rebuilding an unrelated valley or changing shared border samples.

### 37C Volumetric sculpting

- [x] Implement sparse object edits before composition and world edits after composition. Raise, lower, inflate, deflate, flatten, plane, terrace, noise and smooth operate on fields. Fill and cut retain explicit volumes.
- [x] Carry object strokes through uniform and per-axis scaling, including one-sided primitive face drags. Keep world strokes fixed and preserve generated mountain relief during resize.
- [x] Reproject strokes on upright mountain seed and relief edits and on one unambiguous compound member at a time. Preserve original samples and keep world strokes fixed. See [supported changes](PRODUCTION_TOOLS.md#keeping-detail-when-the-surface-changes).
- [ ] Add pinch, relax, reusable stamps and controlled remapping for changed topology, blended joins and bent paths.
- [ ] Verify [the AlpineStudy sculpt workflow](PRODUCTION_TOOLS.md#alpinestudy-visual-check) at 1080p, including object duplication, world joins, save and reload, collision and small-brush detail.
- [ ] Shape directional fractures, strata, glacial gullies, talus aprons and wind-scoured snow with deterministic masks, erosion and drainage. Preserve caves and overhangs beneath surface work.
- [ ] **Check** a stroke longer than 64 stamps across four tiles. Hold `[` and `]` during the stroke, cancel a preview, then repeat and undo as one action. Shift-drag over a ridge, vary the layer strength and reopen. Verify the tunnel roof, cliff silhouette and drainage across the borders.

### 37E Shared splines

- [ ] Use common point editing, distance and frame sampling for roads, underground paths, passages, chamber and passage walls, boundaries and sweeps. Preserve old curves. Add Bézier handles, curvature, per-point width, roll and cross-section, reusable profiles, banking and maximum slope.
- [ ] Grade continuously against terrain. Support branches, junctions, bridges and tunnel transitions. Drive dirt paint, drainage, retaining walls, posts, rails and vegetation exclusion from one path.
- [ ] **Check** moving one road bend across a ravine and into a tunnel updates all outputs. Include tight corners, coincident points, spacing, slope violations, undo and output limits.

### 37G Materials and alpine lighting

- [ ] Blend sparse world-space terrain weights continuously across triangle, tile and LOD boundaries. Use bounded triplanar layers without authored terrain UVs. Include grass, dirt, gravel, rock, mud, sand, snow, ice and moss with albedo, normals, roughness, height, scale and tint.
- [ ] Combine elevation, pre-detail slope, curvature, concavity, orientation, exposure, moisture and proximity to paths and water with paint overrides. Break up repetition at multiple scales. Expose masks, normals, roughness and residency in Lit. Preserve CSG projection alignment, scale, rotation, texture lock and trim sheets per face.
- [ ] Match visible diffuse materials to GI and reflection capture. Share sky radiance, sun direction and exposure. Add bounded aerial perspective and layered cloud occlusion for distant peaks. Retain resident fallback texture data on eviction.
- [ ] **Check** the slate and talus transition across adjacent chunks, LODs, baked lighting and recooked regions. Check sheltered snow, exposed ridges, overhangs and wet rock against the photo. Cross the snow line, evict detail pages, change sunlight and compare the Lit, reflected and indirect result.

### 37F Local resolution and mesh quality

- [x] Implement bounded local 2:1 transitions down to quarter cells for sparse sculpt edits. Preserve edited vertices during mesh simplification and account for old and new footprints on moves and undo.

- [ ] Refine by projected error, curvature and explicit local detail volumes. Example spacings are 1 m distant, 50 cm general, 25 cm playable, 12.5 cm entrance and 6.25 cm in a tightly bounded feature. Select feasible tiers within the existing limits.
- [ ] Keep coarse parents resident, balance adjacent levels 2:1 and use shared samples and watertight transition faces for both meshers. Preserve sharp features and smooth joins. Simplify planar regions. Tune collision independently and diagnose slivers, degenerates and thin surfaces.
- [ ] **Check** an oblique ridge, cliff lip and tunnel spanning several boundaries. Force mixed LOD, rapid movement and a failed fine allocation. Reject gaps, duplicates, lost entrances, lighting discontinuities and unsafe collision swaps.

### 37I Reusable assemblies

- [ ] Link definitions containing Carver modifiers, CSG solids and cutters, meshes, lights, materials, splines, actors, Logic Boards and fragments. Preserve typed instance overrides by stable member ID through updates. Support nesting, detach, remapping and explicit conflicts. Reject cycles.
- [ ] Connect a fortress foundation to a terrain pad, doorway to excavation, frame and trim, passage to cave and vegetation masks to footprints. Rebuild dependents only.
- [ ] **Check** gatehouse, tower, bridge, dungeon room and staircase instances. Change a shared opening, preserve local materials and lights, move one instance, delete a referenced member and verify no links silently retarget.

### 37H Procedural dressing

- [ ] Scatter scree, boulders, trees, vegetation and ground debris by seed and cell with spacing, collision, slope, orientation, random scale and yaw. Support include/exclude paint, manual overrides and local regeneration.
- [ ] Use spatially partitioned GPU instances with cluster culling, LOD, distance thinning, shadow budgets and per-asset collision choices. Keep small stones out of the actor list.
- [ ] **Check** the close foreground, treeline and road edges after reload, neighboring cell edits and a route change. Verify stable placement, no duplicates, no blocked doorways and a bounded instance count.

### 37J World validation

- [ ] Check the combined terrain, CSG, mesh and collision result with player dimensions. Report reachability, blocked entrances, step height, slopes, headroom, floating and intersecting geometry, missing collision or materials, invalid Booleans and broken references.
- [ ] Report lighting gaps, excessive density and memory pressure per region. Make issues selectable with focus and rerun. Expose the same checks headlessly with actionable output and a failure exit code.
- [ ] **Check** deliberately broken cave, stair, bridge and assembly examples. Repair each from its report and verify unaffected regions stay clean.

### 37K Regions, streaming and cooking

- [ ] Partition authored data by region with lightweight unloaded proxies. Cook dependency closures separately from editable sources. Stream render, collision and saved regional lighting under bounded I/O, worker, upload and residency budgets. Camera movement must never trigger a bake.
- [ ] Pin coarse coverage and nearby collision until replacements are complete. Cancel obsolete work and reject stale revisions. Handle teleports, missing pages and allocation failures.
- [ ] **Check** the entire acceptance route at speed in both directions, restart from a cold cache and revisit repeatedly. Verify bounded memory, identical seams and stable collision. Feed the cooked result into the separate shipping gate.

## Continuing work

- **36 Shipping remains paused.** Keep existing surface lighting and cache compatibility. Traditional terrain lightmap UVs remain outside the plan.
- [Static probe GI](STATIC_PROBE_GI.md) saves the method, settings and matching per-level caches. Check manual and automatic refresh, reflection-only refresh, common triangle classification and relocation, thin walls, cracks and support in Main Chamber B, Test Chamber 9 and Beacon Crag. Track Sponza performance separately. Dynamic updates remain deferred.
- Keep gameplay, AI, rendering and packaging work below visible. The numbered editor and rendering history records earlier work. The table above sets the active implementation order.

## 32 — Animation
A. Per-component playback clocks, restart, pause and rate.
B. Bind measured Character Movement to typed animation inputs through Logic Board.
C. Editable pose graph and transition rules.
D. Idle / walk / run blend space, transitions and preview.
E. Clip markers, gameplay events and named bone sockets.
F. Root displacement through character collision, with authored and in-place alternatives.
G. Layer masks, aim offsets and two-bone IK.
H. Bounded GPU skinning and identical pose evaluation across preview, game and shadows.

Acceptance: Mannequin goes idle to walk to run and back through board wires. Verify independent instances, wall blocking, loop events, moving attachments and lighting. No physical rendering without authorization.

### Current checkpoint

[Mannequin setup and implementation limits](ANIMATION_BOARD.md). The first pass covers A–H. CPU checks cover imported and pinned Mannequin assets, logic binding, transitions and markers. GPU shaders compiled offline. Open validation includes hardware, camera-relative body placement, player collision, socket alignment and laptop memory. Follow-up scope includes arbitrary pose wiring, multiple socket and event tracks, terrain IK and complete material preview.

## 33 — Gameplay foundation
[Try the example door and cup](FRAGMENTS.md). First implementation through 33F.2G. Validate the editor and gameplay on hardware separately.

- [x] 33A. Bounded spawn and destruction with stable runtime slots.
- [x] 33B. Typed calls, returns, queued events and named event fields.
- [x] 33C. Attached and inline Logic Board fragments.
- [x] 33D. Linked definitions, binding and call checks, private variables, per-field overrides, protected conflict handling and a native interaction callback.
- [x] 33E. Segment queries against world collision and actor boxes, channel filtering, hit positions and normals, movable prop forces and impulses.
- [x] 33F. Shared interaction request, nearest target, carry and release, playable door and cup assets.
- [x] 33F.2A–G. Action edges, branch, component lookup and transforms, line trace, shared typed events, attachment and physics controls, authored Player Interaction and example door/cup. [Rebuild the examples](FRAGMENTS.md).
- [x] Jolt props in Play. Box compounds, axis constraints, fixed rotation, forces, impulses and simulation switching.
- [ ] 33G. Collections, structs, tags and data assets.
- [ ] 33H. Live debugger, watches, execution traces and breakpoints.
- [ ] 33I. Timers, cancellable latent actions and asynchronous fragment calls.

### Follow-up validation and limits
- Verify camera rig and controller alignment, interaction reach, event layout and prop collisions in Play.
- The native hook accepts interaction requests. General native fragment registration, capability priorities, arbitrary dependency cycle diagnostics, automatic reconciliation of locally rewired graphs and asynchronous results remain open.
- Validate physical props against moving doors, character contact and high-speed throws. Legacy trigger Interact events retain their original independent behavior.

## First playable demo gate

Build a single level with a start, a cup or weight puzzle, an exit door, a completion condition and a reliable reset. Test two independent instances and repeated restarts. Add interaction prompts, basic audio feedback and pause/restart controls. For a build someone can run without the editor, verify the standalone entry point and cooked asset dependencies on a clean laptop. AI, durable saves and multi-level travel depend on the demo design.

## 34A–C — Carver terrain and battlefield layout

See the [terrain and primitive editing guide](TERRAIN.md). The earlier [Three Knolls](THREE_KNOLLS.md) study remains available separately.

- [x] 34A.1. Independent landmasses with editable footprints, elevations, taper and noise.
- [x] 34A.2. Surface paths with bounded cut, fill and combined grading, plus solid treads and standalone Carver fills without a chamber.
- [x] 34A.3. Cross-sections, per-point profiles, shoulders, banking and material slots.
- [x] 34A.4. Cave composition, collision, incremental rebuilds and bounded mesh publication.
- [x] 34B. [Bob-omb Battlefield graybox](BATTLEFIELD.md) from the supplied references, including the Carver spiral. [Route map](BobOmbBattlefield.svg).
- [ ] 34C. Verify traversal, spawn sightlines, the ascent and recovery routes.
- [ ] Playtest and approve the layout before adding gameplay. Any C++ change needs prior approval from both the user and Fable.

## 34 — Game systems
Spatial sound, UI and widgets, persistent saves, game mode, level transitions, input remapping and settings. Expose capabilities to fragments.

## 35A-I. Level editor, asset dependencies and runtime parenting

- [x] 35E. Resolve active mesh dependencies on load, level changes and actor edits inside the existing budgets.
- [x] 35A. Shared viewport and Outliner selection, hover, overlap cycling and box selection.
- [x] 35B. Mixed transforms, duplicate drag, deletion and paired undo.
- [x] 35C. Editor grouping, folders and parenting. Battlefield CPU coverage includes mixed duplication and save/reload.
- [x] 35D. Explicit [Carver world backgrounds](TERRAIN.md) with legacy compatibility.
- [x] 35F.1. Shared parent transforms, cycle checks, world and relative controls.
- [x] 35F.2. Parent-first Play updates with standalone meshes, lights and fog.
- [x] 35F.3. Dynamic light classification and undoable child mobility promotion.
- [x] 35F.4. Physics and Logic Board attachment operations. Run [SmokeTest.cmd](SmokeTest.cmd) for headless Play coverage.
- [x] 35G. [Surface Path Alt-drag and selective bevels](TERRAIN.md) for CSG, Carver and terrain. CPU regression cases use the 35G prefix.
- [x] 35H. [Segmented bevels](TERRAIN.md) and viewport picking after tool, selection and Play transitions. CPU regression cases use the 35H prefix.
- [x] 35I. [Numbered Outliner operations](TERRAIN.md#outliner-order) for Carver and CSG. Additive and Subtractive terminology. CPU coverage for old layouts, incremental builds, order and undo.
- [ ] Inspect spotlight shadows and mist in [PlatformSmoke](levels/PlatformSmoke.scene.json) on hardware.
- [ ] Visual check of hover and drag behavior, point editing and editor responsiveness on the laptop.

### Editor and rendering history and open checks

The laptop currently runs most of the engine at 1080p around 30 FPS according to the user. Treat 33.3 ms per frame as a working budget. Check busy scenes and edit hitches separately. Keep the existing memory limits. [Terrain controls, diagnostic legend and code map](TERRAIN.md).

- [x] 35J. Direct path handles and point-specific editing. Bevel button beside Scale with Ctrl+B, V or unbound. Test cancellation, point limits and copied overrides.
- [x] 35K. Preserve matching additive box and cylinder top planes across overlaps. Keep separate side blends and ordered cuts.
- [x] 35L. Prefer better triangle pairs, skip zero-area faces, simplify planar interiors with locked borders, and preserve mixed material ranges. Compare raw, final and field samples across edits, undo and full rebuilds.
  - [x] **Lit > Geometry > Cluster LOD** reports actual full, coarse, unavailable and bypassed geometry. Freeze frustum, LOD and occlusion for inspection. Screen-depth occlusion works at any size of the view and of the object.
  - [x] Spatial leaves with two GPU-selected parent levels within eligible terrain material runs. Cutout, sorted glass, ordinary model slots and single shadow commands use indirect draws where supported.
  - [ ] Hardware check of cluster splits, mixed painted slots, cutouts, transparent ordering, shadow attribution and frozen frustum cuts on wide and laptop viewports.
- [x] 35M. Validate a separate collision index reduction, reuse unchanged Jolt static bodies, and show triangle totals and reuse in Cave Stats. CPU tests include seams, a sloped path, a step, a ledge, a cutout and moving attachments.
- [ ] 35N. Compare shadow banding against raw visibility. Tune world-stable sample placement without increasing tap count or compromising PCSS and receiver-plane correction. Test stationary and moving cameras at 256-pixel local shadow resolution.
- [x] 35O. [Offline CPU path-traced diffuse lighting](OFFLINE_LIGHTING.md). Keep the interactive surfel preview. Trace material hits at fixed surface resolution for final quality, then verify that storage and display preserve the result.
  - [x] 35O.0. Bound static geometry before launching the solver. Share repeated mesh data, page unique terrain and include final CSG in the cost report. Recheck the Battlefield counts and exercise an oversized fixture.
  - [x] 35O.1. Manual CPU bake with hit-material evaluation, emissive area sampling, shadowed lights and multiple diffuse bounces. Compare at matching preview locations and against an independent patch integral.
  - [x] 35O.2. Opt-in fixed surface tiles, capped CPU batches, checkpoint resume and automatic validated reload. Battlefield fits at 65 cm.
  - [x] 35O.3. Lit comparisons for raw, filtered, packed, displayed, density and variance. CPU seams, thin walls and moving-door invalidation. [Desktop 1080p measurements and limitations](OFFLINE_LIGHTING.md#battlefield-20-december-2026).
  - [x] Save Approximate or Path Traced per level, show active lighting and keep edits to the next bake separate. [Lighting guide](OFFLINE_LIGHTING.md#pick-one-surface-lighting-result).
  - [x] Bounded CPU workers, improved low sky visibility, depth-aware interpolation and spare atlas space for fine relief. CPU coverage tests for Main and Sponza.
  - [x] Curved Carver surfaces. [Main receiver checks](OFFLINE_LIGHTING.md#curved-carver-surfaces) cover coarse grid lookup, parallel steps, stacked layers, legacy cache reads and sample preservation.
  - [x] Imported static mesh clusters in the GPU visibility and LOD passes. This includes static actor mesh components, transformed bounds, whole-slot fallback, full-resolution shadow leaves and a comparison switch. [Sponza CPU checks](OFFLINE_LIGHTING.md#imported-mesh-visibility).
  - [ ] Check Sponza on the laptop at 1080p. Compare GPU frame cost, occlusion, seams, material transitions and shadow contact as the camera moves. CSG, moving rigid meshes and skinned meshes still need dedicated validation and support. Deforming meshes need animated bounds and skin-aware simplification.
  - [ ] Follow-up. Verify laptop budget and remaining noise. Separate receiving baked light from shadow casting on static detail meshes. Check coverage on thin props, angled steps, imported foliage and the moving door in Play.

- [x] 35P. [Path traced lighting on curved surfaces](OFFLINE_LIGHTING.md#35p-bake-reconstruction).
  - [x] 35P.1. Blend primary and detail lighting continuously according to sample coverage. Keep valid black samples.
  - [x] 35P.2. Fade taps as their depth approaches the rejection limit. Use the same rules on CPU and GPU.
  - [x] 35P.3. Prioritize gaps, blend across nearby detail cells and filter fine samples with surface and visibility checks.
  - [x] 35P.4. Preserve the baked triangle planes for static receivers. Keep GPU frustum and depth culling.
  - [x] 35P.5. Add Lit → Indirect Lighting → Bake Reconstruction and test Main, legacy caches and boundaries at 1080p.
  - [ ] Verify the laptop in motion. Investigate any residual rejected samples on tight turns without loosening wall separation.

- [x] 35Q. [Stable baked lighting across terrain LODs](OFFLINE_LIGHTING.md#35q-baked-terrain-and-cluster-lods).
  - [x] 35Q.1. Measure coverage and error on the packed lighting that reaches the renderer. Check each terrain chunk on bake and load.
  - [x] 35Q.2. Reserve bounded space in the existing atlas for the original terrain vertices. Trace weak locations and retain valid primary samples.
  - [x] 35Q.3. Repair missing samples along compatible, visible edges. Protect real darkness and match shared chunk borders.
  - [x] 35Q.4. Interpolate mesh lighting where the surface lookup fails. Show it in Lit → Indirect Lighting → Bake Reconstruction. Preserve earlier caches.
  - [x] 35Q.5. Allow GPU cluster LODs on verified baked terrain. Keep full shadow detail and test near and distant views of Main.
  - [ ] Check transitions while moving on the laptop. Static meshes without a validated mapping still use full-detail baked triangles. Inspect the remaining missing samples on Main's chrome sphere separately.

- [x] 35R. [Low-light precision and curved surfaces](OFFLINE_LIGHTING.md#35r-low-light-precision-and-curved-surfaces).
  - [x] 35R.1. Preserve low-energy bounce in the same two texture layers and read earlier completed bakes.
  - [x] 35R.2. Add Bake Precision and Bake Loss to Lit under Indirect Lighting.
  - [x] 35R.3. Spread first-bounce rays across the hemisphere with a progressive sequence.
  - [x] 35R.4. Filter in linear light using variance, surface continuity and visibility. Keep valid black samples black.
  - [x] 35R.5. Blend terrain lighting before a verified cluster simplifies. Check nearby and distant views.
  - [x] Follow-up. Prioritize curved cave interiors when the vertex budget fills. Check Test at both 48 cm and 64 cm, including the tunnel entrance and the smooth sphere.
  - [x] Use the same vertex budget for compact curved static imports. Check the smooth sphere next to the pink box in Test.
  - [ ] Verify transitions in motion on the laptop and evaluate larger imported surfaces separately.

- [x] 35S. [Surface coverage and probe placement](OFFLINE_LIGHTING.md#35s-surface-coverage-and-probe-placement).
  - [x] 35S.1. Verify open space before interpolating across contacts. Check sealed and exposed surfaces separately.
  - [x] 35S.2. Weight the Carver filter by edge distance using a single pass over the original samples.
  - [x] 35S.3. Combine contributions at compatible chunk boundaries. Keep opposing or isolated surfaces separate.
  - [x] 35S.4. Identify connected areas and classify rooms, passages and open air.
  - [x] 35S.5. Prefer uncovered visible surfaces and reflective materials when placing automatic probes.
  - [x] 35S.6. Fit probe bounds and expose the placement checks in Lit under Reflections.
  - [x] Choose sampling per connected component on eligible static meshes and test budget pressure independently of placement order.
  - Deferred under the UV-free terrain plan. Evaluate continuous lightmap charts for broad, folded and multilayer surfaces. Check the same geometry under different tessellations, asset sources, scales and lighting conditions.

### Volumetric fog and passage reflections

- [x] Clip local lights to each ray segment in both fog renderers. Check the side-on spotlight at eight steps with [the 1080p image regression](scripts/check_spot_fog.py) and compare with the numerical reference.
- [x] Keep Lit fog inspections on the selected renderer, except for the dedicated raw depth comparison. Show skipped light entries when a fog cell is full.
- [x] Validate automatic captures along passage interiors using the final geometry. Check the bend from Chamber 9 to Chamber 1 in Test after baking and after loading.
- [ ] Check moving lights, disocclusion at thin silhouettes, overlapping mist and the passage entrance on the physical laptop.

### Rendering performance priorities

The main GPU submission path is in place. See [what runs on each processor](CarverEngine-Laptop-Handoff.md#gpu-submission). These are candidates for measurement on the target laptop.

1. Compare CPU frame preparation and GPU pass times at 1080p. Track typical and slow frames separately, including cold pipeline setup.
2. Reduce shadow work for overlapping local lights. Measure moving casters separately from static views. Preserve full PCSS and receiver-plane correction.
3. Cull empty fog tiles and empty depth ranges conservatively. Preserve thin beams, colored media, glass and lights behind foreground silhouettes.
4. Reuse static scene records and update disjoint dirty ranges. Compare CPU occlusion work with current-frame GPU Hi-Z. Keep CPU visibility for texture demand and fallbacks where needed.
5. Extend cluster coverage to CSG and moving rigid geometry, then validate animated bounds before adding deforming clusters.

## 35 — AI
Navigation from Carver, CSG and mesh collision, dynamic updates, queries, perception and reusable decisions using the same interaction contract.

## 36 — Shipping (paused)
Standalone executable, dependency closure and asset cooking, strip editor, settings, distribution and laptop validation.

## Rendering backlog
Fog history, surfel noise, animated bounds and shadows, material parity in previews, hardware validation. Custom shader permutations deferred.

## Integration references

[First experiments and asset terms](INTEGRATION_STUDY.md) cover bake validation, dynamic probes, character authoring, water and vehicle physics.
