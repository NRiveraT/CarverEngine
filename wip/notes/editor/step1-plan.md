# New editor, step 1: build plan

**Nothing of the new screen is built yet.** There is an approved design, a picture of the goal and six reports about today's code. For this plan I read code only. I built nothing, ran no test and started no engine.

- **Read:** everything said about today's behaviour, and every line number.
- **Calculated:** the shares of the window.
- **Measured:** only the build times in section 1, from file times of other copies.
- **Estimated:** every count of lines to write.

Goal picture: `docs/superpowers/specs/carver-tools/proposed.png` in the private copy.

Code paths are relative to `wt/editor/src/`. `$W` is `C:/carver-scratch/wt`. All work happens in the private copy `$W/editor`. It holds the current engine plus the finished inspector work of the other session. `C:/Dev/CarverEngine` stays untouched.

## 1. The slices

| | Slice | What you can try after it | Lines | Start |
|---|---|---|---|---|
| 1 | More level, fewer dots | The level fills about 73 % of the window instead of 33 %. The dots are gone. New colours. Assets open with Ctrl+Space, log and stats from the status bar. Your own panels stay until you click *Use the new screen* | 200 | now |
| 2 | Tool bar and hints | Twelve tools on the left, the first ten also on keys 1 to 0. A tool stays on until you pick another one or press Esc. The bottom line says what the mouse does | 340 | now, beside 1 |
| 3 | Value bar | Size, material, radius and so on at the top middle, for the tool or the selected thing | 300 | after 2 |
| 4 | Esc goes back one step | One press, one step, everywhere. Every drag can be cancelled | 380 | after 2 |
| 5 | Right side | Search on top, tree sorted by kind with counts, details with one fold | 400 | after 1 |
| 6 | Helpers | Lights, player start, fog and probes show only under the mouse, when selected, or while their tool is on | 230 | after 2 |
| 7 | Final top | One bar at the top. Camera, light, *Show* and snapping in one card. Level about 75 % | 320 | after 4 |
| 8 | Built rooms (decision 2) | Hollow room by dragging, door-size cut on a wall, stairs by a click | 180 | after 3 and 4 |
| C | Checks that can fail | Scripted runs that end with an error when the screen does something wrong | 220 | now, beside 1 and 2 |

Slices 1 to 7 are the new screen: about 2,170 lines. After slice 6 everything in the list for this step works. Slice 7 is the final look. With C and 8 it is about 2,570 lines.

This screen is step 1 of the 9 steps in the design. Drawing rooms, doors and tunnels the new way is step 4.

**Do this first:** start the full build of `$W/editor`. The copy has no build folder. The first full build took 9 minutes in `mountain` and 19 minutes in `cliff`, with other builds running at the same time. Later builds take seconds to a few minutes.

## 2. Three places that decide

| Question | Decided by | Written by | Used by |
|---|---|---|---|
| Which tool is active? | `ToolOf()` in `live/EditTool.h` (new) | `LiveEditor::SetTool()` only | tool bar, value bar, hints, Esc, helpers |
| What does Esc do? | `NextEsc()` in `live/EscSteps.h` (new) | `LiveEditor::ToolKeys()` only | nobody else reads the key in the view |
| Which helper is drawn? | `Shown()` in `live/Helpers.h` (new) | the *Show* menu | every overlay |

All three are small headers without ImGui, so the unit tests can load them.

**The old variables**

| Today | Becomes |
|---|---|
| `App::placing`, `CarverEditor::painting`, `sculpt_.active`, `scatterPaint_`, `bevelMode_`, `precision_.tool` | Stay as storage. Only `SetTool` writes them, only `ToolOf` turns them into a tool (from slice 4 on without exception) |
| `App::placeNow`, `placeAtPixels` | Stay. They mean "place once, here": a drop, Shift+A, typed coordinates |
| `App::pointerMode` and the gizmo mode | Stay. They are the handles of *Select* (Q, W, E, R), not a tool |
| `LiveEditor::Arm()` | Helper inside `SetTool`. Its other callers go |
| `showLog_`, `showPerformance_`, `restoredPanels_` | Go in slice 1. `App::view` already holds the same values |
| the `cancelled` flags of three drags | Go in slice 4, replaced by one `App::dragCancelled` |
| `sculpt_.open` | From slice 2 the same as "Sculpt is active". Goes in slice 7 |
| `toolbarWidths_` | Goes in slice 7 |
| `placeCategory_`, `placePanelArmed_` | Stay with the Place panel |

Why the old flags stay as storage: turning them into one variable would touch about 60 places at once, and there would be nothing to try in between.

## 3. Common start (about 25 lines, counted in slice 1)

One person does this, builds once, and then slices 1, 2 and C split.

- LiveEditor.h:173-177: declare everything slices 1 and 2 need, with empty bodies in the new files `PanelLayout.cpp` and `ToolBar.cpp`: `PanelFrame`, `NewPanels`, `CleanView`, `KeepOldPanels`, `ActiveTool`, `SetTool`, `ToolKeys`, `ToolBar`, `HintLine`. New members: `popupOpen_`, `openStairs_`, `lastItem_[]`, and `openScatter_` beside CarverEditor.h:113. `kLayoutVersion` moves here from LiveEditor.cpp:206 and becomes 4.
- LiveEditor.cpp:302: after `DockSpace(app);` add `PanelFrame(app); ToolKeys(app);`.
- App.cpp:838-844: add the new window names to the list of `LevelShortcuts()`: `New screen`, `##valuebar`, `##viewcard`, `##topbar`, `##local_dimensions`. A window that is missing there switches off Esc, Del and all other keys after a click into it. `##local_dimensions` is missing today.

