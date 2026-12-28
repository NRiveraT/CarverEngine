# Everything drawn over the level (input for the plan of step 1, "One tool at a time")

Source: the private copy `C:/carver-scratch/wt/editor`.
All paths below are relative to its `src/` unless noted. Read from the code only. Nothing was built or run, no engine started.
Not checked: anything on screen, any timing of my own, the actor editor's own preview window (live/ActorBoard.cpp:145-1000, a separate panel, not over the level).

Short names: `LE` = LiveEditor, `CE` = CarverEditor. `CE` is a friend of `LE` and `LE` of `CE` (live/LiveEditor.h:131, carver_ui/CarverEditor.h:36).
`CE::precisionEditor_` is the pointer from CE to LE.

## 0. Read this first

1. **The "280 dots" in BobOmbBattlefield** are 34 shape origins + 246 path points, all from `CE::ShapeOverlay` (carver_ui/CarverShapes.cpp:546-550 and 579-582). Counted from levels/BobOmbBattlefield.carver.json: 34 shapes (all visible, none locked), 246 pathPoints, 0 chambers, 0 passages; scene has 0 lights, 0 actors, 0 fog zones, 0 reflection probes.
2. **None of the dots of an unselected shape can be clicked.** All three callers of `CE::PickAt` pass `handlesOnly=true` (CarverEditor.cpp:1118, 1267; CarverTerrain.cpp:86), and that mode rejects every unselected element, every `ShapeOrigin` and every `Chamber` (CarverEditor.cpp:996-997). Clicking a shape, chamber or passage selects it through `LE::PickLevel` (rock raycast), which ignores the Show flags. So removing the dots removes no way of selecting.
3. **Dead code:** because of point 2, `CE::PickAt` lines 1055-1108 never run, `HoverHint` never reports Chamber, ChamberOutline, PassageLine, ShapeOrigin or Surface, and the "hovered" style in `CE::Overlay` (CarverEditor.cpp:951) and `CE::ShapeOverlay` (CarverShapes.cpp:543) is never true. In `PassageOverlay` it can only be true for the already selected passage.
4. **The Carver overlays already skip unselected elements** when their Show flag is off (`continue`). `--carver-debug nooverlay` does exactly that today (CarverEditor.cpp:140).
5. **Changing the defaults in `ViewportShow` does nothing for the user.** The whole struct is saved in imgui.ini (live/Viewport.cpp:96-105) and a stored field overrides the default (engine/reflect/Reflect.h:38-45). Needs new field names, or a one-time migration keyed on `view.layoutVersion` (`kLayoutVersion = 3`, LiveEditor.cpp:206; the stored value is overwritten every frame at LiveEditor.cpp:894, so read it before that line).
6. **The selected thing is outlined two or three times** (section 3).
7. **Four kinds of permanent helper have no switch at all:** actor dots, actor trigger boxes, fog zones, reflection probes (section 1B).
8. **Light picking depends on the light icon flag** (LevelViewport.inl:469). Turning icons off makes lights unclickable in the view.
9. **Several handles are on ImGui's foreground list** and draw over any floating bar: face handles, bevel handles, measure and grid lines (section 5).

## 1. Inventory

Columns: what / function and lines / condition / switch / how the mouse finds it / cost if drawn only for hovered + selected.
`Show` flags are `app.view.show.*` = `struct ViewportShow` (engine/ViewOptions.h:76-99). `Px(n)` = n x handleSize x display scale (engine/App.h:518).

Gates for all of section 1A (`CE::Update`, CarverEditor.cpp:219-323): skipped when not in Edit mode (280), sculpting (287), `app.gameView || viewportCovered_` (288), `app.EditorRockHidden()` (293), scatter painting (294), rock painting (295-299). Order of calls: lines 303-309.
Note: `EditorRockHidden()` (App.h:367-370) is true if **any one** shape, chamber or passage is hidden in the editor; then **all** Carver overlays and handles disappear.

### 1A. Carver overlays (Im3d, no depth test, drawn through walls)

