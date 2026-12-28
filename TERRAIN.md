# Carver terrain

## Direct point editing

Select or drop a Surface Path, underground Path or Landmass. Drag a yellow point horizontally or select it and use **W** for constrained movement. **Alt-drag** copies a point with its width, shoulders, bank and bend settings. Open ends extend outwards. Interior and closed-loop points insert the copy after the original. **Ctrl+D** also duplicates a selected point.

Click the body to switch back to the whole object. **Delete** or **Backspace** acts on the active point first. **Escape** clears a point selection. With a whole object selected, **Ctrl-click** toggles another object, and **Shift-click** away from the path adds to selection. Shift near a path inserts or extends it. Select an open end to extend that end into empty space.

**Escape** cancels a drag. Release to commit one undo step. **Ctrl** inverts grid snapping. The copy needs horizontal separation from both neighbours, so extend first and use W to raise it. At the point budget the original stays in place.

## Cluster LOD

Use **Lit > Geometry > Cluster LOD** with GPU camera culling and Carver cluster LOD enabled in Performance. The inspector reads the same indirect commands used for drawing. Only this view splits multi-range color draws so each range can read its own slot. Costs in this view include that display work.

**Color individual clusters** is on by default. Each selected record has a different color. Move back from a large terrain patch, then approach it again. The same group can cover one large region from far away and several smaller regions up close. Turn the checkbox off to inspect depth in the hierarchy.

| Color | What was drawn |
| --- | --- |
| Green | Leaf with a parent |
| Blue | First parent level |
| Violet | Second parent level |
| Amber | Independent leaf with no suitable parent |
| Gray | Draw bypassed cluster selection |

The color list counts commands before GPU rejection. Rejected commands draw no pixels. The table above it shows what the GPU was sent, what it found in view and what it drew after the depth test, in objects, clusters and triangles. The GPU answers two frames late. **Freeze culling camera** keeps the original frustum, distance and depth decisions while you move, so everything hidden from that camera is missing when you look behind a wall. Leaving the view releases the freeze.

Each eligible material range has leaves of at most 128 triangles. Sets of up to four leaves can share a simplified parent with locked boundary edges. The next level can group up to four of those parents. No hierarchy crosses a material range or a terrain chunk. Measured simplification error and a projected size threshold control the switch. Each child evaluates the same parent decision before frustum and depth rejection. Shadows draw only full-detail leaves. A missing parent leaves its children independent.

Groups require an exact match with the original material interval. Small runs, paint edits, partial slots or insufficient budgets can use a single command instead. CSG and ordinary meshes can use indirect rendering while appearing gray in this terrain view. The performance panel lists submitted shadow, masked and glass commands. The CPU still prepares scene records, selects pipelines and materials, batches compatible draws, sorts glass and decides which shadow views to update. Merged ranges, incompatible groups, excess shadow views and resource failures can use direct draws. There is no GPU feedback or hardware measurement in the CPU tests.

The index suffix is capped at 4 MiB and the scene table at 4096 records. A chunk retains its original mesh for painting, picking, baking and collision. Only the inspector splits a multi-draw into individual commands to show region identity.

## Surface and collision checks

Additive boxes and cylinders with matching flat top planes retain their top height across a blend. Rounded and beveled primitives keep their authored profile. Test with noise off. Check the field separately from raw and final triangles. For collision, **Show > Collision** uses the selected physics topology. **Cave Stats** compares raw, rendered and collision triangles per chunk and shows reuse from the last static body update.

A curved cut can change its surface normal sharply within the allowed position error. During mesh extraction Carver keeps both endpoints of edges where the field normal turns more than 15 degrees. Chunk boundaries stay locked. If the protected result exceeds 8,192 triangles in a chunk, Carver retries the original reduction to keep collision work bounded. Flat areas still use planar reduction.

At grazing angles, a smooth Carver surface can face the sun while the supporting triangle faces away. The sun shader transitions from the triangle plane to the smooth tangent plane as the depth slope passes the PCSS correction limit. This uses the existing shadow samples. Changes to the extracted mesh invalidate the old lighting cache. Bake affected levels once to refresh it.

