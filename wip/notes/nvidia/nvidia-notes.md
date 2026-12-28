# Reading notes: NVIDIA papers and samples

Read on 24 December 2026 for Carver. Sources: https://github.com/NVIDIA-RTX/Whitepapers (texts, CC BY 4.0, Copyright 2026 NVIDIA Corporation), https://github.com/nvpro-samples/vk_forest_ray_tracing and https://github.com/nvpro-samples/vk_tessellated_clusters (code, Apache 2.0, Copyright NVIDIA CORPORATION & AFFILIATES). Paths below are inside those repositories. These notes summarise and adapt; "my" in them means the reader. Nothing was built or run.

## Plants

### Usable now

**1. Far plants stamped into the ground's height and material, so the grass does not stop at a ring. Highest value for Carver. The data layout and swap rule carry over; the ray-traced bake and the hit-shader lookup do not and must be rewritten for raster.**

- *how:* Paths are under forest/repo.
  
  Map: a square world map, one uint32 per texel (stampMap). Bits 0-15 material id, 16-18 barycentric U, 19-21 barycentric V, 22-23 proxy normal (up, or 3 horizontal axes 60 degrees apart with a per-texel random phase), 24-26 sky visibility (0..7), 27-31 height (0..31 over maxStampHeight = 2 x tallest stampable plant). No colour is stored: colour comes from the plant material that the id and barycentrics point to. Coverage is not stored either.
  
  Bake, per group (128 m cell x size layer), per texel: 16 vertical rays in a 4x4 pattern with a random rotation; height = highest hit minus terrain height, clamped. Material = Boyer-Moore majority vote over the hits. Sky visibility = 16 cosine-weighted rays per hit, 4 m long, against this group's plants; cross-group shadow constant 0.6. A 2.5 m, 3x3 density estimate follows (I did not read how it combines).
  
  Runtime height: h = terrainHeight + bilinear mix of 4 stamp heights taken at p = uv*size - 0.5 (terrain_tessellation.h:262-297).
  
  Swap: the bake stores delta = new XOR old per group. Entering or leaving the stamped state does atomicXor of the delta into the live map. XOR is its own inverse, so no undo buffer is needed.
  
  When: group distance = distanceToAABB / lodSwitchDistanceFactor; stamped when distance > endDistance. Only plants smaller than 'medium' stamp. Per plant, stampStartDistance = plantHeight * H / (2*tan(fov/2)*px), with px = 4, H = 1080, fov 60 degrees. My arithmetic: factor 233.8, so a 0.5 m plant stamps from about 117 m. Texel rule: distance >= texelWorldSize * the same factor with 4 px.
  
  Hiding the change: (a) the height step is under 4 px by construction; (b) a per-plant jitter of the transition distance for small plants (getPlantGroupTransitionJitter); (c) at shading: sample position jittered inside a disc of radius max(kStampJitterRadius, 0.5*footprint in texels) with a random ellipse (axes 0.75-1.25), a random neighbour tap for gap filling, a second tap at grazing angles with probability clamp(1/max(|rayDir.y|,0.5) - 1, 0, 1), jittered barycentrics, sky visibility blended over 4 texels and applied as ao *= mix(mean, vis, contrast). There is no cross-fade.
  
  Raster version (my suggestion, not in the source): render each group top-down with an orthographic camera to get max height, albedo and normal. Or store colour directly, not material id plus barycentrics. Displace the terrain mesh, or only blend colour and normal if the terrain mesh is too coarse. Choose the noise so it is stable without temporal filtering.
- *where:* shaders/terrain/stamp_utils.h:105-135 and packStampEntry; shaders/terrain/bake_heightmap_delta.comp.glsl (main); shaders/terrain/terrain_tessellation.h:245-297; shaders/forest/forest_2_update_groups.comp.glsl:~85-138; shaders/forest/forest_3_register_plants.comp.glsl (XOR block); shaders/renderer/raytrace_beauty_gi_terrain.rchit.glsl:~160-390; src/forest/plant_lod/plant_lod_bake.cpp:1706-1728; src/forest/forest_vk_init.cpp:1175-1202; IMPLEMENTATION_NOTES.md 'Heightmap baking pipeline' and appendix F
- *gain:* The ground keeps the plants' height, colour and self-shadow past the last blade. No instances are drawn there.
- *cost:* M for a simple raster bake plus shader blend; L with the per-group XOR swap and displacement. No running cost is stated. Map memory is 4 bytes per texel (from the format).
- *needs:* Raster version: compute and storage buffers only. The source bake needs ray queries (GL_EXT_ray_tracing), so it is of no use on a laptop without them.
- *licence:* Apache 2.0

**2. Branch and leaf wind with no stored per-branch state; the formulas can run directly in Carver's vertex shader.**

- *how:* influence = m/(m+2), where m is wind magnitude at the plant root (half at 2.0).
  
  Per bone, hash h = wangHash(plantIndex + boneSeed + depth); r0, r1 = the two 16-bit halves/65536; r3 = (r0+r1)/2.
  Period in seconds: trunk (depth 0) 6 + 3*r3; leaf 1.2 + 0.6*r3; other 4 - 2*relDepth + r3, with relDepth = depth/maxDepth.
  phase = (r0+r1)*pi + (plantIndex & 255)*0.1.
  sway = sin(wrappedTime * cycles * 2pi/1000 + phase), wrappedTime = mod(t, 1000 s), cycles = max(round(1000/period), 1). This keeps float precision with no jump at the wrap.
  angle = sway*swayAmp*influence + influence*leanAmp.
  Axis: turn the wind direction into plant space by the plant yaw (a hash of plantIndex), axis = normalize(localWind.y, -localWind.x, 0) (model is Z-up).
  Clamp the angle to 0.3 rad.
  Amplitudes are multiplied by clamp(12/(maxDepth+1), 1, 4) for shallow skeletons (not applied below BONE_MIN_COMPENSATED_DEPTH; I did not read its value).
  Player push: add it as a rotation vector (axis*angle) to the wind's before the clamp.
  
  Bone transform: walk the parent chain multiplying local transforms, times the inverse bind pose; blend up to MAX_BONES_PER_PLANT_NODE weights; fill the remaining weight with identity.
  
  For a vertex shader (my adaptation): store per vertex a pivot, depth and leaf flag for 2-3 levels and apply the same angles in turn.
- *where:* shaders/forest/forest_shaderio.h:~1331-1520 (computeLocalBoneTransform3x4), getBoneChainCompensation ~164-192; shaders/scene/plant_sway.h; shaders/forest/forest_6_write_instances.comp.glsl:135-210
- *gain:* Trees and bushes (about 30 models) move by trunk, branch and leaf from one formula, matching how grass already works.
- *cost:* M, including authoring or deriving the per-vertex pivot data. Running cost not stated.
- *needs:* Vertex shader only.
- *licence:* Apache 2.0

