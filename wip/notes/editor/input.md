# Input in the level view, as it is today (for step 1 "One tool at a time")

Paths are relative to `scratchpad/wt/editor/src`. Everything here was READ in the code. Nothing was built or run.
"(inferred)" = follows from the code and Dear ImGui 1.92.9 / Im3d behaviour but was not run.
Short names: LE = live/LiveEditor.cpp, LV = live/LevelViewport.inl, CE = carver_ui/CarverEditor.cpp,
CS = carver_ui/CarverShapes.cpp, CT = carver_ui/CarverTerrain.cpp, SC = carver_ui/CarverSculpt.cpp,
PP = live/PlacePanel.cpp, PR = live/Precision.inl, BT = live/BlockTool.cpp, APP = engine/App.cpp.

Not checked: Play-mode input, ContentBrowser internals beyond its two drag sources, LinkedMembers, the passage /
wall-path handle functions' insides, ArrangePanel, Behavior Board keys beyond those listed, ImGui's own keyboard nav.

## 1. Order inside one frame (decides who wins)

Layers: CarverEditor, then LiveEditor, then PlayerEditor (main.cpp:397-403; ToolStack App.h:123-221).
All BeginFrame calls run first, then all Update calls. Only LiveEditor has a BeginFrame.

| # | What runs | Where |
|---|---|---|
| 1 | Reset `input.*`, `clickConsumed=false`; SDL events | APP:1111-1121, HandleEvent APP:960-969 |
| 2 | Undo/Redo requests of the LAST frame are applied | APP:1146-1153 |
| 3 | F1, Play-mode Esc | APP:1179-1186 |
| 4 | ImGui::NewFrame (ImGui's own Esc acts here), SaveShortcuts, F4 | APP:1189-1199 |
| 5 | BeginIm3dFrame: gizmo mouse button, W/E/R/Q/L, gizmo snap | APP:849-881 |
| 6 | LiveEditor::BeginFrame: retire drags, menu, dialogs, G, Q/W/E/R, **BlockTool** (object face dots + its Esc) | LE:266-341 |
| 7 | CarverEditor::Update: UpdatePointDrag -> SculptTool -> PaintScatter -> PaintTerrain -> HoverHint/overlays -> ShapeFaces -> PlaceUpdate or ClickPick -> Handles -> Carver Shortcuts | CE:219-323 |
| 8 | LiveEditor::Update: FlyCamera, panels, ViewportToolbar, PrecisionInput, ToolPalette, AddMenu, PlacementInput, SunGizmo, Viewport (BevelTool or LevelGizmo, then PickLevel), Shortcuts, CommitIfSettled | LE:411-644 |
| 9 | PlayerEditor::Update: its windows, OpenOnDoubleClick, InstanceGizmo, CommitIfSettled | live/PlayerEditor.cpp:420-468 |

Early returns that drop whole parts of the frame:
- Carver: SculptTool/PaintScatter/PaintTerrain return early (CE:287-299): no overlays, no ClickPick, no Handles, no Carver Shortcuts.
  `viewportCovered_` (docked tab over the view OR a measure/pick-face tool, LE:303) or gameView: only Carver Shortcuts (CE:288-292).
  bevelMode_: only Carver Shortcuts (CE:313-316).
- LiveEditor::Update: viewCovered_ returns at LE:467 (no shortcuts at all); gameView returns at LE:472-476 (Shortcuts only);
  **PrecisionInput true returns at LE:477-482**: no ToolPalette, no PlacementInput, no Viewport (no outlines, no picking),
  no Shortcuts (no Ctrl+Z, no Delete, no F) while a measure or pick-face tool is active.
  A new tool bar must be drawn before these returns.
- painting / sculpt_.active / scatterPaint_ skip Viewport() unless something is armed (LE:641).

`actorEditorFocused` is reset and set in PlayerEditor::Update (PlayerEditor.cpp:451, in Window()), so Carver and Live see last frame's value.

## 2. Left mouse

### 2.1 Who gets a press, in order

| Prio | Consumer | Condition (main parts) | Where |
|---|---|---|---|
| 0 | ImGui windows | `io.WantCaptureMouse` (checked by each consumer itself) | - |
| 1 | BlockTool face dot (10 px) of the selected scene Object | focusOwner==LiveEditor, pointerMode, no paint/sculpt/scatter/precision/bevel/placing, not multi, not flying, not Ctrl | BT:79-145, gate LE:325-336 |
| 2 | Path point drag in progress | `pointGesture_.Active()`, consumes every frame | CT:102-126 |
| 3 | Sculpt brush | `s.open && s.active` | SC:99-115, 260-262 |
| 4 | Scatter mask brush | `scatterPaint_>=0` (consumes only while button down) | carver_ui/Scatter.inl:135-164 |
| 5 | Surface paint brush | `painting && placing.empty()` | CE:325-398 |
| 6 | ShapeFaces dot (10 px) of the selected shape | pointerMode, focusOwner==Carver, shape, not terrain, no path points | CS:734-808 |
| 7 | Cave placement | `placing` starts "cave." (PlaceUpdate returns true for ANY non-empty placing, so ClickPick is off while armed) | carver_ui/CarverPlace.cpp:77-251 |
| 8 | ClickPick: sub-element handles (14 px) of the selected Carver element | `handles` (CE:300) and no HotId/ActiveId on a point; Ctrl = leave to level toggle | CE:1163-1321 |
| 9 | Carver Im3d gizmos (only when a sub-element is selected) | `!pointerMode && HasPoint()`, focusOwner==Carver | CE:1323-1353 |
| 10 | Measure / pick face | precision_.tool != None | PR:254-276 |
| 11 | Scene placement (light, primitive, model, actor, player start) | `placing` starts "scene." | PP:331-501 |
| 12 | Bevel handles (10 px) | bevelMode_; a miss falls through to the level picker | live/BevelTool.inl:27-102 |
| 13 | Level gizmo "level_transform" | !pointerMode, !HasPoint, not armed, something selected | LE:3012-3078 |
| 14 | Level picking and marquee | see 2.2 | LV:393-527 |
| 15 | Double-click on the player start capsule (opens Player window) | does NOT look at clickConsumed | PlayerEditor.cpp:510-528 |

### 2.2 How one consumer keeps the others from reacting

- `App::clickConsumed` (App.h:419), reset every frame (APP loop). A consumer sets it, and for a drag sets it again each frame.
- Level picker gate (LV:403-410): `LevelPickAllowed(HasPoint, bevelMode_, click, shift, ctrl, alt, consumed)` (live/LevelSelection.h:13-18):
  consumed -> no. With a point selected or in bevel mode it ONLY runs on a plain click, so **there is no hover outline then**.
  Also needs CursorInView, !WantCaptureMouse, !flying_, placing empty, no Im3d HotId/ActiveId. Test: tests/test_level_selection.cpp:340-351.
- Im3d does not know clickConsumed. Its button = LMB && !WantCaptureMouse && !gameView (APP:858, engine/GizmoInput.h:9-13).
  The picker and ClickPick avoid gizmos by testing Im3d::GetHotId()/GetActiveId().
- Carver tells LiveEditor "not yours" with `pointCommandFrame_` (CE:655-656, read LE:2790) for Delete on a point.

### 2.3 Selecting (PickLevel)

- Click: `SelectLevel(app, hover_, shift /*add*/, ctrl /*toggle*/)` (LV:519-526). Click on nothing deselects.
- Marquee starts when the click hits nothing, or with Shift (LV:521); box >4 px; selects rows whose 8 bound corners are all inside;
  one member per group; Shift adds, Ctrl toggles (LV:412-439). No Esc handling for a marquee.
- Tab cycles the hits under the cursor (LV:411, 505-509). Tooltip "name [Tab]" (LV:512-518).
- Double-click on an actor sets `openActor` (LV:524-526).
- SelectLevel (LV:3-30) clears: inspecting_, face_, point (ClearPoint), bevelMode_, bevel_, Carver shape/chamber/passage, multi_;
  then sets `selected_` (set, last = primary), `selection_`, `carver_.multi_`, `app.focusOwner` (Carver for Shape/Chamber/Passage, else LiveEditor).
- SyncLevelSelection (LV:45-69) reconciles this with Outliner/Carver-made selections every frame.
- Sub-element selection lives only in Carver: shape_/chamber_/passage_ + primitive_, pathPoint_, footprintPoint_, passagePoint_,
  passageEnd_, wallPoint_, passageWallPoint_ (HasPoint CarverEditor.h:38-43, ClearPoint :44-48).

### 2.4 What can be picked

| Thing | How | Condition |
|---|---|---|
| Scene objects (brushes and meshes) | RaycastObjects (LV:454) | CanSelectLevel |
| Actors (meshes) | PickActor | trigger-only geometry skipped in diagnostic views unless Alt |
| Rock/building surface -> Shape, Chamber or Passage | sdf raycast (500 m, ortho farZ) + ElementAt; Tab adds elements within 0.1 m | |
| Light icons | sphere 0.35 m (engine/scene/Picking.h:11) | show.lightIcons |
| Reflection probes, fog zones, actor trigger boxes | centre sphere and wire edges within 5 px | actors: enabled only |
| Sub-elements (chamber centre/outline, footprint points, passage points/line/ends/width/height, wall path base/points, shape origin/primitive/path point) | PickAt, 14 px screen radius; lines 9 px (CE:987-1112) | unselected ones only if the Show flag is on |
| NOT pickable by click | player start (double-click only), sun, paint stamps, scatter stamps | |

- CanSelectLevel (live/ArrangePanel.inl:2-8): not in editorHidden, not in editorLocked, shape layer visible and unlocked.
- Hover picking is throttled to 66 ms; a click always repicks (LV:443-448).
- There are TWO hover states: LiveEditor `hover_` (LevelKey, outline drawn by Highlight LV:290) and Carver `hover_`
  (PickHit, hand cursor + tooltip, CE:1114-1158, only when something in Carver is already selected).

## 3. Right button, middle button, wheel, and the camera

| Input | Effect | Where |
|---|---|---|
| RMB held (perspective) | fly: relative mouse look, yaw/pitch with the Player's mouseSensitivity (0.12) , pitch +-89 | LE:649-676 |
| + W A S D, Q/E | move; Q down, E up; SDL_GetKeyboardState | LE:678-686 |
| + Left Shift | 4x speed (right Shift does nothing) | LE:685 |
| + wheel | fly speed x/÷1.2, 0.5..200 m/s | LE:676 |
| RMB drag (orthographic) | pan; press must start in the view; LMB cancels | APP:733-757 |
| wheel (orthographic) | zoom around the cursor | APP:749-754 |
| F | frame selection (ortho FrameOrtho APP:722; perspective: move back max(2, 1.25*size)) | LE:3080-3109; point: carver_ui/CarverDetails.cpp:161 |
| Wheel in perspective without RMB | **nothing** (no zoom) | - |
| Middle button, orbit, pan in perspective | **do not exist** in the level view | - |

- Fly starts if RMB is down and !WantCaptureMouse and !viewCovered_ (not only on the press edge). It runs under any tool.
- While flying: no level picking (LV:405), no Shortcuts (LE:2761), no Q/W/E/R. Carver brushes stop on `IsMouseDown(1)`.
  Carver::Update runs before FlyCamera and does not test flying_ (PlaceUpdate, ClickPick).
- Camera views (Perspective/Top/Front...) via App::SetCameraView (APP:706).

## 4. Keys: the focus gate

`App::LevelShortcuts()` (APP:829-847) is false in Play, when actorEditorFocused, a text field wants input, any item is active,
any popup is open, or the focused window's root is NOT in a fixed name list:
Place, Outliner, Details, World Settings, Output Log, Content Browser, Checks, Cave Stats, Performance, Render Settings,
Terrain Layers, Sculpt terrain, ##Toolbar, ##StatusBar, ##MainMenuBar, ##viewtools_left, ##viewtools_right, ##toolpalette,
plus no focused window, ImGui's fallback window and the dockspace host.
**Every new window (tool bar, value bar, hint line, right panel, asset browser) must be added, or all keys die after a click in it.**
`##local_dimensions` (the size box, live/ArrangePanel.inl:268) and "Materials" are not in the list today.

## 5. Every keyboard shortcut

| Key | Does | Gate (besides section 4) | Handled at |
|---|---|---|---|
| Ctrl+S | save all | Edit mode; works in text fields too | APP:1063-1081 |
| Ctrl+Shift+S | save as | same | APP:1069-1071 |
| F1 | Edit <-> Play | no LevelShortcuts gate | APP:1179 |
| Esc (Play) | back to Edit | | APP:1183 |
| F4 / Shift+F4 | performance overlay / reset meter | | APP:1195-1199 |
| Ctrl+N / Ctrl+O | new / open scene | no Alt/Super, not flying, no path-point drag | LE:2775-2776 |
| Ctrl+Z | undo (repeats) | same | LE:2778 |
| Ctrl+Y, Ctrl+Shift+Z | redo (repeats) | same | LE:2779-2780 |
| Q | pointer mode (select + face dots); also leaves bevel and disarms | !RMB, no Ctrl/Alt/Super | APP:864, LE:319-324 |
| W / E / R | move / rotate / scale gizmo; also leaves bevel and disarms | !RMB, no Ctrl/Alt/Super | APP:865-868, LE:319-324; Im3d applies it (im3d.cpp "update gizmo modes", about line 1893) |
| L | gizmo local/world | as W | APP:869, 877 |
| G | game view (hide helpers) | no mods, no LMB | LE:307-310 |
| B | arm "scene.box" (again = disarm), sets pointerMode | no mods | LE:2769-2772 |
| Ctrl+B or V (setting bevelShortcut 0/1/2=none) | bevel mode | CanBevel (BevelTool.inl:104) | LE:2762-2768 |
| Shift+A | add menu at cursor | cursor in view, not flying | PP:219-224 |
| Tab | cycle pick under cursor | picker active (2.2) | LV:411 |
| F | focus selection | no Ctrl; LiveEditor skips it while a point is selected | LE:2797; CE:651 |
| Del / Backspace | delete selection | not armed, no face/gizmo drag, not inspecting | LE:2803-2804 |
| Del / Backspace | delete selected point/primitive | point selected | CE:655-701 |
| Del / Backspace | zero selected bevels | bevel mode | BevelTool.inl:293-297 |
| Ctrl+D | duplicate selection | as Del | LE:2802 |
| Ctrl+D | duplicate path point / primitive | point selected | CE:657-679 |
| Ctrl+G / Ctrl+Shift+G | group / ungroup | as Del | LE:2801 |
| PageUp / PageDown (Shift: 0.1 else 0.5 m) | raise/lower | **only with a point selected** (CE:649 returns without HasPoint, so the whole-shape branch is dead) | CE:703-717 |
| [ ] | brush radius x/÷1.125 | paint, sculpt, scatter | live/EditorUi.h:19-33; CE:343, SC:112, Scatter.inl:143 |
| Enter | inspect protected Outliner row | row focused | LV:165, 175 |
| Esc | see section 11 | | |
| Alt (held) | face resize around centre; Alt-drag copies (gizmo, path point); Alt-click adds wall path; shows helpers in diagnostic views | | BT:140, CS:800, LE:3054, CT:98, CE:1177 |
| Ctrl (held) | inverts snap; Ctrl-click toggles selection | | APP:870-871, BT:15, LV:523 |
| Shift (held) | add to selection; insert point on selected line; keep placing; sculpt smooths; marquee | | LV:521-523, CE:1206-1291, PP:414, SC:263 |

Other editors (not the level view): Actor window Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y, Del/Backspace (PlayerEditor.cpp:553-560),
Ctrl+D and F2 on components (:883-890); its preview Q/W/E/R, L, F, Home, RMB+WASDQE, wheel (live/ActorBoard.cpp:578-701);
Behavior canvas Esc cancels a wire, RMB adds a node, MMB pans, wheel zooms (live/BehaviorCanvas.inl:576-592).
Not used anywhere in the level view today: digits 1-0, Ctrl+Space, Space, middle button.
ImGui keyboard navigation is on (APP:120), so arrows/Tab/Space/Enter also drive widgets.

## 6. Gizmos and drag handles

| Handle | What | Modes | Cancel by Esc |
|---|---|---|---|
| level_transform (LE:3012) | all selected level items; pivot modes pivotMode_ 0..3; Alt-drag copies; starts after 1 px | T R S | yes, full restore (LE:3019-3025) |
| carver_primitive / carver_compound / carver_shape (CS:860-895) | only when a sub-element is selected | T R S | no |
| path_point (CS:838) + CT:102 | path point; direct drag on the point plane or gizmo | T | yes (CT:110-118) |
| spline_in / spline_out (CS:818-836) | bezier handles | T | yes (CS:830) |
| carver_footprint, carver_chamber, passage and wall-path handles | (CE:1328-1352) | | no |
| sun (LE:2607) | `sunGizmo_ && !pointerMode` | R | no |
| BlockTool dots (BT) / ShapeFaces dots (CS:734) | face resize | pointer mode | yes (BT:81-90, CS:752-757) |
| bevel handles, measure points, workplane grid | screen-space drawing | | - |

Gizmo size: 64 px x handleSize(1.25) x display scale (APP:879-880, App.h; slider live/Viewport.cpp:217).
InstanceGizmo (ActorBoard.cpp:1180) is no gizmo: it draws mover lines and the actor name.

## 7. Snapping and precision

- Settings (engine/ViewOptions.h:111-115, saved): `snap=false` **(off by default)**, snapMove 0.25 m, snapRotateDeg 15, snapScale 0.25. Ctrl inverts.
- Where the step applies: gizmos (APP:871-874), BlockTool travel (BT:12-17), ShapeFaces (CS:766), path point direct drag
  (CT:123-124), footprint drag size (BT:71), workplane point (PR:184).
- Geometry snap: `precision_.target` Grid/Vertex/Edge/Midpoint/Face center/Surface (LiveEditor.h PrecisionState; combo Viewport.cpp:392,
  choosing one sets snap on; NOT saved). PrecisionSnap (PR:202) keeps the drag axis.
- Workplane: `precision_.plane` 0 auto, 1 XZ, 2 XY, 3 YZ, 4 picked face (PrecisionMenu Viewport.cpp:121-171); session only.
- **Placement does not snap to the step in perspective with the automatic plane**: PrecisionPlacement -> WorkPoint returns false
  unless a plane is set or the view is orthographic (PR:173), so the raw ray hit is used (PP:371, 379-387, CarverPlace.cpp:99).
- Numbers: "Place at coordinates" panel (PP:95-138, shown in "Place"), size box bottom-left (ArrangePanel.inl:250-285),
  Details fields. There is no typing during a drag ("9 Tab 6 Enter" does not exist).
- Measure: distance (2 points) and angle (3 points); the result stays on screen until "Clear measurement" (Esc only cancels an unfinished tool).

## 8. "The active tool" today: no single variable

| State | Meaning | Set by | Cleared by |
|---|---|---|---|
| app.placing / placeNow / placeAtPixels | armed item | Arm (PP:71-87, TOGGLES if same id), AddMenu (PP:245-250), ContentBrowser.inl:619/625/794 (direct), PlayerEditor.cpp:656 | after ONE placement unless Shift: PP:414, 441, 498; CarverPlace.cpp:245-247; Esc; Q/W/E/R; game view |
| app.pointerMode | select/face vs transform gizmo | APP:864-865, Viewport.cpp:353-365, B | - |
| Im3d m_gizmoMode | T/R/S | APP (W/E/R), toolbar | - |
| carver_.bevelMode_ | bevel | ToggleBevel (BevelTool.inl:118-135) | Esc, SelectLevel, Q/W/E/R, Arm(id), sculpt/scatter buttons |
| carver_.painting | surface paint | checkbox in World Settings (LE:2234) | Esc (CE:330-336), Arm(id), Paint mask button |
| carver_.sculpt_.open / active | sculpt window / brush on | Window menu (LE:753); button SC:188-196 | Esc, Arm(id), closing the window |
| carver_.scatterPaint_ | rule being painted, -1 none | Scatter.inl:100-108 | Esc, Arm(id), undo, level switch |
| precision_.tool | pick plane / distance / angle | PrecisionMenu start (Viewport.cpp:123-132) | finishing, Esc, Arm |

Traps for "exactly one tool":
- Arm({}) (empty id) does NOT clear paint/sculpt/scatter/bevel (PP:77-82). So Q/W/E/R and the toolbar's select/move buttons leave a brush running.
- Arm(id) does not set pointerMode. Painting is not cleared by starting sculpt (SculptTool just stays inactive while painting, SC:105).
- ContentBrowser and AddMenu set `app.placing` without going through Arm, so brushes stay on.
- Design wants tools to stay active: the "clear after one use" lines above have to change.

## 9. Which panels start tools today

ToolPalette (PP:260-329): one button per "Cave" place item + flyouts Shapes, Lights, Primitives. "Place" panel tiles (PP:140-215,
drag or click), Shift+A, Window menu "Sculpt terrain", World Settings paint checkbox, Details scatter rules, ##viewtools_right
(select, move, rotate, scale, bevel, local/world, magnet, snap menu, speed; Viewport.cpp:347-428), ##viewtools_left (measure/plane
menu, view mode, Show).

