# Tools: everything that places, draws or edits (preparation for step 1 of the new editor)

Source read: `wt/editor/src` (current engine plus the other session's inspector work). Read only.
Nothing was built, run or tested. All behaviour below comes from reading code. Paths are relative to `wt/editor/src`.
"Proposal" and "judgment" mark my own opinion. Everything else is code with file:line.

## 0. Short answer for the plan

- No new screen exists yet. There is a small left strip (`ToolPalette`, live/PlacePanel.cpp:260-328). It only arms placement items.
- Almost all placing goes through one string, `app.placing` (engine/App.h:432). So most tools can start through `LiveEditor::Arm(app,id)` (live/PlacePanel.cpp:71-86).
- Sculpt, Paint, Scatter and Bevel do not use `app.placing`. Each has its own flag and its own start place.
- Room, Opening: no function. Stairs: only a settings block in the Arrange popup. Details in section 8.
- "Stay active" is the opposite of today. Placing ends after one click (6 `clear()` lines, section 3).
- Esc is handled in about 12 places with no single owner. Several states undo two or more steps at once (section 6).
- The design has 9 steps (spec section 12). This covers step 1 only. The design says the other session's inspector work must be committed first.

## 1. State that says "what tool is on"

| State | Where declared | Meaning |
|---|---|---|
| `app.placing` (string id), `placeNow`, `placeAtPixels` | engine/App.h:432-434 | armed item; empty = none |
| `app.pointerMode` (default true) | engine/App.h:424 | true = Q (select, face dots), false = W/E/R gizmo |
| `app.gameView` | engine/App.h:427 | G view, no editing |
| `app.clickConsumed`, `focusOwner`, `actorEditorFocused` | engine/App.h:419-421 | click and keyboard ownership |
| `carver_.painting`, `carver_.brush` (`PaintStamp`) | carver_ui/CarverEditor.h:89 | paint mode |
| `carver_.sculpt_` {`open`,`active`,`tool`,`radius`,`dragging`,...} | carver_ui/CarverEditor.h | sculpt window and mode |
| `carver_.scatterPaint_` (rule index, -1 off), `scatterRadius_=2`, `scatterInclude_=false` | carver_ui/CarverEditor.h:111 | scatter mask brush |
| `carver_.bevelMode_` | carver_ui/CarverEditor.h:82 | bevel handles |
| `carver_.pathPoint_`, `primitive_`, `footprintPoint_`, `wallPoint_`, `passagePoint_`, `passageEnd_`, `passageWallPoint_` | carver_ui/CarverEditor.h | selected sub-element; `HasPoint()`/`ClearPoint()` at the top of the class |
| `carver_.pointGesture_`, `tangentDrag_`, `face_` (axis -1), `paintGesture_` | carver_ui/CarverEditor.h | drags in progress |
| `precision_` (tool None/PickPlane/Distance/Angle, plane, numeric, numericItem) | live/LiveEditor.h | measure, workplane, exact numbers |
| `drag_`, `levelDrag_`, `marquee_`, `dragging_` (tile drag), `layingFootprint_` | live/LiveEditor.h | drags in LiveEditor |
| `selection_`, `selected_`, `inspecting_` | live/LiveEditor.h | selection; `inspecting_` = read-only locked item |

There is no single "active tool" variable. The plan needs one (proposal).

## 2. Frame order (decides who gets a click or a key first)

- Tool order: CarverEditor, then LiveEditor, then PlayerEditor (main.cpp:397-407). All `BeginFrame` run first, then `Update`.
- `LiveEditor::BeginFrame` (live/LiveEditor.cpp:266): retires drags when the mouse is up, including `Arm(app,{})` after a tile drag (:268-277); leaves all modes outside Edit (:279-292); menu, toolbar, status bar, dock space; `carver_.viewportCovered_ = viewCovered_ || precision_.tool!=None` (:303); G key (:305-309); game view resets and `Arm({})` (:310-317); Q/W/E/R set `bevelMode_=false` and `Arm({})` but leave paint, sculpt, scatter on (:318-323); `BlockTool` only if no brush, measure, placing or bevel (:325-335).
- `CarverEditor::Update` (carver_ui/CarverEditor.cpp:219-323): `UpdatePointDrag` :222; `SculptTool` first; `PaintScatter`; `PaintTerrain` if `painting && placing.empty()`; `handles` condition :300; overlays; bevel early return :313; `ShapeFaces` :317; `if (!PlaceUpdate(app) && handles) ClickPick` :318; `Handles`; `Shortcuts`.
- `LiveEditor::Update` (live/LiveEditor.cpp:411-647): `PlacePanel` :466; `ViewportToolbar` :471; game view returns :472-476; `PrecisionInput` returns :477-482; `SelectionDimensions`; `ToolPalette`; `AddMenu` :638; `PlacementInput` :639; `SunGizmo`; `Viewport` :641 only if no brush mode or something is armed; `Shortcuts` :642.
- Result of :641: while painting, sculpting or scattering there are no light icons, no player start, no gizmo and no click selection.

## 3. Placing: how it starts, runs and ends

### 3.1 Items (the list is data: `PlaceItem` {id, category, label, pictogram, tooltip}, engine/App.h:67-73)

| Category | Ids | Source |
|---|---|---|
| Cave | `cave.chamber`, `cave.passage`, `cave.wallpath`, `cave.passagewall` | carver_ui/CarverPlace.cpp:51-61 |
| Shapes | `cave.shape.` + skylight, alcove, room ("Lobed room"), shaft, pillar, boulder, arch, empty, box, sphere, cylinder, capsule, cone, ellipsoid, torus, path, landmass, surfacepath | carver_ui/CarverShapes.cpp:248-266 (order `kPresets` :119) |
| Lights | `scene.light.point`, `scene.light.spot` | live/PlacePanel.cpp:62-63 |
| Primitives (1 m) | `scene.box`, `scene.sphere`, `scene.cylinder`, `scene.plane` | live/PlacePanel.cpp:64-67 |
| Actors | `scene.playerstart`, `scene.actor.<name>` (Object actors) | live/PlacePanel.cpp:59-61 |
| Not listed, but armable | `scene.model.<name>` | live/ContentBrowser.inl:794 |

That is 29 items plus one per object actor. The design says 31.

### 3.2 Ways to start

| Entry | Code | Uses `Arm`? |
|---|---|---|
| "Place" panel tile click | live/PlacePanel.cpp:187 | yes |
| "Place" panel tile drag | live/PlacePanel.cpp:188-196 (writes `placing` :194, `dragging_=true`) | no |
| Shift+A menu `AddMenu` | live/PlacePanel.cpp:219-257 (writes `placing`, `placeNow`, `placeAtPixels` :246-250) | no |
| Left strip `ToolPalette`: Cave buttons, flyouts Shapes/Lights/Primitives (no Actors) | live/PlacePanel.cpp:260-328 (:290, :314) | yes |
| B key: `Arm(app,"scene.box"); pointerMode=true` (not blocked by brush modes) | live/LiveEditor.cpp:2769-2772 | yes |
| Content Browser actor/player start/mesh drag; project mesh drop | live/ContentBrowser.inl:616-627, :794 | no |
| Actor editor "Place in level" | live/PlayerEditor.cpp:656 | no |
| `--carver-debug placing:<id>`, `placenow` | live/PlacePanel.cpp:333-347 | no |
| Menu "Add" (box, light, probe, fog...) creates at once, 4 m in front of the camera | live/LiveEditor.cpp:736-747, `SpawnPoint` :2957 | does not arm |

`Arm(app,id)` with a non-empty id: ends measure/pick and numeric entry, sets `bevelMode_=false`, `painting=false`, `sculpt_.active=false`, `scatterPaint_=-1` (:72-82). It **toggles**: `placing = placing==id ? "" : id` (:83). A tool bar button that must "stay on" cannot call it blindly twice.
`Arm(app,{})` only clears placing and measure. It does not turn brush modes off.
Writers that skip `Arm` also skip the brush-mode reset (except :246 and :192, which turn bevel off).

### 3.3 What happens while armed

| Id group | Handler | Clicks | What it draws |
|---|---|---|---|
| `scene.playerstart`, `scene.actor.*` | `PlacementInput` live/PlacePanel.cpp:392-419 | 1 | ghost |
| `scene.model.*` | :420-446 | 1 | ghost |
| lights, primitives | :448-500 | 1, or drag a floor rectangle for primitives (`DragFootprint`, live/BlockTool.cpp:44-77; x,z set, height stays 1 m, min 0.1 m) | yellow ghost |
| `cave.chamber` | `PlaceUpdate` carver_ui/CarverPlace.cpp:116-143 | 1 (radius 8 m, height 8 m) | outline and height line |
| `cave.passage` | :144-175 | 2 (chamber, then chamber or passage; first stored in `connectFrom_`) | green outline and line; red dot if no target |
| `cave.wallpath` | :176-194 | 1 on a chamber wall | |
| `cave.passagewall` | :195-210 (`AddPassageWallAtCursor`) | 1 on a passage | |
| `cave.shape.*` | :211-236 (`ShapeAtRay` carver_ui/CarverShapes.cpp:634-695, `DrawShapeGhost`, `AddShape`) | 1 | shape ghost |

- Lights go 0.5 m off the surface. A miss places 6 m along the ray for lights and primitives (live/PlacePanel.cpp:378-389) and 20 m for cave items (carver_ui/CarverPlace.cpp:92).
- `free` = chamber or preset >= Box: may use exact placement and the workplane (carver_ui/CarverPlace.cpp:95). Attached presets (skylight, alcove, ...) need a host.
- While armed: `PickLevel` returns (live/LevelViewport.inl:401-406), Carver handles are off, face dots cleared, bottom-left size box hidden, `BlockTool` off. A tool that stays on cannot select or edit what it just placed unless the plan allows selection while armed.
- Text on screen while armed: only in the "Place" panel: "Placing X", tooltip, "Shift+click keeps placing; Esc stops." (live/PlacePanel.cpp:200-208). No hint line in the view.

### 3.4 How it ends

| Line | When |
|---|---|
| live/PlacePanel.cpp:354 | tile drag released outside the view |
| :357-359 | Esc (`!placing.empty() && LevelShortcuts()`), for every id |
| :414 | actor or player start placed (kept only with Shift, never for player start) |
| :441 | model placed (kept with Shift) |
| :498-499 | light or primitive placed (kept with Shift) |
| carver_ui/CarverPlace.cpp:245 | cave item placed (kept with Shift+click) |
| carver_ui/CarverPlace.cpp:247 | click that placed nothing and need not keep armed |
| live/LiveEditor.cpp:276, :287, :316, :323 | mouse release after tile drag; leaving Edit; game view; Q/W/E/R |
| live/Viewport.cpp:125, :356, :364 | measure start; toolbar Q; toolbar W/E/R |
| live/SceneDialog.cpp:49 | level changed |

For "stay active": change PlacePanel.cpp:414, :441, :499 and CarverPlace.cpp:245. Decide about :354 and :247.

### 3.5 Exact numbers and mesh type (Place panel)

- "Exact placement" header: `PlacementNumbers` live/PlacePanel.cpp:95-138, for `scene.*`, `cave.chamber`, presets >= Box. Position and size, button "Place at coordinates" (`precision_.numeric`, `placeNow`). Used at live/Precision.inl:187-200.
- "Mesh placement" combo (live/PlacePanel.cpp:88-93): Default (CSG shape) / Static mesh / Stationary / Movable, state `meshPlacement_`, used by `AddObject` (live/LiveEditor.cpp:2973-2986). Default brush type is Additive (engine/scene/Object.h:49).

## 4. Editing what is already there (the Select tool)

| Action | Code | Condition |
|---|---|---|
| Click, box select, Tab cycles | `PickLevel` live/LevelViewport.inl:393 | `LevelPickAllowed` (live/LevelSelection.h:13-18), not armed |
| Move/turn/scale gizmo W/E/R, Alt-drag copies, Esc restores | `LevelGizmo` live/LiveEditor.cpp:3012-3078 (Esc :3019) | `!pointerMode` |
| Face dots on an object | `BlockTool` live/BlockTool.cpp:79-144 (Esc :81, no focus check) | `pointerMode`, one object |
| Face dots on a Carver shape, Alt = from centre | `ShapeFaces` carver_ui/CarverShapes.cpp:733-805 (Esc :752) | `pointerMode`, not terrain or path |
| Sub-element handles | `Handles` carver_ui/CarverEditor.cpp:1323-1351; `ShapeHandles` CarverShapes.cpp:810-912 (tangent Esc :830) | `HasPoint()` and focus |
| Click a path point and drag, Alt copies | `ClickPick` CarverEditor.cpp:1163-1320; `StartPointDrag`/`UpdatePointDrag` CarverTerrain.cpp:74, :102 | |
| Shift+click inserts a point (path, land outline, passage, chamber footprint) | `ClickPick`; `InsertTerrainPoint` CarverTerrain.cpp:144; `InsertPassagePointAtCursor` CarverPassages.cpp:360 | |
| Alt+click adds a wall path (selected chamber or passage) | `ClickPick`; `AddWallPathAt` CarverWallPaths.cpp:84 | |
| Picking radius 14 px; tooltips per hit type | `PickAt` CarverEditor.cpp:987-1112; `HoverHint` :1114-1160 | good source for the hint line |
| F, Ctrl+D, Del, PageUp/Down 0.5 m (Shift 0.1 m) on a sub-element | `CarverEditor::Shortcuts` CarverEditor.cpp:645-716 | `HasPoint()` and focus |
| F, Ctrl+G, Ctrl+D, Del/Backspace on the selection | `LiveEditor::Shortcuts` live/LiveEditor.cpp:2758-2805 | |
| Size box bottom left ("##local_dimensions") | `SelectionDimensions` live/ArrangePanel.inl:250-288 | one object or primitive, pointer mode. A model for the value bar |
| Bevel | `CanBevel` live/BevelTool.inl:104-116, `ToggleBevel` :118-135, `BevelTool` :137-340; Ctrl+B or V (`view.bevelShortcut`), toolbar button live/Viewport.cpp:370-375 | settings in Details: width, segments, Only cut edges, Clear |
| CSG profile (Box/Extrude/Wedge/Roof/Sweep/Revolve, Inset, Hollow wall, Close shell ends, Clip top, Mirror X) | live/CsgProfiles.inl:115-163; 2D grid `EditProfileGrid` :3-113 (Cancel/Esc :36) | Box brush objects only |
| Arrange popup: align, distribute, mirror, repeat, copies, CSG cut group, stairs, hide, lock | live/ArrangePanel.inl:10-246; button in Outliner live/LiveEditor.cpp:1331 | |
| Measure, workplane | `PrecisionMenu` live/Viewport.cpp:121-172 (start turns off Arm, bevel, paint, sculpt, scatter :123-131); `PrecisionInput` live/Precision.inl:214-312 | |

## 5. Brush modes

| | Paint | Sculpt | Scatter |
|---|---|---|---|
| Start | Checkbox "Paint Carver surfaces" in World Settings (live/LiveEditor.cpp:2234) | Window > "Sculpt terrain" sets `sculpt_.open` (:753), then button "Start sculpting" (carver_ui/CarverSculpt.cpp:192-197) | World Settings > Terrain scatter > rule > "Paint mask" (carver_ui/Scatter.inl:100-109) |
| Flag | `painting` | `sculpt_.active` | `scatterPaint_` = rule index |
| Turns off others | nothing | bevel, sub-element, face drag | painting, sculpt, bevel, placing |
| Settings shown | material, radius .1-4, strength, Erase, stamp count, "Remove last stamp" (:2235-2245) | 11 tools (Raise, Lower, Inflate, Deflate, Fill, Cut, Flatten, Plane, Terrace, Noise, Smooth), Object/World, radius .1-32, strength, soft edge, spacing, mode values | Include (default off = erases, red circle), brush radius (:110-116) |
| Needs | `brush.materialId` not empty, else clicks do nothing (`PaintTerrain` CarverEditor.cpp:325-398); default empty (carver/PaintField.h:31-37) | Fill/Cut need ordered shapes (`EnableShapeOrder`) | an existing rule; "Add scatter rule" code is inline UI (Scatter.inl:38-43); max 8 rules, 64 stamps each (engine/scene/Scatter.h:38) |
| Ends | Esc (CarverEditor.cpp:330-336): cancels stroke, else exits | Esc (CarverSculpt.cpp:210-214): cancels stroke, else `active=false`. `CancelSculpt` :44-53 | Esc, placing, painting or sculpt (Scatter.inl:139-140). No stroke cancel: stamps are stored at once |
| Blocks sculpt window | | window not drawn at all while armed, painting, scattering or rock hidden (:104-108) | |

- Material drag onto rock while painting loads the brush (live/ContentBrowser.inl:811-814). `[` and `]` resize all three brushes.
- Paint works on rock only. CSG and mesh materials are set by dropping from the Content Browser.
- Keeping the World Settings and sculpt windows as the only way to reach these settings would break "rarely used settings under one fold". The values used most need a second home in the value bar.

## 6. Esc today

Handlers: CarverTerrain.cpp:111 (point drag), CarverSculpt.cpp:210, Scatter.inl:140, CarverEditor.cpp:330 (paint), CarverShapes.cpp:752 (face) and :830 (tangent), Precision.inl:219, PlacePanel.cpp:357 (armed), BlockTool.cpp:81 (object face), LevelViewport.inl:282 (modal), CsgProfiles.inl:36, LiveEditor.cpp:2784 (bevel), :2792 (sub-element), :2796 (deselect), :3019 (gizmo). Dialogs: SceneDialog.cpp:125, WorkDialogs.cpp:60. Also BehaviorCanvas.inl:590, PlayerEditor.cpp:1220, Play mode App.cpp:1183.

`LiveEditor::Shortcuts` order (live/LiveEditor.cpp:2761-2801): focus and drag gate :2761; bevel key; B; Ctrl keys; return if game view or brush mode :2781; bevel Esc :2783-2788; `HasPoint` Esc :2791-2794; return if gizmo drag :2795; **Esc deselects :2796**; only after that the checks for armed and face drag (:2799-2800).

One press, more than one step (from code order, not run):

| State | What one Esc does today |
|---|---|
| Armed item and something selected | disarm (PlacePanel.cpp:357) and deselect (LiveEditor.cpp:2796) |
| Dragging a floor rectangle | ends drag, disarms and deselects |
| Paint mode, no stroke | exits paint, then deselects (flag already false at :2781) |
| Scatter brush | exits and deselects |
| Sculpt on, not dragging | off and deselects |
| Object face drag | restores and deselects |
| Shape face drag | restores and deselects (and clears the picked primitive if any) |
| Bezier tangent drag | restores and clears the sub-element |
| Profile grid drawing | probably cancels and deselects (depends on focus, not checked) |

Already one step: path point drag, gizmo drag, measure, bevel mode, selected sub-element, paint or sculpt stroke.
Proposal: one place decides Esc, in this order: drag, shape, tool, selection. The other handlers report "what I have open" instead of reading the key. Then one scripted test can walk every step.
ImGui keyboard navigation is on (engine/App.cpp:120). How ImGui popups take Esc was not checked.

## 7. Keys, windows, scripting

- Keys 1-0 and Ctrl+Space: no use found in engine, live or carver_ui (searched for digit and Space key names).
- Used: Q/W/E/R (also engine/App.cpp:864-865), B, G, F, F1, F4, Ctrl+B or V, Ctrl+N/O/Z/Y/D/G.
- `App::LevelShortcuts` (engine/App.cpp:829-849) has a fixed list of window names. A new tool bar, value bar, hint line or search window must be added, or all level keys (Esc too) stop after a click in it. "##local_dimensions" is not on the list today (not tested).
- Menu bar `MenuBar` live/LiveEditor.cpp:690 (Window menu :748, View :760, "Reset layout" :765). Old `Toolbar()` :772-822, `StatusBar` :824-866, `BuildDefaultLayout` :868-888, `DockSpace` :890-914 (keeps existing user layouts, :893). View toolbar `ViewportToolbar` live/Viewport.cpp:174-429 (Q/W/E/R :353-369, then snap; Show flags before them).
- Script driver for the step-1 check: `--script` (main.cpp:211, engine/InputScript.h): key (with Ctrl/Shift/Alt, down and up in one step), text, move, down, up, click (left only), close. It **cannot** hold Shift or Alt during a click or drag and has no right button. So "Shift keeps placing", Alt+click and Alt-drag cannot be scripted. Also `--carver-debug placing:<id>,placenow,addmenu,menu:<show|viewmode|options|snap>,worldsettings` and `--select <name>`.
- Tests: `tests/test_level_selection.cpp` covers `LevelPickAllowed`. A search of tests for placing, `Arm` and `carverDebug` found nothing.

## 8. The 13 tools mapped to today

| Tool (key) | Can start in step 1 | What is missing |
|---|---|---|
| Select (Esc) | `pointerMode=true`, `Arm({})`, and set `painting=false`, `sculpt_.active=false`, `scatterPaint_=-1`, `bevelMode_=false`. Toolbar Q (live/Viewport.cpp:353-357) does only part of this | nothing; decide how W/E/R stay reachable |
| Room (1) | **no room function.** Nearest: `cave.chamber` (round natural cave room, 16 m across, 8 m high). Or `scene.box` + CSG profile Extrude + Hollow wall (3 manual steps; walls only unless "Close shell ends", engine/scene/BrushProfile.cpp:156-178) | built room; it does not clear rock or buildings. A preset (Extrude, wall 0.25 m, height 3 m) is new code. Cave room can be the second choice in the value bar |
| Tunnel (2) | `cave.shape.path` (3 points, y -1 to 6, radius 1.6 m, carve) or `cave.passage` (needs a chamber; 3 x 3 m, routed by itself) | click point by point; 2.0 x 2.5 m cross-section; cutting CSG buildings (design step 3) |
| Block (3) | `scene.box` (drag floor, height 1 m); `cave.shape.box/cylinder/sphere` for rock | pull for height; add/cut choice before placing |
| Opening (4) | **nothing.** Workaround: box, then Brush Type Subtractive (cuts only brushes earlier in the order). `cave.shape.alcove` = rock niche. `cave.shape.arch` is a solid rock block, not an opening | door and window that belong to a wall |
| Stairs (5) | **no viewport tool.** "Build stairs" in the Arrange popup (live/ArrangePanel.inl:166-214): Straight/Curved/Spiral, Steps 10, Rise .18, Width 1.6, Run .32; "Create stairs" builds CSG boxes at the selection pivot or in front of the camera | click bottom and top; design sizes 0.15 x 0.25 m; a callable function (the code is inside the UI block) |
| Land (6) | `cave.shape.landmass` (20 x 20 m square, 16 m deep; then drag points, Shift+click) | free outline; on walls; land as cut |
| Road (7) | `cave.shape.surfacepath` (10 m straight, 3 points, width 4 m, shoulders 2 m; extend with Shift+click while the end is selected) | click point by point |
| Sculpt (8) | `sculpt_.open=true; sculpt_.active=true`, placing empty, painting and scatter off | settings move to the value bar |
| Paint (9) | `painting=true`; turn sculpt, scatter, placing, bevel off | pick a default material or show a "choose material" hint; else clicks do nothing |
| Scatter (0) | `scatterPaint_=i` for an existing rule | with no rules the tool must create one (move Scatter.inl:38-43 into a function); default brush erases, rule `paintedOnly` false |
| Light | `scene.light.point` / `scene.light.spot` | probe and fog volume only via Add menu at the camera (`AddReflection` live/LiveEditor.cpp:1743-1756, `AddFog` live/FogEditor.inl:66-81) |
| Object | `scene.actor.<name>`, `scene.model.<name>`, primitives | no "last picked asset" state exists; no asset to arm on first use |

### 8.1 Functions with no tool in the design (must stay reachable)

| Item | Where it could go (proposal) |
|---|---|
| `cave.wallpath`, `cave.passagewall` | buttons for a selected chamber or passage (Alt+click already works) |
| skylight, lobed room, shaft, pillar, boulder, arch, empty, capsule, cone, ellipsoid, torus | second list in Block or Land value bar, and in search |
| `scene.plane` | Block or Object |
| player start | Object (or Light group "PLACE"); not decided in the design |
| bevel | action on the selection (value bar) |
| measure, workplane | top right or the snap menu |
| reflection probe, fog volume | Light tool choice; they need click placement (new code) |

## 9. Settings the user sees, and which matter most

Where they are now: `LiveEditor::InspectorPanel` live/LiveEditor.cpp:1985 (read-only panel, several selected, parent, bevel, then `Tools()->DetailsPanel`). Carver: `DetailsPanel` carver_ui/CarverDetails.cpp:55-66. Scene: `LiveEditor::DetailsPanel` live/LiveEditor.cpp:2083-2220.

| Thing | All settings today (code) | Value bar (my judgment) |
|---|---|---|
| Chamber | name, position, floor height, up, yaw, radius, height, shell, auto dome start, connect, wall paths (`ChamberSection` CarverEditor.cpp:731-802) | radius, height, shell |
| Passage | ends, width/height per end, shell, re-route, points, walls, delete (`PassageSection` CarverPassages.cpp:223) | width, height |
| Shape (all) | name, Brush Type, floor cut, blend, attach, position, rotation, path radius/closed/points, dimensions, round edges, compound, result, duplicate, delete (`ShapeSection` CarverShapes.cpp:279-528) | add/cut, size |
| Tunnel path | radius, closed, points | radius, mode, blend |
| Land | depth, base expansion, rim rounding, relief (peak height, rock scale, direction, ridge width, fractures, erosion, strata, seed), noise, material, spline, points (`TerrainSection` CarverTerrain.cpp:337) | depth, rim rounding, material, relief |
| Road | solid tread, tread depth/grading/reach, follow land, closed, even grade, width, shoulders, bank, material, spline controls (same section) | width, shoulders, solid tread, material |
| CSG object | name, transform, mobility, brush type, mesh slot, CSG profile, animation, materials, face overrides, collision, rendering (live/LiveEditor.cpp:2083-2220) | size, add/cut, wall thickness, material |
| Light | name, position, rotation, enabled, type, colour, intensity 20, range 12 m, spot 35, shadows, fog (engine/scene/Light.h:20-42) | type, colour, intensity, range (spot angle) |
| Sculpt | section 5 | brush, radius, strength, soft edge |
| Paint | section 5 | material, radius, strength, erase |
| Scatter | per rule: mesh, material, tint, seed, centre, radius 12, cell, spacing 1.5, density .45, altitude, slope, scale, offset, path margin, view distance, align, painted only (Scatter.inl:31-133) | rule, include/exclude, brush radius, density |
| Stairs | section 8 | shape, steps, rise, run, width |
| Actor/model | transform, mobility | asset, mobility |

The design's first values (door 1.25 x 2.25 m, walls 0.25 m, room 3.0 m high, tunnel 2.0 x 2.5 m, steps 0.15 x 0.25 m, snap 0.25 m) do not match today's defaults (1 m primitives, chamber 8 m radius, passage 3 x 3 m, stair rise .18 and run .32). "Tools remember last values" has no storage today for placement values (no such state seen).

## 10. Traps for the plan

1. Esc (section 6) needs one owner first. Doing it per handler will keep the double steps.
2. `Arm` toggles and several entry points write `app.placing` directly. Route all through one "set tool" function.
3. Brush modes hide `Viewport()` (LiveEditor.cpp:641). The "thing under the mouse has an outline" rule will not work in brush tools without a change there.
4. New windows must join the `LevelShortcuts` name list.
5. Sticky placing blocks selection (section 3.3).
6. `LiveEditor::Shortcuts` returns early in brush modes (:2781), so Del, Ctrl+D and Ctrl+G are dead there.
7. The script driver cannot hold modifiers during a click.
8. Clean view: dots and outlines are drawn from many places (`Viewport` :2613-2756, `Highlight` LevelViewport.inl:290, the Carver `*Overlay` calls in CarverEditor::Update). Another report may cover view drawing; I did not list every dot here.

## 11. Not checked

- Nothing was compiled or run. The Esc double steps and the window-list effect are from reading only.
- Not read: actor, behaviour, animation and material editors (not level placing), batch details, the read-only inspection panel.
- Only skimmed: terrain layers panel, sky and probe views, `PassageWallCanvas`, parts of CarverPassageWalls.cpp and CarverWallPaths.cpp.
- `PickAt`, the `*Section` functions, `ArrangePanel.inl` and `CsgProfiles.inl` line ranges come from the first reading and were not all re-checked line by line.
