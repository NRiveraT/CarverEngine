# Characters: what to try

One line for each thing: what to press, and what should happen. Anything that does something else is a fault, so note the number.

The files to start are in the folder of the test build.

| Start | Opens |
| --- | --- |
| `Character creator.cmd` | the window People |
| `Character lab.cmd` | the test level with eleven stations |
| `Crowd.cmd` | 60 people at once |

## A. Creator (window People)

| | Press | Should happen |
| --- | --- | --- |
| A1 | `Random` at the top, several times | each time somebody new, dressed, with hair, in the middle |
| A2 | `New person` | somebody plain stands there and the tool `Body` opens; `Begin with` shows twelve figures, click one and the body changes to it |
| A3 | type a name, `Enter` | the list at the top shows it |
| A4 | tool `Body`: `Drag height`, or pull at the top of the head | grows and shrinks, the feet stay on the ground |
| A5 | tool `Body`: weight, muscle, age, shoulders, waist, hips | the body changes while you drag, the clothes follow |
| A6 | tool `Face`: `Random face`, `Strength` | another face, the same body |
| A7 | tool `Face`: nose, mouth, eyes, jaw, ears | changes while you drag |
| A8 | tool `Face`: `Skin`, `Eye colour` | other skin, other eyes |
| A9 | `Ctrl+Z`, `Ctrl+Y` | every step back and forward |
| A10 | `Copy`, `Delete`, `Take back` | a second one; gone; there again |
| A11 | `Player of this level`, then `Play` | you walk as this person |
| A12 | `Put into the level` | stands in front of the camera, on the ground, selected |

## B. Moves and states (window People)

| | Press | Should happen |
| --- | --- | --- |
| B1 | tool `Moves`, click pictures | the person does the move at once |
| B2 | search `walk` | only the walks are listed |
| B3 | `walk_sneaking`, `Use for`, `Walking`, then `Play` | walks sneaking in the game |
| B4 | `Copy as style`, change `assets/moves/<name>.move.json`, save | the person changes in less than a second |
| B5 | with `Moves` open, drop a `.glb` or `.fbx` with an animation on the window | asks what it is, then the person does it |
| B6 | tool `States`: slider `speed` | stands, walks, runs |
| B7 | tool `States`: `attack`, `wave` | the upper body does it, the legs walk on |
| B8 | tool `States`: `+ State`, search `dance`, drag an arrow to it | it plays when its condition is true |

## Life (window People, tool `Life`)

| | Press | Should happen |
| --- | --- | --- |
| L1 | turn the picture with the mouse | head and eyes follow you, then the person looks ahead again when you are behind them |
| L2 | `Looks at the player`, `Head turns to`, `Head turns with` | off: looks ahead; wider; quicker |
| L3 | `Breathing` 3, `Shifts weight` 3 | clearly more movement while standing |
| L4 | `Blinks`, `Blinks every` 1 | the eyes close often |
| L5 | `Play`, stand on the stairs or on a slope | each foot stands on its own step, the knee bends |
| L6 | `Feet on the ground` off, then the same again | the feet hang in the air or sink in, as recorded |

## C. Your own model (window People)

| | Press | Should happen |
| --- | --- | --- |
| C1 | tool `Rig` open, drop a `.glb`, `.fbx`, `.vrm` or `.blend` on the window | a question with a picture, then `This is a person` |
| C2 | `Walk`, `Run`, `Wave` under `Try it` | the model does it |
| C3 | a model without a skeleton | orange dots; drag a dot to its joint and the arm bends there |
| C4 | `Player of this level`, `Play` | you walk as your model |

FBX and `.blend` files need Blender on the computer. The first reading takes some seconds.

## D. Walk through the lab

Green button or `F1` starts, `Esc` ends, `F5` starts again.

