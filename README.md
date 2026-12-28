# CarverEngine

[Development roadmap and fragment design](ROADMAP.md) · [Animation workflow](ANIMATION_BOARD.md)

## Windows build

Install Visual Studio 2022 with Desktop development with C++, CMake, Ninja,
Git and the Vulkan SDK with DXC. Run scripts\build.cmd Release CarverEngine
from a developer command prompt. CMake fetches dependencies on first configure.
Keep the executable beside its matching shaders in the build directory.

Imports and Sponza are local import examples. Their scene definitions retain
source paths for reimport. Supply your own Damaged Helmet and Sponza sources.
Converted third-party content and baked lighting stay local.

See [Sun shadows and glass](PHASE_19.md) for settings and resource limits.

Double-click OpenPortal.cmd to open the portal scene. Window > Player opens
the component editor. Player assets are shared across levels.

Manifold 3.3.2 builds from a pinned commit. Rendering, scene picking and static
collision use the boolean result. Carver, CSG and standalone meshes contribute to the world lighting bake.

## Scenes and primitives

File > New level (Ctrl+N) makes a level in the folder of the open one: a copy of
the test yard (levels/Template) or an empty floor with sun and sky. Enter a base
name only. Open level (Ctrl+O) lists that folder. Save level as (Ctrl+Shift+S)
writes both files under a new name.

Q selects and resizes faces. W moves, E rotates, R scales. Holding the right
mouse button reserves these keys for camera flight. Alt at the start of a
handle drag mirrors it. Ctrl during a resize temporarily inverts grid snapping.

Drag a box, sphere, cylinder or plane from Place > Block. Alternatively,
click its tile, then click to place or drag a horizontal footprint. 3 or B arms Box.
New objects are Additive. Select one and change Brush Type in Details.

- Additive adds volume to the world.
- Subtractive cuts all earlier solids it crosses. Later additions can fill the opening.
- Standalone renders and collides independently, outside the boolean sequence.

Drag an Objects row to the top or bottom half of another row to insert before
or after it. The blue line shows the destination. Click a cut surface to
select its cutter. Select hidden or fully removed brushes in the Outliner.
Planes are flat in Standalone mode. CSG planes have 2 cm thickness at unit scale.
Legacy nested brushes expand into world rows on load. Their cuts can now
affect other earlier objects. Save As preserves the original level files.

## Saving and recovery

Ctrl+S, Save in the toolbar and File > Save all write everything that is open:
the level (scene and cave together), the player, object actors, and an event,
fragment or animation board that is being edited. It works in any window and
while you type in a field. During a drag it saves when the drag ends. The status
bar lists what is unsaved.

Closing the window, Alt+F4 and File > Quit ask first when something is unsaved.
Opening or creating another level asks about the level, closing an asset's
window about that asset. If a file cannot be written, nothing closes and the
question says why.

Every two minutes, unsaved work is also copied to
`%LOCALAPPDATA%\CarverEngine\recovery`, never into the project. After a crash
Carver offers it when that level is open again. Restored work is unsaved until
you save it. Saving, or closing without saving, removes the copies. Windows
does not wait for the question when it shuts down or logs off. Only the copies
cover that.

## Hybrid cave terrain

OpenShellTrail.cmd opens a separate example. Press F1 and walk straight
ahead from Trailhead. The cylinder opens onto a short outdoor crossing.
A curved path enters Return. Turn right there for the tunnel into the ridge.

In a chamber or passage, choose Details > Rock mode.

- Buried is the default and retains the terrain cover from World Settings.
- Exposed adds a finite rock shell with wall, ceiling and floor thickness,
  variation and blend in metres. Wall thickness follows the footprint.
  Ceiling thickness is measured from the highest roof, so the rock above
  a sloping dome can be thicker. Adjacent shells merge with each other and
  with terrain from buried elements. An exposed shell alone can float.

Rock set breaks the walls of land, a chamber or a passage into blocks, ledges, columns
or boulders, and Edges rounds them. See [Rock](docs/guide/rock.md).

Use the rock shapes in Place > Block to carve or fill rock: Rock box, Rock sphere,
Rock cylinder, Capsule, Cone, Ellipsoid, Torus and the original presets. Path stands
under Tunnel. Box, Sphere, Cylinder and Plane create separate Manifold objects.

On an exposed wall, Cylinder and Path sample along the surface normal for
up to 40 m of cover when placed. They start inside and extend through the
first exterior surface they find. Later edits keep the authored length.
If the Result section shows no opening, lengthen the cut or check for
overlapping terrain. For a horizontal exit, place it at walking height.
Use a radius large enough for the capsule and provide ground outside.

A Path sweeps a circular section along a spline. Select a point in the
viewport or Details and press W to move it. Adjust radius, extend the path,
remove points or close the loop in Details. Whole path returns to editing
the parent frame. Through-cuts in hybrid layouts also carve earlier fills.
The exterior mesh covers local build regions, not a continuous open world.
Checks measure air connectivity. Test player clearance and drops in Play.

## Cave foundations

A small engine for one game: a first-person horror game in a cave system.
Carver, the cave editor, and a light live editor run as a debug mode inside
the engine (F1). Shipping builds compile them out (`-DCAVE_TOOLS=OFF`).

Stack: SDL3 + SDL3 GPU or Carver's own Vulkan 1.3 backend (HLSL compiled with the Vulkan SDK's dxc),
volk, Vulkan Memory Allocator,
Jolt, Dear ImGui (docking), im3d, Boost.Describe, nlohmann/json, meshoptimizer,
par_shapes, enkiTS, FastNoiseLite, doctest. All are fetched by CMake at pinned versions.

## Build and run

