# The editor window today: facts for the build plan of step 1 (the new screen)

Read from the private copy `wt/editor` (commit 016e408 plus the uncommitted inspector work). `src/live` and `src/carver_ui`
match C:/Dev/CarverEngine when line endings are ignored, so line numbers hold in both.
Nothing was built or run. Sizes taken from pictures or from `imgui.ini` are marked "estimate".

Short names: `LE` = src/live/LiveEditor.cpp, `VP` = src/live/Viewport.cpp, `PP` = src/live/PlacePanel.cpp,
`PE` = src/live/PlayerEditor.cpp, `CE/CD/CC` = src/carver_ui/CarverEditor.cpp / CarverDetails.cpp / CarverChecks.cpp.
ImGui is 1.92.9-docking (CMakeLists.txt:61).

## 0. What matters most (details below)
1. `App::LevelShortcuts()` has a fixed list of window names (engine/App.cpp:838-845). A new window that takes focus and is not on it turns off Esc, Del, F, number keys.
2. `++frame_` and the "save view settings" check live inside `ViewportToolbar` (VP:177-181, VP:198). Replacing that function without moving both breaks captures and saving.
3. `Cave Stats` and `Checks` are drawn every frame with no open flag (CE:807, CC:147). They cannot be closed today.
4. Terrain paint and scatter paint can only be started from the `World Settings` panel (LE:2234, Scatter.inl:100).
5. No single "active tool" variable exists (section 11).
6. At 1920 wide the mockup's value bar and top-right bar overlap (section 10, estimate).
7. Changing the defaults of the `Show` flags does not change anything for the user: his `imgui.ini` stores every flag (section 6).

## 1. Frame order (who draws when)
`ToolStack` calls every layer's `BeginFrame`, then every layer's `Update` (engine/App.h:127-134). Layer order: CarverEditor, LiveEditor, PlayerEditor (main.cpp:398-404).

| Order | Call | Draws |
|---|---|---|
| 1 | `App::SaveShortcuts` App.cpp:1064, `BeginIm3dFrame` (Q W E R L keys, App.cpp:858-872) | nothing |
| 2 | `LiveEditor::BeginFrame` LE:266-344 | `MenuBar`, `WorkDialogs`/`SceneDialog`, `Toolbar`, `StatusBar`, `DockSpace`, `BlockTool` |
| 3 | `CarverEditor::Update` CE:219-323 | `LayerPanel` (CE:283), `StatsPanel` (CE:284), `ChecksPanel` (CE:285), `SculptTool` window, view overlays |
| 4 | `LiveEditor::Update` LE:411-644 | `UpdateContent`, `ScenePanel` 455, `InspectorPanel` 456, `SettingsPanel` 457, Log 458, Performance, Render Settings, Calibration, Content 462, Materials 465, `PlacePanel` 466, then view overlays (from 471) |
| 5 | `PlayerEditor::Update` PE:412-468 | event window, fragment window, actor window |

Early returns that hide chrome:
- Play mode: `BeginFrame` returns at LE:279-291 (only `DockSpace(..KeepAliveOnly)`); `Update` draws only `##playhint` (LE:439-448).
- `app.gameView || viewCovered_`: `BeginFrame` returns at LE:311-318 (also disarms placement).
- `viewCovered_` (a window is docked in the central node): `Update` returns at LE:467 before all view overlays.
- `app.gameView` (key G, LE:307-310): `Update` returns at LE:472-476 after `ViewportToolbar`, so the toolbar stays.
- `PrecisionInput` true: `Update` returns at LE:477-482 (no `SelectionDimensions`, no `ToolPalette`).

## 2. Every panel and window

### 2.1 Fixed chrome
| Window | Function, lines | Contents |
|---|---|---|
| Main menu bar | `LiveEditor::MenuBar` LE:690-770 | section 3 |
| `##Toolbar` (top side bar) | `Toolbar` LE:772-822 | section 4 |
| `##StatusBar` (bottom side bar) | `StatusBar` LE:824-866 | section 4 |
| Dock host `WindowOverViewport_..` | `DockSpace` LE:890-914 | section 5 |