New .cpp files need no change to CMake. They are found by pattern.

## 4. Slice 1: more level, fewer dots (200 lines)

Sized for about one hour: small edits in known places, one new file, four or five builds. The old tool strip on the left stays in this slice, so everything can still be placed.

**New files**

- `live/PanelLayout.cpp` (60): which panels are open, the offer of the new screen, Ctrl+Space.
- `tests/test_editor_screen.cpp` (25).
- `TryNewEditor.cmd` in the private copy only: starts the built engine with a private settings folder, as `engine.sh` does.

**Changes**

| Where | Now | Then |
|---|---|---|
| ViewOptions.h:118, 125 | flags for assets, performance, log | also `placeOpen`, `checksOpen`, `caveStatsOpen`, all **true**. An old `imgui.ini` does not have them, so its owner keeps these panels |
| EditorUi.cpp:45-114, EditorUi.h:34-35 | greys, dark blue | colours of the picture: panels #1b1d21, fields #282c31, lines #33383f, text #dfe3e8, dim text #8d949e, accent #3fa0ff, selected row #1f5fa8, field corners 5 px |
| LiveEditor.cpp:292-296, 458-464, 755, 757 and LiveEditor.h:212, 244, 251 | log and performance flags kept twice | `app.view.logOpen` and `performanceOpen` used directly. `LogPanel` (LiveEditor.cpp:1282) takes `App&` |
| LiveEditor.cpp:748-767 | *Reset layout* under View | under Window, with Place, Checks, Cave Stats and *My old panels*. View gets *Hide all helpers* |
| LiveEditor.cpp:777 | own dark grey | panel colour |
| LiveEditor.cpp:855-861 | frame time at the right end | Assets, Log, Stats (lit while open), "3 checks" (click opens Checks), frame time |
| LiveEditor.cpp:874, 876 | right column 27 %, bottom 20 % | right column as wide as its text: `clamp(26 * font size / width, .18, .34)`, that is 390 px at 1920. Bottom 30 %, used only while assets or log are open |
| LiveEditor.cpp:892-899 | builds the layout, overwrites the version | code below |
| PlacePanel.cpp:142 | always drawn | returns while closed, gets a close button |
| CarverEditor.cpp:806-807 | the same for Cave Stats | the same. Line 806 must run before the return |
| CarverChecks.cpp:143-148 | the same for Checks | code below |
| ArrangePanel.inl:266 | size window at the bottom left | top middle, where the value bar will be |
| App.cpp:1190, App.h:445 | | `App::layoutToLoad`: read once, just before the new frame starts |
| main.cpp:217 | | `--layout <file.ini>`, only together with `--offscreen`. Fills `layoutToLoad` at the start, so a check can use your layout |
| .gitignore | `imgui.ini` | also `imgui.ini.old` |

**Easy to get wrong: the order in `DockSpace`**

```cpp
const ImGuiID id = ImGui::GetID(kDockId);
const bool fresh = !ImGui::DockBuilderGetNode(id);
if (fresh || resetLayout_) {
  const bool first = fresh || app.view.layoutVersion < kLayoutVersion;  // the offer is still open
  app.view.layoutVersion = kLayoutVersion;     // before the copy, so that loading it later does not ask again
  if (!fresh) KeepOldPanels();                 // before anything changes
  BuildDefaultLayout(id);
  NewPanels(app);
  if (first && !app.options.hideUi) CleanView(app);
  resetLayout_ = false;
}   // LiveEditor.cpp:894 goes. It overwrote the version every frame, so nobody could see that the offer is open
```

```cpp
void LiveEditor::KeepOldPanels()
{
  const char* ini = ImGui::GetIO().IniFilename;              // null in offscreen runs
  if (!ini) return;
  const std::string copy = std::string(ini) + ".old";
  if (!std::filesystem::exists(copy)) ImGui::SaveIniSettingsToDisk(copy.c_str());   // once, never overwritten
}
void LiveEditor::NewPanels(App& app)
{
  auto& v = app.view;
  v.placeOpen = v.checksOpen = v.caveStatsOpen = v.contentOpen = v.logOpen = v.performanceOpen = false;
}
void LiveEditor::CleanView(App& app)
{
  auto& s = app.view.show;
  s.grid = s.stats = s.lightLabels = s.checks = s.chambers = s.passages = s.shapes = false;
  // Not wallPaths and passageWalls: they draw only on the selected room or tunnel, and clicking them needs the flag
  // (CarverEditor.cpp:1025, 1041). Not lightIcons and playerStart: clicking needs them until slice 6.
}
```

`PanelFrame` draws the small window *New screen* while `layoutVersion < kLayoutVersion` and the panels are not hidden: *Use the new screen* only sets `resetLayout_`, *Keep my panels* only sets the version. It also handles Ctrl+Space, but not while typing, in a dialog, in a popup or in the actor window.

**Easy to get wrong: Checks**

```cpp
if (reloaded_) { worldIssues_.clear(); worldChecked_ = false; }   // was inside the window: a closed panel would keep old issues
if (scrollToChecks_) { app.view.checksOpen = true; ImGui::SetNextWindowFocus(); scrollToChecks_ = false; }
if (!app.view.checksOpen) return;
if (ImGui::Begin("Checks", &app.view.checksOpen)) {
```

**Nothing is lost.** None of the dots of an unselected thing can be clicked today: all three calls of `PickAt` ask for handles only (CarverEditor.cpp:1118, 1267, CarverTerrain.cpp:86), and that drops everything unselected (CarverEditor.cpp:996-997). Selecting works on the rock itself and in the tree. The 280 dots in BobOmb are 34 centres and 246 path points from CarverShapes.cpp:545-550, 579-582.

