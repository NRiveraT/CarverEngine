# New editor, step 1: how to drive and check it without a person

Code read: `wt/editor` (paths below are relative to it). Nothing was built or run for this report.
Three kinds of statement: **read** (file:line), **seen** (a file another run left in `wt/work`), **estimate** / **not checked** (said so).

## 0. Short answer

- A scripted input system **already exists**: `--script` (`src/engine/InputScript.h`, `src/main.cpp:211-216`). It sends keys, text, left clicks and drags into the real event path (`App.cpp:1123` -> `App::HandleEvent`, `App.cpp:960-969`).
- Offscreen pictures **include the editor UI** and scripts can operate it (**seen**: `wt/work/characters/today/pics/ed5.png`, 1920x1080, content browser and anim board opened; `ed.sh` beside it shows the command).
- **No pass or fail exists for it.** A script that does nothing useful ends with exit 0.
- Smallest addition: `expect` steps, world/UI-name click targets, held keys, "all steps ran" check. Estimate 120-170 lines of C++, about 30 of them in step 1's own new UI code.

## 1. Command line switches that matter here (`src/main.cpp`)

| Switch | Line | What it does / limits |
|---|---|---|
| `<x.scene.json>` | 222 | level; the carver file is derived (287-293). Relative to project root (279-280) |
| `--frames N` | 197-207 | quit after N frames. 1..60, with `--bench` 1..3000 |
| `--bench` | 64, 254 | needs `--offscreen-size` and `--screenshot`; removes the 30 FPS cap (`App.cpp:1156`); logs CPU timings |
| `--offscreen` | 131, 258 | hidden window; needs `--frames`; real input is dropped, only script events (`App.cpp:1119-1121`) |
| `--offscreen-size WxH` | 132-141 | 320x180..3840x2160; removes high pixel density (`App.cpp:85`) |
| `--screenshot f.bmp` | 208 | captures the **last** frame only (`App.cpp:1356-1357`), UI included unless `--hide-ui` (`App.cpp:1469`) |
| `--script "..."` | 211-216 | see 2. Needs `--frames` (262-265) |
| `--recovery-dir d` | 217 | only way an automated run writes recovery copies (284-285) |
| `--select name` | 209 | see below |
| `--camera x,y,z,yaw,pitch` | 147-154 | start camera. A malformed value is silently ignored |
| `--hide-ui` | 130 | no panels drawn; also disables the save question (`App.cpp:992`). **Do not use for editor checks** |
| `--play`, `--play-keys` | 66, 210 | Play mode; not for editor checks |
| `--carver-debug list` | 146 | capture hooks that set editor state without input (table below) |
| `--renderer vulkan` / `sdl` | 71-78 | |

`--select` (two places, both first frame only):
- chambers, passages, shapes: `carver_ui/CarverEditor.cpp:106-115` (inside `Load`), sets `focusOwner`.
- objects, lights, protected carver rows: `live/LiveEditor.cpp:421-432`. Does not set `focusOwner`.
- **Not** actors, fog zones, reflection probes, player start. An unknown name is silently ignored.

`--carver-debug` words that set editor state (substring match, applied on a fixed frame):

| Words | Where |
|---|---|
| `selshape`, `selprim`, `selwall`, `selpwall`, `view:*`, `collision`, `lightranges`, `nooverlay`, `goissue` | `CarverEditor.cpp:117-170` |
| `menu:show|viewmode|options|snap` (frame 5) | `live/Viewport.cpp:193-197` |
| `addmenu` (frame 6) | `live/PlacePanel.cpp:227-232` |
| `placing:<id>` (frame 5), `placenow` | `live/PlacePanel.cpp:335-348` |
| `sungizmo`, `rendersettings`, `levelmaterials` | `live/LiveEditor.cpp:433-437`, `1809` |
| `player`, `playercomp:<n>` (frame 3), `playerinput` | `live/PlayerEditor.cpp:426-434`, `569` |
| `worldsettings` (frame 5) | `live/LiveEditor.cpp:2224` |

