# States of a body

States say which move a body plays, and when. A set of states names its moves and never a mesh, so one set works for every person.

## Change the states of a person

1. `Window > People`, choose a person, click the tool `States`. She stands in the middle, her states are below.
2. On the right, choose one of the ready sets, or one of your own.
3. Drag the slider `speed`: she walks, then runs. Press `wave` or `attack`: the upper body does it while the legs walk on.
4. The green card is the state she is in. The arrow that was taken glows for a moment.
5. Change what you like. A ready set stays as it is: with the first change she gets her own copy, named after her.

The same canvas has a window of its own: `Window > States of a body`, or the folder `States` in the assets (`Ctrl+Space`). There a change of a ready set counts for everybody who uses it.

Ready are `Walker`, `Walker with crouch and strafe`, `Fighter`, `Worker who carries` and `Sitter`. A person file names one of them: `"states": "walker_crouch"` (`walker`, `walker_crouch`, `fighter`, `worker`, `sitter`). Without the entry it is `walker_crouch`.

## Build a set from nothing

1. In the assets, `+ States` makes an empty set and opens it.
2. `+ State`, `walk by speed`: standing, walking and running in one card, mixed by the speed.
3. `+ State`, search `punch`.
4. Drag the dot at the right of `any state` to the card `punch`. The arrow is selected. Click `Signal`, type `attack`, press `Enter`. The sentence now reads: when attack is sent.
5. Drag the dot of `punch` to `move`. It already waits for the end of the punch.
6. `+ Layer`, `Upper body`. `+ State`, search `wave`. Drag an arrow from `any state` to it with the signal `wave`, and one back to `nothing`.
7. Press `attack` and `wave` on the left, at any speed.

There is no save button. Every change is saved when you let go. `Ctrl+Z` and `Ctrl+Y` work in this window.

## What is in it

| Thing | Meaning |
| --- | --- |
| Card | One state. Drag it to place it, click it for its moves, speed, `Again and again` and marks |
| Arrow | Goes when its conditions are true. Click `and` between two conditions to make it `or` |
| `finished`, `time` | How long before the end of the move, and seconds in this state |
| `Asked as number` | When two arrows could go, the smaller number wins |
| `Also while it plays` | The state begins again when it is asked for once more |
| `Change takes` | The new move starts at once. The difference to the old pose fades in this time |
| `Move to mix` | Several moves in one state. Drag the points in the small map. With `and by` the map has two directions, for walking to the side |
| `Moment set by` | A value from 0 to 1 sets the moment of the move: doors, levers |
| Layer | Moves only a part of the body: upper body, right arm, left arm, head, whole body, or a bone and all below it. `On top` adds the move, for breathing |
| Mark | A named moment, for example `hit`. Steps need none, they come from the feet |

Every body knows `speed`, `forward`, `side`, `turn`, `falling`, `rise`, `ground` and `crouch` by itself. Your own values and signals are listed when nothing is selected.

All moves of the library can be chosen ([moves](moves.md)). A name without a file is grey: the most similar move plays, and the note above the canvas says so. Marks such as `hit` that belong to a move in the library come with it.

## In the game

- A key action with the name of a signal sends it, and one with the name of a switch holds it. No wiring. People get `Attack` on the left mouse button and `Wave` on `Q` when their set knows these signals. Other keys: in the tool `States` click `Keys and logic`, then the tab `Input`. The tab `Logic Board` is next to it.
- `F3` in Play shows the states of the player while you play.

Logic boards have these nodes:

| Node | What it does |
| --- | --- |
| `Play Move` | Starts a move on the whole body or on a layer, with fade and speed. `Finished` fires at its end, or when another move takes its place. Every mark you add has its own output |
| `Stop Move` | Ends it |
| `Set Move Time` | Holds a move at 0 to 1 of its way. Connect the `Alpha` of a `Tween` and a door opens |
| `Set State Value`, `Send Signal` | Change what the arrows ask for |
| `On Mark` | Fires once each time a mark is passed. `step` is a foot that lands |

From code: `MeshPart::run` in [States.h](../../src/engine/scene/States.h) has `Set`, `Send`, `Play`, `Stop` and `Hold`, and lists `marks` and `finished` for one step.

Animation Boards from before open as they are and are converted when you change them.