**Check**

1. Unit test: an old settings line without the new flags keeps Place, Checks and Cave Stats open. Writing and reading gives the same values.
2. Picture of a first start. Measure the edges of the level in it: at least 72 % of the window at 1920x1009.
3. Picture with `--layout` and a copy of your `imgui.ini`: your panels unchanged, plus the offer.
4. The same with a scripted click on *Use the new screen*: same picture as 2.

**If time gets short,** leave out "3 checks", then *My old panels*. Not `--layout`: without it nobody can check that your panels survive.

## 5. Slice 2: tool bar, hints, keys (340 lines)

**New files**

- `live/EditTool.h` (75): the tools as one table (name, group, key, first item, hint), `ToolForItem()`, `ToolOf()`.
- `live/ToolBar.cpp` (160): tool card, hint line, `SetTool`, `ToolKeys`.
- `tests/test_edit_tool.cpp` (40).

**What each button starts in this step**

| Key | Tool | Starts | Also in its small list |
|---|---|---|---|
| Esc | Select | handles of the selected thing | |
| 1 | Room | cave room (`cave.chamber`) | two-sphere room, wall path |
| 2 | Tunnel | path that cuts (`cave.shape.path`) | passage between two rooms, passage wall, shaft |
| 3 | Block | box (`scene.box`) | sphere, cylinder, plane and all other cave shapes |
| 4 | Opening | skylight | alcove |
| 5 | Stairs | opens *Arrange > Build stairs* | |
| 6 | Land | landmass | |
| 7 | Road | surface path | |
| 8 | Sculpt | sculpt brush | |
| 9 | Paint | paint brush | |
| 0 | Scatter | mask brush of the first scatter rule | |
| | Light | point light | spot light |
| | Object | its list | actors, player start |

*Bevel* and *Measure* appear as an extra row only while they are active. The lists come from today's `PlaceItems`, so no item can be forgotten.

Hints are one line per tool in the same table. *Block:* "Click one block | Drag to size it | Esc done". *Select* has two: without a selection "Click select | Drag box select | Right mouse fly", with one "Drag a dot resize | W move, E turn, R scale | Ctrl+D copy | Del remove".

```cpp
struct ItemHome { std::string_view prefix; EditTool tool; };
inline constexpr ItemHome kItemHomes[] = {                                  // the first match wins
  {"cave.chamber", EditTool::Room},          {"cave.shape.room", EditTool::Room},      {"cave.wallpath", EditTool::Room},
  {"cave.passage", EditTool::Tunnel},        {"cave.shape.path", EditTool::Tunnel},    {"cave.shape.shaft", EditTool::Tunnel},
  {"cave.shape.skylight", EditTool::Opening},{"cave.shape.alcove", EditTool::Opening}, {"cave.shape.landmass", EditTool::Land},
  {"cave.shape.surfacepath", EditTool::Road},{"cave.shape.", EditTool::Block},         {"scene.light.", EditTool::Light},
  {"scene.playerstart", EditTool::Object},   {"scene.actor.", EditTool::Object},       {"scene.model.", EditTool::Object},
  {"scene.", EditTool::Block}};

struct ToolFlags { std::string_view placing; bool measure, sculpt, scatter, paint, bevel; };
inline EditTool ToolOf(const ToolFlags& f)
{
  if (!f.placing.empty()) return ToolForItem(f.placing);   // first: a drop places even while another tool is on
  if (f.measure) return EditTool::Measure;
  if (f.sculpt)  return EditTool::Sculpt;
  if (f.scatter) return EditTool::Scatter;
  if (f.paint)   return EditTool::Paint;
  return f.bevel ? EditTool::Bevel : EditTool::Select;
}
```

**Easy to get wrong: `SetTool`.** `Arm()` toggles (PlacePanel.cpp:83). Arming the item that is already armed ends it, so everything goes off first.

```cpp
void LiveEditor::SetTool(App& app, EditTool tool, std::string_view wanted)
{
  Arm(app, {});                                                  // placing, footprint and measuring off
  if (carver_.sculpt_.dragging) carver_.CancelSculpt();
  carver_.sculpt_.open = carver_.sculpt_.active = tool == EditTool::Sculpt;
  carver_.painting = tool == EditTool::Paint;
  carver_.scatterPaint_ = -1;
  carver_.connectFrom_ = 0;
  carver_.bevelMode_ = false;
  bevel_ = {};
  std::string& item = lastItem_[int(tool)];                      // the tool remembers what it placed last
  if (!wanted.empty()) item = wanted;
  if (item.empty()) item = InfoOf(tool).firstItem;
  if (!item.empty()) Arm(app, item);
  auto& brush = carver_.brush;
  switch (tool) {
    case EditTool::Block: app.pointerMode = true; break;         // as key B does today
    case EditTool::Stairs: openStairs_ = true; ImGui::SetWindowFocus("Outliner"); break;
    case EditTool::Sculpt: carver_.ClearPoint(); carver_.face_ = {}; break;
    case EditTool::Paint:
      if (brush.materialId.empty() && !app.scene.materials.entries.empty())
        brush.materialId = app.scene.materials.entries.front().name;
      ImGui::SetWindowFocus("World Settings"); break;            // the brush settings are only there until slice 3
    case EditTool::Scatter:
      carver_.openScatter_ = true; ImGui::SetWindowFocus("World Settings");
      if (app.scene.scatter.rules.empty()) status_ = "Add a scatter rule first"; else carver_.scatterPaint_ = 0;
      break;
    case EditTool::Bevel: ToggleBevel(app); break;
    default: break;
  }
}
```