**3. Distance LOD from a pixel error budget, for shape and for motion, with motion amplitude faded across each level.**

- *how:* factor(px) = H / (2*tan(fov/2)*px), H = min(1080, viewport height), fov clamped to at least 3 degrees.
  Defaults: geometry 1 px, animation 4.5 px, animation skip 2.5 px, stamp 4 px.
  Shape switch distance = max(proxyError, simplifyError) * plantScale * factor(1).
  Motion switch distance = arcLength * plantScale * factor(4.5). Animation stops at arc * scale * factor(2.5), using the last merge's arc.
  Motion arc of a bone: maxAngle = leanAmp*windInfluence + swayAmpA*windInfluence + swayAmpB; pendingArc = sum along the chain to the merge target of max_corner_distance(bone, child geometry) * maxAngle. Bones are merged greedily, cheapest first.
  
  Runtime: d = distanceToAABB / (length(aabbDiagonal) * lodSwitchDistanceFactor); step the level while d > lods[i].endDistance.
  Strong wind: d *= defaultInfluence / max(defaultInfluence, influence), plus LOD -= min(peak*windLodInfluence, maxReduction) using a slowly decaying peak.
  Off screen: d *= a multiplier (test the frustum only if it changes the result).
  
  Popping of motion: blend = clamp((d - start)/(min(animEnd, end) - start), 0, 1); each bone's swayAmp and leanAmp = mix(own, merge target's amplitude in the next LOD, blend), so motion already matches when the level changes.
  
  Shape popping: there is no cross-fade. The article relies on DLSS Ray Reconstruction for that.
- *where:* src/forest/forest_lod_config.h getLodDistanceFactor; src/forest/plant_lod/plant_lod_bake.cpp:75-98 and 1704-1728; src/forest/forest_generator.hpp:240-246; shaders/forest/forest_3_register_plants.comp.glsl; libs/ommlod/IMPLEMENTATION_NOTES.md:247-282
- *gain:* One set of switch distances tied to pixels, and animation that fades without a jump and without TAA. Shape changes still need Carver's own fade or dither.
- *cost:* S for the distance rule; M with motion-arc errors and amplitude blending.
- *needs:* None.
- *licence:* Apache 2.0

**4. Ground-level wind field with plant inertia: one 2D grid solved in compute, one texture-like lookup per plant.**

- *how:* One dispatch per simulated frame, 256 threads per group, res.x*res.y cells. Read from last frame's copies.
  
  Per cell:
  (1) semi-Lagrangian advection with a fixed dt = 20/60 s;
  (2) turn the direction by a sine noise field, strength min(speed*0.08, 0.8), only when speed > 0.3;
  (3) friction = 1 - clamp((|hL-hR|+|hD-hU|)*0.02, 0, 0.1);
  (4) mix 0.01 with the 4-neighbour average;
  (5) *= 1 - clamp(div*0.5, 0, 0.1), then *= 0.9995*friction;
  (6) downhill direction bias min(slope*terrainInfluence*0.25, 0.3), uphill speed factor clamped to 0.7..1;
  (7) add emitters;
  (8) clamp to 50; mix 0.5 with the previous value; blend to the global wind by 1 - exp(-deltaTime).
  
  Plant spring per cell: target = velocity + breezeDir*breezeStrength; a = k*(target - defl) - 1.8*v, k = 3 (15/|target-defl| when that exceeds 5); v = v*0.995 + a*dt; defl += v*dt.
  LOD peak: peak = max(|defl|, peak*decayRate).
  
  A vertex shader can read defl (a vec2) at the plant root as m and direction for the sway formula above.
- *where:* shaders/scene/wind_update.comp.glsl (updateWindGrids, spring at ~625-690); shaders/scene/wind_shaderio.h; shaders/scene/wind_grid.h; IMPLEMENTATION_NOTES.md appendix E
- *gain:* Gusts travel, plants overshoot and settle, and pushes or blasts affect grass and trees alike.
- *cost:* M. No timing is stated. I did not find the grid resolution in what I read.
- *needs:* Compute and storage buffers. The float atomics extension is enabled in the header; the parts I read do not show it being used.
- *licence:* Apache 2.0

**5. Fixed instance pool managed on the GPU, with a budget controller that pulls LOD distances in using last frame's readback.**

- *how:* Pool sized once at load. The free list is a ring indexed (freeBegin + freeCount) % size; recycling is freeCount++.
  Allocation: atomicAdd(freeCount, -1); if negative, put it back, cancel, and count canceledAllocations. Requests are bucketed by the number of nodes, one dispatch per bucket. An unchanged LOD keeps its slot.
  Output: one atomicAdd per subgroup using ballot counts.
  
  Controller, once per frame, u = pool occupancy:
  - u > high: throttle *= 1 - 0.02*min(1, (u-high)/(1-high));
  - cancellations > 0: throttle *= 0.97, at most once per 2 frames (readback latency);
  - u < low: throttle += 0.002, up to 1.
  Clamp to [minFactor, 1] and multiply into lodSwitchDistanceFactor. Hold it for 3 frames after a reset and while LOD is frozen. The steps are kept small because LOD switches have no cross-fade.
- *where:* src/forest/forest_vk_write_instances.cpp:124-200 (updateLodBudgetThrottle); shaders/forest/forest_4_cleanup_items.comp.glsl and forest_5_allocate_plants.comp.glsl (described in IMPLEMENTATION_NOTES.md 'Forest module' passes 4-6; I did not open the two shaders)
- *gain:* Instance and triangle counts stay bounded on the laptop without the CPU counting anything.
- *cost:* S for the controller; M for the pool.
- *needs:* Compute; subgroup ballot for the packed output.
- *licence:* Apache 2.0

**6. ommlod's processor-only parts: error-scheduled mesh simplification and the bone-merge schedule.**

- *how:* Build one simplifier per source mesh: it runs meshopt_simplifyWithRecord to the end and keeps the collapse history. Collapses whose error exceeds 3 % of the root vertex's decimation error are undone when building the schedule. ommlod_getSimplificationAtError is a lookup; ommlod_simplify rewrites only the index buffer and remaps per-triangle materials. targetError = worldError / maxObjectScale. ommlod_createBoneMergeSchedule gives merges ordered by hidden motion arc.
  
  The simplifier by itself has no leaf-keeping step that I saw. The application keeps foliage appearance by replacing leaf clusters with proxy cards.
- *where:* libs/ommlod/include/ommlod.h; libs/ommlod/IMPLEMENTATION_NOTES.md:247-322; libs/ommlod/INTEGRATION_NOTES.md:448-520
- *gain:* Levels for Carver's trees at chosen screen errors, and merged branch motion at distance.
- *cost:* M. Needs the bundled meshoptimizer fork (upstream does not build ommlod) and Eigen.
- *needs:* CPU only.
- *licence:* ommlod Apache 2.0. I did not check the licence files of the meshoptimizer fork or Eigen.


