# Choose, change and add moves

All people share one library of moves, the folder `assets/moves`. A move is fitted to a body when that body first needs it, so one file plays on tall and short people.

![The builder plays ten moves from the tool Moves](pictures/moves-tool.jpg)

## Give somebody another walk

1. `Window > People`, click a person, then `Moves` at the left.
2. Type `walk` into the search field. Click a picture to see the move on her.
3. `Use for`, then `Walking`. A green dot marks the moves she uses.
4. `Esc` goes back to the level. If she is the `Player of this level`, press `F1` and walk.

`Use for` and `Walking` again gives back the usual walk. The choice is stored in the file of the person: `"moves": { "walk": "walk_sneaking" }`.

![Sneaking in Play after a click on Use for](pictures/moves-usefor.jpg)

If a needed move has no file, a line above the list says which one, and the nearest move plays instead.

## Make a style

1. Click a move, then `Copy as style`. Type a name, `Keep this name`.
2. Open `assets/moves/<name>.move.json` in a text editor and write what is different.
3. Save. The person in Carver changes in less than a second.

This is a whole tired walk:

```json
{
  "base": "walk",
  "speed": 0.8,
  "seconds": 1.35,
  "corrections": [
    { "name": "back and head hang", "by": "you", "add": { "spine.bend": 14, "head.bend": 14 } },
    { "name": "arms hang", "by": "you", "scale": { "arms.forward": 0.6 }, "set": { "arms.elbow": 12 } }
  ]
}
```

- `add` puts something on top, `scale` makes the movement larger or smaller, `set` fixes a value.
- `speed` is in metres per second, `seconds` is the length of the move. `loop` says whether it goes round. `"mirror": true` swaps left and right.
- `from` and `to`, parts of the move from 0 to 1, limit a correction in time. `fade` is how softly it comes and goes.
- `"on": false` switches a correction off without deleting it.
- `"bones": ["hand_r"], "add": [0, 0, 20]` turns single bones about the axes of the person.
- `"marks": [ { "name": "hit", "at": 0.4 } ]` names a moment.

| Part | Values, in degrees unless metres are named |
|---|---|
| `hips` | `lean`, `side`, `turn`, and in metres `up`, `over`, `ahead` |
| `spine` | `bend`, `side`, `twist` |
| `head` | `bend`, `side`, `turn` |
| `arms`, `l_arm`, `r_arm` | `forward`, `out`, `twist`, `elbow`, `hand`, `hand_side`, `hand_roll`, `shrug` |
| `legs`, `l_leg`, `r_leg` | `forward`, `out`, `toe_out`, `knee`, `foot` |

The feet stay where they were when the hips move or `legs.knee` bends both knees.

Six examples are ready: `walk_tired`, `walk_proud`, `walk_sneaking`, `walk_hurt`, `walk_cheerful` and `walk_marching`. A mistake in a file is shown in red under the list.

![A number changed outside while Carver runs](pictures/moves-outside.jpg)

## Bring in a move

1. Drop a `.glb` or `.fbx` file with an animation on the window while `Moves` is open, or press `+` beside the search field.
2. Say what it is: `Walking or running`, `Stays in place, goes round` or `Done once`.

Carver fits it, closes the loop and takes the way forward out of a walk. It knows the bone names of `game_engine`, Mixamo and Rocketbox. For FBX and `.blend` files Blender must be installed. Carver starts it without a window, which takes some seconds. With another tool than `Moves` open, a dropped file becomes a person instead.

`Rename` and `Delete move` are there for your own moves and styles. A deleted file is kept in `assets/moves/deleted`.

## The check

The lines at the bottom say what is wrong with the move on this body: a foot slides, a sole is below the floor, the loop does not close, or a joint turns too sharply. Click a line to stop at that moment. For a roll or a fall most of these lines mean nothing.

## Not good yet

- Styles are written as text. Dragging bones and sliders in the picture are not there yet.
- After every change of a file all small pictures in the list are drawn again and are empty for a moment.
- `Undo` does not take back `Rename`, `Delete move` or an added file.