**Easy to get wrong: Esc.** With tools that stay on, one press would end the tool in PlacePanel.cpp:357 and also deselect in LiveEditor.cpp:2796. So Esc for tools already moves to one place now, and the key is locked for everybody after it:

```cpp
void LiveEditor::ToolKeys(App& app)
{
  // ImGui closes a popup before this runs. Without this memory the same press would also end the tool.
  const bool popup = std::exchange(popupOpen_, ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
  if (app.gameView || viewCovered_ || !app.LevelShortcuts() || fileAction_ != FileAction::None) return;
  if (!popup && !EditingLevel() && ActiveTool(app) != EditTool::Select && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (layingFootprint_) layingFootprint_ = false;              // the box being drawn
    else if (carver_.connectFrom_) carver_.connectFrom_ = 0;     // the first room of a passage
    else if (precision_.count) precision_.count = 0;             // the points of a measurement
    else SetTool(app, EditTool::Select);
    ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);
    return;
  }
  const ImGuiIO& io = ImGui::GetIO();
  if (flying_ || io.KeyCtrl || io.KeyShift || io.KeyAlt || io.KeySuper || ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1)) return;
  for (const ToolInfo& t : kTools) {                             // by key position: works on every keyboard layout
    if (!t.key || !app.input.Pressed(SDL_Scancode(t.key == '0' ? SDL_SCANCODE_0 : SDL_SCANCODE_1 + (t.key - '1')))) continue;
    SetTool(app, t.tool);
    break;
  }
}
```

**Changes**

| Where | Now | Then |
|---|---|---|
| LiveEditor.cpp:322-323 | Q, W, E, R end bevel and placing | `SetTool(app, EditTool::Select)`. They also end Sculpt, Paint and Scatter |
| LiveEditor.cpp:476-484 | `ToolPalette` after measuring | `ToolBar(app); HintLine(app);` right after line 476. Line 477 returns early while measuring, and the bar would disappear |
| LiveEditor.cpp:753 | flag of the sculpt window | `SetTool(Sculpt)` |
| LiveEditor.cpp:809-816 | grey key help at the top right | removed, the hint line replaces it |
| LiveEditor.cpp:2234 | checkbox writes `painting` | checkbox calls `SetTool` |
| LiveEditor.cpp:2766, 2769-2772 and Viewport.cpp:374 | bevel and B write flags | bevel switches between Bevel and Select. B is `SetTool(Block, "scene.box")` |
| Viewport.cpp:125-129 | clears five flags by hand | `SetTool(app, EditTool::Select)`, then the measuring tool |
| Viewport.cpp:205 | left group at the top left of the view | directly left of the right group (position from `ImGui::FindWindowByName("##viewtools_right")`). Camera, light, *Show* and snapping are now all at the top right |
| Viewport.cpp:354-356, 361-364 | write bevel flag, `Arm` | `SetTool(app, EditTool::Select)`, then the handle mode |
| PlacePanel.cpp:187 | `Arm` | `SetTool` with this item. Clicking the lit tile again still ends it |
| PlacePanel.cpp:206 | "Shift+click keeps placing" | "Stays on until Esc" |
| PlacePanel.cpp:414, 441, 498-499 | one click, then off | off only when `app.placeNow`. Line 414 also for the player start |
| CarverPlace.cpp:243-248 | the same for cave items | `if (placed) app.focusOwner = this;` and `if (!click && !keep) app.placing.clear();` |
| ArrangePanel.inl:13, 166 | button opens the popup | also when `openStairs_` is set, with *Build stairs* unfolded |
| Scatter.inl:33, 100-109 | header closed, button writes five flags | header opens when `openScatter_` is set, button calls `SetTool(Scatter)` and then sets its rule |
| CarverSculpt.cpp:118, 192-197 | window anywhere, start button | window at the right edge of the view. The button goes: open means active |

The card keeps the window name `##toolpalette` and still sets `paletteWidth_` (PlacePanel.cpp:323). Other views place themselves beside it (LiveEditor.cpp:488, 919). In a view narrower than 900 px or lower than 620 px it shows icons only.

**Removed:** `ToolPalette` (PlacePanel.cpp:259-327).

**Known rest until slice 4:** while the mouse is dragging a face dot, a curve handle or a scatter stroke, one Esc can still do two things.

**Check**

1. Unit test: every key once, every item id has exactly one tool, one tool for every combination of flags.
2. Scripted: key 3, two clicks in the view, Esc. Two boxes, no tool, the second box still selected. Count the objects: a click must not place twice.
3. Picture of every tool with its hint.

**If time gets short,** leave out: the stairs link, the remembered item, the narrow card.

## 6. Slice 3: value bar (300 lines)

**New files:** `live/ValueBar.cpp` (210), `tests/test_value_bar.cpp` (30).

**One rule for what it shows:** a brush tool shows its brush. A placing tool shows the thing it just placed while that is still selected, before that the thing to be placed. *Select* shows the selected thing. With nothing selected the bar is not drawn. "..." opens the full Details.

| Selected or active | Values, in this order |
|---|---|
| Block, box, cylinder, ball | size, material, adds or cuts |
| Mesh | material, scale, turn |
| Light | colour, brightness, range, angle for spots |
| Actor | asset, turn, edit |
| Cave room | radius, height, rock mode |
| Tunnel | width, height of the selected point |
| Land | depth, material. Rim values after the rock edge change is merged |
| Road | width, depth or reach, material |
| Fog | density, size, colour |
| Sculpt | brush, radius, strength |
| Paint | material, radius, strength, erase |
| Scatter | rule, add or remove, radius |
| Several things | the shared fields of `BatchDetails` |