## 2. `--script` today (`src/engine/InputScript.h`)

Format: `"<frame> <action> [value]; ..."` (lines 29-50). README.md:455-458 documents it.

| Action | Sends (`Play`, lines 53-100) |
|---|---|
| `key Ctrl+Shift+S` | KEY_DOWN with mods, then KEY_UP with no mods, same frame |
| `text some words` | TEXT_INPUT (no `;` possible inside) |
| `move x,y` / `down` / `up` / `click x,y` | motion, then left button only |
| `close` | SDL_EVENT_QUIT |

Behaviour that a script writer must know:
- Events play **before** ImGui's NewFrame and the tools' update of the same frame (`App.cpp:1117-1123`, then 1190-1213).
- ImGui spreads a same-frame down+up over two frames (its input queue, on by default). `click` at frame N: press at N, release at N+1. Buttons act on release. The same key twice needs frames N and N+2 or later.
- Mouse: `input.mousePixels` follows the script cursor (`App.cpp:1132`). Coordinates are picture pixels.
- A `move` one frame before a click on a gizmo is needed, else hover is not yet known (**estimate** from `LevelViewport.inl:404-407`; not run).
- ImGui double click is time based (0.30 s, about 9 frames at 30 FPS). Two clicks on one spot closer than that count as a double click.
- Unit test of the parser: `tests/test_documents.cpp:480-495`.

### Gaps in the input

| Gap | Why (read) |
|---|---|
| No held key: no Ctrl+click, Shift+click, Alt+drag | `key` releases at once (`InputScript.h:65-68`); mouse events carry no modifiers |
| A held scripted key would still be invisible to `FrameInput::KeyDown` | it reads `SDL_GetKeyboardState` or `forced` (`App.cpp:30-35`); script events bypass SDL's queue. Used by fly keys (`LiveEditor.cpp:679-685`) and Ctrl-inverts-snap (`App.cpp:870`) |
| No right button, no middle, no wheel | `InputScript.h:91`. RMB state is read with `SDL_GetMouseState` anyway: `LiveEditor.cpp:651` (fly), `App.cpp:736` (ortho pan/zoom), `App.cpp:857`, `game/Player.cpp:26`. So the fly camera cannot be tested |
| No "click here in the level" | only pixels. `App::WorldToPixels` exists (`App.cpp:760`) |
| No "click that button" | only pixels. UI pixel positions depend on layout, font and display scale (`App.cpp:127-131`). Scale of offscreen runs on this PC: **not checked** (the ed5 picture looks like 100 %) |
| Real mouse can interfere in a non-offscreen scripted run | only offscreen drops real events (`App.cpp:1120`). Always use `--offscreen` |

### Gaps in pass or fail

| Gap | Why (read) |
|---|---|
| No assertion, no state dump | nothing in `InputScript` or `App` |
| A step with frame >= `--frames` never runs, exit 0 | `Play` matches `step.frame != frame` only (line 56); no check in `main.cpp` |
| Messages can vanish | the supervised child has no console (`AutomationGuard.h:65`, `main.cpp:39`). The log file `<shot>.render.txt` exists only with `--offscreen-size` **and** `--screenshot` (`main.cpp:273-276`) |
| One picture per run, the last frame | `App.cpp:1356` |

Exit code path that can be reused: set `app.tileCheckFailed` (`App.h:440`) -> `main.cpp:498` returns 5. `engine.sh` retries only 3 and 24, so a 5 is not retried.

## 3. What a script can observe today

Nothing outside the picture and the log. State a check needs, and where it lives:

