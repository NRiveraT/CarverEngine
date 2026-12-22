# 15C · Content Browser, streaming and Carver paint

## Import

**Window → Content Browser → Project → Import** opens the file picker. Choose a GLB or glTF. That starts background conversion, publication and attachment to the initiating level. When the import completes, drag the mesh card into the viewport. Save the level to persist the assignment. Choosing an already registered whole-scene source updates it. If the level path changes while the worker is running, only the project asset is published.

**Options** gives access to a custom name, scale and inspection of individual mesh nodes. Use the mesh context menu for reimport, source folder, references or duplication. Existing matching 15B snapshots recover dropped bindings from their project manifest on load. This can also restore a deliberately empty input in an older snapshot. Already upgraded snapshots keep intentional edits.

## Browser and assignments

- Imports expands into virtual collections for meshes, materials and textures used by that imported model in the level. Global categories, search and adjustable grid size work together. Favorites are session-local. Unloaded assets use icons. The in-level previews are inexpensive approximations.
- Double-click a mesh for its slots, a material for its parameters, a texture for a detail view or an actor for its editor. Opening a level keeps the normal confirmation flow.
- Drop a level material on a model to override that slot for that placement. Instance slots in Details can restore inheritance. CSG assigns the hit signed face group. A standalone primitive changes its entire surface. Carver changes the **level-wide base rock**.
- Drag a map to an input on the last selected material, or use **Materials → Drag maps to inputs**. New actor surface selections use material IDs when available. Legacy name-only references in external actor files have not been migrated. References shown by the browser are level-local.
- The current import representation bakes static node transforms and retains source hierarchy metadata. Alpha remains opaque pending 16B.

## Residency and quality

The 15B array exhausted its twelve bindings on base colors. 15C admits up to 96 distinct texture and color-space combinations. Every admitted map keeps a 128² preview shared by draw and bake lookups. Imports that exceed the cap fail instead of silently dropping bindings. Editing the raw material fields can still produce missing or over-budget inputs. Check the material diagnostics.

Visible surfaces request sharper detail using transformed slot bounds, camera distance and approximate projected size. Base colors and normals have priority. A 15% replacement margin dampens churn. One CPU task reads or encodes a chain at a time. The standard tier streams at most one chain per frame to a BC3 array of up to 22 layers. Each chain runs from 512² to 4². Normal X uses alpha, Y uses green, Z is reconstructed. Unsupported BC3 devices keep the previews. The mechanism streams whole detail chains rather than independent virtual texture tiles.

Steady texture payload ceilings before allocation overhead are 8 MiB for preview mip chains and 7.33 MiB for compressed detail. The preview array may temporarily coexist with its replacement and its upload staging buffer. A texture detail upload requests at most 349,520 bytes. The global device guards still apply. These are design limits, not measured performance. The CPU bake reads the preview tier. It does not depend on camera visibility or detail eviction. Imported compressed chains and preview data live under assets/mips. Retain original source textures. A cold conversion includes compression work, and final attachment still validates the cache on the UI thread.

Phase 38B adds a 1024² tier for small terrain sets at a device budget of 22 pages. It fits four linear BC3 chains and two RGB BC1 chains in 6.67 MiB before allocation overhead. The larger mip uploads in four stripes. A final transfer supplies the remaining mips down to 4² before publication. Large, imported or generated map sets retain the standard tier. See [Locker materials](assets/textures/locker/README.md).

## Paint atlas

PaintAtlas.h builds sparse CPU weight pages per owner and surface sheet. Each 16² page covers a metre and has a one-texel gutter on every edge. Each material used on a page gets an independent 8-bit plane. Planes are normalized to a total of 255 per texel. The LRU is limited to 256 pages or 2,048 planes, whichever fills first. The authoritative stamp list remains independent. Page IDs distinguish sheets and owners.

This is a CPU foundation only. A live brush, save integration, production surface projection, GPU evaluation and bake blending still need integration. There is no custom shader generation or material-specific shader permutation.
