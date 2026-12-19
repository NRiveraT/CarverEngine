# Phase 15A and 15B · Project content

## Importing Sponza

Open **Window → Content Browser → Project**. Choose **Import glTF / GLB** and browse to the file. The local GameEngine sample is at `C:/Dev/GameEngine/assets/models/Sponza/Sponza/sponza.glb`.

1. Set the asset name and scale. **Analyze** reads metadata and estimates geometry size. Counts describe the active scene before removal of degenerate triangles. Validation of external files and decoding happen during conversion.
2. Select the whole static scene or a mesh node. **Convert in background** launches one CPU worker. Cancel is cooperative between units of work. Closing the browser waits to present the result until it is opened again.
3. Review the result and choose **Add to project**. This publishes a manifest and leaves the current level alone. **Discard** leaves no visible asset. Already converted, content-addressed cache blobs may remain.
4. Select the project entry and choose **Add to level library**. Existing level maps get priority. Geometry cache validation and the initial level page build happen synchronously here and may briefly stall the editor.
5. In **Level meshes**, drag **Place static mesh** to the viewport or click it and then click the destination. The cursor places the original pivot. Save the level.
6. Each slot can use another level material. **Edit** opens its shared material. **Save independent copy** publishes a separate project material. Use **Project → Materials** to load it, then assign it in the level. A locally authored material uses **Save to project** to publish its own ID.

**Reimport** uses the same asset ID and can point at a replacement source. Check the node selection if the exporter reordered nodes. Publish the revision, then choose **Update level** in each affected level. Keep overrides enabled to retain matching level materials and assignments. Disable it to accept all source slot and material changes. Slot matching uses source material keys. Renaming source materials or changing the order of unnamed or duplicate source materials can require manual reassignment.

## What is stored

- `assets/catalog/<id>.asset` contains the model, node tree, source transforms, mesh indices, material dependencies, separate alpha metadata and immutable cache references. A display rename leaves the ID and level-local binding names intact.
- `assets/catalog/<id>.surface` holds an independent material. The shader and optional parent fields are data for future use. The current renderer uses the shared Standard shader. There is no generated shader per asset, paint layer or parameter combination.
- Mesh revisions live in `assets/imported`. Image blobs live in `assets/textures/imported`. Keep the catalog and both directories together. Older levels retain their scene-local bindings. Changes to project documents do not automatically rewrite level or actor files.
- The current static importer bakes node transforms and consolidates by material. Shared source instances expand into the placement budget. There is no skeletal import, animation, runtime scene hierarchy, compressed geometry decoder or editable per-node actor tree here.

## Memory and fidelity

The GLB reader loads the JSON header, reads only referenced geometry views, then streams individual images. Limits include 32 MiB JSON, 32 MiB embedded geometry views, 32 MiB linked buffers, 64 MiB cumulative parser allocations, 16 MiB per encoded image, 2048 pixels per dimension, 256 images and 512 MiB total encoded image input per project conversion. These separate guards leave total process memory unmeasured. No extra GPU resources are created by the converter.

Level limits remain 64 MiB of model geometry, 500,000 vertices and 500,000 triangles per import, 500,000 expanded static triangles, and twelve 512² pages shared by all materials. Deferred base maps get an average linear tint. Deferred detail maps use scalar defaults. Separate occlusion maps are retained as dependencies. Masked and blended material previews are opaque. Streaming, compression, and alpha rendering are still pending.

Both local Sponza sources use 25 material slots and three alpha materials. Tests publish to a separate fixture project. They do not add Sponza to user levels. A second full placement of either source exceeds the current static triangle budget.

## Carver material painting

`src/carver/PaintField.h` is a CPU authoring experiment. Store ordered brush stamps per stable Carver owner in local space. The sparse metre grid indexes only touched cells. Sample coverage at regenerated vertices or arbitrary surface points. IDs select reusable materials, independent of the number of vertex color channels. Erasing a material reveals what was underneath. A normal gate and shallow brush depth reduce bleed through opposite walls. Nearby parallel surfaces with matching normals may still need separate owner IDs or connectivity checks.

The prototype limits each field to 16,384 stamps and 65,536 cell references. It has no editor brush, scene persistence integration or GPU rendering yet. For production, rasterize dirty regions into bounded atlas pages with per-tile palettes and shared edge samples. Keep the authoritative stroke history independent of atlas eviction. Use the same blend weights for bake reflectance and shading. Treat wetness as a roughness and tint override so it can preserve the underlying rock normal. No shader permutation per combination.

## Order

15A registry → 15B static import → 15C compression and residency → 15D material editor and instances → 16B masking and translucency → 16A indirect specular → 16C effects. Custom shader authoring is deferred.