### Later, with a ray tracing level

**1. ommlod proxies used as they are: opacity micromaps on a few cards per leaf cluster (3 triangles, or 6 with the Quad flag), plus 3 triangles for a whole plant.**

- *why:* Opacity is stored as bits per micro-triangle that the ray hardware reads during traversal, with separate sparse records per 32 fragments. A raster alpha test cannot read this as it is. Each record is 8 bytes: a 28-bit normal and 4-bit material offset, then 12+12-bit UV and 8-bit AO. So colour is not baked; it is sampled from the source material at that UV. For raster use Carver would have to resample bits and records into ordinary atlas textures (alpha, normal, albedo). The library does not do that; this is my inference from the data layout.
- *where:* libs/ommlod/include/ommlod_gpu_types.h:105-222; libs/ommlod/src/ommlod_omm.cpp as described in IMPLEMENTATION_NOTES.md:323-391; INTEGRATION_NOTES.md phases 5-6

**2. Baking the proxies.**

- *why:* Proxy geometry generation is CPU. The GPU bake traces a TLAS with ray queries, so it needs ray tracing hardware. A CPU bake exists (ommlod_bakeOmmCpu) over a tracer you supply (Unreal uses Embree), so no ray tracing hardware is needed for it. The article gives about 1 s per plant model on an i9-14900K with a GeForce RTX 4090 for preprocessing; no CPU-bake time is stated.
- *where:* libs/ommlod/INTEGRATION_NOTES.md:1410-1462; forest_blog/README.md, section on ommlod

**3. Sharing CLAS geometry between levels, and merged whole-group proxy instances.**

- *why:* These depend on acceleration structures.
- *where:* IMPLEMENTATION_NOTES.md 'Bake-time pipeline' step 4; forest_blog/README.md parts 2-3


### Not usable

**1. PTLAS partitions, the zone quadtree and partition hash (forest_3_z1..z3), cluster BLAS (CLAS) and templates**

- *why:* VK_NV_partitioned_acceleration_structure and VK_NV_cluster_acceleration_structure are NVIDIA ray tracing extensions. Of no use for the laptop or for a raster renderer.

**2. Runtime opacity micromaps (VK_EXT_opacity_micromap) and the hit-shader stamp shading**

- *why:* Needs ray tracing hardware.

**3. Visibility-based LOD demotion as written**

- *why:* It reads per-instance pixel counters filled by the ray tracer. A raster renderer would need its own coverage counts.

**4. DLSS Ray Reconstruction as the means of hiding LOD changes**

- *why:* DLSS and temporal denoising are excluded in Carver.

**5. Grass blade animation at scale**

- *why:* The demo does not have it. The article says large grassy areas would require extending the approach.


### Surprises

1. The article says transitions are seamless because DLSS Ray Reconstruction cross-fades LODs over frames (forest_blog/README.md, Results). The code says LOD switches have no cross-fade (src/forest/forest_vk_write_instances.cpp, comment above updateLodBudgetThrottle). Without temporal accumulation, shape changes will show.
2. The stamp stores no colour and no coverage: only a material id, barycentrics, normal code, sky visibility and height (shaders/terrain/stamp_utils.h:105-135).
3. Only plants below 'medium' size stamp; larger plants get an infinite stamp distance (src/forest/plant_lod/plant_lod_bake.cpp:1727-1728). A tree in the bake would raise the terrain to canopy height (generate_plant_instances.comp.glsl comment).
4. The stamp is a flat sheet at canopy height and would render fully sunlit, so sky visibility has to be baked while the plants still exist (stamp_utils.h comment).
5. 'Stateless' wind applies to branch transforms only. The wind grid and the per-cell spring deflection are stored state (wind_update.comp.glsl).
6. The wind advection uses a fixed 1/3 s step per frame, so wind speed depends on frame rate (20x real time at 60 fps, per the code comment). At 30 FPS Carver would need to scale it by frame time.
7. The code's own comment says the wind's 'density gradient' is not a gradient and turns the wind along one world diagonal (wind_update.comp.glsl, direction noise block). Do not copy that part.
8. Foliage appearance with distance comes from replacing leaf clusters with proxy cards, not from a simplifier that keeps leaves.

### Not read

Stopped for the time limit. Not read: the end of bake_heightmap_delta.comp.glsl (coverage and density compositing); the values of kStampJitterRadius, kStampGapFillRadius, kStampBaryJitter and the occlusion constants; the body of getPlantGroupTransitionJitter; forest_4 and forest_5 shaders (notes only); wind_vk.cpp (grid resolution, decay rate); the budget controller's default high, low and minFactor values; ommlod.h and most of both ommlod notes, including 'From primitives to a LOD ladder' (INTEGRATION_NOTES.md:766-850) and the proxy options (675-765); the DX12 and HLSL side; the paper linked from the article (not downloaded or opened). Nothing was built or run.

## Land and rock surfaces

### Usable now

**1. Edge subdivision count from distance, with crack-free shared edges**

- *how:* Tess sample: for each edge, factor = round(edgeLength / max(nearPlane, min(distA, distB)) * viewportHeight * tessRate), clamped to [1, 32768]. tessRate = 1 / tessRatePixels (default 4), rescaled by targetHeight/renderHeight. Displacement does not enter the factor.
  Crack rule, as read from the code: the factor depends only on the two end points of the edge (length and nearer distance), so both triangles get the same number. Table patterns put edge vertices at uniform parameters. Barycentrics are stored as 16-bit fixed point with 1<<15 = 1.0, and the third component is computed as the remainder so the three sum exactly.
  Above 11 segments the triangle is split: splitFactor = min((f + 10) / 11, 8) per edge (integer). Each child is re-encoded against the original triangle's barycentrics, its factors are recomputed with the same formula, and it is split again if the maximum is still above 11.
  Terrain variant: screen = (len/dist) * tessRate * max(1 - smoothstep(T, 2T, dist), frustum), with tessRate = viewport.y / pixelsPerSegment (default 8) and T = gridToPhysical.x * TESS_TILE_SIZE * 0.25. factor = min(screen, len / minEdgeLength (0.05 m)), clamped to [min, 256], then rounded (to even for coarse tiles). frustum = mix(1.0, 0.2, smoothstep(1.3, 2.5, NDC radius)), and 0.2 when behind the camera. Coarse tile edges are snapped up to a power of two and inherited by fine tiles. Split cells pick the diagonal by checkerboard parity (cellPos.x&1 == cellPos.y&1).