| | Station | Press | Should happen |
| --- | --- | --- | --- |
| D1 | 1 Walk and turn | `W A S D`, `Shift`, `Alt` | walks, runs, sprints; feet do not slide |
| D2 | 2 Stairs and slopes | walk and run up the stairs | goes up at every speed |
| D3 | 2 Stairs and slopes | the four slopes | 15 and 30 degrees can be walked, on 45 and 60 you slide down |
| D4 | 2 Stairs and slopes | the single steps | 20 and 40 cm are climbed, 60 cm and 1 m need a jump |
| D5 | 3 Jumps | `Space`, short and long, over the gaps | a longer press jumps higher |
| D6 | 4 Crouch | `Ctrl` or `C` | fits below the beams, stays low while something is above |
| D7 | 5 Push | walk against boxes and ball | light things move easily, the heavy box slowly |
| D8 | 7 All moves | walk along the rows | 82 people, each with one move and its name |
| D9 | anywhere | right mouse button | aims: closer camera, walks sideways and backwards |
| D10 | anywhere | left mouse button, `Q` | punches, waves, also while walking |
| D11 | anywhere | `V`, `X` | view from the eyes, other shoulder |
| D12 | anywhere | gamepad | sticks, `A` jumps, `B` crouches, triggers aim and punch |
| D13 | 11 Water | walk in at the shallow end, on to the middle | slower the deeper it is, still walks in 1 m |
| D14 | 11 Water | on into the deep end | floats and swims, `Shift` swims faster, without a key the person floats on the spot |
| D15 | 11 Water | hold `Ctrl` or `C`, then `W`, then let go | dives, swims under water to where you look, comes up again |
| D16 | 11 Water | swim against the edge, or up the steps | gets out by itself |
| D17 | 11 Water | jump in from the edge | no hard landing, the fall ends in the water |
| D18 | 11 Water | the boxes, the ball, the raft | light ones float high, the dark one is nearly under, the grey one lies on the ground |
| D19 | 11 Water | get in, then out | the blue gate opens while you are in the water, and closes again |
| D20 | 11 Water | swim with `Shift`, look back; jump in from the edge | a wake and rings on the water, foam where you fall in |

## E. All settings

Press `F2` while you play. `Keep` saves for this person, `Back` returns to what was kept. The same values are in the window People under `Movement` and `Camera`.

| | Change | Should happen |
| --- | --- | --- |
| E1 | `Ready sets`: Heavy, then Fast shooter, then Old school | clearly different to steer |
| E2 | `Walk`, `Run`, `Sprint` | the line at the top shows the new speed |
| E3 | `Speeding up`, `Braking`, `Turning` | small values feel heavy, large ones quick |
| E4 | `Jump height`, `Gravity`, `Jumps in the air` 1 | higher, floating, a second jump in the air |
| E5 | `Highest step` 0.6 | climbs the 60 cm step of station 2 |
| E6 | `Steepest slope` 70; or `Sliding` 0 | walks up the 60 degree slope; or holds on to it without getting higher |
| E7 | `Gets tired` on | a bar shows the breath, empty means no sprint |
| E8 | `Distance`, `To the side`, `Field of view` | the camera moves while you walk |
| E9 | `Starts in the eyes` | the game begins in the view from the eyes |
| E10 | change something, `F5` | the changed value is still there |
| E11 | `All other movement settings`, `Water`: `Swimming` 4, `Comes up by itself` -0.5, `Can swim` off | swims fast; sinks without a key; walks on along the ground of the pool |
| E12 | `Save as set...` | the set is in the list for every person |

## N. A new level and Carver, the template character

Until Carver's model is in `assets/people`: a green capsule stands at the player start, N2 to N5 play the usual player of the project, the button of N6 is not there, and N7 opens with somebody else.

| | Press | Should happen |
| --- | --- | --- |
| N1 | `File > New level...`, `Create level` | the test yard opens as `Level 1`: steps, ramps, a wall, boxes, a pool, a rock with a tunnel. Carver stands at the player start |
| N2 | `Play` or `F1` | you see him from behind. He walks, runs, jumps and crouches, `V` looks through his eyes |
| N3 | the steps of 20 and 30 cm, both ramps, the gap with a running jump | he gets up and over. The steps of 40 cm need a jump |
| N4 | `F1`, then `Play` again | the editor; then he goes on where he stood |
| N5 | `File > New level...`, `Empty`, `Create level` | a floor with a line every metre, sun and sky, and him |
| N6 | another level, tab `World Settings`, `Play as Carver` | he is the player of this level. `Ctrl+Z` takes it back |
| N7 | `Window > People` in a level whose player is no person | the window opens with Carver, he is first in the list |

## Not there yet

These are being built. They are not faults.

- Choosing hair and clothes by hand. `Random` and the start figures choose them.
- Posing the body in the picture, and making a move without a text file.
- People who walk around in a level by themselves, look at you, or fall down.
- Station 6 has no moves for sitting down yet.