**Changes**

| Where | Now | Then |
|---|---|---|
| LiveEditor.cpp:2012, 2017-2025 | the rule "an edit of one thing moves all selected things" sits inside Details | function `WithSelection(app, body)`, used by Details and the bar |
| CarverEditor.cpp:743, 755-763 | the rule for room size (minimum 0.5 m, sculpted detail scales along) sits between the rows | `SetChamberSize(room, radius, height)`, used by both |
| ArrangePanel.inl:250-288, LiveEditor.cpp:483 | size window | removed. Its edit (lines 274-283) moves into the bar |
| PlacePanel.cpp:88-138 | mesh kind and exact coordinates only in the Place panel | also under "..." while placing |
| LiveEditor.cpp:2236-2243, Scatter.inl:110-116, CarverSculpt.cpp:121, 160-175 | brush rows inside their panels | small functions, called from the panel and from the bar |
| `SetTool` | brings World Settings to the front | no longer needed for Paint and Scatter |

**Easy to get wrong:** the bar must not write values past the rules that Details follow. These are `LockDomain` for sculpted land (CarverTerrain.cpp:345-346), `ResizePrimitive` for shapes (ArrangePanel.inl:276), `ModelPlacementsFit` for meshes (LiveEditor.cpp:2132), `BuildProfile` for outlines (CsgProfiles.inl:156) and the smallest size (LiveEditor.cpp:2196). `ui::Label` rows cannot stand side by side, so the bar needs its own compact field (label and number in one box).

**Check:** one picture per row of the table above. Scripted: change one value of a selection of two, both change, one Ctrl+Z takes both back.

**If time gets short,** leave out: fog, actor, several things.

## 7. Slice 4: Esc goes back exactly one step (380 lines)

**New files:** `live/EscSteps.h` (45), `tests/test_esc_steps.cpp` (50), `tests/test_editor_rules.cpp` (35).

```cpp
enum class EscStep { Nothing, Drag, Shape, GameView, Tool, Point, Selection };
struct EscState { bool taken, drag, shape, gameView, tool, point, selection; };
inline EscStep NextEsc(const EscState& s)
{
  if (s.drag)  return EscStep::Drag;      // first: a drag owns the mouse, also while a tile is being dragged
  if (s.taken) return EscStep::Nothing;   // a popup, dialog, text field or other window used this press
  if (s.shape) return EscStep::Shape;     // footprint, first room of a passage, measured points, outline being drawn
  if (s.gameView) return EscStep::GameView;
  if (s.tool)  return EscStep::Tool;
  if (s.point) return EscStep::Point;     // part of the selection: first the point, then the thing
  return s.selection ? EscStep::Selection : EscStep::Nothing;
}
```

`ToolKeys` grows to this order, also while a panel covers the view, and then locks the key as in slice 2.

**One cancel for every drag.** Undo already keeps a copy of the level from before the drag: nothing is recorded while `EditingLevel()` is true (LiveEditor.cpp:2829-2839).

```cpp
// BeginFrame, first lines: what a cancelled drag goes back to besides the level.
if (!EditingLevel()) { dragSelection_ = selected_; dragPivot_ = customPivot_; }
if (!ImGui::IsMouseDown(0)) app.dragCancelled = false;

void LiveEditor::CancelDrag(App& app)
{
  int point = -1;                                                // a path point stays selected
  if (auto& g = carver_.pointGesture_; g.drag.shape)
    if (auto* s = carver_.layout_.FindShape(g.drag.shape)) point = g.drag.Restore(*s);
  app.scene = recordedScene_;                                    // brush strokes and Alt copies live in these two as well
  carver_.ApplyLayout(recordedLayout_);                          // also drops a sculpt stroke and the point drag
  customPivot_ = dragPivot_;
  RestoreSelection(app, dragSelection_);
  if (point >= 0) carver_.pathPoint_ = point;
  drag_ = {}; levelDrag_ = {}; carver_.paintGesture_ = {}; carver_.tangentDrag_ = {};
  layingFootprint_ = marquee_ = false;
  if (dragging_) { dragging_ = false; app.placing.clear(); }     // a tile dragged from a panel
  Im3d::GetContext().resetId();
  pickDirty_ = true;
  app.MarkCollisionDirty();
  app.dragCancelled = true;                                      // until the button is released
}
```

`ApplyLayout` (CarverEditor.cpp:611-634) is split: the JSON version reads and calls a new one that takes the finished layout. While `dragCancelled` is set, App.cpp:858 and Scatter.inl:158 treat the button as released and `EditingLevel()` answers no. So the drag cannot start again by itself, and a second Esc acts on the tool.

**The 14 readers of Esc that go:** BlockTool.cpp:81, CsgProfiles.inl:36, LiveEditor.cpp:2784, 2792, 2796, 3019, PlacePanel.cpp:357, Precision.inl:219, CarverEditor.cpp:330, CarverSculpt.cpp:210, CarverShapes.cpp:752, 830, CarverTerrain.cpp:111, Scatter.inl:140.
**The 6 that stay,** because they belong to other windows or to Play: BehaviorCanvas.inl:590, LevelViewport.inl:282, PlayerEditor.cpp:1220, SceneDialog.cpp:125, WorkDialogs.cpp:60, App.cpp:1183.

**The writers of tool flags that go through `SetTool`:**