- *where:* tess/repo/shaders/tessellation.glsl tess_getTessFactors, tess_getSplitFactor, tess_encodeBarycentrics; tess/repo/shaders/triangle_split.comp.glsl:163-302; tess/repo/src/tessellatedclusters.cpp:1042-1044, tessellatedclusters.hpp:83; shaderio.h:167; forest/repo/shaders/terrain/terrain_tessellation.h:176-216; terrain_fine_lod.comp.glsl:193-205; forest/repo/src/terrain/terrain_vk.hpp:214-215
- *gain:* Near rock gets triangles sized to screen pixels without stitching meshes or per-chunk transition strips.
- *cost:* M for the factor pass and the unsplit case (up to 11 segments). Recursive splitting adds days more and Carver can leave it out: a 1 m triangle at 11 segments is about 9 cm.
- *needs:* Plain compute. The factor math needs no extension. The sample's split kernel uses subgroup operations to pack work, which a simpler loop can replace (my assessment). Displacement must be identical on both sides of a shared edge (same position, direction and height lookup). For surface-net rock that means a world-space height lookup and matching normals across 16 m chunk borders (my reading; the sample uses per-vertex normal and UV and does not handle seams).
- *licence:* Apache-2.0

**2. Ready-made table of triangle subdivision patterns**