### 2.2 Panels of the default layout
| Tab name (= ImGui ID) | Function, lines | Open state | Default dock |
|---|---|---|---|
| `Place` | `LiveEditor::PlacePanel` PP:140-215; `MeshPlacement` PP:88-93; `PlacementNumbers` PP:95-138 | always | left 24% |
| `Outliner` | `ScenePanel` LE:1321-1378; tree `LevelTree` LevelViewport.inl:71-288; `ArrangePanel` ArrangePanel.inl:10-246; rows from `OutlinerItems` LE:1380-1423, CD:20-53, PE:492-507 | always | right top 45% |
| `Details` | `InspectorPanel` LE:1985-2027 | always | right bottom |
| `World Settings` | `SettingsPanel` LE:2222-2579, then `CarverEditor::WorldSettings` CD:69-145 (called at LE:2577) | always | tab with Details |
| `Output Log` | `LogPanel` LE:1282-1314 | `showLog_` (saved as `view.logOpen`) | bottom 20% |
| `Content Browser` | `AssetsPanel` LE:1805-1822; `ContentBrowser::Draw` ContentBrowser.inl:448-660 | `view.contentOpen` (saved, default off) | bottom |
| `Checks` | `CarverEditor::ChecksPanel` CC:141-193; `ChecksSection` CC:195-306 | always | bottom |
| `Cave Stats` | `CarverEditor::StatsPanel` CE:804-898 | always | bottom |

What `Outliner` holds, top to bottom: pivot combo (LE:1327-1330), `Arrange` button + "N selected"/"Read-only" (1331-1334), Group / Ungroup / Folder... (1335-1350), search box with hand-drawn "Search..." placeholder (1352-1358), dependency warning (1361), 2-column table "Item Label | Type" with `LevelTree` (1365-1375). `outlinerFilter_` is the search state.

What `Details` calls: `inspecting_` -> `CarverInspectionPanel` (CarverInspection.inl:187-252). Multi-selection of one kind -> `BatchDetails` (BatchDetails.inl:70-164). Else `ParentDetails` (LE:1917-1980), `BevelTool(app,false)` (BevelTool.inl:137-340), then `app.Tools()->DetailsPanel`: first layer that returns true wins: `CarverEditor::DetailsPanel` CD:55-67 (`ChamberSection` CE:731-799, `PassageSection`, `ShapeSection` CarverShapes.cpp:279-526), then `LiveEditor::DetailsPanel` LE:2083-2220 (reflection probe, fog, actor, object, light). Nothing selected: one grey hint line. `PlayerEditor` has no `DetailsPanel`.
Details has no "rarely used" fold. Objects use headings Mobility, Mesh/Shape, Animation, Materials, Collision, Rendering (LE:1832-2200).

`World Settings` folds (all `CollapsingHeader`): Sun & Sky (LE:2247, open), Indirect Lighting (2287, open), Ambient Light (2460), Reflections (2482), `FogControls` "Fog" (FogEditor.inl:83-197), Exposure & Camera (2508), Shadows (2548), Player Start (2569); then Carver: Terrain scatter (Scatter.inl:33), Terrain materials (CD:72), Carver world (CD:117, open), Cave Generation (CD:139), Cave Exterior (CD:144). Above the folds: player bindings, "Carver rock" material, "Paint Carver surfaces" (LE:2229-2245).