Needs Visual Studio 2022 (C++ workload) and the Vulkan SDK (for `dxc` and the Vulkan headers).

Easiest: double-click `build.bat`. It builds Release, runs the unit tests and offers to start Cave.
From a terminal: `build.bat [debug|release] [notest] [nopause] [target]`. Or by hand:

```
scripts\build.cmd Debug            # or Release
build\Debug\bin\CarverEngine.exe           # any current directory: levels\ is found from the exe
build\Debug\bin\CarverEngineTests.exe      # unit tests
```

Options: `CarverEngine.exe [scene.json] [--play] [--gpu-debug] [--frames N [--screenshot out.bmp]] [--select <name>] [--play-keys "W,Left Shift"] [--renderer sdl|vulkan] [--gpu-info]`.
`--play-keys` holds those keys (SDL key names) for the whole run, for offscreen Play tests; Play then logs the
player state every 30 frames.
Carver draws with its own Vulkan backend (`src/engine/gpu/vk`). `--renderer sdl` runs the same passes and shaders
on SDL's renderer instead. When no renderer is named and Vulkan cannot start on a computer, SDL's renderer takes
over and the status bar says why. A renderer named with `--renderer` draws or the start fails with the reason, so
that a run measures what it asked for. `--carver-debug novulkan` acts as a computer without a usable GPU, to try
that. With `--gpu-debug` Vulkan also reports missing barriers. `--gpu-info` lists each GPU and the optional features
it has. `scripts\laptop-check.cmd` measures both renderers at 1920x1080 against the 30 FPS floor.
The scene defaults to `levels/main.scene.json`; a built-in test scene is used if the file doesn't exist.

## Editor layout

Unreal-style and docked by default: **Place** on the left, the 3D viewport in the middle, **Outliner** and
**Details** / **World Settings** on the right, **Output Log** and **Cave Stats** below the viewport, a toolbar
(Save, Undo, Redo, Play) under the menus and a status bar at the bottom. Drag tabs to rearrange; imgui.ini (in
the project root) remembers it. **View > Reset layout** puts the default back. The theme, property rows and icon
buttons live in `src/live/EditorUi.*`; icons are the [Lucide](https://lucide.dev) font (lucide-static 1.92.0,
downloaded to `bin/fonts` at configure) with IconFontCppHeaders' `IconsLucide.h` (`src/live/Icons.h`).

