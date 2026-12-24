# CarverEngine laptop handoff

## Static GI laptop check

Pull main and run `scripts\build.cmd Release CarverEngine`. Use **World Settings → Indirect Lighting → Method → Static Probes**. Check Main Chamber B, Test Chamber 9 and Beacon Crag at 1920 × 1080. Under **Lit → Indirect Lighting**, use **Static Probe Placement** to inspect sample positions and ray hits. Compare **Static Probe Coverage** and **Static Probe Bounce** at the same camera. See [the test guide](STATIC_PROBE_GI.md) for camera coordinates. The level saves its method and settings. A matching local bake reloads from disk. Turn off **Auto Bake** to edit without retracing and use **Bake Now** to refresh. Saved surface lighting stays intact.

The preview now has **Spacing**, **Rays per probe** and **Bounces** controls. Auto starts at 75 cm, with 96 rays and one bounce. The effective spacing can increase to stay under 4 MiB. Check the smooth sphere beside the pink wall and the cut sphere by the pillar in Test. Use **World Settings → Reflections → Rebake All Reflection Probes** for a capture-only refresh.

Open [AlpineStudy](levels/AlpineStudy.scene.json) with its paired Carver layout for the first terrain study. The [editing guide](PRODUCTION_TOOLS.md) covers controls, limitations and an exact camera pose. The [production tools plan](ROADMAP.md#37--carver-and-csg-production-tools) tracks the first implementation and remaining checks for all twelve phases. Phase 36 remains paused. Check [the roadmap](ROADMAP.md) for current gameplay, editor and rendering work. Keep local imports, including the mannequin, on the laptop. Git omits the import cache, source model catalog, generated lighting and build products. The earlier notes below are historical.

## December 19 baseline

Rebuild after pulling main. Use Lit > Reflections > Captured Faces to see each capture, mip, Carver hit count and lit texels. Probe Coverage shows cyan automatic origins and gold authored boxes. Adding or moving a probe should refresh its capture after editing stops and reuse the lighting solve. The Sponza CPU test reused 10 of 12 captures on add and 11 on move. The hardware path still needs verification.

The user confirmed these open issues on December 19. Earlier entries below describe implementation history and regression checks.

- Fog history during motion and surfel bake splotchiness.
- Per-object shadow casting and Static, Stationary and Movable classifications. Define these with the actor and Logic Board work. Movable props should receive baked lighting without entering the static bake or invalidating it on movement. Decide exactly what Stationary permits before implementing it.
- Hardware validation at 1080p, including frame pacing, memory headroom and stability.

### Proposed next feature work

1. Define actor mobility, bake participation and shadow flags before adding animated components. Test a moving door, player and loose prop.
2. Add skeletal meshes and animation. Carver currently rejects skinned glTF nodes in src/engine/scene/ImportModel.inl. Review GameEngine's assets/AnimationImport, animation/AnimationBuild, AnimatorPose and Clip implementations. Start with one glTF/GLB character, stable skeleton and clip IDs, inverse bind matrices, normalized weights and a bind-pose regression test. Preserve the static import path.
3. Add a skeletal mesh component and preview with clip selection, scrubbing, playback and crossfades. Use bounded joint palettes, animated bounds and consistent skinning in color, depth and shadow passes. Reserve previous poses for motion vectors. Verify indirect lighting on a walking character. Add sockets and animation events to the Logic Board before expanding into state machines, root motion and IK.
4. Continue rendering features with scene anti-aliasing and motion vectors, smooth Carver paint atlas blending shared with the bake, effects such as decals and particles, and improved translucency. Revisit dynamic resolution after laptop validation. Custom shaders and HDR monitor output remain optional.

## Working agreement

- Work in CarverEngine. Cave is the authoring reference and GameEngine is the rendering reference. Desktop paths were C:/Dev/CarverEngine, C:/Dev/Cave and C:/Dev/GameEngine.
- No physical GPU rendering, editor launches, GPU profiling or benchmarks without fresh authorization. A previous GPU crash makes memory safety critical. Use CPU correctness tests, static review, offline DXC and spirv-val. The user does visual testing. Ask before invoking Claude or Fable again.
- Target a 1080p laptop as well as the desktop RTX 4070 Super. The user reports below 40 FPS. Cause is unknown. First establish the exact laptop build, hardware, resolution, active fog path, scene and whether this is editor or play mode. Avoid attributing the slowdown to fog without evidence.
- Preserve local scene, catalog, actor and material changes. Pull main including this document for the latest tracked code, shaders, actors and levels. As described in README.md, Sponza, sphere.gltf and Damaged Helmet source assets are local. To reproduce the desktop imports, copy assets/catalog/*.asset, assets/imported/ and assets/textures/imported/ privately from the desktop, preserving paths, or reimport your local source models. Mips and lighting caches can regenerate. Reconfigure builds locally instead of copying CMake caches.

## Receiver culling, static depth and fog

Reconfigure and rebuild all targets together to include tile_restore. Performance reports unused local faces, static restores and fills. Check a stationary point light with a moving door, then turn the camera across a cube edge and move the light. The atlas preserves original indices. Culling includes glass, probe donor reach, filter radius and the active fog grid. Casters outside the camera remain eligible. Big mesh bounds and fog can keep all faces active.

The optional 1024² base depth cache holds two 512² and eight 256² tiles, at most 4 MiB. It requires telemetry and spare budget. Static changes invalidate the base cache. Dirty views without slots still render this frame. Full PCSS and receiver-plane correction read the combined atlas. No resolution changes or deferred updates.

Both the screen march and the froxel grid clip local illumination to range, forward cone, occupied media and light-grid cells. The renderer integrates up to four angular strata per intersecting lamp and cell interval. The clear distance, height falloff and localized mist affect the contribution. Screen history follows the scattering depth. One history depth still approximates multiple overlapping beams. The packed grid keeps twelve lights per cell and reports dropped entries in Performance. The output is SDR with stable display dithering.

Use Lit > Fog > Local Scattering to inspect the current renderer. The dedicated depth comparison uses the froxel path. [Check the side-on spotlight](scripts/check_spot_fog.py) with the two Test cameras. Add --check-laptop to the supervised capture commands for the 480 x 270 preset, or --check-local-fog for the local scattering inspection alone. Inspect the timing file for the actual path, view number, ray divisor and step cap. Use the Lit captures for the numerical image check.

## Local light investigation

Reconfigure the build to pick up local_bounds.comp.spv and the scene shaders. Rebuild the editor and all shaders together. The frame uniform is now exactly 4,096 bytes, the full SDL slot. Do not mix older binaries or shader files.

The user reports a possible slowdown from local lights. The cause is unconfirmed. Performance > Local lights and isolation has temporary switches for direct shading, direct shadow filtering, all local maps, dynamic bounce and local scattering. Muting runtime lights still leaves baked indirect contributions. The direct filter bypass leaves map generation and other consumers active. Disabling maps also changes bounce and fog visibility, so those modes are visually different. Clear exclusions restores the original scene. Timings are CPU elapsed time, including waits in setup. These are not GPU timestamps.

All presets including Laptop select full PCSS. Older compact preferences reset once. Compact remains an explicit option. The normal path uses 21 blocker probes and 16 or 32 filter taps for soft lights. Compact uses 13 and 8 or 16 with the same receiver-plane correction. A receiver can require a fallback center tap. The shorter pattern may lose detail. Save on this device retains compact filtering and the LOD preference. Isolation switches start off. GPU submission defaults on for eligible viewports. With two or fewer submitted lights the shader skips grid reads.

### Phase 25 checks at 1080p

- Direct and bounce share one ordered traversal with independent membership. Two camera-centered 16³ grids cover 32 m and 128 m per side. Outside coverage each receiver independently falls back to all lamps. Fog rejects cells outside spot cones before filling its existing 12 slots.
- Performance > Local lights and isolation > Conservative PCSS depth bounds is on by default. Compare with it off and Compact unchecked at the same camera. Re-enabling invalidates cached local views once. Only redrawn tiles update the 4, 8, 16 and 32 texel min/max levels. Ambiguous footprints and cube seams retain the full filter. Watch moving silhouettes, thin occluders and cross-face penumbrae.
- Lit > Local Lights displays per-fragment counts on lit meshes. Range overlap counts in-range grid candidates before facing and precise cone tests. Direct contributors pass those tests. Shadow evaluations count direct visibility calls. Atlas depth samples include bounce and exclude min/max reads. Surface cluster candidates counts the surface mask, including the all-lights fallback. Uniform exits counts successful bounds tests. Select Lit to return. Shadow atlas and fog cells shows CPU tile reuse and a slice through the packed fog lists without GPU readback.
- Fixed depth bounds use 2,785,280 bytes. Forward masks use 256 KiB in the existing light buffer plus the optional compute output when enabled. The CPU path uploads those masks above two lights. Transfer cycling and driver allocations are additional. Bounds construction may cost more than it saves if many shadow maps change every frame. Check both static and moving lights. No laptop speedup is assumed.

## GPU submission

GPU submission is enabled by default on supported devices. Performance > GPU submission retains a CPU reference. Device preferences can override the defaults.

- The CPU builds the draw list and computes bounds, coarse visibility, material groups, transparency order, texture demand, shadow cache reuse and fog light bins. The scene table compares each submitted record with its resident copy and uploads one range spanning the first through last changes.
- Compute selects visible subranges and eligible cluster detail, compacts instance IDs within groups and writes indexed indirect commands. Masked and sorted glass draws can use a single indirect visibility command with their original pipelines. Unlit overlays, tiny paint ranges and other ineligible draws keep a direct path.
- The current-frame reverse-Z hierarchy has six levels with cells of 8 to 256 pixels, at any viewport size. A box is compared on the level where it spans at most eight cells a side. [depth_pyramid.hlsli](shaders/depth_pyramid.hlsli) holds the rule. It reuses the depth prepass or adds one. It can save expensive shading after the depth work.
- Eligible Carver ranges and imported static slots have spatial leaves and up to two parent levels. A baked receiver without a verified alternate can still be culled while retaining its full visible geometry. Collision, picking and source mesh data keep their original indices. Lit > Geometry > Cluster LOD shows the actual selection.
- The GPU can cull casters for up to eight uncached shadow views. The CPU handles additional views. Above two lights the forward mask grid can run on compute. The fog light list remains CPU-built.
- The table holds 4,096 records. Under pressure a draw can fall back to a whole slot or CPU submission. Keep both fence-protected uploads, the fixed command regions, the separate 4 MiB pools for terrain and imported alternate indices, and the existing allocation guards. Guarded captures require --tile-clusters for GPU submission.

The 1080p Test checks exercised indirect camera drawing and Hi-Z on a desktop RTX 4070 SUPER. The Laptop preset on that adapter verifies the workload settings. Physical laptop frame time and memory remain to be measured. Keep future hardware checks opt-in and supervised.

## Current renderer

SDL3 GPU, reverse-Z scene depth, conventional shadow maps. Keep PCSS, receiver-plane depth correction, cache invalidation, allocation guards and frame limits. Carver, CSG and standalone meshes share materials and CPU world lighting. Continuous sparse volumes are preferred, Dense 4A is the reference. Keep legitimate skylights such as cut 22 in regression testing.

Phase 16B uses resident 128-square base alpha for masked mesh, fog depth, sun and local shadows, CPU BVH and surfels. Sponza GLB has three masks. Indirect specular uses local reflection captures with analytic sky and bounce fallback, plus optional SSR. Custom shader permutations are deferred.

## Laptop rendering changes

Rebuild the editor and all shaders together after pulling. The light buffer and fog uniform layouts changed. The Performance panel shows the active fog path, local shadow views reused and draw counts. CPU command recording times cannot establish GPU cost. Check the startup adapter and presentation mode on hybrid laptops.

- 22A shares the sorted visible list between High depth and color, reuses compatible depth, and uses imported material slot bounds.
- 22B uses an 8 by 8 by 8 grid around the camera with 8 metre cells and a 256-bit mask per cell. This adds 16 KiB to the forward light buffer and at most 16 KiB of cluster data per upload. Small light lists and out-of-grid queries use the full loop. The shader includes both receiver and bounce donor cells. Local shadows reuse unchanged atlas tiles while lights move. Topology changes still invalidate the whole local atlas. With stable mesh ranges, transform and mask changes dirty views intersecting the union of prior and current caster bounds.
- 22C caches up to 8192 resolved draw materials per frame. Streaming still selects detail pages after resolution. Only consecutive compatible opaque ranges merge. Transparent ordering stays independent.
- With sun containment enabled, a camera inside proven sealed Carver air suppresses exterior shafts and limits ambient haze to the configured floor. Local lights remain active. Check a sealed chamber, a separate exterior opening and a moving flashlight. Mixed or possibly connected areas still depend on existing shadow visibility.

## Device quality on the laptop

22D reduces adaptive ray steps on short uniform paths and crops the extra translucent fog dispatch to the combined projected glass bounds with two cells of padding. Camera-plane crossings fall back to full coverage. The existing allocation limits remain in place.

22E adds Device quality in the Performance panel. Choose Laptop and Save on this device. Overrides are local and leave scenes unchanged. Scene restores authored settings. At 1080p the High fog grids and maximum ray steps including refinement are

- Scene uses 960 x 540 and up to 64 steps.
- Balanced uses 640 x 360 and up to 12 steps.
- Laptop uses 480 x 270 and up to 8 steps. It keeps near cascades, PCSS and receiver-plane correction available. It disables colored sunlight through glass. Select Laptop again to enable six detail pages if a previous saved preset disabled streaming.

Check the displayed High fog grid and glass dispatch size. Compare thin shafts and glass edges with Scene if detail is lost. The smaller grids reduce work within the existing memory budget. Hardware performance and visual quality remain unverified.

## Visibility and residency

23C uses a 16 by 9 screen grid indexing at most 64 projected opaque blockers. Each mesh retains at most six candidate faces. Full silhouette containment and reverse depth separation are required. Glass, masks, debug overlays and bounding boxes never act as blockers. The optimization is per draw range and cannot remove individual hidden triangles inside one large draw. Shadow and bake inputs remain independent. Toggle Cull fully hidden geometry in Performance and check Hidden and Blockers at doorways, foliage and glass. Any disappearing visible geometry is a bug.

23D ranks texture requests using visible projected bounds and distance. The Scene, Balanced and Laptop presets request 22, 12 and 6 BC3 pages respectively, alongside the resident 128 px fallback. One read and one bounded upload remain the limits. Reducing the page limit immediately limits active slots. Save and restart to change an already allocated array size. Unused slots can keep cached content until needed. Performance reports requested and resident pages separately.

The review still needs hardware observations. CPU command recording does not establish GPU pass timings. Wide light-grid fallbacks, separated panes, dense imported draw ranges and high fog sampling remain potential costs.

## 23E draw submission

Rebuild the editor and shaders together. The mesh and shadow vertex uniforms changed. Visibility and submission remain CPU-driven. The GPU executes indexed instances in groups of up to 16. Camera depth and color use the same filtered list. Opaque sorting groups pipeline, material and geometry within 8 metre depth bands. Masks, glass and wire overlays keep separate draws. Each shadow view uses its own culling, irrespective of camera visibility. The colored transmission pass remains separate.

Nearby Carver and CSG meshes uploaded together can share up to eight meshes per 256 KiB page. The total live shared page budget is 8 MiB, including holes left by edits. Ineligible meshes keep individual buffers. A static draw requires contiguous surviving indices, matching transforms and compatible shading. Virtual lightmap draws also require a matching surface owner. Repeated meshes can instance with distinct lighting IDs. The Performance panel counts opaque draws per pass, avoided draws and reasons for splits. These counts do not measure GPU time.

Check repeated props behind a moving door, painted chunks, masked foliage, glass and off-camera casters. Look for stale geometry after cutting or undoing a chunk. Earlier hardware observations do not validate this version.

## Current fog investigation

The current main level removes Skylight 22 and Light 9. An earlier version with the skylight showed visible mottling. Fable identified sparse samples, an intensity gate and reprojection at the background wall. High screen-space fog defaults to half resolution and can fall back to the froxel path above 1920 by 1080. Check the active path first. Main level previously used eight steps, adaptive on and 0.88 history.

Review shaders/fog_march.hlsl, fog_resolve.hlsl, atmosphere.hlsli, fog_read.hlsli and src/engine/gpu/FogPass.inl. The new High path stratifies sun visibility with a 64-frame permutation, up to eight extra taps per ray, and a brightness-weighted sun distance packed into existing metadata. It rejects foreground mismatches. It still integrates multiple depths into one history color. Check lateral motion, static shafts, thin foreground edges and moving flashlight overlap. No performance or visual claims have been verified on hardware.

Rebuild the executable and all shaders together using scripts/build.cmd Release CarverEngine. CPU regression tests live in tests/test_sky_visibility.cpp. Run asset-writing tests in disposable projects. Never overwrite the working Sponza scene during import tests.

## Editor direction

Shared actor workflow for Player and generic actors, component-driven reflected nodes, stable references, wire field filters, lifecycle events, reversible tweens and actor overlap outputs. Keep viewport controls consistent across tools. Preserve artist overrides and stable IDs. Avoid opaque presets.

## HDR and reflections

World settings > Exposure & Camera controls grading and bloom. Scene color uses R11G11B10_UFLOAT with RGBA16F fallback. At 1080p the HDR target and two quarter-size bloom targets total 8.9 MiB packed or 17.8 MiB with fallback, excluding driver overhead. The editor and display remain SDR. Compare dark gradients with bloom disabled first.

World settings > Reflections controls automatic placement and optional screen-space reflections. Add a standalone probe, move its center into open space and scale its box to the room. The shared pool holds 12 probes with authored captures first and automatic placement filling spare slots. Lit > Reflections > Captured Faces shows Carver hits and capture reuse. Probe edits can reuse unchanged captures. Scene lighting changes require a new bake.

Screen-space reflections default off. They use previous-frame color and depth up to 960 x 540 (3.96 MiB). Check smooth surfaces while moving the camera for lag and edge loss. Offscreen objects rely on baked lighting. Offline checks cannot establish GPU performance or visual quality.