| # | What | Function, lines | Drawn when | Switch (default on) | Under mouse | Only hovered + selected |
|---|---|---|---|---|---|---|
|1| Chamber outline line + centre dot Px14 | `CE::Overlay` CarverEditor.cpp:946-971 | each chamber; `selected = c.id==chamber_` or flag (950) | `show.chambers` | not pickable (point 2) | flag off = selected only; hover needs a new test |
|2| Footprint points of selected chamber, Px10, active Px14 yellow | same, 972-979 | `selected` | none | `Pick::FootprintPoint`, Px14 radius; `footprintPoint_` | already selected only |
|3| Passage centre line + control point dots Px10 | `CE::PassageOverlay` CarverPassages.cpp:292-309 | `p.id==passage_` or flag (296) | `show.passages` | points of selected only: `Pick::PassagePoint` | flag off = selected only |
|4| Passage end dots, width and height dots | same, 310-322 | selected; width/height need `passagePoint_>=0` | none | `PassageEnd`, `PointWidth`, `PointHeight` | already selected only |
|5| Passage wall path section curve + base dot + profile dots | `CE::PassageWallOverlay` CarverPassageWalls.cpp:157-187 | only selected passage; path `i==passageWall_` or flag (161,168) | `show.passageWalls` | `PassageWallBase`, `PassageWallPoint` | already selected passage only |
|6| Chamber wall path curve + base dot + profile dots | `CE::WallPathOverlay` CarverWallPaths.cpp:237-268 | only selected chamber; `i==wallPath_` or flag (241,246) | `show.wallPaths` | `WallBase`, `WallPoint` | already selected chamber only |
|7| **Shape path point dots** Px10, active Px16 | `CE::ShapeOverlay` CarverShapes.cpp:545-550 | `layer.visible` (538) and (`s.id==shape_` or flag) (542) | `show.shapes` | selected shape only: `Pick::PathPoint` (ShapePicks 622-624) | flag off = selected only |
|8| Terrain outline (path/landmass edge teal; guides yellow when selected) | call 551; `CE::TerrainOutline` CarverTerrain.cpp:485-530 | same as 7; guides only `selected` | `show.shapes` | not pickable | cheap: n line segments per shape |
|9| Primitive / path segment wireframes (blue add, green cut, red subtract, yellow active) | 552-571; `DrawPrimitive` 59-83 | same as 7; smooth shapes only if selected or hovered (555) | `show.shapes` | not pickable | `PathSegments(s)` (552) recomputed every frame per drawn path shape; empty for terrain (carver/Shapes.cpp:437) |
|10| Primitive centre dots Px10/14 | 572-576 | `selected` | none | `ShapePrimitive` if `primitives.size()>1` (626-627) | already selected only |
|11| **Shape origin dot** Px12, hovered/selected Px16 | 579-582 | same as 7 | `show.shapes` | never pickable (point 2) | flag off = selected only |
|12| Selected shape's XYZ axes; floor quad for carve with `floorCut` | 583-602 | `selected` | none | no | already selected only |
|13| "Opens to outside" ring + line | 603-610 | same as 7 and `v.opens` | `show.shapes` | no | flag off = selected only |
|14| Chunk bounds boxes, chunk text "x,y,z / tris", locked vertex dots, brick boxes | `CE::DebugOverlay` CarverEditor.cpp:900-941 | `debug_.bounds/locked/bricks` (from `SyncDebugView` 577-589); `debug_.hasSelected/hasHovered` set by the Cave Stats table (874-881) | `show.chunkBounds, lockedVertices, bricks` (off) | table only | debug; leave. Loops all chunks each frame |
|15| Check issues: ring, vertical tick, dot Px9/14 (highlighted `checkIssue_`); unreachable elements red; selected passage readouts | `CE::ChecksOverlay` CarverChecks.cpp:308-358 | `show.checks && checksKey_!=0` (310) | `show.checks` (also a checkbox, CarverChecks.cpp:200) | no | permanent markers today; flag off hides all, or keep only `checkIssue_` |

### 1B. Level helpers (`LE::Viewport`, LiveEditor.cpp:2613-2756)

Called from `LE::Update` line 641: skipped while painting, sculpting or scatter painting unless `app.placing` is set. `LE::Update` returns earlier for Play (437), `viewCovered_` (459), gameView (464), measure/workplane picking (469-474). Loops skip `app.EditorHidden`.

