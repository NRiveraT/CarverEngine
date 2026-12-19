# CarverEngine laptop handoff

Use this as context in a new local Codex thread. It summarizes the desktop work through the narrow-shaft fog pass on December 18, 2026. It contains no source files or chat transcript.

## Working agreement

- Work in CarverEngine. Cave is the authoring reference and GameEngine is the rendering reference. Desktop paths were C:/Dev/CarverEngine, C:/Dev/Cave and C:/Dev/GameEngine.
- No physical GPU rendering, editor launches, GPU profiling or benchmarks without fresh authorization. A previous GPU crash makes memory safety critical. Use CPU correctness tests, static review, offline DXC and spirv-val. The user does visual testing. Ask before invoking Claude or Fable again.
- Target a 1080p laptop as well as the desktop RTX 4070 Super. The user reports below 40 FPS. Cause is unknown. First establish the exact laptop build, hardware, resolution, active fog path, scene and whether this is editor or play mode. Avoid attributing the slowdown to fog without evidence.
- Preserve local scene, catalog, actor and material changes. Pull main including this document for the latest tracked code, shaders, actors and levels. As described in README.md, Sponza and Damaged Helmet source assets are local. To reproduce the desktop imports, copy assets/catalog/*.asset, assets/imported/ and assets/textures/imported/ privately from the desktop, preserving paths, or reimport your local source models. Mips and lighting caches can regenerate. Reconfigure builds locally instead of copying CMake caches.

## Current renderer

SDL3 GPU, reverse-Z scene depth, conventional shadow maps. Keep PCSS, receiver-plane depth correction, cache invalidation, allocation guards and frame limits. Carver, CSG and standalone meshes share materials and CPU world lighting. Continuous sparse volumes are preferred, Dense 4A is the reference. Watch for buried-chamber seams while preserving legitimate skylights such as cut 22.

Phase 16B uses resident 128-square base alpha for masked mesh, fog depth, sun and local shadows, CPU BVH and surfels. Sponza GLB has three masks. Phase 16A approximates indirect specular with an analytic sky and existing bounce data. Dedicated local reflection captures and SSR are outstanding. Custom shader permutations are deferred.

## Current fog investigation

The main cave has a small vertical skylight with visible mottling. Fable identified sparse samples, an intensity gate and reprojection at the background wall. High screen-space fog is half resolution and can fall back to the froxel path above 1920 by 1080. Check the active path first. Main level previously used eight steps, adaptive on and 0.88 history.

Review shaders/fog_march.hlsl, fog_resolve.hlsl, atmosphere.hlsli, fog_read.hlsli and src/engine/gpu/FogPass.inl. The new High path stratifies sun visibility with a 64-frame permutation, up to eight extra taps per ray, and a brightness-weighted sun distance packed into existing metadata. It rejects foreground mismatches. It still integrates multiple depths into one history color. Check lateral motion, static shafts, thin foreground edges and moving flashlight overlap. No performance or visual claims have been verified on hardware.

Desktop test build lives under build/Release/bin16 with matching shaders. CPU regression tests live in tests/test_sky_visibility.cpp. Run asset-writing tests in disposable projects. Never overwrite the working Sponza scene during import tests.

## Editor direction

Shared actor workflow for Player and generic actors, component-driven reflected nodes, stable references, wire field filters, lifecycle events, reversible tweens and actor overlap outputs. Keep viewport controls consistent across tools. Preserve artist overrides and stable IDs. Avoid opaque presets.