- *how:* tessellation_table_nv_raw.hpp: max 11 segments per edge, 286 configs (all x>=y>=z), 7059 vertices (one uint32 each, u | v<<16, 0..32768), 8398 triangles (one uint32 each, three 8-bit local indices, ordered by meshopt_optimizeMeshlet), config = {firstTriangle, firstVertex, numTriangles, numVertices} as 4 x uint16. Arithmetic: about 62 KB packed, plus a 32 KB lookup of 16^3 entries x 8 bytes. Largest pattern: 121 triangles, 78 vertices.
  Lookup: rotate the factors (and the triangle's vertices) so the largest is first. index = x + 16y + 256z - (1+16+256). If z > y, set bit 15; then swap barycentric x and y and reverse winding (indices.xzy).
  It was generated by NVIDIA's tool triangle_tessellation_cli, using hints from Brian Karis' blog (graphicrants, 2026/02, 'how to tessellate'). The generator was not seen in the repo files listed.
- *where:* tess/repo/src/tessellation_table_nv_raw.hpp (header lines 1-25); tess/repo/src/tessellation_table.cpp:46-86; tess/repo/shaders/tessellation.glsl tess_getConfig; tess/repo/README.md section 'Tessellation Table'
- *gain:* Drop-in data for refining near rock triangles with any three independent edge counts, something hardware tessellation does with vendor-dependent patterns.
- *cost:* S to import and load the header. Running cost not stated for raster.
- *needs:* Only storage buffers. No NVIDIA feature for the table itself (the cluster templates built from it are NVIDIA-only and can be skipped).
- *licence:* Apache-2.0 (SPDX header). The older Unreal-derived table linked in the #else branch is under Unreal licence terms: do not use it.

**3. Raster path for the tessellation without mesh shaders (my adaptation; the sample does not contain it)**

- *how:* The sample's raster path is compute classify/split into partTriangles[] and fullClusters[], then drawMeshTasksIndirect, so the final expansion needs VK_EXT or VK_NV mesh shaders. Replacement: keep the compute classify, append each triangle record into a bucket per table config, and issue one indirect indexed instanced draw per non-empty config (static index buffer built from the table, vertexOffset = firstVertex, instanceCount = bucket count). The vertex shader does what render_raster_clusters_tess.mesh.glsl does per vertex: read barycentric from the table, rebase it into the sub-triangle, interpolate position and normal, position += normalize(normal) * (height*scale + offset). Flipped configs need a second winding in the index buffer. Untessellated clusters draw as they do today.
- *where:* tess/repo/README.md steps 4-8; tess/repo/shaders/render_raster_clusters_tess.mesh.glsl:140-257 (line 28/30 requires mesh shader extension)
- *gain:* The method runs on Carver's existing indirect-draw pipeline on both back ends, including a laptop with no mesh shaders, as an optional level.
- *cost:* M to L. Running cost unknown: all timings in the README are for the ray tracing path on an RTX PRO 5000 Blackwell.
- *needs:* Compute, storage buffers in vertex shader, multi-draw indirect. No mesh shaders, no NVIDIA extensions.
- *licence:* Apache-2.0 for the source it is adapted from

**4. Triangle budget controller with hysteresis**

- *how:* usage = generated vertices of previous frame / target (default 1<<20). State: pixelsPerSegment p (start 8, range 1..256), tessRate = viewportHeight / p.
  If usage > 0.95 or a pool overflows: p = min(p*1.3, 256).
  Else if settling, or usage > 0.9, or usage < 0.6: settling = usage > 0.8 or usage < 0.7; if settling: p = clamp(p * clamp(sqrt(usage/0.75), 0.99, 1.01), 1, 256).
  Else hold. Skipped frames keep p. If it still overflows at p=256 for 2 frames, restore the pre-overflow p and accept holes.
  The notes also band-limit displacement: sample the mip whose texel size matches max(distance/tessRate, minEdgeLength), so a rate change resamples a smooth surface.
- *where:* forest/repo/src/terrain/terrain_vk.cpp:542-601; IMPLEMENTATION_NOTES.md 'Rate controller' (line 877)
- *gain:* Bounded geometry cost on the laptop without constant visible re-tessellation, which matters with no temporal AA to hide it.
- *cost:* S once a GPU counter readback exists.
- *needs:* One counter readback per frame. Any GPU.
- *licence:* Apache-2.0

**5. Triplanar weights with axis culling and mip-corrected multi-scale layers**

- *how:* w = pow(max(abs(n), 0.0001), 4), normalised. Drop axes with w < 0.01 and renormalise. No UV mirroring between the two faces of an axis; only the out-of-plane normal component takes sign(n).
  Three world scales 1, 0.25 and 0.0625 with weights 0.4, 2.35, 4.25 (displacement: TERRAIN_DISP_BASE_SCALE 1.4 * sum((h-0.5)*weight)/sum(weight)). For a stretched layer use lod + log2(scale), i.e. -2 and -4 mips, otherwise the normal goes smooth.
- *where:* forest/repo/shaders/terrain/terrain_material_utils.h:67-73; raytrace_terrain_utils.h:133-190; terrain_shaderio.h:384-400; forest/repo/shaders/forest/raytrace_forest_utils.h:197-258
- *gain:* Cliff and rock faces keep detail at several sizes and repeat less, with fewer texture reads on faces aligned to one axis.
- *cost:* S. Reads per pixel rise to up to 3 axes x 3 scales per map if all scales are used.
- *needs:* Any GPU. Use two scales or one on the laptop.
- *licence:* Apache-2.0

**6. Stochastic (simplex grid) tiling to hide texture repetition**

- *how:* Cell size 2.0 (in UV units). Skew s = uv + (uv.x+uv.y)*F2 to find the triangle of the simplex grid; three vertices get weights max(0.5 - |d|^2, 0)^2, normalised. Each vertex hashes to a random rotation theta (and, presumably, offset: not read). Sample the normal map at each, rotate its XY back by -theta, blend, then undo the fixed grid pre-rotation. The 'fast' variant, on by default for terrain triplanar, takes only the vertex with the largest weight (one read).
- *where:* forest/repo/shaders/nvvkhl/shaders/pbr_mat_eval.h:112-236 (constants STOCH_SIMPLEX_F2/G2); forest/repo/shaders/forest/raytrace_forest_utils.h:110-180
- *gain:* Rock and ground textures stop repeating visibly at a few metres.
- *cost:* S to M. 3 reads per sample for the blended form, 1 for the nearest form (which has hard cell borders: my inference, and worse without temporal AA).
- *needs:* Any GPU. In a raster shader use textureGrad or explicit LOD.
- *licence:* Apache-2.0 repo; check the header of pbr_mat_eval.h before copying (not read)

**7. World-space break-up field for what a tile cannot hold**

- *how:* Five octaves of value noise on XZ, wavelengths 0.45, 1.2, 2.5, 9, 34 m, amplitudes 0.90, 1.00, 0.75, 0.65, 0.75, each octave rotated by 0, 0.91, 1.87, 2.64, 3.57 rad with offsets 5.1, 19.7, 61.3, 113.9, 191.7. Octave weight = amp * smoothstep(2, 5, wavelength/pixelWorldSize). sum((noise-0.5)*w) / sqrt(sum w^2). The analytic gradient tilts the normal, and per surface type the field also swings albedo and adds a dry tint.
- *where:* forest/repo/shaders/forest/raytrace_forest_utils.h:714-760; shaders/terrain/terrain_shaderio.h:305-335; notes 'World-space detail fields' (line 951)
- *gain:* Hillsides keep structure at distance instead of one flat colour, without shimmer.
- *cost:* S. ALU only, no texture reads.
- *needs:* Any GPU. The footprint fade replaces temporal filtering.
- *licence:* Apache-2.0

**8. Rock strata as a swap to a second rock material**

- *how:* bedNormal = normalize(0.22, 1, 0.13); along = dot(pos, bedNormal) plus XZ value noise at (scale, amplitude): (0.004, 7.0), (0.040, 1.30), (0.170, 0.78), (0.660, 0.38), (1.7, 0.15). Slot = floor(along/2.4). Each slot hashes: bed if hash < 0.52, thickness mix(0.30, 1.00), multiplied by smoothstep(0.38, 0.80, noise(XZ*0.018 + slot*(7.31, 3.17))). Undercut shade +0.21 and ledge +0.09, shoulder 0.30. The material id is swapped before fetching, so there is still one material evaluation.
- *where:* forest/repo/shaders/forest/raytrace_forest_utils.h:836-878; terrain_shaderio.h:251-287
- *gain:* Cliffs show layered rock without repeating bands.
- *cost:* S, ALU only plus a second rock material.
- *needs:* Any GPU. The five noise calls should fade with pixel size in Carver (the function as read has no fade).
- *licence:* Apache-2.0

**9. Coarse cliff-scale colour variation and macro albedo tint**

- *how:* Sample the rock's own height map triplanar at world scale 0.0012 at mip 5 (value h - 0.5) and use it to lighten and darken. With an aerial or painted macro map: relativeLum = lum(macro)/lum(coarsest mip), clamped; albedo = base * mix(1, macro/lum(macro), chromaStrength) * mix(1, relativeLum, lumStrength).
- *where:* forest/repo/shaders/forest/raytrace_forest_utils.h:636-665 and 880-897; terrain_shaderio.h:404
- *gain:* A tall face no longer reduces to one tone at distance.
- *cost:* S, up to 3 extra reads.
- *needs:* Any GPU.
- *licence:* Apache-2.0

**10. Normal map baked from the height grid**

- *how:* 5x5 weighted central difference, weights {1,2,4,2,1}: dx = sum over rows and non-zero columns of sign(col)*h*w_row*w_col/|col|, divided by 60*sampleSpacing (same for dz); n = normalize(-dx, 1, -dz). Store X and Z only as fp16 (or BC5), Y = sqrt(1 - x^2 - z^2). Default map resolution is 0.5 of the heightmap. At run time the displacement direction uses central differences one texel apart with a fixed step, and the shading code must use the same step.
- *where:* forest/repo/src/terrain/terrain_vk_maps.cpp:72-132; terrain_vk.hpp:87; shaders/terrain/terrain_material_utils.h:86-132
- *gain:* Smooth, stable distant shading on Carver's planned mountain height grid. For 2 km at 1 m spacing (my arithmetic): height 2049^2 is 8.4 MB as R16_UNORM or 16.8 MB as R32F; the half-resolution two-channel fp16 normal map is about 4.2 MB.
- *cost:* S
- *needs:* Any GPU. The sample picks R16_UNORM only if USE_UNORM16_HEIGHT_MAP is defined, else R32F (terrain_vk_maps.cpp:1231-1235).
- *licence:* Apache-2.0

**11. Heightmap cleanup chain for scanned data**

- *how:* In order: spike rejection per tile, median gap fill, median+MAD outlier clamp, slope retag to rock, 5x5 median + bilateral, thin-peak erosion, gradient clamp, cliff softening. Thresholds were not read. Useful only if Carver imports LiDAR.
- *where:* forest/repo/IMPLEMENTATION_NOTES.md 'LAZ ingestion pipeline' (lines 662-722)
- *gain:* Usable terrain from point clouds.
- *cost:* M
- *needs:* CPU only. The sample uses LASzip, whose licence I did not check.
- *licence:* Apache-2.0 for the NVIDIA code


### Later, with a ray tracing level

**1. Rock triangles generated per frame must be grouped as clusters instantiated from fixed topology templates, one BLAS per block of clusters**

- *why:* Ray tracing tessellated geometry in both samples depends on VK_NV_cluster_acceleration_structure (CLAS templates, BLAS over CLAS). It is NVIDIA-only: of no use for the laptop unless its GPU is a supporting NVIDIA part.
- *where:* tess/repo/README.md steps 9-15; forest notes 'Terrain module' steps 7-9

**2. The hit shader needs, per tessellated cluster, which part of which source triangle it covers**

- *why:* Attributes are reconstructed from partTriangles[] barycentrics at hit time.
- *where:* tess/repo/README.md step 15

**3. Shading must rebuild the same displaced surface as the geometry: same octaves, mip level and normal step**

- *why:* The terrain hit shader reconstructs normals from the height data; a mismatch lands on a different surface.
- *where:* forest/repo/shaders/terrain/raytrace_terrain_utils.h:105-135; terrain_material_utils.h:101-110

**4. Small clusters with few triangles should be batched into combined templates**

- *why:* In the README's table on an RTX PRO 5000 Blackwell at 2560x1440 the frame drops from 6766 to 3503 us (64-triangle clusters).
- *where:* tess/repo/README.md 'Low Tessellation Performance'


### Not usable

**1. CLAS templates, per-frame BLAS build, PTLAS, the terrain compute chain as written**

- *why:* Needs ray tracing hardware and NVIDIA extensions. Of no use for the laptop.

**2. Sample raster shaders as they stand (mesh and task shaders)**

- *why:* Carver has no mesh shaders. Only the compute classify/split part and the table carry over.

**3. Stochastic material-map sampling (per-frame jittered anisotropic kernel)**

- *why:* The jitter is seeded with the frame index and relies on temporal accumulation (DLSS). Without TAA it would flicker.

**4. XOR-encoded stamp deltas**

- *why:* Not a heightmap compression. It is a way to add and remove a plant group's baked height and material from a live 32-bit buffer (apply the same delta twice to undo). Entry layout: 16-bit material, 3+3-bit barycentrics, 2-bit frame, 3-bit sky visibility, 5-bit height. The bake is done with ray tracing. Carver could use it only for toggling far-forest height bumps, and would have to rasterise the bake.

**5. Unreal-derived tessellation table**

- *why:* Unreal licence terms.

**6. DLSS / DLSS-RR paths in both samples**

- *why:* NVIDIA-only and temporal.


### Surprises

1. The tess sample does not choose the edge count from displacement: factors come from the undisplaced triangle (tess/repo/shaders/cluster_classify.comp.glsl:152; README 'Future Improvements').
2. The terrain 'rate controller' budgets generated vertices (target 1<<20), not triangles (forest/repo/src/terrain/terrain_vk.cpp:560).
3. The XOR 'encoding' compresses nothing (forest/repo/IMPLEMENTATION_NOTES.md:1594-1610).
4. The table is small and no longer Epic's: 286 patterns, max 11 segments, Apache-2.0 (tessellation_table_nv_raw.hpp).
5. The terrain's macro rock displacement exists in code but is switched off: TERRAIN_DISP_ROCK_MACRO_GAIN = 0.0 (terrain_shaderio.h:409). The same 0.0012 scale is still used for colour variation.
6. Terrain displacement in the tessellator is read from mip 5 or coarser (TERRAIN_TESS_DISP_SAMPLE_LOD 5.0, terrain_shaderio.h:445), while shading normals use mip 0 (TERRAIN_DISP_SAMPLE_LOD).
7. No ambient occlusion map computed from the terrain heights turned up in the files I read. The only baked sky visibility is for plant stamps.
8. No hardware or software fallback for the ray-traced terrain was seen: it is rebuilt every frame and has no static mesh (notes line 624-629).

### Not read

Not read or only searched: terrain_coarse_lod and fine_lod bodies beyond searched lines; terrain_quad_instantiate, terrain_triangle_split, terrain_triangle_instantiate, terrain_tilings.h; bake_heightmap_delta.comp.glsl; most of raytrace_terrain_utils.h past line 277 and of raytrace_forest_utils.h; pbr_mat_eval.h except the simplex weights and constants (so whether albedo also uses stochastic tiling in the terrain path, and the exact total texture reads per pixel, are not confirmed); render_raytrace_clusters and task/batched mesh shaders; the table generator. Texture compression/baking of terrain material sets (BC) was not examined. LAZ cleanup thresholds were not read.

## Path tracing guide

### Usable now

**1. Timing and measurement method, per preset and per platform**

- *how:* For each target (laptop preset, desktop preset) record: native and output resolution, target FPS and frame-time budget, time per pass, memory footprint, temporal stability. The paper's list is written for ray tracing; for Carver replace 'rays per pixel' and 'TLAS/BLAS time' with pass times, chunk rebuild time and grass time. Log frame time split by pass in every preset. Content benchmarks: one alpha-heavy scene (foliage), one dynamic-light scene, one glossy interior, one open-world scene. Test camera cuts, fast motion and dynamic lighting. Compare every advanced path with its fallback for both cost and artifacts.
- *where:* PT README.md:54-75 (Table 1), :979-989 (shipping gate); 16.67 ms at 60 FPS at :33
- *gain:* Laptop floor checked per preset; regressions and fallback differences show up
- *cost:* S-M
- *needs:* Timestamp queries only
- *licence:* CC BY 4.0 (text, no code)

**2. Debug views for content and cost**

- *how:* Paper's set: rays per pixel by signal, termination reason, any-hit count, AS build time, material cost heatmap, SER before/after, memory breakdown. Raster analogues (my mapping, not in the paper): overdraw / alpha-test discard heatmap, lights per cluster heatmap, material cost heatmap, chunk rebuild time, memory split into textures, geometry and transient buffers. Also the detached camera check: hold LOD, culling and streaming as if seen from the original camera, then fly away and inspect. Include validation modes from the first integration. Do not treat timings taken with debug views on as shipping performance.
- *where:* PT README.md:946-962 (Table 5), :972-977 (detached camera), :930-936, :1000-1005
- *gain:* Finds wrong Hi-Z culling, LOD choices and streaming decisions; shows which content is expensive
- *cost:* M
- *needs:* None for raster versions. NVIDIA ray tracing validation (:940-944) is RT only
- *licence:* CC BY 4.0

**3. Shader optimisation review for compute and fragment shaders**

- *how:* 1) Check generated code for unwanted unrolling in loops over lights, material layers, texture layers and shadow samples (bigger code, instruction cache pressure, longer live ranges). 2) Keep temporaries in narrow scopes so fewer registers stay live. 3) Do not build divergent uber-shaders, and do not duplicate code through permutations that do not reduce divergence. 4) Count dependent memory reads before useful shading and reduce them; avoid branching on values fetched from global memory. 5) Measure register count, occupancy, active threads per warp and instruction cache behaviour (Nsight). The paper says nothing about HLSL wave intrinsics or subgroup operations.
- *where:* PT README.md:819-825, :832-834, :858-866, :868-881 (Table 4), :428-431
- *gain:* Better occupancy in clustered light loop, grass compute and material shading
- *cost:* S-M
- *needs:* Profiler; Nsight only on the desktop NVIDIA card
- *licence:* CC BY 4.0

