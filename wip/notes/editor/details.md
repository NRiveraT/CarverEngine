# New screen, step 1: the right side (tree, search, selection, details, assets)

Read on 24 December 2026 from `wt/editor` (commit 016e408 plus the uncommitted inspector work).
Nothing was built or run. Behaviour below is from reading the code. Counts are from `setting_stats.py`
(same folder) over the 17 levels in `wt/editor/levels` (16 have both files; `spike` has no carver file).
Paths are relative to `wt/editor/src`. "LV" = `live/LevelViewport.inl`, "LE" = `live/LiveEditor.cpp`.

## 1. The most important facts

1. Selection, batch edit, undo and the read-only inspector already exist and can stay. The new right side
   is mostly new layout around them.
2. The tree is flat (folders and parent links only). The mockup groups by kind (Land, Roads, Caves and
   cuts, Blocks, Objects, Lights). That grouping does not exist, and it conflicts with the operation order
   the tree shows and edits today (section 3).
3. "Player start" is in the mockup tree, but it is not a selectable thing: `LevelKind` has no such value
   (`engine/scene/LevelKey.h`).
4. The mockup has no World Settings. Today World Settings holds Paint and Scatter, which are bar tools 9
   and 0 (section 9).
5. The tree panel also holds pivot, Arrange (which includes the only Stairs maker), Group, Ungroup and
   Folder. None is in the mockup.
6. There is no "value bar" code. `ui::Label` (`live/EditorUi.cpp:154`) lays a row as name 40 % + widget
   filling the rest, so `inspect::Inspect` rows cannot be put side by side in a top bar.
7. Esc with a tool armed, or during a face drag, also clears the selection (section 4.3).

## 2. Frame order and state

`LiveEditor::BeginFrame` (LE:266): MenuBar, Toolbar, StatusBar, DockSpace, then `BlockTool` (LE:335).
Carver's `Update` (and so its picking and handles) runs before `LiveEditor::Update` (comment near LE:310).

`LiveEditor::Update` (LE:411), in order: `UpdateContent` 452, `SyncLevelSelection` 454, `ScenePanel` 455,
`InspectorPanel` 456, `SettingsPanel` 457, Log, Performance, Render Settings, `AssetsPanel` 462 (only if
`app.view.contentOpen`), material windows, `PlacePanel`, early return if `viewCovered_`, ViewportToolbar,
early return if `app.gameView`, `PrecisionInput`, `SelectionDimensions`, `ToolPalette`, diagnostics,
`AddMenu`, `PlacementInput` 639, SunGizmo, `Viewport` (gizmo + `PickLevel`), `Shortcuts` 642,
`CommitIfSettled` 643.

State (`live/LiveEditor.h` unless said):
| Variable | Meaning |
|---|---|
| `selected_` (`LevelSelection`) | ordered keys; `Primary()` = last = what Details shows (`live/LevelSelection.h:22`) |
| `selection_` (`LevelKey`) | the active key, used by the Selected* functions |
| `inspecting_`, `inspectionPart_`, `inspectionOutline_`, `revealInspection_` | read-only view of a protected Carver row |
| `hover_`, `candidates_` | under the mouse, and the stack Tab cycles |
| `app.focusOwner` | `this`, `&carver_` or null; decides which layer draws Details |
| `carver_.shape_`, `chamber_`, `passage_` | Carver's own selected ids |
| `carver_.multi_` | more than one selected: Carver handles off |
| `carver_.primitive_`, `pathPoint_`, `footprintPoint_`, `passagePoint_`, `passageEnd_`, `wallPoint_`, `passageWallPoint_` | point sub-selection; `HasPoint()` / `ClearPoint()` (`carver_ui/CarverEditor.h:34,40`) |
| `carver_.bevelMode_`, `painting`, `sculpt_.active`, `scatterPaint_`, `app.placing`, `app.pointerMode`, `precision_.tool`, `app.gameView` | today's "which tool" flags; there is no single tool variable |

Undo: nobody records edits by hand. `CommitIfSettled` (LE:2836) calls `Commit` (LE:2841) when
`!EditingLevel() && !ImGui::IsAnyItemActive()`; `Commit` compares scene and layout with `recordedScene_` /
`recordedLayout_` and `Record` (LE:2861) marks collision dirty. A new value bar that writes scene or layout
inside the ImGui frame before line 643 gets one undo step per drag without extra code.

## 3. Level tree and search