## 10. Automated input (for "scripted run through every tool and every Esc step")

engine/InputScript.h: `key Ctrl+X` (down and up in one step), `text`, `move`, `down`, `up`, `click` (LEFT button only), `close`.
- No right button, no wheel, no held keys. A modifier cannot be held across a click (key up resets mods).
- Camera (SDL_GetMouseState/GetKeyboardState, LE:651, APP:736, 857) and FrameInput::KeyDown (APP:30-35; gizmo Ctrl) are not scriptable.
- Esc, digits and letters reach ImGui (the script sets keycode and scancode, InputScript.h:58-61). `input.pressed` is set too.

## 11. Esc, place by place

No handler consumes the key. Every `IsKeyPressed(Escape)` in the same frame sees it. Order as in section 1.

| Place | Condition | Clears / does | Where |
|---|---|---|---|
| ImGui nav | NewFrame | ends the active widget; else leaves child window; else closes a non-modal popup (menu, Shift+A, flyout, toolbar popup) | imgui.cpp NavUpdateCancelRequest (about line 15169) |
| Play | mode Play | EnterEdit, same frame the editor also sees Esc | APP:1183 |
| Scene dialog (New/Open/Save as) | modal open | fileAction_=None, fileError_ | live/SceneDialog.cpp:125 |
| Unsaved-changes question | modal | leave.Answer(Cancel) | live/WorkDialogs.cpp:60 |
| Reorder-brushes question | modal | pendingOrder_={} | LV:282 |
| CSG profile drawing | drawing | draft={} | live/CsgProfiles.inl:36 |
| BlockTool (BeginFrame) | BlockTool runs; **no focus or text-field test** | restores object position/scale if drag_.axis>=0; drag_={}, layingFootprint_=false | BT:81-90 |
| Path point drag | pointGesture_.Active() | restores path, cancelled=true until button up | CT:110-118 |
| Paint | painting, LevelShortcuts | stroke: paint.resize(g.start); no stroke: painting=false; g={}; clickConsumed | CE:330-336 |
| Sculpt | s.open&&active | dragging: CancelSculpt(), message; else s.active=false (window stays open) | SC:210-215 |
| Scatter paint | scatterPaint_>=0 | scatterPaint_=-1 (stamps stay) | Scatter.inl:139-140 |
| Face drag (ShapeFaces) | face_.axis>=0 | restores primitive and sculpt; face_={} | CS:752-757 |
| Spline tangent | tangentDrag_ active | offset=before, cancelled | CS:830-832 |
| Measure / pick face | precision_.tool!=None (also if something is armed) | tool=None, count=0; frame returns early | PR:219-223 |
| Armed item | placing non-empty, LevelShortcuts | Arm({}) | PP:357-359 |
| Level gizmo drag | levelDrag_.active | RestoreLevel(before), RestoreSelection(start), cancelled until button up | LE:3019-3025 |
| LiveEditor::Shortcuts, bevel | bevelMode_ | bevelMode_=false, bevel_={} ; return | LE:2783-2789 |
| Shortcuts, point | HasPoint() | ClearPoint(); return | LE:2791-2794 |
| Shortcuts, selection | not (levelDrag_ active/cancelled) | SelectLevel({}) | LE:2795-2796 |

