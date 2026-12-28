# What Carver still needs for a complete game

24 December 2026. Based on reading code and saved levels (commit 016e408 plus today's uncommitted changes). Nothing was built, run or measured for this page. Sizes: **S** under a day, **M** one to three days, **L** more. They are estimates of machine-assisted work.

## 1. The answer

1. You can make a place, not a game. A board cannot move the player, restart a level or draw text, so there is no losing, winning, menu or credits.
2. There is no sound, no gamepad and no saved progress.
3. There is no packaged build. The program built without the editor refuses 13 of your 21 saved levels, Beacon Crag among them.
4. The laptop has no timing yet, so nobody knows how much room is left for water, plants and shadows.
5. Before any of this: commit your work. The paused game and the older engine's newest code are not in Git (section 6).

## 2. The order of work, title screen to credits

The test game is Beacon Crag, as your list proposes. The level tools stay the main work. I change the order in your list: restart, screens and a folder to give away come before sound and gamepad, and loading a second level comes later, because one level does not need it. A gamepad needs menus to control, and later steps can then be tested in the form that others get.

| | What | Why now | Size | Needs first |
|---|---|---|---|---|
| 0 | Test runs: show the error text (T4), one lock per level (T6), wait for textures (T5), hold keys (T2). Pause and single step | Every later step is tested with these. From reading the code: Save can fail while a test loads a level | M for all | Nothing |
| 1 | Laptop check: `Measure.cmd` from `build/CarverTest.zip`, nothing to build there. Later `scripts\laptop-check.cmd` for your own levels | Sets the budget for water, plants, shadows and resolution | S | You, at the laptop |
| 2 | Move the player, checkpoint, fall limit, Restart level | First loss and first win in one level | S | Nothing |
| 3 | Text, bars, buttons, own font. Title, hint, pause and credits over the paused level | This is title to credits. One level needs no level loading | M | Your choice of UI system, pause from step 0 |
| 4 | A folder to give away: full program, editor locked, one command that copies everything | Somebody else can play it | M | Your word: shipping is paused in `ROADMAP.md` |
| 5 | Sound and music | Gate, drums, wind, lantern have no feedback | M | Sound files with a known licence |
| 6 | Gamepad | Play without a keyboard | M | Step 3 |
| 7 | Saved progress and settings, key rebinding | Close, start again, go on | S | Step 3 |
| 8 | Load another level, own player per level | A second level | M | Step 2 |
| 9 | Automatic resolution | Holds 30 FPS in busy places. Move it up if step 1 shows less than 30 | M | Step 1 |
| 10 | Hits with owner and speed, launch the player | Damage, impact sounds, springs | M | Fixed names for moving boxes (G10) |
| 11 | Program without the editor: fog zones, all kinds of baked light, the tools design's rock and ground covers in its terrain files | Smaller program, quick start. Only needed if step 4 is not enough | L | Step 4 |
| 12 | Enemies: walking for any actor, path finding, behaviour as data | Only when a game needs them | L | Walking for any actor. Today only the player can walk |

Fits in at any time: undo in the fragment, event and animation windows (M), import by command (T1, S), crash reports (S), the board file format page (T7, S). On demand: particles, material values from boards, more than 256 spawns, lists and loops (M each).

Small and worth doing with step 2: keep an early jump press and allow a late one (G9), ground contact and speed for boards (G6), fixed names for moving boxes (G10), clamp, min, max, sine, random (T3). They touch the same files, so one worker should do them in turn.

## 3. Everything open or partly done

59 rows. Several rows name the same job, so they share a line here. "No." is the row in the ElevenSeconds engine notes. A dash means the item is from your list, which has no numbers. "Own check: yes" means the writer of this page read the place in today's code; "no" rests on the earlier gap check. 50 rows are open, 9 partly.

### Game basics

| No. | Missing | State | Size | Own check |
|---|---|---|---|---|
| G1, - | Audio and music, including 3D sound and muffling (3 rows) | open | M | yes, no audio code found |
| G7, - | Gamepad and rebinding menu (3 rows) | open, one row partly | M | yes, no gamepad code found |
| G5, - | Game UI: text, menus, pause, credits. RmlUi is one way (3 rows) | open | M | yes, no board action draws |
| G8, - | Game flow: load, restart, quit (2 rows) | open | M, restart alone S | yes, no such action |
| G2, - | Death and checkpoints: move or launch the player (2 rows) | open | S move, M with launch | yes |
| G3 | Third-person camera with arm and wall check (also in the character design) | open | M | no |
| G4 | Own player per level (all use one file) | open | M | yes |
| G6 | Ground contact and speed for logic boards | open | S | no |
| G9 | Forgiving jumps | open | S | yes |
| G10 | Removing one moving box shifts the others | open | S | no |
| R2 | Change material values during play | open | M | yes, no such action |
| T3, - | Board maths, random, loops, lists; 48 nodes per graph (2 rows) | open | S maths, M loops and lists | partly |
| - | 256 spawned actors per session, not at once | open | M | yes |
| - | Saved progress | open | S | yes, none found |
| - | Shippable build | open | L | partly |
| - | Crash reports and gameplay tags | open | S | yes, no crash handler |
| - | Sweeps (testing a moving shape for hits) and contact events | partly | M | no |
| - | Navigation | open | L | yes, none found |
| - | AI and state trees, a way to write behaviour as states (2 rows) | open | L | no |

### Editor

| No. | Missing | State | Size | Own check |
|---|---|---|---|---|
| - | Undo in fragment, event and animation board windows | open | M | yes |
| - | Copy and paste between levels | open | M | no |
| - | Saved building sets shared across levels: actors work, brushes, rock and groups do not | partly | M | no |
| - | Delete assets | open | M | yes, no such menu item |
| - | Rename actors and levels. Models and materials can be renamed | open | M | yes |
| - | Live values and breakpoints on logic boards | open | M | no |
| - | Pause and single step in Play | open | S | yes, none found |
| - | A material dropped on rock changes the whole level | open | S | no |
| R3 | Model limit of 500,000 placed triangles. The error names no model | open | S for a better message. The tools design notes the limit but plans no more room | yes |

### Characters and animation

The character design covers these except A2 (it plans face bones instead). It is a design, not built.

| No. | Missing | State | Size | Own check |
|---|---|---|---|---|
| A1 | Boards set the time of an animation, backwards too | open | S | no |
| A2 | Morph targets (stored second shapes of a surface). A model that has them is refused at import | open | L | yes |
| A3 | New pose is first skinned on the processor. Over 32 poses or 16 MiB, figures stand in rest pose | open | M | yes |
| A4 | Collision that follows a bone | partly | M | no |
| - | Foot placement, look-at, footsteps | partly | M | no |

### Rendering, textures, water, foliage

| No. | Missing | State | Size | Own check |
|---|---|---|---|---|
| R1 | Water. It runs in a test program, not in the engine | open | M, L with wakes and swimming | no |
| R5 | One size limit for all maps, set by their number | open | S | yes |
| R6 | 512 px copies are stored at import. Larger maps are decoded and compressed again while playing | open | S | yes |
| R7 | Surfaces marked two-sided are drawn one-sided | open | M | yes |
| R8 | Light through thin surfaces (leaves, wave crests) | open | M | no |
| R9 | Texture coordinates too coarse on large models | open | M | yes |
| - | Automatic resolution | open | M | partly |
| - | A moving object redraws whole sun shadow maps, still objects included | partly | M | no |
| - | The processor still rebuilds its list of things to draw every frame | partly | M | no |
| - | Particles | open | M | yes, none found |

### Workflow

| No. | Missing | State | Size | Own check |
|---|---|---|---|---|
| T1 | Import a model from the command line | open | S | yes |
| T2 | Timed input: press, hold, release | partly | S | no |
| T4 | Error text of a failed automated run is lost | partly | S | no |
| T5 | Automated pictures are taken before textures arrive | open | S | no |
| T6 | Two automated runs at once fail. Likely cause: one lock for all levels | open | S | lock yes, failure not reproduced |
| T7 | Board file format is undocumented | open | S | no |

## 4. Done

| Item | Note |
|---|---|
| Dark texture colours (R4) | Fixed after the check, in both renderers. **Not committed.** I did not look at it on screen |
| Save all, question before closing, recovery copies, Ctrl+S, fragment asks before dropping edits | Your list still shows several as missing |
| Sun shadows in their own pass | On by default |
| Sun and lamps share one soft shadow filter; hidden objects are skipped with six depth levels | |
| No limit on the number of behaviors | Other board limits remain: 48 nodes, 32 rules, 8 actions per rule |
| Textures at their own size | Vulkan only, and R5 still applies |
| Scripted input for automated runs | Taps keys, cannot hold them |

Also written since: designs for the level tools and for characters. Foliage has an outline only. Water and grass run in test programs, not in the engine. A mountain design is in progress (not checked).

## 5. Where the code differs from what the lists assume

| Assumption | What the code says |
|---|---|
| The level tools design will bring copy and paste, shared building sets, rename and delete | It does not mention them (text search). The gap check only proposed adding them to its steps 8 and 9 |
| The design's face-by-face material drop solves the rock case | It covers faces of rooms and buildings, and covers dropped on a land. It does not say what a drop on tunnel, road or other rock changes |
| A build without the editor only loses rock | Saved light and reflections are also restored by editor code only. It refuses levels with fog zones or some kinds of baked light (`src/runtime/RegionPlayer.cpp`) |
| Automated pictures can check the shipped light | Automated runs of stored terrain skip saved light (`src/runtime/RegionLighting.cpp`) |
| Carver runs on its Vulkan renderer | Vulkan is the default since 26 December 2026. SDL's renderer draws only with `--renderer sdl` or when Vulkan cannot start. R5 and large own-size textures need Vulkan |
| Boards cannot teleport anything | A Teleport action exists. It is blocked for the player only (`src/game/ActorAsset.cpp`) |
| Riding and launching need no extra logic | With the shipped player (air control 1.0) sideways speed is gone after 1/60 s |
| Raise the model limit, culling handles it | The limit protects collision memory, which culling does not save |
| Any downloaded texture will load | Pictures over 2048 px or 16 MB are refused, not scaled down |
| Limits tell you when they are hit | Rest-pose figures (over 32) and collision boxes over 1,024 during Play give no message |
| Plants can use today's scatter | 8 rules and 1,024 copies per frame, without shadows. Each cut-out surface (leaf, fence) is its own draw call |
| The older engine's systems can be moved over | Its tests cannot run today (a build folder is gone). Its contact events hold no speed. Much of its newest code is marked in its own notes as written but not built |
| The older game's assets are free to use | One level there loops a Metroid Prime 2 track. 145 other sound files have no licence note beside them. Copy no sound until its origin is known |

## 6. Not in Git: you can lose this

**Git holds no copy of the following. Unless you have another backup, a disk fault, a cleanup or a wrong command removes it for good.**

- CarverEngine: the `games` folder (ElevenSeconds, the parked water, the timed input player) has no tracked file: 658 files at the check, 680 now.
- Saved since this evening, on this computer only: the code of the test build (new water, grass, sharp rock edges) is on the local branch `test-build`. It is not on GitHub.
- CarverEngine: 37 changed files are not committed, including the colour fix. Your list, the character design and the Mining Plaza levels are untracked.
- GameEngine: 84 new, 158 changed and 26 deleted files are not committed (counted today: source, scripts, tests and docs only). Its last commit is from 30 October.
- The paused game's notes say 270 MB of downloaded body and animation sources are still in a temporary folder. They are only needed to rebuild from source.

## 7. What was not checked

- Nothing was built, run or measured. No laptop number exists. No test was run.
- Rows with "Own check: no" or "partly" rest on the gap check's reading at commit 016e408.
- The GameEngine and older game statements in section 5 come from the gap check. Only the missing build folder and the Git counts were looked at again.
- "None found" means a text search of the source found nothing.
- "13 of 21 levels refused" comes from applying the game build's start rule to the saved levels with a script, repeated today with the same result. No level was started that way.
- The full program with a locked editor is expected to show all levels. Not tried.
- Sizes are rough. They were not measured against how long earlier work took.

## What you decide

1. **Laptop:** unpack `build/CarverTest.zip` there, plug in the charger, run `Measure.cmd`, send `results.txt`.
2. **Save the work:** commit CarverEngine, including `games`, and GameEngine.
3. **UI:** RmlUi (menus as text files, much like web pages, two added libraries) or a few plain text and button nodes. I recommend RmlUi.
4. **Shipping:** lift the pause, and start with the full program with the editor locked. I recommend yes.