### 2.3 Floating windows opened on demand
| Window name | Function, lines | Opened by | State |
|---|---|---|---|
| `Render Settings` | `RenderSettingsPanel` LE:956-1140 | Window menu; button in Performance; view guide | `showRenderSettings_` (not saved) |
| `Performance` | `PerformancePanel` LE:1142-1280 | Window menu | `showPerformance_` (saved as `view.performanceOpen`) |
| `Terrain Layers` | `LayerPanel` carver_ui/CarverLayers.cpp:32-148 | Window menu; CD:118; CarverShapes.cpp:286 | `carver_.showLayers_` (not saved) |
| `Sculpt terrain` | `SculptTool` CarverSculpt.cpp:99-481 (window ~118-198) | Window menu only | `carver_.sculpt_.open` / `.active` (not saved) |
| `Materials###Material Editor` | `DrawMaterialEditor` LE:1764-1803; `MaterialPanel` LE:1640-1721 | Window menu | `Surfaces().visible` |
| `<name>###SingleMaterial` | LE:1776-1802; `SingleMaterial` LE:1604-1638 | double-click a swatch, "Edit current" | `Surfaces().editing` |
| `Display calibration` | `DisplayCalibration` LE:371-409 | View menu; Render Settings | `showCalibration_` (NoDocking) |
| `<name>.actor###Player` | `PlayerEditor::Window` PE:528-594 | Window > Player & Actors; tree; double-click | `open_` |
| `...###EventEditor` | `PlayerEditor::EventWindow` PE:269-307 | from boards | draft |
| `...###FragmentEditor` | `PlayerEditor::FragmentWindow` PE:327-410 | from boards | draft |
| `...###AnimEditor` | AnimEditor.inl:133-140 | Content Browser | draft |
| `...###TexturePreview`, `...###MeshEditor` | `UpdateContent` ContentBrowser.inl:662 onward | Content Browser | `textureKey`, `focusMesh` |
| `Indirect Lighting` | `DrawIndirectView` SurfelView.cpp:11-70 | view mode | view mode |
| `Surfels` | `DrawSurfels` SurfelView.cpp:72-209 | view mode | view mode |
| `Static Probe Placement` | StaticProbeView.cpp:98-185 | view mode | view mode |
| `Lighting Probes` | LightingProbes.cpp:61-153 | view mode | view mode |
| `View guide###ViewGuide` / `Captured Faces###CaptureInspector` | LE:485-628 | any diagnostic view mode | view mode |
| `ImGui demo` | LE:637 | View menu | `showDemo_` |

Dialogs: `SceneDialog` SceneDialog.cpp:78-132 (New/Open/Save as); `WorkDialogs` WorkDialogs.cpp:40-73 (unsaved, restore); Import options and Asset details (ContentBrowser.inl:201, 480); Outliner order question (LevelViewport.inl ~262-288); Clear sculpt edits (CarverSculpt.cpp:141).

## 3. Menus (LE:690-770)
| Menu | Items |
|---|---|
| File (693-724) | New scene (Ctrl+N), Open (Ctrl+O), Save as (Ctrl+Shift+S), Save all (Ctrl+S), Cook terrain regions, Carver's Reload cave / Reset cave (CD:147-157), Revert, Reset to default, Quit |
| Edit (725-735) | Undo, Redo (with step name), Duplicate, Delete, Focus |
| Add (736-747) | Point light, Reflection probe, Fog volume, Spot light, Box, Sphere, Cylinder, Plane |
| Window (748-759) | Player & Actors (PE:470-477), Content Browser, Materials, Terrain Layers, Sculpt terrain, Render Settings, Performance, Performance overlay (F4), Output Log |
| View (760-768) | 1 m grid, Stats in viewport, Display calibration, **Reset layout** (sets `resetLayout_`, LE:765), ImGui demo |

The mockup has File, Edit, View, Window and no Add. "Reset layout" must move from View to Window (design section 1). `Outliner`, `Details`, `World Settings`, `Checks`, `Cave Stats`, `Place` have no menu entry today and no close button.

## 4. Toolbar and status bar
Toolbar (LE:772-822): height = frame height + 2*WindowPadding.y + 4 (37 px at 100%). Buttons Save, Undo, Redo, "|", Play (triangle drawn by hand, F1), and a right-aligned key hint "RMB + WASD/QE fly Q select/resize W/E/R ... F focus" (LE:810-817). Background Gray 0.10, `NoSavedSettings`.
Status bar (LE:824-866): height = one frame (21 px at 100%). Full scene path; "Unsaved: <names>" (`app.unsaved`); backup problem (`app.recovery.Problem()`); `status_` (LiveEditor message); `app.Tools()->Status(app)` (CarverPlace.cpp:69-76: geometry error, level message, "Regenerating cave...", mesher error); stray-levels warning; ms/fps at the right.