| # | What | Lines | Drawn when | Switch | Under mouse | Only hovered + selected |
|---|---|---|---|---|---|---|
|16| Fog zone: centre dot Px12 + box | 2615-2630 | every zone, alpha .35 unselected (`SelectedFog`) | **none** | centre sphere 0.35 m and box edges within 5 px (LevelViewport.inl:470-492) | one `if (selected||hovered)` |
|17| Reflection probe: dot + box | 2668 | every probe (`SelectedReflection`) | **none** | same as 16 | same |
|18| Probe placement diagnostics (dots, spheres, boxes) | 2631-2667 | view mode `ReflectionPlacement`; focus `placementFocus_` | view mode | no | leave (diagnostic) |
|19| Capture dots | 2669-2678 | view mode `ReflectionCoverage` or `CapturedFaces` | view mode | no | leave |
|20| Light icon dot Px12, selected Px18 | 2682-2690 | `show.lightIcons || selected` | `show.lightIcons` (on) | sphere `kLightPickRadius`=0.35 m, **only if `show.lightIcons`** (LevelViewport.inl:468-469) | add `|| hovered`; decouple picking from the flag |
|21| Light range sphere / spot arrow + circle | 2691-2705 | `selected || show.lightRanges` | `show.lightRanges` (off) | no | already selected only |
|22| **Light name text** (background list) | 2706-2708 | `show.lightLabels || selected` | `show.lightLabels` (on) | no | flag off + `|| hovered` |
|23| Player start capsule + "Player start" text | 2711-2725 | `show.playerStart` and camera outside the capsule | `show.playerStart` (on) | double-click opens player editor (PlayerEditor.cpp:510-525, same flag). Not a level item | permanent today |
|24| Actor trigger / collision / overlap boxes | 2727-2747 | trigger boxes of **every enabled actor**; collision and overlap only when selected | **none** | trigger box edges (LevelViewport.inl:493-499) | gate trigger on selected||hovered |
|25| **Actor dot** Px9, selected Px14 | 2748-2751 | every enabled actor **without a mesh**, plus selected | **none** | `PickActor` (LevelViewport.inl:458) | gate on selected||hovered. Risk: an invisible actor can then only be found by pointing at it or in the tree |
|26| Sun arrow, dot, rotate gizmo | `LE::SunGizmo` 2583-2609 | `sunGizmo_` (off) | World Settings "Sun arrow in the view" (2253) | Im3d gizmo | leave |

### 1C. Selection and hover outlines, marquee (live/LevelViewport.inl)

| # | What | Function, lines | Drawn when | Under mouse |
|---|---|---|---|---|
|27| **Selection outline** orange (active brighter, 2.5 px; others 1.7 px) | `LE::Highlight(app,k,false)` 290-391, called 397 | each key in `selected_.keys`, always while `Viewport()` runs | - |
|28| Read-only inspection outline | 398-402 | `inspecting_ && inspectionOutline_`; shapes use `CE::DrawShapeGhost(*shape,inspectionPart_)` | set from the tree (`InspectCarver`) |
|29| **Hover outline** cyan + 7.5 % tint | `Highlight(app,hover_,true)` 513-518 | `hover_` set and the early return at 404-409 not taken | `candidates_` |
|30| Hover tooltip with name, "[Tab]" | 515-517 | with 29, mouse button up | - |
|31| Marquee rectangle (background list) | 412-440 | `marquee_` and drag > 4 px | - |

What `Highlight` draws by kind: chamber = floor + roof loop + 8 uprights (307-317); passage = two side lines (318-327); shape with a path = ribbon; landmass = top and bottom loop with tinted walls, tint also when only selected (328-346); CSG box/cylinder/sphere without model = real wireframe (349-382); **everything else (shapes without path, models, actors, lights, fog) = axis-aligned bounds box** from `LevelItems::Bounds` (383-390; live/LevelSelection.h:142-199). There is no silhouette outline anywhere.

Cost: `Highlight` is linear in path points, or one pass over all level items for a bounds box. It runs today for selection and hover, so "only hovered + selected" adds nothing. With a large multi-selection it is O(selected x items).