| Meaning | Variable | Declared |
|---|---|---|
| placing tool armed | `app.placing` | `App.h:432` |
| select vs transform | `app.pointerMode` | `App.h:424` |
| clean game view (G) | `app.gameView` | `App.h:427` |
| terrain paint | `carver_.painting` | `CarverEditor.h` (public) |
| sculpt | `carver_.sculpt_.active`, `.open`, `.dragging` | `CarverEditor.h` SculptState |
| scatter brush | `carver_.scatterPaint_` (>=0) | `CarverEditor.h` |
| bevel | `carver_.bevelMode_` | `CarverEditor.h` |
| measure / workplane | `precision_.tool` | `LiveEditor.h:132-146` |
| selection | `selected_.keys`, `inspecting_` | `LiveEditor.h:59-61` |
| selected point | `carver_.HasPoint()` | `CarverEditor.h:38-42` |
| drags | `drag_.axis`, `levelDrag_.active`, `carver_.face_.axis`, `carver_.pointGesture_.Active()`, `dragging_`, `marquee_`; all gathered in `EditingLevel()` | `LiveEditor.cpp:2829-2834` |
| hover | `hover_` | `LiveEditor.h:68` |
| camera flying | `flying_` | `LiveEditor.h:242` |

`LiveEditor` is a friend of `CarverEditor` (`CarverEditor.h:36`), so one `LiveEditor` method can answer all of these.

## 4. Esc today, which the check must cover

Esc is read in at least these places; there is no single ladder:

`live/BlockTool.cpp:81`, `live/PlacePanel.cpp:357`, `live/Precision.inl:219`, `live/LiveEditor.cpp:2784/2792/2796` and `3019`, `live/LevelViewport.inl:282`, `live/CsgProfiles.inl:36`, `live/SceneDialog.cpp:125`, `live/WorkDialogs.cpp:60`, `carver_ui/CarverEditor.cpp:330`, `CarverSculpt.cpp:210`, `CarverShapes.cpp:752` and `830`, `CarverTerrain.cpp:111`, `Scatter.inl:140`, `engine/App.cpp:1183` (Play), `live/PlayerEditor.cpp:1220`.

Frame order: carver update, then live update (`main.cpp:401-404`); inside live update `AddMenu`, `PlacementInput`, `SunGizmo`, `Viewport`, `Shortcuts` (`LiveEditor.cpp:638-642`).

**One Esc does two steps today (read, not run)** when something is selected:

| State | First consumer | Then, same frame |
|---|---|---|
| placing armed | `PlacePanel.cpp:357` disarms | `LiveEditor.cpp:2796` clears the selection |
| sculpt on, not dragging | `CarverSculpt.cpp:210-213` turns it off | guard at 2781 now passes -> 2796 clears |
| paint on, no stroke | `CarverEditor.cpp:330-336` turns it off | same |
| scatter brush | `Scatter.inl:140` turns it off | same |
| a menu or popup open | ImGui closes it in NewFrame (its `NavUpdateCancelRequest`) | the editor still sees Esc and no popup, so 2796 can clear too |

The new single Esc handler needs one `expect` pair per row, and must note "a popup was open last frame".

## 5. Traps for the new screen that scripts will hit

- `App::LevelShortcuts` (`App.cpp:829-848`) allows keys only when the focused window's **name** is in a fixed list (838-845: `Place`, `Outliner`, `Details`, ..., `##viewtools_left`, `##toolpalette`). New windows (tool bar, value bar, hint bar, top-right bar, search) must be added, or number keys and Esc stop working after a click on them.
- Offscreen runs set `IniFilename = nullptr` (`App.cpp:119`), so they always get the default layout (built at `LiveEditor.cpp:895-899` when no dock node exists). Good for fixed positions; but "your arrangement is kept", "first start offers the new one" and "Reset layout" **cannot be checked** without a switch that names an ini file.
- View toolbar settings are kept in the ini (`Viewport.cpp:118`), so offscreen runs start from defaults.
- Non-offscreen automated runs load and write the project's `imgui.ini` (`App.cpp:118`, `main.cpp:281`).
- Ctrl+S in a script writes the real level files. Run scripts on a copy of the levels. Offscreen runs without Ctrl+S did not look like they write level files (saving prefs blocked at `App.cpp:197`; other writers **not checked**).