**4. Precision and packing**

- *how:* FP16 for values that stay in registers and need no FP32 range (some material factors, roughness intermediates, packed radiance). Avoid repeated FP16/FP32 conversions. Flags, types and some material data in integer bitfields. The paper says not to assume FP16 raises scalar ALU throughput; the gain is data size, bandwidth and register pressure. No formats or error limits are given.
- *where:* PT README.md:845-856
- *gain:* Lower bandwidth and register use on the laptop
- *cost:* S per shader
- *needs:* shaderFloat16 / 16-bit storage must be capability checked with an FP32 path (my note, not in the paper)
- *licence:* CC BY 4.0

**5. Vertex data split and compact encodings**

- *how:* Split hot attributes (packed normal, UVs, tangent basis) from cold ones (second UV set, vertex colours, authoring data). Group attributes that are read together. Normals and tangents as octahedral or SNORM; tangent rebuilt from normal + packed tangent angle + handedness bit. Keep the number of distinct layouts small. Prefer structured or typed buffers, byte-address buffers for variable-size records. Index buffers can stay shared between raster and a later ray path.
- *where:* PT README.md:410-429, :439-449
- *gain:* Less vertex bandwidth now and a geometry record a ray shader can read later without remeshing
- *cost:* M
- *needs:* None
- *licence:* CC BY 4.0