### 1D. Handles and gizmos

| # | What | Function, lines | Drawn when | Under mouse |
|---|---|---|---|---|
|32| CSG object box outline + 6 face handles (foreground), dot r 6, hover 8 | `LE::BlockTool` live/BlockTool.cpp:83-145; `Outline` 26-37; called from `LE::BeginFrame` LiveEditor.cpp:320-341 | `app.pointerMode`, one selected object (`!carver_.multi_`, `focusOwner==this`), no paint/sculpt/scatter/measure/bevel/placing/flying/file action. Plane has 4 handles | 10 framebuffer px; state `drag_.axis`; click sets `app.clickConsumed` |
|33| Shape primitive face handles (foreground) | `CE::ShapeFaces` CarverShapes.cpp:733-805 | `pointerMode`, `focusOwner==CE`, shape visible+unlocked, not placing, not painting, not terrain, no pathPoints; primitive = the only one or `primitive_`; `!multi_` (CarverEditor.cpp:312,317) | 10 px; state `face_` |
|34| Bevel edge lines, corner and rim dots (foreground) + tooltip + hand cursor | `DrawBevelHandles` live/BevelTool.inl:27-108 via `LE::BevelTool(app,true)` (LiveEditor.cpp:2753) | `carver_.bevelMode_` | 10 ImGui units to line or dot; `bevel_.selected` |
|35| Level transform gizmo | `LE::LevelGizmo` LiveEditor.cpp:3012-3078 (`Im3d::Gizmo("level_transform")`, 3047) | `!pointerMode && !HasPoint() && placing.empty() && !selected_.keys.empty()` (3029-3030) | Im3d hot/active id |
|36| Carver point gizmos: footprint, chamber, path point, bezier tangents + lines, primitive, shape, compound | `CE::Handles` CarverEditor.cpp:1323-1351; `ShapeHandles` CarverShapes.cpp:810-913 | only if `HasPoint()` (CarverEditor.h:38-43), `!pointerMode`, `!multi_`, `!pointGesture_.direct`, `focusOwner==CE` | Im3d; `Px(5)` thick, 64 px tall (App.cpp:877-879) |
|37| Passage / wall path gizmos | `PassageHandles` CarverPassages.cpp:328-357; `PassageWallHandles` CarverPassageWalls.cpp:192-230; `WallPathHandles` CarverWallPaths.cpp:272-290 | as 36 | Im3d |

Q/W/E/R set `app.pointerMode` and the gizmo mode in `App::BeginIm3dFrame` (App.cpp:859-869). `pointerMode` defaults to true (App.h:424), so there is no move gizmo until W, E or R.

### 1E. Tool previews (ghosts, brush circles, measuring)

| # | What | Function, lines | Drawn when |
|---|---|---|---|
|38| Place ghost: player start / actor / model = small sphere; light = sphere; box/sphere/cylinder/plane wire | `LE::PlacementInput` PlacePanel.cpp:331-501 (392-475) | `app.placing` starts with `scene.` |
|39| Cave place ghost: chamber outline + up line; passage candidates; wall path line; dots; red "no target" dot | `CE::PlaceUpdate` CarverPlace.cpp:75-252, `NoTarget` 32-38, `DrawOutline` 41-47 | `app.placing` starts with `cave.` |
|40| Shape ghost | `CE::DrawShapeGhost` CarverShapes.cpp:699-726 (also used by 28) | shape presets |
|41| Sculpt brush circle | `CE::SculptTool` CarverSculpt.cpp:256-259 | `sculpt_.active`, cursor on rock |
|42| Paint brush circle | `CE::PaintTerrain` CarverEditor.cpp:359 | `painting` |
|43| Scatter brush circle (green include, red exclude) | `CE::PaintScatter` carver_ui/Scatter.inl:155-157 | `scatterPaint_>=0` |
|44| Workplane grid lines (21 x 2 around the cursor), pinned face, snap ring mark | `LE::PrecisionInput` live/Precision.inl:214-312 (grid 232-252); `PrecisionMark` 22-31 | `precision_.showGrid` (true) and (`precision_.plane` or orthographic), or a measure tool/result |
|45| Measure lines + text box "Length / Height / Run / Slope" or "Angle", bottom-left hint | Precision.inl:278-309 | `precision_.tool` or `precision_.count` |

