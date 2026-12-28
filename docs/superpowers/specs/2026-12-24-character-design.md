# Characters and animation: design

2026-12-24. Approved 2026-12-25: "dont wait for my approval, get everything done". Only test scripts exist so far. The two editor pictures are mockups over real engine renders. The people, the moves and the measurements in them are real. The other pictures and the films come from Blender, not from Carver.

**Two things are open.** I judged the walks only in still pictures. Please look at them in motion: [film from the side](character-design/captured_styles_side.mp4), [from an angle](character-design/captured_styles_front.mp4), 8 seconds each. And nothing was measured on your laptop. All times here are from the desktop.

## Goal

You or an AI make a person or a move in minutes, and each of you can continue the other's work.

| | Today | Goal |
|---|---|---|
| Your own person walks in a level | 60 actions or more (estimate) | about 15 actions, 2 to 3 minutes (estimate) |
| Make or change a move | not possible in Carver | drag a hand or change a number |
| Use a move on another body | convert and import it again | the same file |
| Ten people with 40 moves | 400 import dialogs (calculated) | 40 small files |
| An attack ends while walking | a bone jumps 41 to 68 cm in one frame | about 7 cm in a test outside the engine, normal movement is up to 5 cm |
| You and an AI work on one move | there is no shared file | one text file, both parts stay |

## 1. What you see first

![Mockup of the pose tool](character-design/pose_tool.png)

Double-click a person in the level. The level tools on the left become the tools of this person, and Esc goes back. The rest works like the new level tools: one tool at a time, values at the top, what the mouse does at the bottom.

- **Drag a dot** and the body bends. The pale blue arm shows the walk as it was captured.
- **Corrections have names.** *hold the lamp* is yours, *look ahead* is from an AI. Each can be switched off, limited to a part of the move, or deleted. The captured walk below them never changes.
- **The strip** shows the move in pictures, when each foot stands on the ground, and how far it slides. With *Time* you drag a moment earlier or later.
- **The file** on the right is the move. Drag the hand and the blue line changes. Change the line in any editor and the hand moves.
- **Orange** marks a place to look at. Here it is the sharpest jerk of this walk, in the left shin when the right foot lands. Holding the feet causes it (section 5).

![Mockup of body, clothes and rig](character-design/character_sheet.png)

The same place with the tools Body, Clothes and Rig. Drag the dots for height, muscle and weight. Click a picture and she wears it. Space makes her walk. The skeleton is made together with the body, so you never place bones or paint weights.

A change to body or clothes takes 9 to 13 seconds. The old body stays until the new one is ready, and you can go on working.

## 2. From nothing to your own person who walks

| | You, in the editor | An AI, at the command line | The computer |
|---|---|---|---|
| 1 | *New person*, pick one that is close | copies a person file | |
| 2 | drag height and build, click clothes and hair | changes a few lines | 9 to 13 s for each new body |
| 3 | nothing, the state set *walker* is already chosen | the same | 15 s to fit five moves |
| 4 | drop her on the level | `--person` puts her into a test level | 3 to 4 s |
| 5 | Play, hold W | `--film` makes a strip of pictures | about 10 s to the first picture |
| 6 | something looks wrong: stop, drag it, play | adds a correction, makes the strip again | 1 to 2 s, plus the picture |
| | **2 to 3 minutes** (estimate) | **about 1 minute** (estimate) | **about 40 s** (sum of 2 to 5) |

A ready-made person skips step 2. It is converted once instead (about 8 s in a test script), then steps 3 to 5 follow, less than a minute in all (estimate).

The scripts that build a body and fit moves to it exist and were run many times today. The editor side and both commands do not exist yet. With other programs busy, the computer's part took 1.2 minutes instead of 40 seconds.

Once per computer you need Windows, Blender 4.2 or newer, Python, and one setup command: 327 MB of downloads, about a minute. That covers made-to-measure people only. The ready-made people and captured moves are further downloads, and I have not counted their size. Blender works in the background. You never have to open it.

## 3. Bodies, clothes and hair

![People from two sources, as a portrait, from 5 m and from 10 m](character-design/people_compared.png)