Shortcuts returns before any Esc when (LE:2761, 2781): !LevelShortcuts, Super, Alt, flying_, path point drag, gameView,
scatterPaint_>=0, painting, sculpt_.active, WantTextInput, or pointCommandFrame_ is this frame.

### 11.1 Places where one press does TWO steps (inferred from order, not run; the script in section 10 can confirm each)

1. Armed item + selection: PlacementInput disarms (PP:357), then Shortcuts deselects in the same frame (LE:2796).
2. Exit paint (no stroke), exit sculpt (not dragging), stop scatter: the flag is off before Shortcuts, so it also deselects.
3. Resizing an Object face (BlockTool): restored in BeginFrame, then deselected in Update (the drag_ guard at LE:2799 is below the Esc line).
4. Resizing a shape face (ShapeFaces): restored, then deselected (or point cleared). Not with Alt held.
5. Spline tangent drag: restored, then the point is cleared.
6. Open menu/popup (Shift+A, Show, snap, flyout): ImGui closes it in NewFrame, so IsPopupOpen is false later and the selection is cleared too.
7. Modal dialogs close in BeginFrame / Outliner, then Shortcuts runs and deselects.
8. A dragged number field: ImGui ends it in NewFrame, then the selection is cleared.
Also: Esc during a Carver gizmo drag (primitive, footprint, passage, wall point, shape) does not restore; it only clears the point or
selection, and the changed value is committed. Esc does nothing for: marquee (it keeps selecting),
a finished measurement, gameView. The passage tool's first chamber step has no step of its own (Esc disarms the whole tool).
Not determined: Esc during a tile drag from a panel (`dragging_`); likely disarms, but `dragging_` stays set until release.

