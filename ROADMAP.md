# Carver Engine roadmap

## Lighting experiment

- **Phase 36 paused.** Keep the existing surface bake and its cache format.
- Compare the [session-only static diffuse probe field](STATIC_PROBE_GI.md) with the current lighting in Main Chamber B, Test Chamber 9 and Beacon Crag. Check thin walls, support, memory and 1080p cost before deciding whether to persist it. Dynamic probe updates remain out of scope.


Keep this file at the project root. Advance by playable acceptance checks. Preserve CPU fallbacks, memory limits and the 1080p laptop target.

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

### Next priorities in order

The laptop currently runs most of the engine at 1080p around 30 FPS according to the user. Treat 33.3 ms per frame as a working budget. Check busy scenes and edit hitches separately. Keep the existing memory limits. [Terrain controls, diagnostic legend and code map](TERRAIN.md).

- [x] 35J. Direct path handles and point-specific editing. Bevel button beside Scale with Ctrl+B, V or unbound. Test cancellation, point limits and copied overrides.
- [x] 35K. Preserve matching additive box and cylinder top planes across overlaps. Keep separate side blends and ordered cuts.
- [x] 35L. Prefer better triangle pairs, skip zero-area faces, simplify planar interiors with locked borders, and preserve mixed material ranges. Compare raw, final and field samples across edits, undo and full rebuilds.
  - [x] **Lit > Geometry > Cluster LOD** reports actual full, coarse, unavailable and bypassed geometry. Freeze frustum and LOD for inspection. Limit screen-depth occlusion to the existing 1080p pyramid.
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
  - [ ] Evaluate continuous lightmap charts for broad, folded and multilayer surfaces. Check the same geometry under different tessellations, asset sources, scales and lighting conditions.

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

## 36 — Shipping
Standalone executable, dependency closure and asset cooking, strip editor, settings, distribution and laptop validation.

## Rendering backlog
Fog history, surfel noise, animated bounds and shadows, material parity in previews, hardware validation. Custom shader permutations deferred.

## Integration references

[First experiments and asset terms](INTEGRATION_STUDY.md) cover bake validation, dynamic probes, character authoring, water and vehicle physics.
