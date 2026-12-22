# Opaque materials • 13A and 13B

## Edit materials in an existing level

Open **Window → Content Browser → Level materials**. This lists the saved surfaces in the
current level, including imported mesh slots and materials with no project copy. Double-click
a card or use **Edit material**. The selector at the top of the editor switches surfaces
without changing the viewport selection.

**Terrain base**, **Cliff faces** and **Snow cover** identify the assigned terrain layers.
In Davy Jones’ Locker, edit **Tidal gravel** for the base and **Salt shale** for cliffs.
**Inspect references** also lists terrain paint, scatter rules, mesh slots and face overrides.
Use **File → Save all** for level edits. **Save to project** publishes a reusable copy for new
uses. Existing levels keep their own values.

Under **Terrain relief**, turn off **Displacement** to flatten that material while preserving
its depth, normal map and packed height for blending. An instance can override the switch
independently. Relief requires opaque triplanar terrain with height data. The switch does
not add tessellation to ordinary imported meshes.

In **Window → Render Settings → Terrain and textures**, disable **Adaptive tessellation**
to keep displacement on the original terrain triangles. Disable **Displacement** to stop
geometric relief, parallax, and fine height shadows together. Device settings do not change
the level or project assets.

## Try the Slate sample

1. Open Window → Materials → Add Slate. This adds one named entry to the current level. Existing levels start with their original colors.
2. Choose Slate 1 in Carver rock to cover the cave chunks. Disable chunk tint and raw debug display for normal shaded materials.
3. Select an additive brush, a cutter or a standalone object. Pick Slate 1 under Surface. A cutter shades the exposed cut faces. To change just one side of a brush, open Face overrides. The six groups are signed axes in brush space, classified by the final face normal. A curved brush may have many triangles per group.
4. Use Auto for the geometry-specific mapping. Adjust the scale and rotation while editing the same material to update all its users. Save the level to keep the material and assignments.
5. The Surfel Albedo display shows diffuse reflectance at each sample. Inspect an individual surfel to see emission. Let the background bake settle after editing.

## Authoring

New material creates a shared level definition. Material names must be unique. Renaming updates Carver and level objects. Actor mesh slots prefer project asset IDs. Existing name-only references in separately saved actors may need reassignment after a rename. Moving actors sample the lighting at runtime and stay outside the static bake.

Use PNG or JPEG paths relative to assets/textures, such as slate_base.png. Use Reload maps after changing file contents. Missing and over-budget maps fall back to the scalar controls. Files must be at most 16 MiB and 2048 pixels per axis. Square, seamless sources work best.

| Control | Interpretation |
|---|---|
| Base color | Linear tint times sRGB base map. Unassigned objects retain their albedo. |
| Normal | Linear tangent-space map with positive green along increasing V. Strength zero flattens it. |
| ORM | Linear red ambient occlusion, green roughness, blue metallic. Roughness and metallic multiply their sliders. Set both to 1 for full map control. |
| Emission | The color tints the emission map in linear space. White keeps the map colors. Black disables emission. |
| Emissive strength | Multiplies emission from 0× to 1000×. 1× keeps the original brightness. Ctrl-click to type an exact value. Rebuild baked lighting and reflection probes to update stored lighting. |
| UV | Uniform tiling, rotation in degrees, U/V offset in repeats. World projections use metres. Primitive mapping uses local repeats. |
| Floor tint | Blends in as the upward normal component rises from Floor slope to 1. |
| Damp tint | Full below Damp height, fading to neutral over Damp falloff metres. |
| Macro variation | Low frequency world-space modulation of surface color. |
| Opacity | Reserved for later transparency support. This pass is opaque and casts opaque shadows. |

Auto uses world triplanar on Carver, dominant-axis planar on CSG and local analytic UVs on primitive meshes. XY, XZ and ZY force individual world planes. Dominant is the lower sampling cost alternative to triplanar. Carver has one shared rock assignment with slope and height tint controls.

## Lighting and bounds

Direct lighting uses GGX for assigned materials. Geometry normals drive occlusion and shadow bias. Static probe hits and surfel donors sample the CPU pages using geometry normals at full page resolution. Diffuse reflection accounts for the metallic fraction and ORM occlusion. Emissive donors inject radiance into the surfel solve once. The legacy probe volume represents reflected sunlight and local bounce, without a separate emissive channel. Specular and normal detail stay in the pixel shader. Filtered GPU samples can differ from the bake, particularly at grazing angles or smooth cave walls.

Up to 12 distinct map and color-space pairs share 512 × 512 RGBA8 pages. A full set takes 12 MiB in CPU page storage, approximately 16 MiB for the GPU mip chain and 12 MiB in temporary upload data. These are per-set sizes. Old resources can coexist with new ones during a replacement. The allocation guard checks the texture and staging requests before upload. Texture edits load synchronously. Each surfel adds two RGB values, about 4.6 MiB per full 200,000-sample set. Existing surfel, brick, shadow and in-flight frame limits remain in effect.

The optional Slate files are generated by tools/stone_pages.py. The PNG and JPEG decoder is stb_image in third_party/stb, with its license in the header.