`ScenePanel` (LE:1321), window "Outliner", top to bottom: pivot combo (`pivotMode_`), `ArrangePanel`
button, "n selected", Group, Ungroup, Folder..., search (`outlinerFilter_`), dependency warning, a
2-column table calling `LevelTree`.

`LiveEditor::LevelTree` (LV:71):
- First row is the player asset (not the player start); click sets `openActorIndex=-1`.
- Rows come from `LevelItems::Rows()` (`live/LevelSelection.h`), rebuilt every frame: objects, actors,
  lights, fog, reflection, shapes, chambers, passages. No list clipper (every row is submitted).
  Frame cost not measured.
- Layout: "World root" (LV:246), then `scene.organization` folders and parent links
  (`live/LevelHierarchy.h`). No grouping by kind.
- Label `#n name` for ordered brushes (`~n` if `!layout.orderedShapes`). CSG objects and Carver shapes
  have separate numberings.
- Drag payload `"LEVEL_LINK"`: middle of a row = parent; top/bottom 28 % = reorder (`OutlinerDrop`);
  lambda `accept` LV:102, row lambda `draw` LV:137.
- Right-click: Detach from parent, Remove from folder, Select only this item, Move earlier/later.
- Badges: `C<scope>`, `Link #`, `G<group>`, "Fixed in Play", "Hidden"/"Protected", shape parts.
- Reordering a legacy-order Carver level opens the modal "Use Outliner order for Carver?" (LV:265).
- Double-click opens only actors (`openActor`).

Search: `outlinerFilter_.PassFilter(name + type + parts + material or mode)`. With a filter on, the result
is a flat list (no folders, no parents). Lights' or objects' materials and asset names of meshes are not
searched (type is "Mesh"); actor type is the asset name, so actors are found by asset.

Grouping rule that reproduces the mockup's counts for BobOmb (checked against the level files):
Land = landmass shapes (25), Roads = surface paths (7), Blocks = CSG objects with
`brushType != Standalone` (13), Objects = standalone objects (255). "Caves and cuts 3" = 2 subtractive
shapes plus the mock's tunnel. Lights 2 come from the mock level. Where chambers, passages, additive
Carver shapes, actors, fog and probes go is not defined by the mockup. "Door" and "Tunnel" as children of
"Room" need step 4 objects, or existing parent links.

Dead code: `LiveEditor::OutlinerItems` (LE:1380), `CarverEditor::OutlinerItems`
(`carver_ui/CarverDetails.cpp:20`) and `PlayerEditor::OutlinerItems` (`live/PlayerEditor.cpp:492`) have no
caller (`OutlinerBuilder` has no implementation). Do not build the new tree on them by mistake.

The design also lists a layer's on/strength/lock. These are not in the tree or Details; they are in the
"Terrain Layers" window (`CarverEditor::LayerPanel`, `carver_ui/CarverLayers.cpp:32`, `showLayers_`).
No saved shape uses a non-default layer setting.

## 4. Selection

### 4.1 Functions
- `SelectLevel(app,key,add,toggle)` LV:3. The one way in from tree and view. Refuses if
  `!CanSelectLevel`; clears `inspecting_`; `LevelHierarchy::Pick` (selects whole groups); resets all Carver
  ids and points, `bevelMode_`, `bevel_`; sets `multi_`, `focusOwner`.
- `SyncLevelSelection` LV:45. Copies a selection made by Carver handles (or `selection_`) into `selected_`;
  drops everything if any key became hidden or locked. Read the selection after this call.
- `CanSelectLevel` (`live/ArrangePanel.inl:2`): not hidden, not editor-locked, shape visible and not locked.
- `PickLevel` LV:393. Draws `Highlight` for every selected key, then hover; click selects; Shift adds,
  Ctrl toggles; empty or Shift drag = box select; Tab cycles; double-click opens actors. Skipped when
  `!LevelPickAllowed(HasPoint, bevelMode_, ...)`, over UI, flying, `!app.placing.empty()`, or a gizmo is hot.
- `Highlight` LV:290: selected = orange lines (brighter for primary), hover = cyan lines plus tint.
  Hover also shows a name tooltip.
- Second picker: `CarverEditor::ClickPick` (`carver_ui/CarverEditor.cpp:1163`) takes handle clicks first
  (only when `focusOwner==carver` and something is selected), and returns on `Pick::Surface`.

### 4.2 Point sub-selection
While `HasPoint()`, Details of the whole object still shows, `ParentDetails`, batch edit and transform
propagation are skipped, Delete/Duplicate act on the point (`CarverEditor::Shortcuts`,
`CarverEditor.cpp:645`), and `LiveEditor::DeleteSelection` returns at once.