The collision worker tries half the final triangles. It locks open borders and checks winding, finite simplification error and the field at triangle centers and edge midpoints. The error limit is 8 percent of a voxel up to 2 cm. Results over 4096 triangles or outside tolerance use render geometry. Reduced indices share positions and count against the 96 MiB terrain limit. Camera LOD never supplies collision or bake geometry.

Planar reduction runs separately on each material range. Locked borders protect material seams and chunk edges even when several materials share a chunk.

| Task | Start here | Checks |
| --- | --- | --- |
| Selection and point drags | [CarverEditor.cpp](src/carver_ui/CarverEditor.cpp), [CarverTerrain.cpp](src/carver_ui/CarverTerrain.cpp) | [Terrain tests](tests/test_terrain.cpp), [level selection](tests/test_level_selection.cpp) |
| Flat tops and cut ordering | [Shapes.cpp](src/carver/Shapes.cpp), [Sdf.cpp](src/carver/Sdf.cpp) | [Field compatibility](tests/test_field_compat.cpp) |
| Extraction and collision | [CaveMesh.cpp](src/carver/CaveMesh.cpp), [Physics.cpp](src/engine/physics/Physics.cpp) | [Terrain tests](tests/test_terrain.cpp), [Play smoke tests](tests/test_play_smoke.cpp) |
| Cluster eligibility and draw decisions | [ClusterLod.h](src/engine/gpu/ClusterLod.h), [scene_cull.hlsl](shaders/scene_cull.hlsl), [Renderer.cpp](src/engine/gpu/Renderer.cpp) | [Draw and remap tests](tests/test_local_shadows.cpp) |
| Bake placement limits | [CarverSky.cpp](src/carver_ui/CarverSky.cpp), [WorldLighting.cpp](src/carver/WorldLighting.cpp) | [Offline bake plan](OFFLINE_LIGHTING.md) |

## Bevel individual features

1. Select a CSG brush, Carver box, cylinder, Landmass or Surface Path. For a compound, select the primitive first. Click the bevel tool next to Scale or press **Ctrl+B**. In **Viewport options > Handles > Bevel shortcut**, choose Ctrl+B, V or Unbound. Plain **B** still places a block.
2. Click a line or dot in the viewport. Hold **Shift** to add features and **Ctrl** to toggle them. Gold marks the selection. Green marks an existing width. Pink marks a brush intersection.
3. Drag **Bevel width** in metres or Ctrl-click the field to type. Set **Segments** to **1** for a flat chamfer, or **2 to 6** for a rounded profile. Start with **4**. A width of zero leaves the feature uncut.
4. Changing Segments preserves each selected width. Changing width keeps each existing segment count. **Delete**, **Backspace** or **Clear selected** removes the selected bevels. **Escape** returns to object selection.

A plain click away from a handle can select a different object in the same click. Shift and Ctrl remain available for editing the bevel selection. On path points, Shift and Alt keep their insertion and duplication gestures.

| Geometry | Selectable features |
| --- | --- |
| Box | 12 straight edges and 8 corners. Each has its own width and segment count. |
| Cylinder | Upper and lower rims. On an ellipse, radial width scales from the shorter radius. |
| Landmass | Boundary corner dots and individual top rim segments. Width tapers at rim ends. |
| Surface Path | Bend dots. Add a third point to a straight two-point trail first. A bevel splits the bend for meshing and preserves the editable control. |
| CSG intersection | Enable **Only cut edges** to isolate the seams shared by different brushes. Convex seams cut back and concave seams fill in. |

One segment preserves previous saved chamfers. The Segments setting changes the geometry. It does not change shading normals. Generated cuts follow the angle between the adjoining faces. For very short terrain bends, the compiler drops samples too close together. The 256 expanded points per terrain shape are shared among all bends.

For Carver, try a width of at least two voxels. Existing global rounding or blending can hide a smaller cut. **Round all edges** remains a separate primitive setting.

Cut bevels follow the brush pair and overlap along the original line in the lower-ID brush's local frame. Moving both together keeps the bevel. If a topology edit moves the edge off that line, reselect the new edge. **Clear cuts stored on this brush** removes all stored cut widths on that owner, including detached ones. Duplicating both brushes together carries their shared cut across.