For the mockup's top bar and status bar:
- Level name: `LevelName(app)` SceneDialog.cpp:10-14.
- "saved 12:04": no such state found (searched src/live, engine/Documents.h, App.cpp). It must be added.
- "Level ready": no string today; empty `Status()` is the condition.
- "1 check: player start": live report `carver_.checks_.issues` (CarverEditor.h:465, filled by `UpdateChecks` CC:50-99, runs even with the panel closed; LiveEditor is a friend, CarverEditor.h:36). `worldIssues_` fills only on "Check world". Actor issues are computed inside the Checks window (CC:179-188), so closing it stops them.
- `GoToIssue` sets `scrollToChecks_` (CC:76, CC:143-146) to focus `Checks`; a closable Checks panel must also be opened there.
- "Stats" is ambiguous: `Cave Stats` panel, `Performance` window, or `##viewstats` overlay (on by default, `show.stats`). Decide in the plan.
- `Window title` of the OS window is fixed "CarverEngine" (App.cpp:88); nothing calls SetWindowTitle.

## 5. Dock space and level view
- ID: `constexpr kDockId="CaveEditorDock"` (LE:204), `ImGui::GetID(kDockId)` called from `DockSpace` with no window open. Keep name and call context, or the saved arrangement is lost.
- `BuildDefaultLayout` LE:868-888: split right 0.27, then left 0.24, then bottom 0.20; right split Up 0.45 (Outliner) / rest (Details + World Settings). Docks: Place left; Output Log, Content Browser, Checks, Cave Stats bottom.
- `DockSpace` LE:890-914: line 894 `app.view.layoutVersion = kLayoutVersion;` (every frame); 895 `if (resetLayout_ || !DockBuilderGetNode(id))` builds default and sets `showLog_=true`; 900 `DockSpaceOverViewport(.., PassthruCentralNode)`.
- Level view = the central node's rectangle. 903 `viewCovered_ = central && !central->Windows.empty()`; 904 `app.viewportCovered`; 906-913: `viewRectPoints_` (ImGui points) and `app.SetViewRect` (pixels). App clamps it (App.cpp:1125-1142). `app.CursorInView()` App.cpp:770-774 is only this rectangle; clicks on floating windows are blocked by `io.WantCaptureMouse`.
- A new chrome strip added with `BeginViewportSideBar` before line 900 shrinks the dock space. A floating window over the view does not.

Share of the window that shows the level:
| Case | View | Share | Source |
|---|---|---|---|
| today.png 2560x1440 | about 1416x1070 | 41% | estimate from picture, same as design |
| the user's current `imgui.ini` | about 1083x592 of 1920x1009 | about 33% | estimate from dock entries |
| mockup 2560x1440 (top 46, status 28, right 420) | 2140x1366 | 79% | mockup-source/draw.py |
| mockup sizes at 1920x1009 | about 1500x935 | about 72% | estimate. Below the 75% goal unless chrome is narrower |

## 6. Saving and restoring
- File: `<project root>/imgui.ini` (main.cpp:281, App.cpp:118). Offscreen runs set `IniFilename=nullptr` (App.cpp:119): they always get the default layout and default view settings.
- Own section `[CaveViewport][Settings] Json={App::view}`: handler `RegisterViewSettings` VP:109-119; read VP:94-99; write VP:101-105. Registered in `SetupImGui` (LE:255).
- `ViewportSettings` engine/ViewOptions.h:103-124 (`BOOST_DESCRIBE` list at 124): mode, show, snap, snapMove 0.25, snapRotateDeg, snapScale, flySpeed, gizmoLocal, bevelShortcut, contentOpen, performanceOpen, logOpen=true, performanceOverlay, displayGamma, layoutVersion=0. A new saved flag must be added to the struct AND the describe list.
- Reading is tolerant: a missing key keeps the default (engine/reflect/Reflect.h:38-46).
- Dirty mark: VP:177-181 (`viewState_` compared each frame, `MarkIniSettingsDirty`); F4 also marks (App.cpp:1198).
- Restore of open flags: once, LE:292-296 (`restoredPanels_`): `showLog_`, `showPerformance_`; copied back at LE:463-464.
- First start: no dock node -> default layout. An existing tree is never rebuilt (comment LE:893). `kLayoutVersion=3` (LE:206) is written but never read for a decision.