The design's order (drag -> shape -> tool -> selection) therefore needs one Esc dispatcher that asks in order and stops at the first
taker. The table plus two handlers of other editors (live/PlayerEditor.cpp:1220 ends a key-binding capture,
live/BehaviorCanvas.inl:590 drops a wire) is the complete list found by searching `Escape` in engine/, live/ and carver_ui/.

## 12. Undo and redo

- One order across editors: App::undo (engine/UndoOrder.h). Each editor keeps its own history; LiveEditor's holds the whole level
  (scene + layout) as text deltas, 256 steps / 64 MB (live/History.h:24); UndoOrder keeps 512.
- A step is recorded by CommitIfSettled -> Commit -> Record when `!EditingLevel() && !IsAnyItemActive()` and scene or layout differ
  (LE:2829-2871). Called at LE:468, 474, 480, 643 (end of LiveEditor::Update; not in Play).
- EditingLevel: paint stroke, path point drag, drag_.axis, face_.axis, levelDrag_.active, scatter while LMB down, sculpt dragging,
  any Im3d ActiveId. **A new drag type must be added here, or every frame of it becomes a step.** Placement footprint drag and
  marquee change nothing until release.
- So one mouse gesture or one widget edit = one step; a repeating key (PageUp) = one step per repeat.
- Commit also: refreshes linked members, reprojects sculpt detail, resolves models, validates hierarchy (LE:2841-2858).
- Also commits: ApplyState (Edit menu Revert / Reset to default, LE:718-719, 2873-2880), SaveLevel (LE:2921), recovery (LE:2953),
  leaving a level (SceneDialog.cpp:29).