### 4.3 Esc today
`LiveEditor::Shortcuts` (LE:2758) returns first if `!app.LevelShortcuts()`, Super, Alt, flying or a path
point drag; if paint/scatter/sculpt/text input it returns before Esc. Then: bevel mode off -> (return) ->
`HasPoint` clears point -> (return) -> gizmo drag active or cancelled (return) -> `SelectLevel({})`.
It does not check `app.placing`, `drag_` or `carver_.face_` before deselecting (those checks come after).
So by reading:
- Armed tool + Esc: `PlacementInput` (`live/PlacePanel.cpp:357`) disarms, then `Shortcuts` deselects in the
  same frame.
- Esc during a block face drag (`live/BlockTool.cpp:81`) or primitive face drag
  (`carver_ui/CarverShapes.cpp:752`) cancels the drag and also deselects.
- Esc on a CSG outline being drawn in Details (`live/CsgProfiles.inl:36`) cancels it; `Shortcuts` runs
  later with Details focused and also deselects.
Other Esc handlers: `CarverEditor.cpp:330` (paint), `CarverSculpt.cpp:210`, `Scatter.inl:140`,
`Precision.inl:219`, `CarverTerrain.cpp:111`, `CarverShapes.cpp:830`, LE:3019 (gizmo), LV:282 (modal).
The design needs one ordered Esc handler. Not run, so confirm with a scripted run (`engine/InputScript.h`).

## 5. Details: how it dispatches

`InspectorPanel` (LE:1985), window "Details":
1. `if (inspecting_)` -> `CarverInspectionPanel` and return (LE:1996).
2. `selected_.keys.size()>1 && !HasPoint() && SameKind()` -> `BatchDetails` and return (LE:2005).
3. Otherwise: `ParentDetails` (LE:1917, attachment + relative transform), `BevelTool(app,false)`, then
   `app.Tools()->DetailsPanel(app)`; empty text if none.
4. Afterwards, if the primary's `LevelCommands::Anchor` changed, `TransformSet` applies the same move, turn
   and scale to the rest of the selection and children (LE:2019-2027).

A mixed-kind selection falls to 3: it shows the primary only; non-transform edits change only the primary.

`LiveEditor::DetailsPanel` (LE:2083; returns false if focus is another layer), in this order:
reflection probe 2086, fog 2095 (`MistDetails`, `live/FogEditor.inl:33`), actor 2100, object 2120,
light 2204. `CarverEditor::DetailsPanel` (`carver_ui/CarverDetails.cpp:55`, needs `focusOwner==carver`):
`ChamberSection` (`CarverEditor.cpp:731`), `PassageSection` (`CarverPassages.cpp:223`), else
`ShapeSection` (`CarverShapes.cpp:279`), which calls `TerrainSection` (`CarverTerrain.cpp:337`) for
landmass and surface path.

Rules that live inside these panels and that a value bar must not bypass:
- Chamber radius/height also scales `sculpt`, and reverts if that fails (`ChamberSection`).
- Terrain position/rotation with sculpt blocks calls `terrain.LockDomain` (`TerrainSection`).
- Primitive size goes through `SetPrimitiveExtents` / `FollowPrimitive` / `carver::ResizePrimitive`.
- Mesh swap checks `ModelPlacementsFit` and resets overrides and playback (LE:2136-2150).
- CSG profile changes are accepted only if `BuildProfile` succeeds (`CsgProfiles`, `CsgProfiles.inl:115`).
- A working example of a viewport value field that keeps these rules: `SelectionDimensions`
  (`live/ArrangePanel.inl:250`, "Size (m)" for one box/sphere/cylinder object or one primitive, bottom
  left of the view). It is the closest thing to the value bar today.

## 6. Every kind of object: settings and what is changed

Caveat on the counts: "changed" = saved value differs from the struct default. I did not determine which
levels were made by hand and which by script (names like "01 / Wooden bridge | board 1" suggest scripts).
So each row shows items and also levels. Position, name, size and point lists are content, not preferences.