**6. Many-light handling on top of the clustered lists**

- *how:* Keep the clustered lists for camera-visible surfaces (the paper says they fit primary shading). Treat sun and moon as their own path, not through the generic light loop or sampler. Prune lights by explicit energy and distance thresholds exposed as quality settings: aggressive for low presets (distant emissives, tiny lights), relaxed for high. No threshold values are given. RIS/ReSTIR (small candidate set, weighted by estimated contribution, one picked; :584-590) gives no formulas here and is noisy without reuse, so it is not for Carver now.
- *where:* PT README.md:592-598, :628-631, :731-735, :584-590
- *gain:* Cheaper light loop on the laptop, with the quality level under control
- *cost:* S
- *needs:* None
- *licence:* CC BY 4.0

**7. Priority queue with two budgets for chunk rebuilds and other dynamic updates**

- *how:* Written for BLAS updates; applying it to chunk remeshing is my transfer. Per frame set both an instance limit and a geometry-work limit; pick the highest-impact items that fit both, so neither many small nor a few large items spike the frame. Boost close objects by distance regardless of size or visibility. The figure shows distance threshold, priority queue, oldest/stale and deferred segments; its ~25% and ~38% updated are examples, not measurements.
- *where:* PT README.md:336-359
- *gain:* No frame spikes when terrain changes
- *cost:* S-M
- *needs:* None
- *licence:* CC BY 4.0

**8. Simplified material for rough, distant and low-value shading**

- *how:* Skip high-frequency normal and detail textures where rough or distant, but keep albedo, Fresnel, metallic and roughness behaviour so the cheap version does not turn brighter or sharper. Baked material proxies where full evaluation is too costly. The paper says this for secondary and cache-update rays; using it for distant raster shading or for Carver's light bake is my transfer. Its only texture LOD advice is for rays (ray cones, per mesh or instance scale factor, :511-517); nothing on raster texture sampling.
- *where:* PT README.md:474-487 (Table 3), :519-537
- *gain:* Cheaper distant shading and bake
- *cost:* S-M
- *needs:* None
- *licence:* CC BY 4.0

**9. Low-resolution sky and cloud environment map for indirect queries**

- *how:* Generate a small environment map from the procedural sky, atmosphere, clouds, moon and sun-side scattering; use it for ambient and indirect queries (and later for ray misses and cache updates) while the full sky renderer still draws the background. No resolution or update rate is given.
- *where:* PT README.md:717-721
- *gain:* Ambient and reflections follow the sky at low cost
- *cost:* M (S if a sky capture already exists)
- *needs:* Compute
- *licence:* CC BY 4.0


### Later, with a ray tracing level

**1. Cluster size: no rule or number in either document**

- *why:* Neither text states triangles or vertices per cluster. The DX article only says clusters can be made offline and stored, for example with meshoptimizer's clustered ray tracing support, and are built into CLAS then BLAS. So Carver must take size limits from the API or meshoptimizer docs, not from these. The article is DirectX 12 (Agility SDK preview, HLSL 6.10, driver 621.01, RTX GPUs); it does not mention Vulkan. Optional level only, with a plain BLAS/TLAS fallback.
- *where:* DX README.md:14-16, :64-70, :162; PT README.md:217-223, :373-377

**2. Keep triangle topology reusable (cluster templates)**

- *why:* Templates cache the topology part of a build; they pay off when the same index list recurs across space or time (skinned characters, tessellation patterns; the sample uses 636 patterns for terrain). Surface-nets chunks have data-dependent topology, so rock chunks would not gain unless regular patterns exist (my inference). A height grid with fixed patch patterns for mountains, and skinned characters, could.
- *where:* DX README.md:82-91, :107-117

**3. Tight, spatially coherent BLASes; merge and split rules**

- *why:* Merge geometry that is close and shares lifetime, update frequency, material behaviour, opacity behaviour and LOD policy. Split where a BLAS would have large empty regions, unrelated parts, mixed opaque and alpha-tested content or different update policies. Avoid very long thin triangles, large thin surfaces and dense overlapping cards. Do not over-split (memory, instances, build cost). Carver's 16 m chunks fit this if rock stays separate from vegetation.
- *where:* PT README.md:234-251

**4. Opaque, alpha-tested and blended geometry in separate ranges**

- *why:* Any-hit is costly. Separate them without needless BLAS fragmentation; keep any-hit very light with compact opacity data. Trees need trunk and branches as an opaque range apart from leaf cards. OMMs are optional hardware features and add preprocessing and memory; do not assume the laptop has them.
- *where:* PT README.md:201-213, :289-290, :432-435

**5. Instance count within budget**

- *why:* Shared BLASes for object groups that are updated, culled, streamed and LOD-selected together; proxies and batching that scale with distance; offline merging by spatial proximity and traversal cost. Measured extreme case: 14.7 ms to 11.4 ms (22%) by merging BLASes, hardware not stated. 40,000 to 280,000 grass plants as separate instances would work against this (my inference); the paper gives no grass method. PTLAS rebuilds only changed partitions but is an optional API level.
- *where:* PT README.md:291-295, :1059-1075; DX README.md:126-139

**6. Material records and the hit record**

- *why:* A hit supplies instance ID, primitive ID, barycentrics, distance and transforms; position need not be read from vertex buffers. Carver needs: instance ID and primitive ID leading to index, attribute and material records; compact opacity metadata; few coarse BRDF classes; each material compiled to full, simplified specular, diffuse-secondary and shadow-opacity variants. Optional non-indexed layout can carry per-primitive texel density for MIP choice.
- *where:* PT README.md:402-408, :451-456, :467-472, :519-524

**7. Update rules for changing rock chunks**

- *why:* Static BLAS: fast-trace build then compact. Dynamic with stable topology and bounded deformation: refit, checked against rebuild. Heavy deformation, large bounds changes or bad refit quality: fast-build settings, refit only where topology allows, periodic rebuild. A remeshed surface-nets chunk changes topology, so it is a new build, not a refit (my inference). Batch builds, overlap them with graphics on async, and budget them per frame by instance count and geometry work. Debris and moving doors break emissive proxies.
- *where:* PT README.md:314-332, :346-353, :280-285