- Undo/Redo: Request (LE:2778-2780, menu 728-729, toolbar 788-793) -> applied next frame (APP:1146-1153) -> RestoreLevel (LE:2882):
  **the selection and point are cleared** (SelectLevel({})); ApplyLayout cancels sculpt, scatter paint, face and point drags (CE:611-618).
- Not undone: selection, camera, view settings, hidden/locked, workplane, armed tool.
- Ctrl+Z is blocked while flying, holding Alt, dragging a path point, typing, or when an unlisted window has focus.
  It is NOT blocked during a level gizmo or face drag.
- Actor assets have their own history (PlayerEditor.cpp:1290-1330), same UndoOrder, "Actor edit".
- ResetLevelHistory (LE:2808-2827) on start, level switch, reload: clears history, hidden/locked, sculpt, scatter, precision_.

## 13. Short list for the build plan

1. One tool variable and one "set tool" function; it replaces the seven states in section 8. Today's functions can stay behind it.
2. One Esc dispatcher (section 11). Without it the double steps stay.
3. Add the new window names to LevelShortcuts (APP:840-847), or better mark editor windows instead of listing names.
4. Draw the tool bar, value bar and hint line before the early returns in section 1.
5. A hint line "what the mouse does now" has to follow the order in 2.1; no function reports the current consumer today.
6. Keys 1-0 are free. W/E/R/Q, B, G and the fly keys WASDQE overlap; the plan must say which tool keys replace Q/W/E/R/B.
7. Extend InputScript (right button, wheel, held modifiers) only if the scripted run has to cover camera or Shift/Alt/Ctrl clicks.