### 6.1 Settings per kind (rows in Details today)
| Kind | Settings | Count |
|---|---|---|
| CSG brush (object) | name, position, rotation, size, mobility (greyed), brush type, shape/mesh, CSG profile (Box only), albedo (if no material), material, 6 face materials, collides, cast shadows, affects GI, in reflections | 20; with a CSG profile 25 to 28 (outline, inset, hollow wall, clip top, mirror, shell ends, angle, height; sweep and revolve add 2) |
| Standalone primitive | name, position, rotation, scale, mobility, brush type, shape, albedo, material, collides, 3 rendering | 13 |
| Static mesh | name, transform 3, mobility, mesh, material, N slot materials, collides, 3 rendering | 11 + N (skinned: + board, clip, loop, speed, root motion) |
| Point light | name, position, rotation, enabled, type, colour, intensity, range, shadows, emitter radius, height-field shadows, lights fog, fog scattering | 13 |
| Spot light | the same + angle, softness | 15 |
| Actor | name, transform 3, mobility, asset, enabled, 3 rendering, "Edit actor asset", 1 per binding slot | 10 + bindings |
| Fog volume | name, enabled, transform 3, tint, contrast distance, edge fade, follow floor, rise height, noise, patch size, wind | 13 |
| Reflection probe | name, transform 3, enabled | 5 |
| Chamber | name, position (floor height shown twice), up, yaw, radius, height, rock mode (+5 thicknesses if exposed), auto dome, dome start; footprint; wall paths (s, height, blend, profile drawing); connect; delete | about 10 + 6 + lists |
| Passage | name, 2 ends (place, height), width, height, rock mode (+5), re-route, per point (position, width, height), wall paths (distance, side, falloff, drawing), delete | about 8 + 5 + lists |
| Carver brush (shape) | name, brush type, floor cut (subtractive), blend, attachment (angle/distance, height, around, normal, detach), position, rotation; one primitive: half extents, base size, round edges; compound: per part kind, combine, smooth, position, rotation, size, rounding; duplicate, delete | about 9 + per part |
| Path brush (shape) | the above head + radius, closed, slope warning, per point (position, Bezier, cross-section) | about 9 + points |
| Landmass | name, position, rotation, fine detail, depth, base expansion, rim rounding, mountain relief (+8), surface noise (+frequency), material, slope warning, points | 11, up to 20, + points |
| Surface path | name, position, rotation, fine detail, solid tread, depth or (grading, reach), follow land (+target), closed, width, left, right, bank, material, slope warning, points with tangents and overrides | 14 to 16 + points |
| Smooth stroke | name, strength, position, rotation | 4 |

Per-point corner and rim bevels of landmasses are edited only in bevel mode (`live/BevelTool.inl:137`).

### 6.2 What differs from default (items / levels)
| Kind (total items / levels) | Most changed |
|---|---|
| CSG brush (42 / 8) | position 41/7, size 40/7, albedo 24/5, rotation 19/5, material 17/4, shape 10/6, brush type 2/2, bevels 1, face materials 1, **CSG profile 0** |
| Standalone primitive (1030 / 5) | position, scale, material 711/2, collides off 590/4, rotation 589/4, albedo 573/4, shape 281/4, shadows off 213/3, mobility 2 |
| Static mesh (14 / 7) | model, position, mobility 8/6, material 4/4, scale 3/3, slot overrides 3/2 |
| Point light (72 / 11) | colour 68/11, intensity 63/7, range 54/6, emitter radius 51/3, shadows off 49/3, lights fog off 43/3, height-field 4/1 |
| Spot light (7 / 4) | intensity 6/3, angle 6/3, colour 5/3, softness 5/2, range 3/2, rotation 3/3 |
| Actor (13 / 4) | asset, position, rotation 4/3, scale 2/2, mobility 1; enabled and shadows 0 |
| Fog (5 / 5) | density 5, noise 5, position 5, feather 4, patch size 4, scale 4, tint 2, height 2, follow floor 1, wind 0 |
| Reflection (6 / 4) | position 6 only |
| Chamber (38 / 8) | footprint 29/5, wall paths 28/4, height 27/4, radius 26/4, shell 7/4, dome start 4/2; up and yaw 0 |
| Passage (32 / 6) | points 28/6, wall paths 15/1, width 8/4, shell 3/3, height 1 |
| Subtractive brush (58 / 13) | position 55, blend 49/9, several parts 19/1, rotation 11/6, attach 3/3 |
| Additive brush (192 / 10) | position 189, blend 167/8, rotation 42/3, several parts 34/2, along normal 11/1 |
| Brush primitives (500 / 13) | smooth 456/5, position 368, size 332/13, kind, rounding 152/5, rotation 19, op 12 |
| Landmass (34 / 3) | outline 34/3, depth 33/3, rim rounding 31/2, skirt 30/2, material 28/2, rotation 26/2, relief 8/2, fine detail 3/2, noise 0 |
| Surface path (10 / 4) | profile (widths) 9/3, depth 9/3, blend 8, reach 8/2, material 8/2, solid 5/2, follow land 2, fine 2 |

