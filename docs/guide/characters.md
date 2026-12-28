# People

![The builder in the level People](pictures/characters-play.jpg)

Thirteen people are ready, among them `builder`, `medic`, `cook`, `farmer` and `teacher`. For a model of your own see [People from other programs](own-models.md). They stand, walk, run, jump, fall and land.

## Try it

1. `File > Open level...`, choose `People`, press `Play`.
2. `W A S D` walks, `Shift` runs, `Space` jumps, the mouse turns the view.
3. Try the stairs and the gap at the right, the wall behind you at the left, and the tunnel.

A jump key pressed up to 0.12 s before landing or 0.10 s after the edge still counts. The camera comes closer when a wall is behind it.

![A jump over the gap](pictures/characters-jump.jpg)

## Carver, the template character

Carver is the figure a new level begins with, like the template character of other engines. In the editor he stands at the player start in his real size. In Play you see him from behind.

His model is not finished yet. Until his two files are in `assets/people`, a new level begins with the usual player of the project, the editor shows a green capsule at the player start, and there is no button `Play as Carver`. The dialog and the test yard work already.

![The dialog New level](pictures/template-new-level.jpg)

1. `File > New level...` (`Ctrl+N`). Choose `Test yard` or `Empty`. Keep the name `Level 1` or type another. Press `Create level`.
2. Press `Play` or `F1`. `W A S D` walks, `Shift` runs, `Space` jumps, `Ctrl` or `C` crouches, `V` looks through his eyes and back.
3. `F1` goes back to the editor. `Play` goes on where he stood. Fly somewhere else first, and `Play` begins there.

![The test yard](pictures/template-yard.jpg)

The test yard is a copy of the level `Template`: a floor of 40 x 40 m with a line every metre, steps of 20, 30 and 40 cm, a gap of 2 m, ramps of 20 and 30 degrees, a wall of 1 m, boxes and a ball to push, a pool, and a rock with a tunnel. Signs on the floor say the sizes. Change `Template` and save it, and new levels begin with what you made. `Empty` is the floor, sun and sky.

Who plays:

- A new level names Carver as its player.
- A level or a project with a player of its own keeps it. `assets/player.actor.json` is never changed.
- A project without `assets/player.actor.json` plays as Carver.
- Another level: tab `World Settings`, button `Play as Carver`. `Ctrl+Z` takes it back.
- `Window > People` shows him first.

A figure of your own takes his place with the line `"templateCharacter": true` in its person file. Such figures come first in every list of people, and new levels begin with the first of them.

A new model of him replaces `assets/people/carver/carver.glb` and `assets/people/carver.person.json`. The next start measures his height again.

## Choose the player of a level

Open the tab `World Settings`. The first line is `Player of this level`. Choose a person, or `The same as in every level` for the usual player. `Ctrl+Z` takes it back. Save the level.

## Change how somebody moves

Press `F2` while you play, move a slider and feel it at once. `Keep` saves it. The same values are in `Window > People` under `Movement` and `Camera`. [moving.md](moving.md) has all keys, the ready sets and the settings.

The feet decide how fast a walk plays, so they do not slide at another speed.

Which move plays when is said by the states of the person. `Ctrl+Space` opens the assets, the folder `States` lists them. [States of a body](states.md) explains how to change them and how to make new ones.

## Make a new person

In the editor: `Window > People`, then `New person`. [The window People](people-window.md) shows how. The steps below are for a body of your own with the bones of the `game_engine` rig.

1. Put a body into `assets/people`, for example `assets/people/baker/baker.glb`. It needs the bone names of the `game_engine` rig, as the bodies there have.
2. Write `assets/people/baker.person.json`:

```json
{
  "name": "Baker",
  "body": "baker/baker.glb",
  "walkSpeed": 1.5,
  "runSpeed": 3.4,
  "jumpHeight": 0.8,
  "states": "walker",
  "moves": { "walk": "walk" }
}
```

3. Run `CarverEngine --person baker`. It makes the mesh and the player, puts the person into the level `People` and opens it. Name another level file after it to use that one. In the editor, `Player of this level` lists new person files too.

`states` names a ready set: `walker`, `walker_crouch`, `fighter`, `worker` or `sitter`. `moves` may be left out. It says which move of the library plays for `idle`, `walk`, `run` and so on. [moves.md](moves.md) lists all moves, [changing-moves.md](changing-moves.md) shows how to choose, change and add them in the editor. One file fits every body, tall or short. Run the command again after a change. What you changed in the editor stays, only the values of the person file are set again.

Two tools in `tools/characters` need Blender. `adopt.py` gives a free Rocketbox avatar the right bones. `moves.py` turns free clips into moves and closes them to loops. Their first lines say how to start them.

## For films and tests

A script can set the player down and look from outside: `--script "2 stand 0,0,6,0; 3 follow 3.4,0.95,0,90,-2; 10 hold W; 58 expect player.slide<3"`. `player.slide` is how many millimetres a standing foot has moved.

## Not good yet

- Carver's model is not there yet, see above.
- Nobody walks up the steps of 40 cm in the test yard. `Highest step` is 0.4 m, and a step must be lower than that. Jump, or raise `Highest step` under `Ground` in the card of `F2`. With 0.45 m he walks up.
- Between the stairs and between the two ramps of the test yard are slots of about 0.4 m. Who walks off the deck there slides down into one.
- On stairs the body glides up. The feet do not feel for each step.
- There is no move for turning on the spot. A person who stands makes small steps instead.
- In a long jump the pose hardly changes.
- Faces do not move and eyes do not blink.
- Only the player walks. People who live in a level come later.
- Moves are changed as text. Dragging bones in the picture comes later.