The hint text of 45 is the only "what the mouse does now" text in the view today.

### 1F. Whole-surface and mode overlays

| # | What | Where | Switch |
|---|---|---|---|
|46| 1 m grid / 10 m markers painted on surfaces | `App::ApplyView` App.cpp:588; shaders/mesh.hlsl:1273-1276 (draft 1172-1175), `TriplanarGrid` 716-722 | `show.grid` (**on**); Show menu and View menu (LiveEditor.cpp:761). Per item off via `DrawItem::grid` |
|47| Collision wireframe | App.cpp:634-656 | `show.collision` (off) |
|48| Wireframe / unlit / lit-wire | App.cpp:608-631 | `view.mode` |
|49| Probe markers, lines, hover ring (background list) | live/LightingProbes.cpp:61-152 | view mode `LightingProbes` |
|50| Surfel dots, normals, hover ring + tooltip | `LE::DrawSurfels` live/SurfelView.cpp:72-200 | view mode `Surfels` |
|51| Static probe spheres | live/StaticProbeView.cpp:98-186 | `Surfels` with static probes |
|52| "Shaders preparing" box (foreground) | App.cpp:1247-1257 | first launch |

`gameView` (G, LiveEditor.cpp:299-311; Show menu "Game View") already hides 1-45 and the grid, but also disables picking and selection.

### 1G. Numbers, text and widgets floating over the view

| # | What | Where | Condition |
|---|---|---|---|
|53| Stats box (ms, fps, draws, tris, camera) | `LE::ViewportOverlay` LiveEditor.cpp:917-946, called 636 | `show.stats && !performanceOverlay`; positioned right of `paletteWidth_` |
|54| "Size (m)" three fields, bottom-left | `LE::SelectionDimensions` live/ArrangePanel.inl:250-288 | pointerMode, one object (box/cylinder/sphere) or shape primitive; no tool active. Today's only size numbers; **there are no dimension labels in the world** |
|55| Tool palette, left edge | `LE::ToolPalette` PlacePanel.cpp:260-327 | replaced by the new tool bar; sets `paletteWidth_` |
|56| Top-left and top-right toolbars | `LE::ViewportToolbar` Viewport.cpp:174-427 | sets `toolbarHeight_`, `toolbarWidths_` |
|57| "View guide" / "Captured Faces" window | LiveEditor.cpp:485-629 | diagnostic view modes |
|58| "Eye" dot + text | `PlayerEditor::Preview` live/PlayerEditor.cpp:1276-1288 | Player window open, `current_<0`, not gameView (458) |
|59| Selected actor: mover travel lines + name text | `PlayerEditor::InstanceGizmo` live/ActorBoard.cpp:1180-1201 | `level_.ActiveActor(app) && !gameView` (PlayerEditor.cpp:466) |
|60| Carver hover tooltip + hand cursor ("Width", "Wall path point", "Drag to move, Alt-drag to copy...") | `CE::HoverHint` CarverEditor.cpp:1114-1158 | only when something of the selection has a handle under the mouse. Text here is a source for the new hint line |
|61| Play-mode hint window and stamina bar | LiveEditor.cpp:437-446; game/Player.cpp:235-250 | Play only |

## 2. How the selected and the hovered thing are known

Key type: `LevelKey {LevelKind kind; uint32_t id}` (engine/scene/LevelKey.h). Kinds: Object, Light, Actor, Fog, Reflection, Shape, Chamber, Passage. `key.Carver()` = the last three. Scene and Carver ids are separate counters.

### Selected