| Flag | Places left after slice 2 |
|---|---|
| `placing` | ContentBrowser.inl:619, 625, 794, PlacePanel.cpp:194, 248, 338, 354, PlayerEditor.cpp:656, SceneDialog.cpp:49 |
| `painting` | CarverEditor.cpp:332, PlacePanel.cpp:79 |
| `sculpt_.active` | CarverEditor.cpp:280, CarverSculpt.cpp:107, 205, 212, PlacePanel.cpp:80, LiveEditor.cpp:2818 |
| `scatterPaint_` | LiveEditor.cpp:2819, CarverEditor.cpp:103, 280, 293, 615, CarverEditor.h:193, Scatter.inl:128, 140, PlacePanel.cpp:81 |
| `bevelMode_` | BevelTool.inl:122, 130, 152, 157, LevelViewport.inl:15, LiveEditor.cpp:282, 2785, PlacePanel.cpp:78, 192, 246, CarverTerrain.cpp:474 |
| `precision_.tool` | Precision.inl:220, 272, 274, Viewport.cpp:138, 147, 168, PlacePanel.cpp:75, LiveEditor.cpp:2820 |

The clearing after a single placing (PlacePanel.cpp:414, 441, 499, CarverPlace.cpp:245-247) becomes one function, `FinishPlacing()`.

**More changes**

- **A tool pauses instead of ending** when a panel covers the view, in game view, when rock is hidden and after undo. For that LiveEditor.cpp:316 no longer calls `Arm`, CarverSculpt.cpp:104-109 returns without switching off, and CarverEditor.cpp:293, 615 no longer reset the scatter rule. The index check in Scatter.inl:139 already covers a rule that undo removed. Play still ends the tool.
- **After a drop or Shift+A the earlier tool comes back.** `FinishPlacing()` sets it, one member `afterPlacing_` remembers it.
- **LevelViewport.inl:15** ends Bevel only when another thing gets selected. Otherwise cancelling a bevel drag would end the tool too, and that is two steps.
- **Scatter without a rule** creates one on the first stroke and adds. Today the brush removes by default (CarverEditor.h:113).
- **Handles go behind the bars:** the foreground lists in BevelTool.inl:30, BlockTool.cpp:36, 126, LiveEditor.cpp:329, Precision.inl:28, 226, CarverShapes.cpp:779 become background lists.
- **The outline being drawn** in CsgProfiles.inl:6-15 is hidden inside a function. It moves out, so that Esc can see and clear it.
- **Removed:** the `cancelled` flags of three drags (LiveEditor.h:110, CarverEditor.h:228, 315) and the JSON copy `levelDrag_.before` (LiveEditor.h:114, LiveEditor.cpp:3051). Two of them also mark a drag that could not start (CarverTerrain.cpp:78, LiveEditor.cpp:3057). These places set `dragCancelled` instead.

**Check**

1. Unit test: from every combination of states each press clears exactly one step, and the presses end at "nothing selected".
2. `test_editor_rules.cpp` reads the source files and fails when a tool flag is written or Esc is read outside the allowed files. This keeps the rule alive after this step.
3. Scripted, once per kind of drag: press, move, Esc, release. The level is the same as before. Kinds: move, turn, scale, Alt copy, face dot of a block, face dot of a shape, path point, curve handle, bevel, footprint, box selection, paint, scatter, sculpt.

**If time gets short,** leave out: the pause rules and the earlier tool after a drop.

## 8. Slice 5: right side (400 lines, 218 of them moved)

**New files:** `live/LevelTree.cpp` (the function moves out of LevelViewport.inl:71-288 and gets groups), `live/LevelGroups.h` (45), `tests/test_level_groups.cpp` (40).

| Where | Now | Then |
|---|---|---|
| LiveEditor.cpp:1323 | `Begin("Outliner")` | `Begin("Level###Outliner")`. The part after ### gives the window its identity, so your layout still finds it |
| LiveEditor.cpp:1327-1351 | pivot, Arrange, Group, Folder above the search | one fold *Arrange* below the tree |
| LiveEditor.cpp:1352-1358 | search below them | first row |
| LevelViewport.inl:245-255 | one flat list of roots and folders | groups with counts: Land, Roads, Caves and cuts, Blocks, Objects, Lights, Fog and probes. Closed at first. Your folders and parent links stay as they are, inside a group |
| LevelViewport.inl:74-79 | row for the player asset | row *Player start* with two small buttons, move and go to. Double-click opens the player, as a click on the row does today |
| LiveEditor.cpp:2103, 2113-2116, 2127, 2197-2201 | collision, shadows, bake as own headings | one fold *Collision, shadows, light bake*, closed at first. Whether it is open is remembered once for all things |
| CarverShapes.cpp:279-526 | all shape settings | rarely used ones under the same fold. Lines CarverTerrain.cpp:352-382 stay untouched because of the rock edge change |
| LiveEditor.cpp:1380-1423, CarverDetails.cpp:20-53, PlayerEditor.cpp:492-507 | dead code of the old outliner | removed |

A small switch *by kind / build order* keeps today's order. Reordering by dragging works in both and keeps the numbers.

**Easy to get wrong:** the build order counts across all groups. The numbers come from `items.Rows()` before the grouping (LevelViewport.inl:85-88) and must stay there.

**Check:** unit test with BobOmb's level: 25 land, 7 roads, 2 caves and cuts, 13 blocks, 255 objects, 0 lights. Scripted: search, click, reorder, one Ctrl+Z.

**If time gets short,** leave out: the order switch, the fold for shape settings.

## 9. Slice 6: helpers by one rule (230 lines)

**New files:** `live/Helpers.h` (40), `tests/test_helpers.cpp` (35).