**Viewport toolbar** (on the 3D view, like Unreal's):
- ☰ camera field of view, fly speed, handle size, gizmo axes.
- **View mode**: Lit, Unlit, Wireframe, Lit Wireframe, Chunk Colors (each cave mesh chunk tinted), Sun
  Visibility (where the sun reaches: shadow map debug), Sky Visibility (how much sky each spot sees: the sky light
  volume, see Lighting).
- **Show**: grid, stats, light icons / names / ranges, player start, collision (what the player collides with, as
  lines); the cave layout per kind (chambers, passages, wall paths, passage wall paths, shapes, check markers; the
  selected element is always drawn, and hidden kinds can't be clicked); cave debug (chunk bounds, raw mesh before
  simplify, locked border vertices, bricks of the chunk selected in Cave Stats).
- Right side: select / move / rotate / scale (Q/W/E/R), world / local axes (L), snap on/off and its steps (Ctrl inverts
  snapping while held), camera speed.
- All of it is editor state, kept in imgui.ini, never in a level.

**Measuring the renderer**

Press **F4** in Edit or Play to see CPU and GPU times. **Shift+F4** clears both histories.
The GPU panel sorts passes by average milliseconds per frame and also shows peaks.
Skipped passes contribute zero on those frames. The times measure intervals on the GPU
queue, so overlapping work can affect the split. **Opaque** and **Glass** include work
inside the material shader, including specular filtering and height-field shadows.
**SSR history** measures the copy. The reflection lookup runs during shading.

With the SDL renderer, use the SDL3 library built with this project for Vulkan timestamps. The overlay reports
when the driver or library lacks support. Timing queries stop when the overlay is off.

**Checking surface detail**

- **World Settings → Exposure & Camera** contains bloom and specular antialiasing.
- **Lit → Local Lights → Height-field Shadows** shows the strongest shadow from surface
  relief among enabled local lights at each pixel. Test with a light shining along a
  wall and the camera within 4 m. Orange marks blocked light, teal marks a clear path,
  blue means no eligible light, yellow means the height map is missing, and gray means
  relief is inactive.

**Adding things** (one list, three ways in; each tool layer contributes its items):
- **Place** panel (left): one group for each tool that places something, as tiles with drawn icons. Click a tile, then
  click in the view; or drag a tile into the view.
- **Shift+A** in the view (Blender): the same list as a menu at the cursor; what you pick goes where you pressed it.
- **Tool card** on the view's left edge: the tools with their keys 1 to 0. The bar above the view shows what the tool can place.
- While placing, a yellow ghost follows the surface under the cursor (a red dot: nothing it can go on there).
  Click places and selects it; **Shift+click** keeps placing; **Esc** stops. Cave items: *Chamber* (on the floor
  you click), *Passage* (click a chamber, then another chamber or a passage to branch off it), *Wall Path* (a
  chamber's wall), *Passage Wall* (a passage's wall or ceiling), and the shape presets.

## Controls

| Mode | Input | Action |
|---|---|---|
| any | F1 | Edit ⇄ Play. Play resumes where you were, or starts from the editor camera if you moved it |
| Play | WASD, mouse, Space | walk, look, jump (player capsule from World Settings) |
| Play | Esc | back to Edit |
| Edit | hold RMB + WASD / Q E, Shift, wheel | fly, down/up, faster, change speed |
| Edit | LMB, Shift-click, Ctrl-click | Select a surface, add, toggle |
| Edit | Drag from empty space, Tab, F | Box select fully enclosed bounds, cycle candidates, frame selection |
| Edit | Ctrl+G, Ctrl+Shift+G | Group, ungroup |
| Edit | Alt + transform gizmo drag, Ctrl+D | Duplicate while transforming, duplicate with offset |
| Edit | Delete or Backspace | Delete the selection or the active sub-element in Edit points |
| Edit | Shift+A, Esc | add menu at the cursor, stop placing |
| Edit | W / E / R, L, hold Ctrl | gizmo move / rotate / scale, local/world, snap |
| Edit | Ctrl+Z / Ctrl+Y, Ctrl+S, Ctrl+D, Del, F | undo / redo, save all, duplicate, delete, focus |

## Level editing

Drag a row onto another object to parent it. Drop on **World root** to detach. The attachment keeps the current world pose. Movable children follow the parent in Edit and Play. **Fixed in Play** flags a child that cannot move. Select it and choose **Make child movable** in Details where supported. Folders and groups remain editor-only. Use the row context menu for CSG order changes. **Folder** organizes selected rows. **Group** lets you select items together. Right-click a member to select it alone.

Choose the pivot in the Outliner. The default is selection center. The last selected item drives Details. Q keeps face handles available and Alt on a face handle resizes symmetrically. Use W, E or R for duplicate drags. Cyan marks the hover candidate, orange marks selection. Imported meshes and actors use bounds for feedback. In diagnostic views hold Alt to include helper icons and wires.

The editor resolves player, placed actor and preview mesh dependencies through the project catalog. A failed resolution appears at the top of the Outliner with a retry button. Existing levels keep their material overrides and mesh revisions.

See [Carver terrain](TERRAIN.md) for world background modes and point editing.

### Test parenting in Play

Run **SmokeTest.cmd** from the project root to build and run the CPU smoke tests. This path never creates a window or a graphics device. It covers loading, player movement on a platform, parent transforms, actor logic, collision, a standalone light, fog and return to Edit. For a built test binary run **ctest --test-dir build/Release -R PlaySmoke --output-on-failure**.

Open **PlatformSmoke** from the Content Browser or run **OpenPlatformSmoke.cmd** for a visual check. Select **Shuttle platform** and expand it in the Outliner. **Traveling spot** is a separate level light. Press F1 to enter Play. The deck travels and rotates, with its lamp housing, spotlight and mist attached. The blue fill stays in the room. Stop and the authored poses return. Try detaching the spotlight by dropping its row on **World root**, then enter Play again.

See [Runtime parenting](RUNTIME_PARENTING.md) for attachment rules, limitations and Logic Board nodes.

### Try a mixed edit on the battlefield

1. Run `OpenBobOmbBattlefield.cmd`. In the Outliner, drag **01 / Wooden bridge | deck** onto **01 / Basin | central dirt hollow**. The deck should keep its world position.
2. Select the basin. Press **W** and drag an axis. The deck should follow once. Undo with **Ctrl+Z**.
3. Expand the basin row. Select the basin and Shift-click the deck, then press **Ctrl+G**. Click either member. Both should highlight.
4. Hold **Alt** while dragging a move axis. Both copies should move together. Undo once to remove the pair.
5. Use **Ctrl+Shift+G** to ungroup both selected members. Drag the deck to **World root** to detach it. Close without saving to leave the level unchanged.

## Carver (spike)

`build\Release\bin\CarverEngine.exe levels\spike.scene.json` opens the spike: two chambers and a passage.
The cave layout lives next to the scene, in `levels\spike.carver.json` (saved together with the scene; File menu:
reload or reset just the cave).
Use the Release build for Carver: Debug is about 10x slower at regenerating.

- **Outliner** lists chambers, passages and shapes alongside scene objects. Click one to select it and press F to frame it.
  **Details** edits the selection: numbers, footprint, wall paths, **Connect** (a chamber to another chamber or
  a passage), passage points and ends, shape primitives. Add chambers, passages, wall paths and shapes from
  **Place**, **Shift+A** or the tool palette (see Editor layout).
  **World Settings > Cave Generation** holds voxel size, blend, floor fillet, noise, mesher (Surface Nets / Dual
  Contouring) and simplification; **Cave Exterior** the ground over the cave.
- **In the view**, double-click a Carver surface or enable **Edit points** in the Outliner before manipulating individual points. Escape returns to object selection.
  - Chamber: **W** move, **E** rotate (yaw and tilt); **PageUp/PageDown** raise/lower 0.5 m (Shift: 0.1 m).
    Passage ends attached to the chamber follow it.
  - Footprint: select a chamber and its outline shows white points; drag one to reshape (a circle becomes
    12 points on its first edit). **Shift+click** on the outline adds a point there; **Del** removes one.
  - Wall paths: **Alt+click** on the outline adds one (a copy of the wall there). Click its base to slide it
    along the outline, or its points to move them in the wall's plane; or edit the profile in the panel's
    canvas (drag, double-click adds, right-click removes). One wall path is the profile of the whole
    chamber; with several, each owns the wall around it and neighbours blend where they meet (`blend` m).
  - Passages: in a chamber's section, **Connect** to another chamber or to a passage (a branch). The new
    passage is routed around chambers and passages in the way (A* + simplification; the panel reports the
    route and warns if it's steeper than the player can walk). **Re-route** reruns it. Each end is attached
    to a wall: drag the cyan point to slide it along the wall and up it (raising it makes a ledge), or set
    position/height in the panel. Ends follow their chamber when it moves. **Shift+click** the selected
    passage's path adds a control point; the red/blue dots on a selected point set its width/height.
  - Passage wall paths: with a passage selected, **Alt+click** near a wall or the ceiling adds one there
    (flat until edited). Drag its points in the cross-section, or edit the profile in the panel canvas
    (push in / carve out across that side); its base slides it along the passage. It fades back to the
    normal cross-section over `falloff`; nearby wall paths blend into each other.
  - Dome start is automatic: walls stay vertical until just above the highest passage opening into the
    chamber (`domeClearance`). Untick *auto dome start* to set it by hand.
  - Free shapes (Place > Block, Details): carve open space or fill rock anywhere, built from primitives (sphere, box,
    capsule, cylinder, cone, ellipsoid, torus) combined top to bottom: union, subtract or intersect, each sharp
    or smooth. Pick a preset (*Skylight*, *Alcove*, *Lobed room*, *Shaft*, *Pillar*, *Boulder*, *Arch*, *Empty*)
    and click the cave to place it (**Esc** cancels): skylights and alcoves stay on the chamber or passage
    surface you click (and follow it); the rest stand on the floor below the click. A carve shape with
    *floor at its y = 0* is cut there like chambers and passages (a sphere is a dome) and its floor joins
    theirs; without it, it cuts through floors too. A carve shape that reaches above the ground opens to the
    outside: there is no separate hole tool. Click a shape's centre point (or the surface it carved) to select
    it: **W** moves it (an attached one slides over its surface), **E** turns it. Click a primitive's centre to
    edit that one: **W/E/R** move, turn and resize it, **Ctrl+D** duplicates it, **Del** removes it.
    Layouts with old holes load them as skylight-like shapes (a chain of capsules).
  - Exterior (World Settings): the ground over the cave, `rockThickness` above its chambers and passages (free shapes
    don't raise it), falling away at `slopeDeg`. Its surface is only generated within `meshRadius` of each
    opening (an open-edged patch).
  - **Ctrl+Z / Ctrl+Y** (or Ctrl+Shift+Z) undo/redo the most recent edit, wherever it was made (cave, scene
    or World Settings): one undo order across tools, named in the Edit menu.
  - Level paths on the command line are relative to the project root (the folder with `CMakeLists.txt` and
    `levels/`), not the current directory, so CarverEngine.exe started from `build\<cfg>\bin` still opens and saves
    the real `levels\`. A stray `levels\` folder next to the exe (from older builds) is reported in the status
    bar and the Output Log; it is never loaded.
- The cave regenerates in the background while you edit (the editor never waits for it); **Cave Stats** shows the
  last build's timings and a per-chunk table (hover a row to find the chunk in the view, click to select it).
- **Checks** (tab next to the Output Log) run in the background after each build settles (never while you drag) and list issues,
  errors first; **Go to** puts the camera on one and selects the element. They find: elements the player can't
  reach from the player start (outlined red in the view), passages blocked or split by rock, passage ends sealed
  from their chamber, elements that run into others they aren't attached to, openings to the outside that aren't
  made by a shape, rock thinner than `thinRock` between separate spaces or the outside, passages too narrow, too
  low or too steep for the player capsule (the Player window), and small enclosed pockets. A passage lower than
  standing but high enough crouching is a warning, "can only be passed crouching" (amber in *Passages*). *Passages* lists
  length, walk time, narrowest/lowest point, steepest metre and the shortest view before a bend (drawn for the
  selected passage); *Chambers* lists floor area and whether each is reachable. Open space is sampled on a
  0.5 m grid (*Check settings*); about 20-50 ms on a three-chamber layout.
- Cave debug views are in the viewport's **Show** menu and **View mode** (chunk bounds: orange = just rebuilt).
- **F1** walks the cave with your capsule (collision is the generated mesh). The Play overlay shows ms and fps.
- The renderer skips anything outside the view (frustum culling); the Stats panel shows the culled count.
- Lighting: see Lighting below.

## The player (Player window)

The player is an **actor asset**, `assets/player.actor.json`, shared by every level (a level keeps its player
start, and may name another player, see [People](docs/guide/characters.md)). New levels begin with
[Carver](docs/guide/characters.md#carver-the-template-character), who also plays where that file is missing. Open the player from **Window > Player**, the **Game > Player** row in the Outliner, *Edit the player...* in World
Settings > Player Start, or by double-clicking the player-start capsule in the view. Like a Blueprint editor:

- **Components** (left): the player's parts. **+ Add Component**; right-click a row (or Del, Ctrl+D, F2) to remove,
  duplicate or rename; drag rows to reorder. Required parts (Character Movement, Player Camera) can't be removed.
  The selected component's settings are on the right, with reset arrows.
- A component is a *part* (camera, light, later meshes and sounds). Abilities that share one state are *sections
  of one part*: walk, jump, sprint, crouch and stamina are sections of **Character Movement**, each with its
  own on/off, as in Unreal's CharacterMovementComponent.
  - **Sprint** (Left Shift): faster, widens the view by *FOV kick*; not while crouched or out of stamina.
  - **Crouch** (Left Ctrl, hold, or *toggle*): swaps the capsule to the crouch height (Jolt `SetShape`); you only
    stand up again where there is room. Eye height eases to the crouched one over *blend seconds*.
  - **Stamina**: drains while sprinting, refills after *regen delay*. Run it empty and you can't sprint until it is
    back to *min to sprint*. A bar at the bottom of the view shows it while not full (*show bar*).
- **Input**: actions and their keys. Click a key and press the new one (a mouse button works on the button; Esc
  cancels); + adds another key, x removes one; *Add action* makes a new one. Components pick actions by name.
  Keys bound to two actions are red; an action a component uses with no key is orange.
- Edits are undoable (Ctrl+Z, "Player edit") and apply at once, also to the next Play. **Save** in this window
  writes the changed actors, Ctrl+S everything (the tab shows `*` while unsaved).
- Levels saved before this kept the player in the level's `"player"` block: when `assets/player.actor.json` does not
  exist yet, the player is made from that block and written on the next save.
- Code: `src/game/ActorAsset.*` (components, JSON, input map), `src/game/Player.*` (Play),
  `src/live/PlayerEditor.*` (the window). A new component type is a described struct added to `Component`.

## Lighting

**World Settings** is in categories: *Sun & Sky* (azimuth/elevation, colours; *Sun arrow in the view* shows the
sun direction as an arrow you can turn with a rotate gizmo), *Ambient & Sky Light*, *Fog*, *Exposure & Camera*,
*Shadows* (bias and push under *Advanced*), *Player Start*, then the cave's *Cave Generation* and *Cave Exterior*. Every
change is one undo step and is saved with the scene.

**Reset to default:** in Details, World Settings and Check settings, a row whose value differs from its default
shows a yellow arrow at its right end (Unreal's); its tooltip names the default, a click restores it (undoable).
Defaults are the values in the struct declarations (`Scene.h`, `carver/Layout.h`). Names, ids, positions and
lists have no arrow. In code: `inspect::Inspect(label, v, def)` / `inspect::Members(v)` add it, and
`inspect::Reset(v, def)` after any hand-made widget (`live/Inspector.h`).

- **Sun:** one shadow map fitted to everything drawn, so sunlight enters the cave only through openings (View
  mode > Sun Visibility shows where it reaches).
- **World lighting** gathers final Carver chunks, Manifold surfaces and transformed standalone primitives.
  A background worker builds a triangle BVH and traces 32 sky directions plus the sun at each active probe.
  The Cave Stats panel reports triangle count, traced and reused cells, or a disk cache hit.
- How the renderer uses it (`shaders/mesh.hlsl`, `SkyLight`):
  - the hemisphere `ambient` is multiplied by *sky seen* (*Sky occlusion*), so it lights the floor under a
    skylight and fades around corners, while dead ends stay dark. *Sky light floor* is the least it lets
    through (0 = pitch dark where no sky is seen);
  - the sun is multiplied by the sun guard, so rock can't leak sunlight into a sealed space whatever the shadow
    map's precision;
  - *Bounce* adds sun-coloured light around sunlit patches (sunlight reflected off the floor under an opening).
- View mode > Sky Visibility shows *sky seen* (square root, so a few percent still shows).
- The old *Preview light down each opening* spot lights are gone: the volume replaces them. Exporting the volume
  for the game comes with M7.

## Render settings on this device

Open **Window → Render Settings** in Edit. The editor saves these preferences locally.
On Windows the file is `%LOCALAPPDATA%\CarverEngine\render-settings.json`. The first launch
can read the older quality settings. A level save never carries your device profile to another machine.
The `--no-vsync` override lasts for one run. The FPS limit is independent of VSync.

- **Scene resolution** starts at Native. Choose an [AMD FSR 1](https://gpuopen.com/fidelityfx-superresolution/)
  preset or a fixed 50–99% custom scale. At 1920 × 1080, Quality renders 1280 × 720.
  Upscaling and optional sharpening follow tone mapping. HUD, tools and picking stay at display
  resolution. Set sharpness to zero to skip sharpening. FSR 1 can soften fine textures or accentuate
  jagged edges. Changing the quality preset leaves your resolution choice alone.
- **High fog scale** sets the ray spacing relative to the scene. Half uses 960 × 540 rays at native
  1080p and 1720 × 720 at native 3440 × 1440 in both Edit and Play. There is no automatic rescaling.
  The three screen textures and the translucent fog grid together take up to about 36 MiB and
  69 MiB respectively. The larger allocation requires GPU budget telemetry and available headroom.
  If it cannot fit, the overlay reports the grid fallback or basic haze. For a visible shaft, enable
  volumetric fog, screen-space scattering, and **Lights Fog** on the light, and supply haze or a volume.
- **Light cutoff** and **Shadow cutoff** set separate end distances in metres from camera to light
  origin. Zero means unlimited. Both fade over the final **Fade length** metres. Turning shadows off
  sooner can expose light through walls. The distances affect live local illumination and fog.
  Baked light and saved reflection captures keep their original contributions.
- **Terrain and textures** controls displacement and adaptive tessellation separately.
  See [material editing](MATERIALS.md) for per-surface controls.

In **Lit → Local Lights → Cluster Candidates**, red means eight or more possible lights.
Use **Direct Contributors** to check actual surface coverage before shadows. Beyond the two
camera grids, the renderer intersects three sets of candidate lights along the world axes.
The additional masks cost 6 KiB per grid for all 256 lights. Range, cone and shadow tests still apply.

## Measuring

Press **F4** in Edit or Play to see scene and output sizes, active fog path, light counts and GPU
pass times where supported. **Shift+F4** clears the sample history. The overlay resets when the
render settings change. Compare the same camera and let textures and terrain settle first.

For a finite, supervised GPU comparison, run
`CarverEngine.exe levels\DavyJonesLocker.scene.json --offscreen --offscreen-size 1920x1080 --play --hide-ui --no-vsync --frames 60 --screenshot locker.bmp`.
The size option accepts 320 × 180 through 3840 × 2160, waits for terrain, and uses the live GPU
path and local resolution settings. It is separate from fixed-size tile checks. The companion
`locker.bmp.render.txt` includes the actual render sizes and pass costs. The median excludes the
first eight completed GPU samples. The automation frame cap still applies to wall time.
For an Edit capture, remove `--play --hide-ui` and add `--carver-debug rendersettings`
or `--carver-debug levelmaterials`. To compare light coverage, use `--carver-debug view:candidates`
and `--carver-debug view:contributors` from the same camera.

**Probe Lit** in F4 means at least one opaque batch used the static probe variant of
`mesh.hlsl`. It keeps the material, PCSS filter, receiver correction, and probe interpolation
settings. Inspection views use the general shader. Both normal and GPU-driven draws fall back
independently if their specialized pipeline is unavailable.

To compare the two opaque shaders, save the level with a current static probe bake first.
Use a Release build. This example runs from the project root and targets the torch in Node 3.

```powershell
.\build\Release\bin\CarverEngine.exe levels\DavyJonesLocker.scene.json --offscreen --offscreen-size 2542x1372 --play --hide-ui --no-vsync --frames 60 --camera "-73.797,4.673,-54.642,96.944,5.005" --static-probe-gi --probe-cache --compare-cost probe-shader --screenshot torch.bmp
```

With `--offscreen-size`, `--probe-cache` reads the level's existing lighting without baking
or writing caches. Missing or stale required data fails the check. `--compare-cost probe-shader`
alternates optimized and general shading in an A/B/B/A pattern. Both render the same GI and
shadows. The final screenshot uses the optimized path. In `torch.bmp.render.txt`, compare
the “with” and “without” GPU samples from the same run. Timings follow the submitted frame
through the GPU fence and exclude the first eight completed samples after lighting is ready.
The frame cap and watchdog still apply. Compare GPU timestamps because the automated
run limits wall-clock FPS. For a full-size viewport, keep both `--play` and `--hide-ui`.

Add `--bench` for numbers you intend to act on. Without it, automated runs are capped at 30 FPS and
the GPU can drop to a third of its clock speed, which inflates every pass time. `--bench` removes the cap,
allows up to 3000 frames, and also logs CPU stage times and slow frames. It still stops after 15 seconds.
The first run after a shader change compiles pipelines, so discard it.

Other `--compare-cost` options measure the effect of temporarily omitting work. Choose one of
`gather`, `local`, `surface-lights`, `fog-lights`, `shadow-filter`, `height-shadows`, `fog`, `ssr`,
`hiz`, `lod`, `multidraw` or `lit-shader`. `multidraw` returns depth and shadow passes to one call
per draw, which mainly costs CPU time. `lit-shader` uses the general shader with its inspection views
instead of the lit-only one. `shadow-filter` bypasses local shadow tests on surfaces, including height-field
shadows. Map generation is timed separately. These costs interact, so avoid adding them together.

To prove that occlusion culling leaves out only what nobody can see, add `--check-culling`:
`CarverEngine.exe levels\BobOmbBattlefield.scene.json --offscreen --offscreen-size 1280x720 --play --hide-ui --no-vsync --frames 60 --camera 26.3,8.5,33.8,12.5,-20.5 --check-culling --screenshot culling.bmp`.
It draws the last frame without the depth test, with it, and with two-phase depth, and ends with exit code 5
unless all pictures are equal, hidden objects were left out, and a frozen view keeps what its camera saw when
seen from another place.
`culling.bmp.render.txt` lists the counts and `culling.bmp.frozen.bmp` shows that other place. Use a view with
something behind a wall. Without `--play --hide-ui` it checks the editor's view between its panels. Fog,
reflections, auto exposure and SMAA reuse earlier frames, so the check leaves them off.

Benchmarks: `build\Release\bin\CarverEngineTests.exe -tc="bench*" --no-skip` (mesher), and
`CarverEngine.exe levels\spike.scene.json --no-vsync --carver-drag-bench 300` (editor frame time while dragging).
Extra options for measuring: `--offscreen` (hidden window, no input: for automated runs), `--no-vsync`, `--hide-ui`, `--camera x,y,z,yaw,pitch`,
`--carver-debug bounds,tint,wire,raw,locked,bricks,collision,lightranges,view:unlit,view:wireonly,view:sun,view:sky,selwall,selshape,selprim,nooverlay,goissue,menu:show|viewmode|options|snap,addmenu,placing:<id>,placenow,sungizmo`
(view mode and Show flags for the run; sungizmo: show the sun arrow; goissue: look at the first issue; menu: open a toolbar menu for a capture;
addmenu: open Shift+A; placing: arm a Place item such as `cave.shape.room` or `scene.light.spot`, aimed at the
view's centre; placenow: place it there once the cave is built; player: open the Player window,
playercomp:<name> select a component in it, playerinput show its Input tab).
`--script "12 key Ctrl+D; 20 click 25,41; 25 close"` sends keys, text and clicks at those frames, so an automated run
can use the editor: `key`, `text <words>`, `move`, `down`, `up` and `click` at x,y in pixels, and `close` for the
window's close button. Its questions then wait for an answer. `--recovery-dir <folder>` lets such a run write and
offer recovery copies there. Both need `--frames`.

## Layout

```
src/engine/    window, GPU, renderer, physics, scene data, reflection/JSON
src/game/      game code (player actor asset and its runtime)
src/live/      live editor (tools only)
src/carver/    Carver core: layout, SDF, meshing, checks, export (no GPU code)
src/carver_ui/ Carver editor UI (tools only)
shaders/       HLSL
tests/         doctest
levels/        scenes and cave layouts
assets/        actor assets (player.actor.json), shared by all levels
```

## Notes

- `PlayerDims::stepHeight` (Character Movement > Capsule > Step Height) is the height the character really climbs. Jolt's capsule
  climbs about one radius more than its step-up setting, so the engine compensates
  (`StairStepUp` in `src/engine/physics/Physics.cpp`; guarded by a test). As a result
  `stepHeight` can't be lower than about the capsule radius.
- The player runs on a fixed 60 Hz step, so movement doesn't depend on the display rate.


### Automated rendering safety

Drag benchmarks are disabled. Offscreen mode requires --frames. Finite runs
accept 1-60 frames at up to 30 FPS. On Windows a supervisor puts the suspended
child in a job with a 1 GiB process commit limit and a 15 second deadline.
The child stops at 768 MiB private commit and watches available RAM and commit. Exit codes include 1 for init
failure, 2 for invalid arguments, 3 for watchdog startup failure, 4 for a GPU
failure, 5 for a failed check, 21-23 for memory checks, 24 for timeout and 25 for supervision failure.
A driver or OS hang can still prevent recovery.

Window > Performance shows engine buffer counts and process memory from DXGI.
Local usually means dedicated VRAM on a discrete GPU. Shared means non-local
memory. Integrated GPUs can use system RAM for the local segment. Buffer counts
exclude driver internals and SDL's backing copies. Automated runs require
a unique DXGI name match and valid budget telemetry. Interactive runs without
a match display unavailable statistics. Losing previously valid telemetry
or reaching 90% of a reported budget stops rendering. Individual engine
allocation requests are limited to 256 MiB. Automation also stops after
384 MiB of sampled growth. These are conservative estimates, not VRAM quotas.

On a detected interactive rendering failure the editor copies unsaved work
before it ends and offers it at the next start (see Saving and recovery). No
original asset is overwritten. This is best effort and cannot run during a hard lock.
Keep the offscreen SDL fence wait even if the fence has already signaled.
With SDL 3.4.16 a claimed hidden window without swapchain acquisition skips
submission cleanup. Waiting retires completed commands and their resources.

### World lighting coverage

The editor snapshots all static surfaces after edits settle, including exterior chunks and objects
with collision disabled. A subtractive CSG brush contributes the actual wall left by the cut.
Standalone geometry casts from both sides. Dynamic objects and editor overlays stay out of the bake.

The world grid starts at 0.5 m spacing. It grows in 25 percent steps to keep the volume at
or below 500,000 cells and 1,024 cells per axis. Three cells of padding protect the outer
surfaces. The worker skips empty 4 by 4 by 4 tiles and uses a triangle hierarchy for ray tests.
Moving objects far apart reduces resolution across the whole grid. Thin walls can still leak
through filtered samples. The shader offsets its lookup along the normal by up to 0.5 m.

The world bake packs four RGBA8 layers along Z in one 3D texture (16 bytes per
probe, up to 500,000 editor probes). They hold visibility and validity, reflected
sun RGB and plane distance, local albedo and weight, and a weighted normal.
Six connected neighbours smooth sky and sun bounce before trilinear sampling.
A segment test rejects neighbours behind walls. The direct sun mask stays separate.
Sixteen spherical rays per nearby air probe gather AO and first hits within three
cells. Sunlit hits reflect the surface albedo. Sky Bounce controls this contribution.
Local lights, including the player flashlight, relight one approximate surface per
probe using current attenuation, cone and available shadow depth. Opposing faces
can cancel. Thin walls and small details remain limited by probe spacing.
Repainting an object invalidates affected probes. Old disk caches rebuild.
The editor targets 0.5 m cells and reports the actual spacing after budget limits.
Untraced cells have zero interpolation weight. Rock and closed solids block rays
on both sides and reflect only toward air. Standalone planes reflect on both sides.
Point and spot lights stay dynamic. View mode > Sky Visibility shows the square root of sky
exposure after the ambient floor. White can also indicate disabled occlusion or a missing volume.

A scene named room.scene.json gets a regenerable room.scene.json.lighting cache once the
background bake completes. A versioned geometry, grid and sun signature plus a payload checksum
protect against stale or incomplete data. Automatic runs skip disk caching. Only packed lighting
is stored on disk. After a disk hit the first geometry change rebuilds ray dependencies.
Subsequent edits can reuse samples whose ray bounds miss both the old and new geometry.
Changing the grid or sun invalidates the sample cache. The original SDF-only sampler remains
available to CPU reference tests.
### Local light shadows

Scene point lights, spotlights and player Light components default to Cast Shadows.
Switch it off per light in Details or Window > Player. No lighting rebake is needed.
All opaque lit geometry casts on both sides. The flashlight follows the camera during Play.

A shared 2048-square depth atlas uses up to 16 MiB per backing texture with D32.
SDL may cycle additional backing textures for frames in flight. The first four spotlights
use 512-square maps. Another 48 tiles at 256 square each hold six views per point light
or one per additional spotlight. Player lights take priority, then scene lights in order.
A light that cannot fit still illuminates without shadows. Window > Performance shows
the view count and the number of lights that did not fit. The existing 256-light limit applies.

### Local shadow softness

Point lights, spots and the player flashlight use percentage-closer soft shadows (PCSS).
Emitter Radius is the physical source radius in metres, clamped to 0–0.5 m at render time.
Existing lights default to 0.05 m. Range still controls falloff. Spot Softness still controls
the cone edge. Zero radius skips blocker search and retains a small antialiasing filter.

The GameEngine receiver-plane correction is evaluated at the sampled depth texel.
When the full search and filter disc, including jitter, fits on one point-light cube
face, the shader rotates the receiver plane and sampling axes into that face once.
Near a seam each tap still selects its own face. Spotlights retain their cone projection.
Both paths reconstruct the snapped texel ray and compare raw depth from the same atlas.
A bounded 21-tap search estimates blocker distance. When blockers are found, a
weighted 16- or 32-tap Poisson filter widens with blocker separation. The minimum
radius is 1.5 texels. No extra depth texture or mip chain is allocated. Sun shadows
use the separate orthographic map and share the raw depth sampler.

Sun shadows use the existing orthographic depth map. The blocker search and
filter compare raw texels against the receiver plane. Sun Angular Diameter
defaults to 0.53 degrees. Set it to zero for fixed contact filtering.
The filter radius is limited to 1.5–10 texels per axis before disc expansion.

### Lighting Probes

Choose **View mode > Lighting Probes** in Edit mode. The overlay shows the last
completed bake through walls. Hover a marker for its cell coordinates, world
position and stored linear values. A square is valid even when its lighting is
black. Crosses mark rock (red), closed solids (orange) and untraced cells (purple).
Use an axis slice to separate overlapping markers. Edit Center to freeze the
grid, or enable Follow camera to look five cells ahead. Radius is capped at four.

Yellow lines show the closest reflecting face sampled by the 16 gather rays.
Cyan lines show the weighted normal accepted by the local bounce shader.
Missing lines mean no reflecting hit or no usable plane, respectively.
These values precede interpolation and dynamic lighting. Local tint is the
weighted material response, not a stored flashlight intensity.
### Surface sampling and directional lighting references

Edit mode > View mode > Surfels inspects the CPU solve after the world bake settles.
The overlay shows the closest 1,200 candidates in the selected range through walls.
Hover for owner, albedo, position, area and geometric normal. The 20 cm target
is an area density, not a minimum separation. The 200,000 sample cap includes
both sides of standalone sheets. Unchanged owner batches can be reused while
hybrid lighting or the surfel preview is active. The preview computes static diffuse lighting on the CPU. Choose Direct + sky,
First bounce, Second bounce, Indirect total or Shaded total. Only Shaded total
includes the receiving material. Preview gain affects display only. Hover for
linear values. Ambient accessibility measures nearby geometry over 1.5 metres.

The worker traces sun, sky and up to 256 enabled scene lights. Sixteen
cosine-weighted rays per receiver connect to surface samples on the hit
owner. Two passes exchange light with a donor energy limit and filter nearby
compatible samples. Unmatched hits absorb light. Lighting edits recompute
transport and reuse matching geometry. The solve excludes runtime player
lights. Lit mode adds their approximate bounce dynamically.

WorldLightingTests validates diffuse SH3 (degrees 0 through 2) and a 15-scalar
ZH3 fit against analytic and discrete cosine integrals. The zonal axis uses
linear luminance with world up on cancellation. Opposing and differently
colored sources may lose detail. The unclamped CPU reference excludes albedo/pi.
See Roughton et al., ZH3: Quadratic Zonal Harmonics (2024).

### Continuous indirect lighting views

In Edit mode choose Surfel Lighting or Probe Lighting. Switch between them in
the Indirect Lighting panel. Both use neutral receivers, scene exposure and
shared preview gain. Magenta marks missing samples. Valid zero light is black.
Surfel Lighting shows the first and second bounce together. The CPU preview
splats solved samples into six signed-axis grids in one RGBA8 texture. It
trades spatial resolution for bounded memory on large levels. Nearby surfaces
facing the same direction can blend. Lit mode uses this same reconstruction when hybrid lighting is enabled.
Probe Lighting uses the existing trilinear bake and local bounce. Disable
Include ambient sky to compare reflected light alone. The two solvers differ
in bounce count and treatment of local lights. Neither view affects Play.

### Hybrid lighting

World Settings > Hybrid Lighting defaults on in the editor and editor Play.
Carver surfaces, completed CSG and standalone level meshes use reflected light
from the shared CPU solve. Direct lights and shadows stay live. The player
flashlight keeps its dynamic probe bounce. Placed light bounce and reflected
sunlight fade to the probe approximation where surface coverage is missing.
Disable Hybrid Lighting for the legacy path. Sky Occlusion controls probe
sampling, including the flashlight approximation. Sky Bounce adjusts the
probe sunlight fallback.

Indirect Intensity scales both solved bounces. First Bounce and Second Bounce
adjust the individual layers without a new solve. Surface accessibility limits
ambient sky without darkening direct illumination. The separate RGBA8 surface
texture packs six directions and two layers in at most 160,000 logical cells
(7,680,000 bytes plus temporary staging). The world settings panel shows the
effective spacing. Tools-free builds without a solved volume use fallback lighting.
### Game View and surface storage comparison

In Edit mode press G or use Show > Game View. This temporarily hides scene
overlays and shows the lit world, preserving the stored Show flags, selection
and view mode. Press G again to resume editing. An armed placement is cancelled.

World Settings > Ambient & Sky Light > Hybrid Lighting selects Dense (the
existing default), Sparse bricks or Virtual surface lightmaps. The Surfel
Lighting view also offers these choices. A layout-only change repacks the
current CPU solve when available. Spacing changes trigger a new solve.
The panel reports effective spacing, payload MiB and page count.

Bricks use 4 cubed interior cells with gutters. Virtual maps project into
8 by 8 surface tiles with gutters, dominant face axis, depth band and owner
ID. Carver uses a shared owner across chunk seams. They are resident pages,
without disk streaming, artist UVs or global chart packing. Both reuse
one RGBA8 atlas with a bounded directory and two bounce layers. A miss
uses the existing probe fallback in Lit mode and magenta in Surfel Lighting.
Parallel surfaces in one band and changes of dominant normal can cause seams.
Budget pressure coarsens the field. Changing layout uploads the active atlas.