| State | Where | Meaning |
|---|---|---|
| `LE::selected_` (`LevelSelection`, `.keys`, `.Primary()`) | LiveEditor.h:59 | all selected; last = active |
| `LE::selection_` | LiveEditor.h:239 | active key |
| `LE::inspecting_`, `inspectionPart_`, `inspectionOutline_` | 61-63 | read-only item (hidden/locked), not selected |
| `app.focusOwner` | App.h:420 | `this` of CE or LE: whose handles are live |
| `CE::shape_`, `chamber_`, `passage_` | CarverEditor.h:389, 372, 374 | mirrored element; 0 when `multi_` or not Carver |
| `CE::primitive_`, `pathPoint_` | 390, 224 | sub-part of the shape |
| `CE::footprintPoint_`, `wallPath_`, `wallPoint_` | 373, 382-383 | chamber sub-parts (`kWallBase`=-2) |
| `CE::passagePoint_`, `passageEnd_`, `passageSize_`, `passageWall_`, `passageWallPoint_` | 375-379 | passage sub-parts |
| `CE::HasPoint()`, `ClearPoint()` | 38-48 | a sub-part is selected (one Esc step) |
| `CE::multi_` | 85 | more than one key |

Single write point: `LE::SelectLevel(app,key,add,toggle)` (LevelViewport.inl:3-26): clears sub-parts and bevel, sets CE ids through `CE::SelectElement` (CarverEditor.cpp:101-116), sets `focusOwner`. `LE::SyncLevelSelection` (45-69, called LiveEditor.cpp:450) copies a CE-side change back. `CanSelectLevel` (ArrangePanel.inl:2-8): not hidden, not editor-locked, shape layer visible and unlocked. `CE::ClickPick` also sets CE ids directly for handle hits (CarverEditor.cpp:1275-1318).

### Hovered (two separate systems)

**`LE::hover_`** (a `LevelKey`, LiveEditor.h:68) with `candidates_`: the one for whole things.
- Computed in `LE::PickLevel` 441-506: ray against objects, actors, rock SDF (`sdf->ElementAt` -> `items.CarverKey`), then helpers (lights if flag, probes, fog, trigger boxes), sorted by distance; re-picked at most every 66 ms (`nextPick_`) when eye, ray, build or `pickDirty_` changed; always on click.
- In diagnostic view modes helpers are skipped unless Alt (443, 457, 467).
- Early return 404-409 (no hover outline): a sub-part is selected or bevel mode and not a plain click (`LevelPickAllowed`, LevelSelection.h:14-19), click already consumed, mouse outside view or over UI, flying, placing, gizmo hot or active. **`hover_` keeps its old value then**; do not read it as "current" for a hint line without the same tests.
- Not run at all when `Viewport()` is skipped (section 1B).

**`CE::hover_`** (a `PickHit {Pick pick; id; index}`, CarverEditor.h:207-217, 359): the one for handles of the selection only.
- Set at CarverEditor.cpp:300-302: needs `!multi_ && !bevelMode_ && !pointGesture_.Active() && focusOwner==CE && !actorEditorFocused && placing.empty() && (shape_||chamber_||passage_)` and cursor in view; else `{}`.
- `PickAt(app,true)`: nearest projected handle within `Px(14)`.
- Face handles (32, 33, 34) compute their own hover inside their draw function; it is not stored anywhere.

Frame order (main.cpp:397-404, App.cpp:1200-1213): `BeginIm3dFrame` -> all `BeginFrame` (BlockTool handles run here) -> `CE::Update` (Carver overlays, picks, gizmos) -> `LE::Update` (helpers, level gizmo, level pick) -> PlayerEditor. So a Carver overlay that wants the level hover reads last frame's `precisionEditor_->hover_`.

## 3. Outlines stacked on the selected thing today

- Shape: `Highlight` orange (27) + `TerrainOutline` teal with yellow guides (8) or primitive wireframes (9) + axes (12) + face handles (33).
- Chamber / passage: `Highlight` orange + Carver outline or centre line in orange (1, 3).
- CSG object: `Highlight` orange + `BlockTool` box outline and handles (32).

The design's "one outline" means `Highlight` and the Carver overlay must be split: one draws the outline, the other only handles.

## 4. What "clean view" needs, in terms of the code above