| Source | What you get | Weak points | Licence |
|---|---|---|---|
| **Made to measure:** MakeHuman bodies, built by Blender and its add-on MPFB | Any adult body, 12 outfits, 6 pairs of shoes, 2 hats, 10 hair styles, 23 skins | From close up, skin looks waxy and hair like a shell. The face cannot move. About 40,000 triangles | The result is CC0, free for any use. The tools are GPL and stay outside Carver ([MPFB](https://github.com/makehumancommunity/mpfb2)) |
| **Ready-made:** Microsoft Rocketbox | 115 people, 111 of them adults. Better faces, with bones that can move them (step 7). 7,470 to 9,376 triangles in the three I tried | Body and clothes are fixed. The project is closed, so nothing new will come | [MIT](https://github.com/microsoft/Microsoft-Rocketbox), free, but its notice must be shipped with every game |
| **Your own model** with a skeleton | Anything within 256 bones, 4 bones per point and a 24 MB file | You set its bone names and stance once, in *Rig* | Yours |

- **One list of bone names for all,** so every move fits everybody. Ready-made people have 28 more bones for the face.
- **Logos:** four of the 12 outfits show the MakeHuman sign. The free licence does not cover it, so they stay out until the sign is gone. Uniforms of the ready-made people still have to be checked for signs.
- **Visible fault:** jeans and overalls look blotchy in Carver, as in the mockups above, but not in Blender. I have not looked for the cause yet.
- **New work:** other colours for clothes, and tops and trousers that can be mixed. Today an outfit is one piece.

**The tools you sent.** I only read about these. None of them is needed here, but their models can come in as *your own model*.

- [Humanoit](https://github.com/azakhary/humanoit): in its own pictures the people look better than MakeHuman's. The realistic body is under Epic's terms ([its licence list](https://github.com/azakhary/humanoit/blob/main/LICENSES.md)).
- [charbaby](https://github.com/directed-games/charbaby): makes a person from photos. Its authors write that nobody has reviewed the results yet.
- [mesh-2-hair](https://github.com/vibegameengine/mesh-2-hair): turns modelled hair into strands or ribbons. Carver could draw the ribbons.
- [Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-app): puts a skeleton into a model that has none. Its free moves are used in section 5.

## 4. Everything is a small text file

![One captured walk and three styles of it](character-design/captured_styles.png)

These four files really ran. The first names a captured walk, the others store only the difference. `add` puts something on top, `scale` makes the person's own movement larger or smaller, `set` fixes a value. Angles are degrees from a person who stands upright, so they mean the same on every body. `scale` works around the loop's own average. `speed` is metres per second, `seconds` the length of one loop, and `begin` names the foot that lands first. The names *you* and *AI* in the mockup need two more fields in each correction, `by` and `at`. The test files do not have them yet.

| File | What is in it |
|---|---|
| `assets/people/engineer.person.json` | Height, build, skin, hair, clothes, and the states she uses |
| `assets/moves/walk_tired.clip.json` | One move, for everybody |
| `assets/states/walker.states.json` | Which move plays when |

- **Working in turns:** the editor saves when you let go of the mouse and loads again when the file changed outside. A change from outside is one step for Undo. If both changed the same file, Carver asks.
- **Commands** (names are proposals): `--person`, `--check`, `--sheet` for a strip of pictures, `--film` with a short script such as `0 speed=0; 1 speed=1.4; 2 attack`, `--import-clip`. The editor's buttons run the same code.

## 5. Making and correcting moves

There are three ways to start. The controls are the same afterwards.

1. **A captured move with corrections.** The normal way.
2. **A style of another move:** tired, sneaking, marching.
3. **Your own poses,** for short actions such as pressing a button. You set a few poses, Carver fills in the rest and keeps the feet on the ground.

![One file on three people](character-design/one_file_three_people.png)

**Feet.** On a new body, a captured walk slides 28 to 84 mm per step. So Carver finds out when each foot stands and holds it there. That left 1.6 to 5.7 mm on these three people. The price is that the hips sink by up to 1.7 cm for a moment, and the leg moves less smoothly: the sharpest change of a joint's speed rose from 148 to 274 degrees per second on the tall person, and also rose on the other two.

**Hold** keeps a hand or a foot on a point, such as a railing. In a push test the hands stayed within 0.9 cm on the tall body but missed by 10 to 11 cm on the small one, who stood too far away. The game has to bring a person to arm's length first.

**The check** says in words what is wrong: a foot slides, a sole is under the floor, the loop does not close, a joint turns too sharply. It finds real faults. The sneaking walk above has a hard jerk in the left thigh, twice as strong as anything in the plain walk. Our own script makes it, not the capture. The limit at which the check warns is not set yet.

| Free moves | How many | Good for | Clean at once | Licence |
|---|---|---|---|---|
| Rocketbox | 471, captured | walking, running, turning, sitting, talking | 39 of 41 tried | [MIT](https://github.com/microsoft/Microsoft-Rocketbox) |
| Mesh2Motion | 103, made by hand | jumping, pushing, climbing, walking backwards | 75 of 103 | [CC0](https://github.com/Mesh2Motion/mesh2motion-app) |
| Quaternius | 89, made by hand | carrying, farming, swords | 6 of 43 tried | [CC0](https://quaternius.com/packs/universalanimationlibrary2.html) |

*Clean* means that no sole is more than 1.5 cm under the floor after a repaired test converter (step 1 of section 7). Today's converter is worse. None of the three has a sideways walk.

**Still bad:** standing around and talking look stiff when written as poses, and the hands look like claws. Both should come from captures. Turning on the spot slides 17 to 37 cm.

**The Keeper** in ElevenSeconds shows why this belongs in Carver. Its 13 moves come from these three libraries, so free moves can be turned into a set for one body. Those 13 have not run in Carver yet. But the repairs sit in seven scripts with 75 KB of text, and nobody can grab a hand there and move it.

## 6. Using moves in a game

You said that state machines were better in GameEngine. The code agrees, so Carver gets that graph:

| | Carver today | New | Comes from |
|---|---|---|---|
| States | one condition per arrow; the seven states of ElevenSeconds need 47 of 48 possible arrows | several conditions, *any state*, *when finished*; the same seven states need 8 arrows | GameEngine |
| Changing the move | a fade that ignores new orders until it ends (0.3 s in a test) | the new move starts at once and the difference to the old pose dies away | new |
| Walk and run | the speed mixes them, without wiring | stays, but speed and loop are set per state | Carver |
| Layers | one, and it shows only the first second of a move | one for the upper body and one added on top, for carrying, aiming or waving | GameEngine, where only code starts them. Starting them from States is new |
| Events | one marker per board | named marks on the strip such as *hit*; footsteps come from the planted feet (Carver has no sound yet) | GameEngine's rule that none is skipped |
| Feet and eyes | the leg solver misses by 4 to 10 cm | feet on uneven ground, looking at things | GameEngine |
| Movement | the body snaps to the camera, full speed at once | turns to where it walks, speeds up, brakes | new |

- **States** is a tool on the canvas you know from the Logic Boards. Old Anim Boards are converted, so only one system stays.
- **Walking needs no wiring.** The player's movement tells its states the speed and whether it falls, stands or pushes. Other people have no movement today, and this design does not yet say what moves them.
- **It fits.** In a test, 23 of GameEngine's animation files compiled with Carver's settings unchanged, and all 146 animation checks passed. 194 new lines replaced a library that Carver does not have. The graph's own 39 checks passed too, but not with Carver's settings. Its fades, action system and import stay behind.

A states file could look like this:

```json
{ "states": {
    "move":   {"blend": "speed", "clips": ["idle", "walk", "run"]},
    "attack": {"clip": "attack", "once": true} },
  "arrows": [
    {"from": "any",    "to": "attack", "when": "attack pressed"},
    {"from": "attack", "to": "move",   "when": "finished"} ] }
```

## 7. What the engine needs

S is up to 300 lines, M up to 1,500, L more. All sizes are estimates. G3 and similar are rows in the notes of ElevenSeconds.

| Step | Part | Size |
|---|---|---|
| 1 | Repair the converter, the script that moves a free clip onto our skeleton: it loses turns, leaves forward travel in the hips and does not always close the loop | S |
| 1 | One command from a person file to a person in a test level. It also moves the level to the changed model, because today a level keeps the old one | S |
| 2 | The check in words. The strip and the film | M, M |
| 2 | Find out why cloth looks blotchy in Carver, and repair it | open |
| 2 | Automated runs with a fixed time step and timed key presses, so a film can show a walk and then an attack (T2) | S |
| 2 | A player for each level (G4). A preview that draws all triangles, not one in four | S, S |
| 3 | Changing moves without a jump, speed and loop per state | M |
| 3 | The body turns, speeds up and brakes. A camera arm that stays out of walls (G3) | M, M |
| 3 | Speed, falling and on the ground for everybody (G6). A jump pressed slightly early or late counts (G9) | S, S |
| 4 | Moves calculated in the engine and compared with the Blender scripts | L |
| 4 | Moves stored once for all people, not inside each model | M |
| 4 | The tools Pose, Time and Hold. Loading again when a file changed outside | L, M |
| 5 | GameEngine's graph and layers, old boards converted | L |
| 5 | The tool States. Events. A clip time that boards can set (A1) | M, S, S |
| 6 | The tools Body, Clothes and Rig. Colours for clothes | M, S |
| 7 | Feet on uneven ground, looking at things | M |
| 7 | More than 15 moving people, and more than 12 made people as plain objects in a level. No 3 ms delay when one appears (A3) | M |
| 7 | Faces with bones instead of shape keys. Swinging hair. A box that follows a bone (A4) | M, S, S |

## 8. Four ways to do it

| | You correct a move | An AI continues your work | Main problem |
|---|---|---|---|
| Blender with an MCP server, so an AI can drive it | in Blender, then import again | only in the open window, nothing can be run again | you have to know Blender |
| Curves on a time line in Carver, as in Blender | curve by curve, 159 tracks for one walk | hardly, it is only numbers | slow for both of you |
| MetaHuman and Unreal | in Unreal, then import again | in Unreal | best faces, but another engine for every change |
| **Captured moves with small text files, tools in Carver** | **drag or type** | **yes, in the same file** | **the motion has to convince you first** |

**I recommend the last one.** An MCP server is good for trying things out in Blender, but it should not be the way everything is made. If you want one for Carver, it can be put around the commands of section 4 later.

**MetaHuman stays possible** for a game of yours, not as part of Carver. Epic's [licence page](https://www.metahuman.com/license) says MetaHumans can be used with any engine. But Epic's [content licence](https://www.unrealengine.com/eula/content) says MetaHuman content is for Unreal only, and the newest [Unreal terms](https://www.unrealengine.com/eula) (10 December 2026) do not mention MetaHumans. Ask Epic in writing before you publish. Above a revenue limit (1 million dollars on the licence page, 10 million in the newest terms) Epic asks for a paid licence per user. A full face has 840 bones and Carver takes 256. A simpler face and body with 192 would fit after cutting 8 bones per point to 4 (calculated), but that leaves out the close-up faces.

## 9. What it costs

Your laptop has to hold 1080p at 30 pictures per second, which is 33.3 ms for everything. **I have no number from it,** and I do not know its graphics chip. The desktop, 1080p, two runs each:

| People who move | Graphics card | Whole frame |
|---|---|---|
| 0 | 0.62 and 0.63 ms | 0.64 and 0.64 ms |
| 1 | 0.73 and 0.67 ms | 0.76 and 0.72 ms |
| 8 | 0.90 and 0.89 ms | 1.23 and 1.08 ms |
| 14 | 0.97 and 0.96 ms | 1.85 and 2.20 ms |

- These are made-to-measure people with about 40,000 triangles. Ready-made ones have less than a quarter of that.
- Today only 15 of these people can move. The 16th stands still with arms held out, and nothing tells you why.
- A level with more than 12 of them placed as plain objects does not open (limit read in the code).
- Step 2 ends with a test level for your laptop with 1, 5 and 14 people. Its number decides whether simpler bodies for the distance are needed.

## 10. Order of work

Every step ends with something you can try.

| | Step | What you get | How it is checked |
|---|---|---|---|
| 1 | Proof | In a private copy of Carver you walk two different people with W, one after the other. You and an AI change the same walk file in turns, in a text editor | The number you changed is still there after the AI's change. A change shows in under a minute. Planted feet slide less than 6 mm (the test script: 1.6 to 5.7). **You like the walk** |
| 2 | Commands | Person, check, strip, film, a player per level | From a file to a film without the mouse. Cloth looks as in Blender. Laptop number |
| 3 | Good movement | No jumps between moves, turning, braking, camera | Film of walk, run, attack, stop. At a change of move no bone moves more than 10 cm in one frame (an attack's own swing may: 16 cm in a test) |
| 4 | Pose and time | The first mockup for real | Dragging and typing give the same move, and the same as the scripts |
| 5 | States | GameEngine's graph and its tool | The seven states of ElevenSeconds with 8 arrows |
| 6 | Body and clothes | The second mockup for real | A new person with clicks only, in 3 minutes |
| 7 | Life | Slopes, stairs, looking at things, faces, crowds | Feet on a stair test. Laptop number again |

If you do not like the walk in step 1, the plan stops there and better motion comes first. Steps 1 to 3 can start now. Step 4 needs the new tool bar, which is step 1 of the level tools.

## 11. Not in this design

- **Later:** climbing, hands on moving things, and own moves for starting, stopping and turning.
- **Left out:** cloth, single strands of hair, lips that follow speech, moves made from video or by an AI model, sound, and shape changes of surfaces such as the wave in ElevenSeconds (A2).
- **Own design:** enemy behaviour and navigation.

## 12. Decided

You said not to wait, so my recommendations apply. Each one can still be changed.

1. The ready-made adults and captured moves from Rocketbox may ship with Carver, with their MIT notice.
2. No close-ups of faces in the first version.
3. No sideways walk while aiming yet.