## 6. Tests that touch the editor

| File | Cases | Covers |
|---|---|---|
| `tests/test_documents.cpp` | 17 | save, leave question, recovery, script parser |
| `tests/test_editor_core.cpp` | 4 | undo order across tools, probe settings, paths (uses `App` without a window and a fake `ToolLayer`) |
| `tests/test_level_selection.cpp` | 13 | `LevelCommands.h`, hierarchy, `GizmoInput.h` drag release (the only input-like tests) |
| `tests/test_production_tools.cpp` | 16 | `History.h`, `LinkedMembers.h`, `ArrangeLevel.h`, world checks |
| `tests/test_spline_tools.cpp` | 5 | `ArrangeLevel.h` |

- `CarverEngineTests` compiles `tests/*.cpp` and links `engine` and `carver` only (`CMakeLists.txt:248-251`). `src/live/*.cpp` and `src/carver_ui/*.cpp` are **not** in it: no test creates `LiveEditor` or `CarverEditor`. Only header code from `src/live` is testable.
- `engine` links ImGui (`CMakeLists.txt:219`). A test with a real ImGui context and no window is possible in principle; **not checked**.
- Not run by me: none of these tests.

## 7. Limits of automated runs

| Limit | Value | Where |
|---|---|---|
| frames | 60 (`--bench` 3000) | `AutomationGuard.h:19-22` |
| frame rate | capped at 30 unless `--bench` | `App.h:242`, `App.cpp:1156` |
| wall time, whole child | 15 s -> exit 24 | `AutomationGuard.h:71`, `97-103` |
| process private memory | 768 MiB -> exit 22 | `AutomationGuard.h:123` |
| free system memory | < 2 GiB -> exit 23 | `AutomationGuard.h:124` |
| job hard limit | 1 GiB | `AutomationGuard.h:54` |
| graphics memory growth | 384 MiB | `gpu/MemoryBudget.h:15`, `.cpp:81` |
| textures | 48 MiB | `App.cpp:68` |
| engines at once | 1 on this PC | `wt/engine.sh` lock |

- **Seen**, 357 logs in `wt/work`: process memory peak min 399, median 644, max 755 MiB (Meadow; BobOmb 754, Sponza 746). Editor view of the big levels is 13-22 MiB from the guard or may cross it (**not checked** which of those were editor views). Exit 22 and 24 both occur in those folders.
- Mesher: with `--offscreen-size` the editor waits for terrain builds (`CarverEditor.cpp:272-276`) and for checks (`CarverChecks.cpp:97`), so frames are repeatable. Without it they are not.
- Guards must not be weakened (brief). `--bench` already gives more frames under the same memory and time guards, but uncaps the frame rate, which changes time-based behaviour (double click 0.30 s; hover pick every 66 ms, `LevelViewport.inl:446-447`).

Frame budget (**estimate**): about 5 frames to settle, then about 8 per tool (arm, check, Esc, check, with gaps). 60 frames hold about 6 tool cases. 12 tools plus the Esc ladder need about 4-5 runs.

## 8. Proposal: the smallest addition

### 8.1 Script (engine, about 90 lines, **estimate**)

1. **`expect key=value`** (and `expect key!=value`). Parse in `InputScript.h:29-50`. Evaluate **after** `tools_->Update` (`App.cpp:1213`), same frame, so `6 key Escape; 6 expect placing=` checks that frame's result. After a `click`, expect at N+2.
   On mismatch: `SDL_Log("CHECK FAILED frame %d: %s wanted %s, got %s")`, set `tileCheckFailed`. At the end log `Checks: P passed, F failed`. An unknown key is a failure.
