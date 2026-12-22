# Locker cave materials

The walls, ceilings and cut steps use [Cliff Side](https://polyhaven.com/a/cliff_side) by Dario Barresi, James Ray Cock and Jenelle van Heerden. The floor uses [Rocks Ground 08](https://polyhaven.com/a/rocks_ground_08) by Rob Tuytel. Poly Haven publishes both under [CC0](https://polyhaven.com/license).

The 1K diffuse JPEG is sRGB. The 1K DirectX normal JPEG uses the engine's increasing V convention. The linear PNG packs the original ARM channels and displacement in alpha, with white at the peaks. All six maps use the existing page pool. Strata and Scree supply the macro variation and the default maps for empty slots.

## Adjusting the cave

In Materials, edit Salt shale for the cliff layer and Tidal gravel for the base. Use Cliff faces and its slope transition to change where they meet. The height contrast control adjusts how the two surfaces interlock. The rock material also covers the cut steps.

With detail textures on, Rock relief controls the maximum apparent depth of opaque triplanar terrain in centimetres. The cave uses 8 cm for rock and 3 cm for gravel. Set it to zero to compare against the flat projection. The shading fades to the normal map between 4 and 12 metres. Relief also uses the damp tint and height range to lower roughness in damp crevices. The steps have the stone texture but retain their geometric edges.

The camera depth and colour passes move the same shared terrain vertices using filtered height from the resident base and cliff maps. The outline can move by at most a quarter of the relief setting in either direction (2 cm for the wall, 7.5 mm for gravel). The camera can subdivide the mesh locally up to four times. Paint runs share the underlying rock outline. If terrain includes cutouts or glass, it keeps its original outline to avoid splitting those boundaries.

The finer parallax search only moves material coordinates. A grazing ray can no longer punch a hole in opaque rock. Nearby shadows follow the displaced mesh. Collision, picking and probe rays retain the original geometry. To check coverage, compare a grazing view of a tunnel mouth and the floor transition with Rock relief on and off. Repeat with GPU clusters and fog enabled.

Rebake static probes once after changing the rock and ground textures to update reflected light. The scene keeps manual baking enabled.

## Checking 38A and 38B

Rebuild the editor and shaders together. Under **Performance → Device quality**, enable **Stream detailed textures**. The **Scene** preset allows all six 1024 px maps when the device budget and formats permit. **Laptop** and **Balanced** start with 512 px. If the existing allocation differs, use **Save on this device** and restart. The panel reports the actual allocation. The 128 px height maps stay resident so detail streaming cannot shift the outline.

Walk from Hub 1 into Salt drift. Move close to the wall, then sight along the outline of the tunnel mouth and move sideways across the entrance. Check **Terrain detail** in Performance for the chunk and extra triangle counts. They can lag by a background update. Use the ordinary perspective Lit view. Raw mesh, orthographic and cluster inspection views show the source topology. Test both with and without GPU submission. Watch for daylight through joined rock, a split along the floor transition, a shadow jump or a change in shape when sharper color maps arrive. Repeat in the Laptop preset at 1920 × 1080, targeting 33.3 ms per frame.

### Inspecting the camera mesh

Choose **Lit → Geometry → Adaptive Displacement** in perspective. Mint edges touch vertices inserted by subdivision. Dark edges join original vertices. The fill shows the signed distance each vertex moves along its normal, interpolated across each triangle. Blue goes inward, orange goes outward and gray stays put. The color range sets the distance for full intensity in either direction. Material parallax is excluded.

Turn off **Color by displacement** to see the edges over lit materials, or hide **Triangle edges** to inspect just the displacement. The guide counts the whole prepared camera mesh before GPU culling. The edge overlay draws terrain a second time, so switch back to Lit for timings.

### Checking 38C

In **Lit** walk along the wall in **Hub 2** under the vault light, then move the player light along the rock at a shallow angle. Look for contact shadows from larger edges and shorter shadows in the cracks. Cross the edge of a chunk, back away past 12 m and approach again. Turning around should reveal shadows from rock behind the camera. Compare with **Rock relief** set to zero and restore the saved values. No probe rebake is needed for this change.

**Performance → Terrain shadows** counts submitted draws, including those culled on the GPU. Refined draws are a subset. Cached views can show zero draws. Check with GPU shadows enabled and disabled, then repeat at 1920 × 1080 on Laptop in ordinary Lit. The target is 33.3 ms per frame. This cave has no active sun. A sunlit level is needed to check the directional shadow maps.

The camera and nearby light passes share the published triangle ranges, resident height maps and displacement fade. An unrefined chunk can still displace its original vertices. The near sun atlas covers the displacement range when available. The single sun map takes over when the atlas is disabled. Local shadow caches track the old and new affected views, including a change in the published mesh or height page. No additional shadow textures are allocated.

**Height-field shadows** under **Shadows** adds fine shadows in surface grooves. Point and spot lights share this switch in both the level and actor editors. It defaults to off. The saved player light and five chamber lights have it on. **Cast shadows** controls shadow maps independently and lets a ridge cast onto other surfaces.

The shader shares the starting height and tests three positions toward each enabled contributor and the shadowed sun. Each overlapping local trace can add up to six height samples per shaded pixel. Leave this switch off on fill lights for the laptop target. To check overlap in Hub 2, enable the two fire lights’ height-field shadows and move the player light past them. Watch that the vault light keeps its shadows as the other lights brighten. Restore the two switches afterward and profile with **Triangle edges** off.

### How the detail works

38A adapts the shared-edge and projected-error principles of [GPU Gems 2, chapter 7](https://developer.nvidia.com/gpugems/gpugems2/part-i-geometric-complexity/chapter-7-adaptive-tessellation-subdivision-surfaces) to Carver triangles. One worker uses resident height extrema, the relief settings, slope, distance, camera projection and screen size to choose subdivisions. Both sides of each edge use the higher requested level. A boundary outside the active set stays unsplit. Interior triangles join those exact edge samples. Camera movement uses a guard band and replaces complete sets at once. The topology changes in discrete steps. The error threshold guides selection and the memory cap can force a coarser level.

One job can snapshot up to 16 chunks, 16,384 original triangles and 768 KiB of source geometry. The additional output allowance is 1,152 KiB on Laptop and 1,792 KiB at higher page budgets. The GPU buffers are capped at 2 MiB for vertices and 1.5 MiB for indices. Upload staging is charged separately. Refined material ranges use GPU visibility where available. The rest retain their usual cluster selection. Without memory headroom, or with a vertex-indexed bake or live sculpt preview, the renderer keeps the source mesh. The saved Static Probes mode supports subdivision.

38B uses a smooth world-space offset shared by height, color, normals and roughness to break up repeats. The 1K tier packs opaque color into BC1 and the other channels into BC3. Each page appears only after all of its mip levels have arrived. The existing probe data remains valid.