To bound temporary geometry, cut discovery skips islands over 32,768 triangles and tracks up to 256 candidate edges per island. The editor stores up to 64 cut overrides per owner and applies up to 64 wedges per island, with a 65,536-triangle output guard. These limits only affect generated cut edges.

## Build without a chamber

New levels start with **World Settings > Carver world > Background > Empty**. Drop **Place > Shapes > Box** into open space as an **Additive** brush. Place a cylinder through it, then choose **Brush Type > Subtractive**. To plug the hole, place a smaller **Additive** box after the cylinder.

### Outliner order

- Carver and CSG each run in their own numbered order. **#1** runs first. Changing **Brush Type** keeps the brush in place. Folders and parent relationships organize the tree, so check the numbers even when the tree is filtered.
- Drag the plug to the **top edge** of the cylinder row. A green line shows where it will go. Drop there to reopen the hole. Drop at the **bottom edge** to plug it again. Right-click a row for **Move earlier** or **Move later**. A drag preserves the relative order of selected brushes from the same stack.
- A **center** drop still parents objects. Red edge feedback means the brushes belong to separate stacks. Reordering leaves links, transforms, standalone meshes and terrain rows alone.
- Landmasses, grades and solid treads provide terrain. In Empty worlds, chambers and passages hollow the resulting rock. Solid treads can bridge rooms. A subtractive shape attached to a room or passage with **floor at its y = 0** shares that floor. Detach or disable its floor to order the brush independently.
- Older files retain their existing rules. **~** marks a list position before conversion. The first reorder asks for confirmation because overlapping surfaces may change across the level. You can also choose **World Settings > Carver world > Use Outliner order**. Undo restores the previous rules and order together. Legacy shape-only levels keep their original air or rock background even when you change which brush runs first. Save the level to retain the new order.

- **Empty** supports freestanding rock, terrain and underground rooms in one level. A room dropped in air starts with its own exposed shell. Buried rooms need surrounding rock. Set **Rock mode** to Exposed to edit the floor, wall and roof thickness.
- **Rock** starts with solid surroundings. A cut makes a cavity. Use Empty when you want to see the exterior of a finite object.
- **Legacy** preserves the original background rules, including additive-first worlds, terrain and buried caves. Opening an older layout keeps these rules. Saving writes the version 4 format with the same policy. Switching background can affect the entire layout and is undoable.

Select surfaces in the viewport or Outliner. Click a visible handle to edit a point. Shift-click inserts points, Alt-click adds wall paths where supported, and Delete or Backspace acts on selected sub-elements. Escape returns to object selection.

## Build a trail

Drop **Surface Path** in empty space or on a primitive. **Build solid tread** creates a top, sloping shoulders, closed ends and an underside. Set **Tread depth** for thickness. Select a point and use **W** to lift it into a ramp. The placement outline shows the tread and its base.

On a landmass top, the tool starts in grading mode. A new drop on a surface starts slightly above it so the trail is visible on flat ground. Move the centerline down to cut a trail. Change **Build solid tread** at any time to switch between modes. Moving or deleting the supporting ground leaves the selected mode intact.

Saved paths keep their original grading behavior. If an old path only shows a line, select it and enable **Build solid tread**. The separate **Path** tool sweeps a round tube.

## First edit