Excluded as artefacts: brush `mode` and `floorCut` differ only because the placement presets set them
(`carver/Shapes.cpp:534-605`); struct defaults are not always what a new object gets (landmass preset depth
is 16, struct 6). Pitch or roll is used by 160 of 609 rotated objects and 25 of 89 rotated shapes, so a
single "Turn" field as in the mockup needs the other two axes under the fold.

### 6.3 Proposed 5 to 8 per kind (my recommendation from 6.2; value bar takes the first 3)
| Kind | Primary rows | Fold |
|---|---|---|
| Block (CSG brush) | size, material, adds/cuts, colour, position, turn (+ walls when it has a profile) | shape/profile details, faces, collides, mobility, rendering |
| Standalone primitive / mesh | material, scale, position, turn, collides, shadows, shape or mesh | colour, mobility, slots, GI, reflections, animation |
| Light | colour, brightness, range, shadows, lights fog, (spot: angle, softness) | emitter radius, fog scattering, height-field, type |
| Actor | asset, position, turn, scale, edit asset, bindings | enabled, mobility, rendering |
| Room (chamber) | height, radius, position, rock mode, edit corners, connect | up, yaw, dome, thicknesses, wall paths |
| Tunnel (passage) | width, height, rock mode, re-route | ends, points, wall paths |
| Land | depth, material, rim rounding, base expansion, mountain relief | fine detail, noise, slope warning, points |
| Road | width, shoulders, material, solid, depth or reach | grading, follow land, bank, fine detail |
| Carved brush | size, blend, position, turn, adds/cuts | floor cut, attachment, parts |
| Fog | density, noise, size, edge fade, tint | height, patch size, wind, follow floor |

Note on the mockup's Room: today such a room is a CSG Box with an "Extrude" profile and a hollow wall
(see `today.png`); no saved level uses a CSG profile. "Floor: Stone" would be face material -Y; "Add
opening" has no function today (not in any `PlaceItems`); "Edit corners" is the outline grid in Details.

## 7. Read-only inspector (protected Carver rows)
Entry: `InspectCarver` (LV:28), only for Carver keys that fail `CanSelectLevel`; from the tree (row icon
lock or eye-off), or `--select` at start. It clears the selection. `CarverInspectionPanel`
(`live/CarverInspection.inl:187`): kind, ID, "Read-only", name, `InspectionReason` (LV:36: hidden / locked /
layer locked / guides hidden), Focus, Outline checkbox, Copy JSON, then field tables; "Solo" per
primitive sets `inspectionPart_`. Shortcuts stop after Esc and F while `inspecting_` (LE:2798). Esc leaves
it through `SelectLevel({})`. It does not cover protected scene objects, lights or actors (those rows are
just greyed). `tests/test_level_selection.cpp` has 13 cases, one for these rows; panels are not unit tested.