To "keep the user's arrangement, offer the new one, Reset layout restores":
- The ini is loaded in the first `NewFrame`, before `BeginFrame`. So before LE:894 runs, `app.view.layoutVersion` still holds the saved value (the user's ini: 3). Offer when `DockBuilderGetNode(id)` exists and that value < 4; LE:894 must then not overwrite it until the user answered.
- No offer when there is no node (fresh start, offscreen).
- The user's ini today: left node `Place` + `Render Settings`; bottom `Content Browser`, `Cave Stats`, `Checks`, `Output Log`; right `Outliner` / `Details` + `World Settings`; `Player`, `AnimEditor`, `FragmentEditor` have been docked in the central node (which sets `viewCovered_`). `contentOpen:true`, `logOpen:true`, `layoutVersion:3`, all `show` flags stored (`stats`, `grid`, `lightIcons`, `lightLabels`, `chambers`, `passages`, `wallPaths`, `passageWalls`, `shapes`, `checks`, `playerStart` true).
- So the clean view (design: no dots by default) needs a one-time migration keyed on the version, not new struct defaults.
- A kept arrangement still has `Place`, `Cave Stats`, `Checks` docked. The plan must say whether they stay available for him.

## 7. Window names and tab names
- The ID of `Title###Name` equals the ID of `Name`: ImHashStr resets at `###` and skips it (imgui.cpp:2578-2583, 1.92.9, read in source, not run). So a tab can be renamed, e.g. `Begin("Level###Outliner")`, and keep its saved dock place and the App.cpp:840 entry.
- Names saved today: `Place, Outliner, Details, World Settings, Output Log, Content Browser, Checks, Cave Stats, Render Settings, Performance, Terrain Layers, Sculpt terrain, Display calibration`, and the `###` ids in section 2.3.
- Focus by name: `SetWindowFocus("Render Settings")` LE:1150.
- Unsaved documents add " *" to the title of the actor, event, fragment and animation windows.

## 8. Style, fonts, icons
`ui::ApplyStyle` EditorUi.cpp:27-116 (called LE:240, after `StyleColorsDark` App.cpp:121; then `ScaleAllSizes(dpi)` and `FontScaleDpi` App.cpp:127-131).
- WindowPadding 8,6; FramePadding 6,3; CellPadding 6,3; ItemSpacing 6,4; IndentSpacing 14; Scrollbar 12.
- Borders 1 on window, child, popup, frame. Rounding: window 0; child, frame, popup, tab 3.
- `WindowMenuButtonPosition=None`, `DockingSeparatorSize 3`, `FontSizeBase 15`.
- Greys: Text 0.86, WindowBg 0.141, PopupBg 0.10, FrameBg 0.059, MenuBar/Title/Tab 0.08, Button 0.22, Header 0.19, Border 0.06.
- Shared colours EditorUi.h:39-43: `kAccent` (0.05,0.45,0.90), `kTextDim` 0.55, `kError`, `kWarning`, `kGood`. `PushSelectionColors` EditorUi.h:105-111.
- Font: one only, `C:/Windows/Fonts/segoeui.ttf` 16 (App.cpp:124-125), Lucide merged at 15 px, min advance 16, offset y 2 (LE:241-253). **No bold or small font exists**; the mockup uses semibold (names, hint keys) and 11.5-13 px text. ImGui 1.92 can `PushFont(font,size)` for sizes; semibold needs a second font file.
- Icons: `ICON_LC_*` from live/Icons.h (lucide-static 1.92.0, CMakeLists.txt:71-83). Missing font file shows '?'.

Mockup values (docs/superpowers/specs/carver-tools/mockup-source/draw.py, main.html), at 2560x1440:
| Item | Value |
|---|---|
| Accent / selected tree row | #3fa0ff / #1f5fa8 |
| Text / dim | #dfe3e8 / #8d949e |
| Top bar | 46 high, #1b1d21; Play #2a7d3f radius 6 |
| Status bar | 28 high, #1b1d21, 13 px; warning #e2b45a |
| Right panel | 420 wide, #1b1d21, padding 14/12, left line #101214 |
| Floating card | rgba(23,25,29,.93), radius 9, shadow 0 6 22 black 28%, 14 from the edge |
| Tool bar | 158 wide, padding 7; row 36 high, radius 6, 14.5 px, icon 18, gap 10; group heading 11.5 px |
| Value bar / top-right | 46 high, padding 18/16, gap 18; divider #33383f |
| Hint bar | 14 px, padding 9/18/10; divider #4b525b |
| Key cap | #2b2f35, #aab1bb, 12 px semibold, radius 4 |
| Tree row / details row | 31 high / 36 high, label column 104, field #282c31 radius 5 |
| Search box | 34 high, #282c31, radius 6 |

Icons the mockup uses (Lucide names): mouse-pointer-2, brick-wall, train-front-tunnel, box, door-open, trending-up, mountain, spline, shovel, paintbrush, trees, lightbulb, package, pentagon, ellipsis, chevron-down/right, sun, eye, magnet, search, footprints, play, undo-2, redo-2, save. Not checked: that each has an `ICON_LC_` macro.
ImGui has no built-in window shadow; the card shadow needs own draw-list code or is left out.

## 9. Helper widgets that exist (`cave::ui`, EditorUi.h/.cpp)
| Helper | Lines (.cpp) | Use |
|---|---|---|
| `IconButton(icon, tooltip, active)` | 258-274 | square if icon only, accent when active. No key cap, no row layout |
| `IconToggle` | 276-281 | flips a bool |
| `ButtonInRow(label, first)` | 143-152 | wraps to next line |
| `Label(label)` | 154-177 | property row, name 40% (`kLabelFraction`), returns hidden id |
| `ResetColumn`, `ResetButton`, `RowTrailing` | 220-246 | reset arrow per row |
| `DragVec/DragVec3/DragVec2` | 179-201 | coloured x y z fields |
| `ColorRow`, `ValueRow` | 203-218, 248-256 | |
| `Tile`, `DrawPictogram`, `PictogramMenuItem` | 461-500, 317-459 | hand-drawn line icons for placeables |
| `BrushResize(radius,min,max)` | EditorUi.h:23-35 | [ and ] |
| `PushSelectionColors` | EditorUi.h:105-111 | |
- `inspect::Inspect/Reset` live/Inspector.h (rows generated from described structs); `inspect::LightDetails`, `BakeVisibility`.
- `FirstPanelPlacement(w,h)` LE:948-954 (centred first placement, static in LE).
- `BeginToolbarPopup(id)` VP:81-86 (popup under its button) and `ShowItem` VP:72-78 are file-local in VP.
- `MaterialPicker` LE:1448-1573, `MeshSlot` LE:1842-1915, `MobilityRow` LE:1824-1840.
- Fold = plain `ImGui::CollapsingHeader`/`TreeNode`; no own fold helper.
- Missing for the mockup: tool-row button with key cap, floating card, hint-line item, search field with icon.

## 10. Overlays on the level view
| Window | Function | Position | Notes |
|---|---|---|---|
| `##viewtools_left` | `ViewportToolbar` VP:174-427 (left part 204-346) | view top-left +6 | menu (FOV, fly speed, handle size, local axes, bevel key), Perspective/Top/Front/Side + section, Precision (`PrecisionMenu` VP:121-172), view mode, Show |
| `##viewtools_right` | VP:348-425 | view top-right -6 | select, move, rotate, scale, bevel, local/world, snap on + target + steps, fly speed |
| `##toolpalette` | `ToolPalette` PP:260-327 | left, under the toolbar | 4 cave tools + flyouts Shapes/Lights/Primitives |
| `##addmenu` | `AddMenu` PP:219-257 | at cursor | Shift+A |
| `##viewstats` | `ViewportOverlay` LE:917-944 | under toolbar, right of palette | when `show.stats` and not the F4 overlay (LE:636) |
| `##local_dimensions` | `SelectionDimensions` ArrangePanel.inl:250-288 | view bottom-left | Size (m) for one box-like selection |
| `##frameMeter`, `##gpuPassMeter` | engine/PerformanceOverlay.inl:54-144, 3-52 | view bottom-right | F4 |
| shader progress text | App.cpp:1251 area | view centre, foreground list | |
| light names, "Player start" | `LiveEditor::Viewport` LE:2613-2756 | background draw list | |
| precision grid | Precision.inl:214-312 | foreground list, clipped below `toolbarHeight_` | |

`Show` menu flags (VP:314-341): Game View; grid, stats, lightIcons, lightLabels, lightRanges, playerStart, collision; chambers, passages, wallPaths, passageWalls, shapes, checks; chunkBounds, rawWire, lockedVertices, bricks. Menus stay open on click (`ShowItem`).

Variables other code reads for placement: `viewRectPoints_`, `toolbarHeight_` (set VP:423), `toolbarWidths_` (compact test VP:202: icons only when both groups do not fit), `paletteWidth_` (set PP:323). Readers: LE:488, LE:919, SurfelView.cpp:16/76, StaticProbeView.cpp:103, LightingProbes.cpp:64, Precision.inl:227. A new tool bar and top bars must keep setting these (or replace every reader).

Fit of the mockup's sizes (estimate, from the picture at 100%: tool bar 158x572, value bar about 818, top-right about 455):
- 1920 wide, right panel 420: view 1500. Value bar centred spans 341-1159, top-right starts at 1031: overlap about 128 px.
- 1600x900 (default offscreen window): view 1180, overlap much larger.
- user's kept arrangement (view about 1083x592): value bar overlaps both sides; tool bar barely fits in height.
The plan needs a narrow-view rule (like `compact` today: icons only, or value bar on a second row).

## 11. Things any new screen part touches
**Shortcut gate** `App::LevelShortcuts` App.cpp:829-848: false in Play, when the actor editor is focused, while typing, with an active item or any popup; true if nothing or the dock host is focused; else only if the focused root window is in the list: Place, Outliner, Details, World Settings, Output Log, Content Browser, Checks, Cave Stats, Performance, Render Settings, Terrain Layers, Sculpt terrain, ##Toolbar, ##StatusBar, ##MainMenuBar, ##viewtools_left, ##viewtools_right, ##toolpalette. Add every new window name here (or give it `NoInputs` / `NoFocusOnAppearing|NoNav` and check focus).

**Tool state is spread** over: `app.placing` (armed id), `app.pointerMode` (Q vs W/E/R), Im3d gizmo mode, `carver_.painting`, `carver_.sculpt_.open/active`, `carver_.scatterPaint_`, `carver_.bevelMode_`, `precision_.tool`, `carver_.connectFrom_`, `layingFootprint_`, `dragging_`. They are cleared by hand in `Arm` PP:71-86, `PrecisionMenu`'s `start` VP:124-134, Scatter.inl:102-106, BeginFrame LE:296-301.
`Arm` toggles: arming the armed id disarms (PP:82). Placement disarms after one use unless Shift (CarverPlace.cpp end; PP:414, 441, 498). "Active until another is picked" changes this.
Sculpt stops unless `s.open`, nothing armed, not painting (CarverSculpt.cpp:104-105). Scatter paint needs a rule index (Scatter.inl:100-108). Terrain paint is the `painting` checkbox (LE:2234).
Today's place items: `cave.chamber/passage/wallpath/passagewall` (CarverPlace.cpp:51-60), 18 `cave.shape.*` (CarverShapes.cpp:119-124, 248-266), `scene.playerstart`, `scene.actor.*`, `scene.light.point/spot`, `scene.box/sphere/cylinder/plane` (PP:57-68).

**Keys in use**: Q W E R, F, G, B (arm box, LE:2769), V or Ctrl+B (bevel), L, Tab (cycle picks, LevelViewport.inl:411), Shift+A, Del/Backspace, PageUp/Down, F1, F4, Ctrl+N/O/S/Z/Y/D/G. Digits 1-0 and Space are not used by the editor.
Ctrl+Space: `NavEnableKeyboard` is on (App.cpp:120) and ImGui activates the focused item on Space without testing Ctrl (imgui.cpp:14737-14738). Not tested; the handler may have to own the key. Windows input methods may also use Ctrl+Space (not checked).

**Esc handlers** (no single place): LE:2784, 2792, 2796 (`Shortcuts`); PP:357 (placing); CE:330 (paint); CarverSculpt.cpp:210; Scatter.inl:140; Precision.inl:219; BlockTool.cpp:81; CarverShapes.cpp:752, 830; CarverTerrain.cpp:111; LE:3019 (gizmo drag).

**Capture hooks** (`--carver-debug`): `menu:options|viewmode|show|snap` (VP:192-197), `worldsettings` (LE:2224), `levelmaterials` (LE:436, 1809), `rendersettings` (LE:435), `addmenu`, `placing:`, `placenow` (PP:227, 335, 343), `player...` (PE). They count on `frame_`.

**Scripted runs** (for the step's check): `--script "<frame> key|text|move|down|up|click|close ...;"` needs `--frames` (engine/InputScript.h). Left button only; no wheel, no right button; a `key` is pressed and released at once, so no held modifier during a drag. Offscreen size is 1600x900 (App.cpp:83) unless `--offscreen-size`; no ini, so always the default layout.
**Tests**: CarverEngineTests links `engine` and `carver` only (CMakeLists.txt:248-251), not src/live or src/carver_ui `.cpp`. Logic to unit-test (tool state, Esc order, layout choice) must be header-only, like live/LevelSelection.h. New `.cpp` files in src/live are picked up by the glob (CMakeLists.txt:234-235).

## 12. Design against today (window part)
| Design | Today | Work |
|---|---|---|
| Tool bar left, 12 tools, one active | `Place` panel + `##toolpalette` | new window; needs one tool state |
| Value bar top middle | `##local_dimensions` (bottom-left), Details, brush sliders in Sculpt / World Settings | new window |
| Camera, light, Show, snapping top right | split over `##viewtools_left` and `_right` | regroup existing popups; decide where gizmo modes, bevel, precision, fly speed go (not in mockup) |
| Hint line bottom | grey hint in `##Toolbar`, text in panels | new window, `NoInputs` |
| Right: search, tree, details, one fold | two tabs `Outliner`, `Details` + `World Settings` | one window or two nodes without tab bars (`AutoHideTabBar`); decide where World Settings goes |
| Assets on Ctrl+Space | `Content Browser` docked bottom | toggle `view.contentOpen`; drag into view must keep working |
| Log, Stats from status bar | tabs always in the bottom node | open flags for Checks and Cave Stats (saved), buttons in status bar |
| One top bar | menu bar + `##Toolbar` | Play, undo/redo/save, level name into the menu bar |
| No Add menu | `Add` menu | new home for reflection probe and fog volume (else only World Settings buttons) |
| Window > Reset layout | View > Reset layout | move; rebuild `BuildDefaultLayout`; reset `showLog_=false` |

## 13. Not checked
- Nothing built, run or screenshotted. Docking behaviour with a kept ini was read in code only.
- ImGui's rename with `###` and keeping the dock place: read in source, not tried.
- DPI other than 100%: many widgets use fixed pixels (e.g. `pad=6` VP:186, `{145,..}` ContentBrowser.inl:501); not audited.
- Inside of the Content Browser, actor editor, board editors, Render Settings and Performance was not read in detail.
- The level view's outlines, dots and picking (design "clean view") and the input and tool logic belong to other parts; only the window side is listed.
- Laptop frame cost of the new chrome: not measured.