```cpp
enum class Helper { Light, PlayerStart, Actor, Trigger, Fog, Probe, Shape, Chamber, Passage, WallPath, Check };
struct HelperState { bool selected, hovered, gameView, checksOpen; EditTool tool; };
inline bool Shown(Helper h, const HelperState& s, bool show)          // show: the switch in the Show menu
{
  if (s.gameView) return false;
  if (s.selected || s.hovered || show) return true;
  if (s.tool == EditTool::Light)  return h == Helper::Light;
  if (s.tool == EditTool::Object) return h == Helper::PlayerStart || h == Helper::Actor;
  return h == Helper::Check && s.checksOpen;
}
```

| Where | Now | Then |
|---|---|---|
| CarverEditor.cpp:950, CarverShapes.cpp:542, CarverPassages.cpp:296, CarverPassageWalls.cpp:168, CarverWallPaths.cpp:246, CarverChecks.cpp:310 | own test of selected and flag | `Shown(...)` |
| LiveEditor.cpp:2686, 2691, 2707, 2715 | lights, ranges, names, player start | `Shown(...)` |
| LiveEditor.cpp:2630, 2668, 2736, 2748-2751 | fog, probes, trigger boxes, actor dots: always drawn, no switch | `Shown(...)` with four new switches in *Show*, off in the clean view |
| LevelViewport.inl:469 | lights can be clicked only while their icons are shown | always |
| PlayerEditor.cpp:513 | the same for the player start | always. The test for "mouse over the player start" becomes a function that the outline uses too |
| Viewport.cpp:314-343 | long list of switches | the same switches in three groups, plus *All* and *None* |
| CarverEditor.cpp:966-968, CarverShapes.cpp:551-571, BlockTool.cpp:125 | draw the selected thing a second time over the outline of `Highlight` (LevelViewport.inl:290) | only `Highlight` draws the outline. Points and handles stay. The wires of single parts stay for shapes made of several parts, because they show which part adds and which cuts |

**Check:** unit test for the rule. Pictures: nothing selected (no outline, no dot), mouse over a light, Light tool, everything on.

**If time gets short,** leave out: the groups in *Show*, the double outline.

## 10. Slice 7: final top (320 lines)

**New files:** `live/TopBar.cpp` (120), `live/ViewCard.cpp` (90), `live/BarLayout.h` (35), `tests/test_bar_layout.cpp` (25).

- Menus, level name, "saved 12:04", Play, undo, redo and save stand in one bar. `Toolbar` (LiveEditor.cpp:772-822) goes. The time is set only after a real save (LiveEditor.cpp:2924), not at the start.
- The two groups of Viewport.cpp:204-422 become one card at the top right: camera, light, *Show*, snapping. Measuring, workplane, local axes and handle size are in its menus. Q, W, E, R and bevel become small icons below *Select* in the tool card.
- `BarLayout.h` decides from the width whether the value bar shows words, icons or a second row. At 1920 the bars of the picture do not fit beside each other (estimate from a report).
- Brush settings appear in Details while a brush is active. The sculpt window and `sculpt_.open` go.

**Easy to get wrong:** Viewport.cpp:176-181 saves changed settings, line 198 counts frames for captures, lines 193-197 open menus for captures, lines 418-420 limit the snap steps. All four must survive the rebuild, and so must `toolbarHeight_` (423).

**Check:** unit test of the layout at widths from 900 to 3840 px. Pictures at 1280, 1920 and 2560. Level at least 75 % at 1920x1009.

## 11. Slice 8: built rooms (180 lines, only if you want it: decision 2)

The parts exist today, but they are hidden in panels.

| Tool | Does | Uses |
|---|---|---|
| Room | drag on the floor: hollow box, wall 0.25 m, 3.0 m high, floor and ceiling closed | profile *Extrude* with *Hollow wall* and *Close shell ends* (CsgProfiles.inl:120-143) |
| Opening | click on a wall: cut of 1.25 x 2.25 m, turned to the wall | subtractive box. It cuts buildings, not rock |
| Stairs | click: stairs with the last values | the builder in ArrangePanel.inl:177-206 as a function |

The cave room, skylight and alcove stay in the small lists of these tools.

**Check:** scripted: room, opening, stairs, three undo steps back to the empty level.

## 12. Slice C: checks that can fail (220 lines)

Scripts exist (`--script`), but a script that does nothing useful still ends with "good".

| Where | Then |
|---|---|
| InputScript.h:21-123 | new steps `expect key=value`, `keydown`, `keyup`. Targets `@x,y,z` (a point in the level) and `#name` (a button of the bars) |
| App.h:119 | `ToolLayer::State()`: every layer reports plain values: tool, selected count, object count, open panels, level share |
| App.cpp:1123 | a failed `expect` prints the difference and ends the run with code 5, as other checks do |
| main.cpp:211-216 | a step after the last frame is an error (code 2). Today it is skipped silently |
| `levels/EditorCheck.scene.json` | small level with one of everything |

The limits of automated runs stay: 60 frames, 15 seconds, 768 MiB. BobOmb came close to the memory limit in earlier runs, so editor checks use the small level.

## 13. Who can write what at the same time

| Together | Why it works |
|---|---|
| 1, 2 and C | after the common start they meet only in LiveEditor.cpp, at different functions |
| 3, 4, 5 and 6 | each in its own copy with its own build folder. New code goes into new files. Shared files meet at different functions: 3 in Details and brush rows, 4 in the readers of Esc and the drags, 5 in tree and outliner, 6 in `Viewport()` and the overlay tests |
| 7 after 4 and 6 | the same functions in Viewport.cpp |
| 8 after 3 and 4 | needs the bar and the cancel |

Hand over as a difference against the common start, merged in the order 3, 4, 5, 6. Only one engine can run at a time, so pictures and scripts queue. Every slice has its own test file.

