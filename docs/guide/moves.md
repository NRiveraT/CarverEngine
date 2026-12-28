# The free moves

Carver comes with 82 moves in `assets/moves`. Every one of them plays on every person with the bone names of the `game_engine` rig: the ready-made people, people made in Carver and your own rigged models that were set up with those names.

![Eight ways to walk, eight moments of each](pictures/moves-walks.jpg)

## Look at them

1. `Window > People`, choose a person at the top.
2. Press `Moves` at the left.
3. Type a name into the search field, or scroll. Click a small picture: the person does the move at once. Below the large picture you can stop, scrub and change the speed.
4. `Use for` makes it the person's walk, run or other everyday move ([changing-moves.md](changing-moves.md)).

![The medic waves, kicks and cheers](pictures/moves-window.jpg)

## Use them

1. A move is called by its name, for example `wave` or `walk_old`.
2. `assets/moves/library.json` lists all of them with group, speed and source. One line is one move.
3. A person's file says which move plays when, in its `moves` block. To give the builder an old man's walk, put `"moves": {"walk": "walk_old"}` into `assets/people/builder.person.json` and open the level again.
4. Wherever Carver asks for the name of a clip (states, layers, boards), the name of a move works as well.

## What there is

| Group | Moves |
|---|---|
| Idle | idle, idle_wait, idle_look, idle_arms, idle_hips, idle_tired, idle_phone, idle_text, idle_angry |
| Walk | walk, walk_female, walk_male, walk_old, walk_happy, walk_sad, walk_fast, walk_back, strafe_left, strafe_right, walk_start, walk_stop, carry_walk |
| Run | run, jog, sprint, run_stop |
| Turn | turn_left, turn_right |
| Crouch | crouch_idle, crouch_walk, crawl, kneel |
| Jump | jump, leap, fall, land, land_hard, roll, slide, climb, climb_ledge |
| Sit | sit_down, sit, stand_up, type |
| Gesture | wave, talk, talk_calm, talk_excited, talk_sure, point, present, applause, think, laugh, salute, nod, shake_head, shrug, victory, cheer, defeat, dance |
| Action | pick_up, drink, work, sweep, lever, open_door, knock, lean, push, throw |
| Fight | punch, hook, kick, block, hit, fall_down, get_up |
| Swim | swim, swim_idle |

![The fighting moves](pictures/moves-fight.jpg)

## How they are made

Most are captured movements from free libraries. 17 are Carver's own key poses, because the libraries have no such move: `source` is `Carver` for them. See `assets/moves/LICENSES.md`. The Rocketbox moves are under the MIT licence: its notice must ship with your game.

No move carries the person forward. The game moves the person, and `speed` in the list says how fast the feet expect to go. Marks say when a foot lands (`step`) and when a blow arrives (`hit`), as a part of the move from 0 to 1.

To change a move or add one, edit `tools/characters/moves.json` and run `moves.py` (see `tools/characters/README.md`). [changing-moves.md](changing-moves.md) shows how to choose, change and add moves in Carver itself.

## Not good yet

- Sideways walking is a simple side step written by us. It looks stiffer than the captured walks.
- `kneel`, `sit` and `type` expect you to put the chair or desk in the right place. A chair seat is about 0.5 m high.
- `lean` has no wall of its own: stand the person with the back to one, about 0.3 m away.
- Nobody holds things. Phones, glasses, brooms and levers are not there.
- `land_hard` ends on one knee, and the change to standing is only a blend.
- Faces and fingers hardly move.