2. **State provider**: `virtual bool State(App&, const std::string& key, std::string& value)` on `ToolLayer` (next to `Status`, `App.h:119`; forward in `ToolStack` near 198). One override in `LiveEditor`, answering the table in section 3. Keys: `tool`, `placing`, `selected` (count), `selection` (name), `drag`, `popup`, `hover`, `objects`, `lights`, `shapes`, `passages`, `panel:<name>`.
3. **Targets**: `@x,y,z` = world point through `App::WorldToPixels` at play time; `#name` = centre of a UI rect. Extend `Position` (`InputScript.h:118-122`) and give `Play` a resolver (`App.cpp:1123`). Unknown name or point off the view = failure.
4. **UI anchors**: `std::map<std::string,glm::vec4> uiAnchors` on `App`; step 1's new bar, value bar, status bar and top-right buttons record `GetItemRectMin/Max` under fixed names (`tool.room`, `status.log`, ...). Rects are from the previous frame, which is fine.
5. **`keydown` / `keyup`**: for Ctrl/Shift/Alt the event's `mod` must carry the modifier (ImGui takes `io.KeyCtrl` from it, `imgui_impl_sdl3.cpp` `UpdateKeyModifiers`); also set/reset `input.forced` (`App.h:48`) so `KeyDown` sees it. Parser already accepts `Left Ctrl` as a key name (`InputScript.h:111-114`).
6. **No silent success**: in `main.cpp` after line 265, exit 2 if any step's frame >= `--frames`, or if the script has `expect` and there is no `--offscreen-size` + `--screenshot`.

Not needed for step 1: right button, wheel (only for fly and ortho camera checks; would also mean replacing the four `SDL_GetMouseState` calls).

### 8.2 Outside the engine

7. **`--layout <file.ini>`** (`main.cpp`, `App.cpp:118-119`): use this ini even offscreen. About 5 lines. Needed only for the three layout promises; give it a scratch copy.
8. **A tiny test level** `EditorCheck` (scene + carver): floor, one object, one light, one landmass. `levels/PlatformSmoke` is already tiny (Floor, objects, one actor, lights, empty carver) but has no rock, and sculpt and paint need a rock hit (`CarverEditor.cpp:337-360`, inside `PaintTerrain`).
9. **Runner** `scripts/check_editor.*`: copies the level to a scratch root, runs 4-5 scripts of at most 60 frames, prints pass/fail per run, keeps each last picture and `.render.txt`. No guard changes.
10. **Unit test for the Esc ladder**: put the new "one active tool + Esc order" logic in a header without `App` (for example `src/live/ToolState.h`), test every order in `tests/test_tool_state.cpp` (picked up by the glob, `CMakeLists.txt:248`). Scripts then only prove the wiring.

### 8.3 Example run

```
CarverEngine.exe levels/EditorCheck.scene.json --renderer vulkan --offscreen --offscreen-size 1600x900
  --no-vsync --frames 60 --camera <x,y,z,yaw,pitch> --screenshot <out>.bmp
  --script "6 key 1; 6 expect tool=room; 9 click @0,0,-5; 11 expect selected=1;
            14 key Escape; 14 expect tool=select; 14 expect selected=1;
            17 key Escape; 17 expect selected=0"
```
(The keys and values `tool=room`, `tool=select` are proposed names, not existing ones.)

### 8.4 What this still does not check
- How it looks (clean view, hint text, sizes): a person or agent reads the pictures. "No permanent dots" could get a number: count Im3d point vertices after `Im3d::EndFrame` (`App.cpp:1258`) as a state key; **not checked** how helpers are drawn.
- "Level share of the window 75 % or more": easy as a state key, `viewRect.z*viewRect.w / window area` (`App.h:317`).
- Fly camera during a tool, and frame time on the laptop.

## 9. Not checked
- Nothing was built or run by me; every behaviour above is read from code unless marked **seen**.
- Whether gizmo drags and placement clicks work from `--script` (no run of that seen).
- Display scale of hidden windows on this PC and on the laptop; wall time of an editor run.
- The design says step 1 changes the same files as the other session's inspector work, which "has to be committed first" (design lines 289-290). Whether it is committed now is for the planner to check.