## 8. Batch editing
`BatchDetails` (`live/BatchDetails.inl:70`) + `SharedFields` (same file, top): position/rotation/scale move
the group around the last selected; only the touched field is written; mixed values show gold; a right-click
menu on a mixed field offers "Use this value for all" (the primary's value).
| Kind | Shared fields |
|---|---|
| Light | enabled, type, colour, intensity, range, spot pair, shadows, emitter, height-field, fog pair |
| Object | mobility (standalone only), collides, shadows, GI, reflections, material, albedo |
| Actor | enabled, mobility, rendering 3 |
| Fog | enabled, tint, density, edge fade, follow floor, noise |
| Reflection | enabled |
| Shape | enabled, strength, blend, floor cut |
| Chamber | auto dome, shell |
| Passage | shell (no transform rotation) |
The value bar for a multi-selection can use this list unchanged. `SharedFields::Row` draws through
`inspect::Inspect` and adds a reset button, so it has the same full-row layout problem.

## 9. What World Settings holds that the new tools need
`SettingsPanel` (LE:2222), docked behind Details: player bindings, "Carver rock" material, **Paint**
checkbox `carver_.painting` with brush material/radius/strength/erase, "Content Browser" button, Sun & Sky,
Indirect Lighting, Ambient, Reflections, Exposure, Shadows, fog, Player Start, then
`CarverEditor::WorldSettings` (`CarverDetails.cpp:69`): **Scatter** rules (`ScatterControls`,
`Scatter.inl:31`, `scatterPaint_`), Terrain materials, Carver world (background, order), generation,
exterior. Sculpt is its own window (`sculpt_.open` / `sculpt_.active`, Window menu).
The design does not say where World Settings goes. Keep it reachable (menu or a tab behind the tree).

## 10. Content browser, Ctrl+Space, dragging
- `LiveEditor::AssetsPanel` (LE:1805), window "Content Browser" (dockable, FirstUseEver 830x590), shown when
  `app.view.contentOpen` (saved in imgui.ini). Body: `ContentBrowser::Draw`
  (`live/ContentBrowser.inl:448`): toolbar (+Event, +Fragment, +Anim Board, +Material, Import, Options,
  Refresh, Search `filter`), folder column, thumbnail grid, size slider.
- No Ctrl+Space exists; no `ImGuiKey_Space` in the source. It can toggle `contentOpen`. A user with it
  docked (default layout: bottom, LE:884) would get the dock tab, not an overlay.
- It has no lights or primitives; those come from `LiveEditor::PlaceItems` (`PlacePanel.cpp:57`), shown by
  the Place panel, Shift+A (`AddMenu`, :219) and `ToolPalette` (:260), which the tool bar replaces. The
  Place panel also owns the mesh mobility combo (`meshPlacement_`) and "Exact placement"
  (`PlacementNumbers`, :95).

Drag sources (`ContentBrowser.inl:607-628`):
| Asset | Payload | How it lands |
|---|---|---|
| Actor, level mesh | `CAVE_PLACE`; also sets `app.placing` and `dragging_` | `PlacementInput` (`PlacePanel.cpp:331`): on release `placeNow` if `CursorInView` and no ImGui window hovered |
| Project mesh not in level | `CAVE_PLACE`; `dragMesh` | `UpdateContent` (:662, release at :784) attaches it, then as above |
| Material | `CARVER_SURFACE`; `dragMaterial`/`dragProject` | `UpdateContent`: on a CSG brush sets that face, on a mesh that slot, on a primitive the object; on rock changes the whole level's rock (or loads the paint brush if painting) |
| Texture | `CARVER_MAP` | material editor map fields (LE:1599) |
Other targets in Details: `MaterialPicker` (LE:1448, accepts `CARVER_SURFACE`), `MeshSlot` (LE:1842,
`CAVE_PLACE`). Place tiles use the same `CAVE_PLACE`.
Consequences: a floating asset window blocks drops where it covers the view; use a normal window, not a
popup, because `App::LevelShortcuts` (`engine/App.cpp:829`) is false while any popup is open.

## 11. Layout and shortcut traps for the new screen
- `App::LevelShortcuts` accepts keys only when a window from a fixed name list has focus
  (`engine/App.cpp:838-844`). Every new tool bar, value bar, hint line or right panel must be added, or
  keys die after clicking it.
- `BuildDefaultLayout` (LE:868) docks Place left, Outliner/Details right (27 % wide), four tabs bottom.
  `DockSpace` (LE:890) keeps an existing dock tree and builds the default only without one or after
  `resetLayout_`. The menu item is "View > Reset layout" (LE:765), the design says "Window".
- "Offer the new layout on first start": `kLayoutVersion` (LE:206) exists but LE:894 overwrites
  `app.view.layoutVersion` every frame; compare before that line.
- Any docked window in the central node sets `viewCovered_`, which turns off placing and picking.
- Details, search and tree are two separate windows today; the mockup is one column. Two docked windows
  without tab bars can give the same look (not tried).

## 12. Open questions for the plan writer
1. Tree grouping by kind: how is operation order shown and reordered inside or across groups?
2. Where do pivot, Arrange, Group/Ungroup/Folder, World Settings, Terrain Layers and the player asset go?
3. Is "Player start" a new selectable kind or a fixed row that only moves the camera or arms placing?
4. Value bar: factor each panel's rows into functions used by both, or a second small set per kind (6.3)?

## Not checked
- Nothing built or run: Esc findings, frame cost of the tree, drag and drop, layout behaviour.
- `ArrangeLevel.h`, `ContentBrowser` import and thumbnail code, `AnimEditor.inl`, `MeshPreview.inl`,
  material editor, actor board and Player window details.
- Which levels are hand-made. Sculpt use is small (one world sculpt layer) and was not broken down.
- Settings counts are counted from the panel code by hand, not by a tool.