**The rock edge change (`$W/preview`)** differs from this copy only at CarverEditor.cpp:265-269, 452-453, 468-469, 484 and CarverTerrain.cpp:356. No slice touches these lines. CarverEditor.h and CarverShapes.cpp are the same in both. The other prepared copies change App.cpp, App.h, main.cpp, CMakeLists.txt and ContentBrowser.inl at other lines than this plan.

## 14. Shortcuts that change

| Key | Now | Then | Why |
|---|---|---|---|
| 1 to 0 | nothing | the ten tools | design |
| Ctrl+Space | nothing | assets open and close | design |
| Esc | up to two steps at once, some drags not at all | exactly one step. Also cancels every drag and leaves game view | design |
| B | box on, second press off | box on, second press does nothing | a tool ends with Esc or another tool |
| Click while placing | places one, Shift+click keeps the tool | keeps the tool. Shift is no longer needed | design |
| Q, W, E, R | end bevel and placing | also end Sculpt, Paint and Scatter | one tool at a time |

All other keys stay: V and Ctrl+B, G, F, L, Tab, Shift+A, F1, F4, Page Up and Down, [ and ], Del, all Ctrl keys, the fly keys.

## 15. What you keep

- **Panels:** nothing moves until you click *Use the new screen*. Before that click your arrangement is copied to `imgui.ini.old`. *Window > My old panels* brings it back. Window names stay, so ImGui finds every panel.
- **Everything you can do today:** the Place panel, Shift+A, the size values, *Arrange*, World Settings and all menus stay reachable. Closed panels are under *Window*.
- **Undo:** unchanged. One drag or one typed value is one step.
- **Levels:** no change to the files. Nothing in this step writes a new field into a level.

**Decided here, with the reason**

- A drop, Shift+A, typed coordinates and the player start place once: you chose one place, not a series.
- Esc while dragging a number field keeps the number: ImGui works that way, and Ctrl+Z takes it back.
- World Settings stays a tab beside Details: sun and sky do not belong to a selected thing.
- *Stats* opens Cave Stats. The text in the corner of the view stays under *Show*, the overlay on F4.
- A tool is not remembered after a restart: you always start with Select.

## 16. Decisions for you

1. **Commit the finished inspector work of the other session first?** Eight files in `C:/Dev/CarverEngine` are changed but not committed, and the new editor changes the same files. *Recommendation: yes, before the new editor goes into your folder.* Trying the slices in the private copy does not wait for it.
2. **What should Room, Opening and Stairs do until the new drawing (step 4) comes?** Either today's cave functions: cave room, skylight, stairs panel. Or slice 8: a hollow room, a door-size cut and click-placed stairs, 180 lines more. *Recommendation: slice 8, but last.*
3. **Lights, player start, fog, probes and empty actors:** hidden until the mouse is over them, they are selected or their tool is on? Or always visible? *Recommendation: hidden. The tree and the Light and Object tools show them.*

## 17. Risks

| Risk | How to notice early |
|---|---|
| Your arrangement gets lost | slice 1, check 3: picture with a copy of your `imgui.ini` |
| *My old panels* does not restore everything. Loading a layout while the editor runs is read, not tried | first build of slice 1: new screen, back, compare two pictures |
| Keys dead after a click into a new bar | scripted: click the bar, then press a key. Every new window name must be in App.cpp:838-844 |
| A tool that stays on places twice | scripted: count the objects after one click, one drop, one Shift+A |
| Ctrl+Space also presses the highlighted button, or an input language uses it | try it by hand on the first day. The status bar button does the same |
| Cancelling is slow in a large level, because it copies the whole level back | time it in BobOmb: below one frame, 33 ms |
| Lights hard to find in the clean view | your answer to decision 3 after trying slice 6 |
| Bars cover handles until slice 4 | pictures of slice 2 and 3 with a selected box |
| Wrong sizes with display scaling | all sizes come from the font size. One picture at 125 % |
| The tree or the bars cost time on the laptop. Not measured | compare the time of the tools per frame with the unchanged build |
| Actor checks run only while Checks is open (CarverChecks.cpp:182), so "3 checks" does not count them | stated in the tooltip |
| Earlier captures with panels look different, because the default layout changed | captures of the level use `--hide-ui` and do not change |
| The other session goes on in the same files | compare the eight files with this copy before each merge |

## 18. Commands

```bash
W=C:/carver-scratch/wt
JOBS=8 bash $W/build.sh editor CarverEngine CarverEngineTests      # first time: full build
cd $W/editor && build/V/bin/CarverEngineTests.exe -tc="*editor screen*"
bash $W/engine.sh editor levels/PlatformSmoke.scene.json --renderer vulkan --offscreen --offscreen-size 1920x1080 \
  --no-vsync --frames 40 --screenshot $W/work/editor/s1.bmp        # add --layout <file.ini> for your panels
bash $W/engine.sh editor levels/PlatformSmoke.scene.json --renderer vulkan --offscreen --offscreen-size 1920x1080 \
  --no-vsync --frames 40 --script "8 key 3; 12 click 900,600; 16 click 1000,650; 24 key Escape" --screenshot $W/work/editor/s2.bmp
bash $W/topng.sh $W/work/editor/s1.bmp                             # then look at it
```

A click is pressed in one frame and released in the next, so look at the result two frames later. Two clicks within 0.3 s count as a double click.

**So that you can try it:** copy your current `imgui.ini`, the new and changed levels, `assets/catalog/*.surface` and `assets/textures/dry_basin/` from your folder into `$W/editor`, then start `TryNewEditor.cmd` there. It writes nothing into your folder.