1. In a new level, open **Place → Shapes → Landmass**. Drop it on the ground. The default footprint is 20 m square, with its top at the origin and 16 m of depth. In an empty view the cursor ray uses the world ground plane where possible.
2. Select a boundary point and press **W**. Lift two neighbouring points to form a hillside. **Shift-click** near an edge to insert a point. Press **Escape** to leave point editing and move the entire landmass. **Page Up / Page Down** nudge a selected point or the whole shape. Hold **Shift** for a smaller step.
3. **Base expansion** sets the difference between the rim and base. Positive values give a wider foot, negative values undercut the rim. **Rim rounding** softens the upper edge. **Surface noise** affects the ground. Every landmass has one closed, non-crossing outline. Combine overlapping masses for terraces and separated ones for floating islands.
4. Drop **Place → Shapes → Surface Path** across the hillside. Move the end points to different heights. **Alt-drag** a Surface Path point horizontally or use **W** and Alt-drag a gizmo axis. The copy inherits the cross-section. Either end extends an open trail. Other copies go after the selected point. Keep points separated in plan. Escape cancels while dragging. **Shift-click** to extend an open trail. On a closed loop it inserts on the nearest edge. **Add point** splits the span after the selected point or extends the last span. Select a point and press **Delete** to remove it.
5. Set **Grading** to **Both**, **Subtractive** or **Additive**. **Both** excavates high ground and builds up low ground. Set **Tread width**, **Left shoulder**, **Right shoulder** and **Bank**. Select a point and enable **Override cross-section** for a passing bay or a banked turn. The editor interpolates profiles between points.
6. Use **Even grade between ends** for a ramp. It spaces intermediate elevations by horizontal distance along the control polygon. The spline can still bend between points. **Follow land at control points** stores elevation offsets relative to the highest landmass at each point. Use absolute heights under floating islands and on stacked trails.
7. Choose a landmass or trail material. Paint still overlays the base assignment. Material boundaries follow mesh triangles. A single chunk falls back to its base slots if paint needs more than 128 contiguous ranges.

**Vertical reach** limits the height above and below the tread that grading can affect. Place the line close enough to meet the ground. If the trail cuts out on a steep slope, adjust its elevation, add intermediate points or increase reach. Keep the reach smaller than the separation between stacked routes. Grades apply in shape order and require a landmass. Solid treads supply their own rock.

## Chambers under terrain

Dropping **Chamber** on a landmass or graded trail places its floor one chamber height plus 2 m below the hit. This is a starting elevation. Check cover over the whole chamber on slopes and near ledges. Connect two rooms with **Passage** or drill to the surface with a through-cut. Moving the terrain leaves the authored room positions fixed.

In **Legacy** mode, adding the first landmass replaces the automatic buried-cave ground throughout the layout. Build enough rock to cover any existing buried rooms. The solid envelope combines the landmasses with exposed shells, grades the terrain, then removes chambers and passages. Free brushes use their own order. A later Additive brush can deliberately seal an opening. Removing the final landmass restores the original exterior rules. Version 3 layouts retain old primitive IDs and load prior cave and path records.

## Direct primitive controls

Select a single Carver primitive in the scene or Outliner.

| Key | Action |
| --- | --- |
| Q | Drag one of six local face handles. The opposite side stays fixed. Hold Alt when starting the drag for symmetric sizing. Escape restores the original shape. |
| W / E / R | Move, rotate or scale directly. Drag an axis to resize only that local dimension. Drag the center to scale all three. |
| Ctrl during a face drag | Invert the current translation snap setting. |

Expand **Compound shape** to add or edit individual parts. On a compound, pick a part for its face handles or clear part selection and press **R** to resize about the group origin.

**Half extents (m)** measures the distance from the center to each local face. On round shapes the radius and taper controls define the original profile. Scaling X stretches that profile, including rim bevels, along X only. Older levels open with the original proportions. A compound resizes each part along its own local axes and moves the centers along the group axes. It does not introduce shear.

## Safety and verification

- A terrain edit allows 128 points per form, 64 forms and 1,024 total points. Each form is bounded to 1,024 m per axis. Use several small landmasses to localize edits.
- Builds containing shapes check the union of occupied and dirty chunk regions separately against 4,096 unique chunks. The retained CPU mesh budget is 96 MiB per build, including debug mesh data. The previous mesh, worker scratch, collision, lighting and GPU storage have separate costs. Rejected edits keep the last successful mesh and report the error in **Cave Stats**. Undo or correct the edit before saving.
- Chunk and static placement geometry share the existing lighting snapshot limit of 1,500,000 indices and 1,500,000 vertices. The terrain uses the same mesh upload, material, collision and lighting paths as the cave. There are no additional screen-sized buffers.
- The **TerrainTests** target includes the CPU regression cases for cave shapes, terrain, grading, rebuilds, geometry budgets, collision, lighting and primitive manipulation. The interactive editor and laptop performance require separate visual verification.