**8. Wind and far LOD must agree between raster and ray data**

- *why:* Restrict dense animation such as foliage wind to patterns that scale in ray tracing if the raster/trace mismatch can be seen. Far trees can sit in their own partition because their motion is imperceptible. Cache-update rays may treat distant foliage as opaque, omit it or use proxies.
- *where:* PT README.md:296-298, :708-713; DX README.md:154-157

**9. Radiance cache data, if runtime indirect light is ever added**

- *why:* SHaRC: spatially hashed world-space cache with hash entries and accumulated/resolved radiance buffers, only active cells stored; updates more often near the camera and dynamic lights. It relies on temporal accumulation and can lag behind light changes, so it conflicts with the no-accumulation choice. The paper does not discuss baked lightmaps or probes.
- *where:* PT README.md:603-619, :694-708, :749-751

**10. Judgement (mine; the paper gives no per-effect cost): first effect = hard or near-hard sun shadow rays, inline ray query from compute, optional level**

- *why:* The paper calls RayQuery suited to shadow and visibility rays with no material dispatch, and visibility needs only opacity data. One ray per pixel toward a point sun gives no stochastic noise, so no denoiser is needed (general knowledge, not from the paper). Force-opaque on foliage keeps it cheap: the paper's SHaRC update went 0.69 to 0.31 ms that way, on an RTX 5090 at 1080p, which says nothing about the laptop. Gain over the current shadow work must be measured.
- *where:* PT README.md:900-906, :495-497, :1041-1043

**11. Judgement (mine): second = mirror-like reflections on water or polished surfaces; alternatively use rays only inside the light bake**

- *why:* One ray along the mirror direction needs no accumulation; rough reflections do. Bake rays have no frame budget. Not first: diffuse GI, ambient occlusion, soft shadows, many-light ReSTIR, full path tracing, because they depend on reuse and denoising, and the baked light already covers much of the static indirect light. The paper's only timings are RTX 5090 whole frames (4.30 ms baseline, 2.95 ms best) and cannot rank effects or predict the laptop.
- *where:* PT README.md:559-562, :767-772, :1011-1033


### Not usable

**1. Capability levels, asked for by name**

- *why:* The paper names four: Baseline hybrid (raster G-buffer, TraceRay or RayQuery, simple visibility rays, temporal denoising); Shipping performance (RIS/ReSTIR, AS compaction/refit, material LOD, radiance cache, NRD); Shipping RTX (SER, OMM, RTXDI, DLSS Ray Reconstruction, HitObject, RayQuery paths); Modern DXR (Clustered Geometry, Partitioned TLAS). No GPU models or generations are attached to them (PT README.md:168-184). All need ray tracing hardware, so none is usable on a laptop without it. Even the baseline level includes temporal denoising, and the lowest level is not a fit for Carver as written.

**2. Ray budgets per frame and resolution at 30 and 60 FPS**

- *why:* Neither document has any. The section titled 'Starting ray-budget model' (PT README.md:77-100) gives only per-signal priorities: visibility and reuse for direct light, VNDF for specular, one shallow bounce plus cache for diffuse, deeper cache paths at lower spatial rate. The only numbers are 16.67 ms at 60 FPS (:33) and case-study timings.

**3. Running without a denoiser or temporal accumulation**

- *why:* Not offered anywhere. The paper says denoising is part of the renderer (:755-758), lists temporal accumulation as central at low ray counts (:121-125) and calls ghosting and history lag more visible than single-frame error (:71, :143-145). For smearing it offers only: reject or cut history on camera cuts, disocclusion, lighting changes and cache invalidation; a confidence signal from the renderer (:769-779); decorrelating ReSTIR reuse (:794-797). All of these still accumulate. Nothing for a user who wants none.

**4. DLSS Ray Reconstruction, NRD, RTXDI/ReSTIR, SHaRC, NRC**

- *why:* Temporal reuse or denoisers, ray tracing hardware, and DLSS needs NVIDIA. None fits the laptop or the no-temporal rule. NRD and RTXDI licences are not stated in these documents and were not checked.

**5. SER and HitObject, Opacity Micromaps, Clustered Geometry, PTLAS, NVIDIA RT validation and Nsight**

- *why:* Optional hardware or vendor features (SER in Shader Model 6.9, DirectX preview SDK, NVIDIA driver 621.01). No use for the laptop unless capability checks pass.

**6. The DX12 clusters article as a raster technique**

- *why:* It is about building acceleration structures faster. Its one raster remark is that clusters are rasterized with mesh shaders (DX README.md:55-57), which Carver does not have; it gives no sizes, layouts, formulas or code.

**7. Wave operations and raster texture sampling advice**

- *why:* Asked about, but neither document covers them. 'Active threads per warp' appears only as a metric to profile.


### Surprises

1. The 'Starting ray-budget model' contains no ray counts, resolutions or frame budgets (PT README.md:77-100).
2. Primary visibility should generally stay rasterized (PT README.md:46-49); full path tracing of everything is not what is advised.
3. SER improved the SHaRC query pass (2.56 to 2.16 ms) but not the update pass (0.69 ms); removing any-hit with RAY_FLAG_FORCE_OPAQUE did, to 0.31 ms (PT README.md:1037-1043).
4. In the measured scene the radiance cache alone gave 14.2% (4.30 to 3.69 ms), about the same as SER alone at 12.1%, on an RTX 5090 at 1080p (PT README.md:1027-1031).
5. Naive Russian roulette is advised against at low sample counts; fixed depth and throughput limits are preferred (PT README.md:156-158, :657-659).
6. Refit is not always better than rebuild (PT README.md:321-322).
7. Hit positions usually need not be read from vertex buffers, and non-indexed geometry may be worth testing for ray work (PT README.md:402-408, :451-456), the opposite of normal raster practice.
8. Clustered light lists should not be the main light structure for ray hits off screen; a world-space grid is needed (PT README.md:592-604).
9. Clustered Geometry and PTLAS are described as an API-level path, not a separate hardware feature (PT README.md:182), and the DX article says driver 621.01 supports them on all RTX GPUs (DX README.md:162).
10. A rare bright sample divided by a tiny PDF is treated as harmful to history, not as noise that will average out (PT README.md:127-132).

### Not read

Read in full: pt_performance_whitepaper/README.md (all 1178 lines) and dx_clusters_and_ptlas/README.md (all 171 lines), in the Whitepapers repository. Also the root README and LICENSE and the first lines of the two folder licences. Not read: the PDF, Japanese and Korean versions, the images and figures (only some label text of image2.svg), blogs_demos, and every external link (DXR spec, meshoptimizer page, NVIDIA blogs, sample repositories), so their licences and limits are unchecked. Nothing was run, built or changed.