| Goal | Change point |
|---|---|
| No dots/lines on unselected Carver things | flags `chambers, passages, shapes` off (items 1,3,7-9,11,13); `wallPaths, passageWalls` only affect the selected element's other paths. Mind point 5 (saved ini) |
| Outline only hovered + selected | already true for `Highlight` (27, 29) once the above is off |
| Fog, probes, triggers, actor dots | new `ViewportShow` fields or `selected||hovered` tests at LiveEditor.cpp:2630, 2668, 2736, 2748 (items 16, 17, 24, 25) |
| Light icons and names | `lightLabels` off; icons: decide, and separate picking from drawing (LevelViewport.inl:469) |
| Player start, check markers, grid | flags `playerStart`, `checks`, `grid` exist. Note player start double-click follows the flag |
| "Show brings helpers back" | menu exists: Viewport.cpp:314-343 (`ShowItem`, 72-78). "Game View" entry 320 |

`ViewportSettings::AnyLayout()` (ViewOptions.h:112) reads the five layout flags; no caller was searched for.

Cost: nothing here gets more expensive. Today's 280 dots are 280 Im3d point vertices of 20 bytes each (shaders/im3d.hlsl). The picture docs/superpowers/specs/carver-tools/today.png shows "overlays 0.1 ms ... handles 0.0" in Cave Stats (desktop, read from the picture, not re-measured).

## 5. Layering with new floating bars

- Im3d is drawn after post-processing with no depth test (engine/gpu/Renderer.cpp:537, 2906-2925) and before the ImGui draw data in the same pass (2934). So Im3d stays under every ImGui window and draw list.
- `GetBackgroundDrawList` (labels, names, marquee, probe markers): under all windows. Good.
- `GetForegroundDrawList` (BlockTool.cpp:36,126; CarverShapes.cpp:779; BevelTool.inl:30; Precision.inl:28,226; App.cpp:1254): **over all windows**, including a new tool bar or value bar. They clip to the view rectangle only (Precision also below `toolbarHeight_`, Precision.inl:227).
- Hover and click tests use `io.WantCaptureMouse`, so handles under a bar do not react, they only draw over it.

## 6. Light and view mode choices (the top right of the new screen)

| Choice | Where | State |
|---|---|---|
| View mode button "Lit" and popup: Lit, Unlit, Wireframe, Lit Wireframe; Diagnostics submenus Geometry, Shadows, Indirect Lighting, Materials, Reflections, Local Lights, Fog | Viewport.cpp:260-311; `ModeName` 22-45, `ModeIcon` 47-69 | `app.view.mode` (`enum ViewMode`, ViewOptions.h:11-25); table `diagnosticViews` 41-74, `DiagnosticFor` 76-80 |
| Effect of the mode | `App::ApplyView` App.cpp:585-631; guide window LiveEditor.cpp:485-629; marker views 630-635 | non-Lit modes also change picking (geometry only unless Alt) |
| Show popup | Viewport.cpp:314-343 | `app.view.show` |
| Camera projection Perspective/Top/Front/Side + section cut | Viewport.cpp:227-250 | `app.camera`, `App::SetCameraView` |
| Field of view, fly speed, handle size, local axes, bevel key | options popup Viewport.cpp:207-224 | `render.fovDeg`, `view.flySpeed`, `app.handleSize`, `view.gizmoLocal` |
| Workplane and measuring | "Precision" popup Viewport.cpp:252-258, `PrecisionMenu` 121-172 | `LE::precision_` (LiveEditor.h:132-146) |
| Snap on/off, target, steps | Viewport.cpp:380-409 | `view.snap, snapMove, snapRotateDeg, snapScale`, `precision_.target` |
| Camera speed | Viewport.cpp:410-417 | `view.flySpeed` |
| Select / Move / Rotate / Scale / Bevel / axes buttons (to move into the tool bar or value bar) | Viewport.cpp:353-379 | `app.pointerMode`, Im3d `m_gizmoMode`, `carver_.bevelMode_` |
| Sun direction, colour, intensity, sun arrow | `LE::SettingsPanel` from LiveEditor.cpp:2222 (arrow 2253) | level data (World Settings), not a view choice |
| Display calibration, stats, grid, Reset layout | menu "View" LiveEditor.cpp:760-767 | |

Automated captures can open these popups with `--carver-debug menu:show|viewmode|options|snap` (Viewport.cpp:193-197). Other useful words: `nooverlay`, `selshape`, `selprim`, `selwall`, `placing:<id>`, `collision`, `lightranges` (README.md:450). `--script` sends keys and mouse moves (engine/InputScript.h).
