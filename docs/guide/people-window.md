# The window People

![The window People](pictures/people-window.jpg)

Everything about a person is in one place. The window takes the place of the level until you press `Esc`. The tools for the person are at the left: [Rig](own-models.md), [Moves](changing-moves.md), [States](states.md), [Movement and Camera](moving.md).

## Open it

- `Window > People`, or
- double-click a person in the level, in the `Outliner` or in the assets, or
- `World Settings > Open in People`, below `Player of this level`, or
- start Carver with `--people builder`.

## Look at somebody

1. Click a picture at the top.
2. Drag in the middle to turn the person. The wheel goes closer. The middle button, or `Shift` and drag, moves the picture. A double click shows the whole person again.
3. Choose `Moves` at the left and click a move at the right. [changing-moves.md](changing-moves.md) says more about them. Below the picture you stop it (`Space`), drag it to any moment, or play it slower and faster.

## Make a new person

1. Press `New person`. It starts as a copy of the builder. `Copy` starts from the person you see.
2. Type a name and press `Enter`.
3. Press `Player of this level` to walk with this person yourself. Press it again for the usual player.
4. Press `Put into the level` to let this person stand in front of the camera, on the ground. The window closes and the person is selected, so you can move it at once.
5. Press `Play`.

There is no Save button. Each change is written at once to `assets/people`, and `Ctrl+Z` and `Ctrl+Y` step back and forward. The level that shows the person changes with it. Who plays in a level, and who stands in it, belongs to the level: save the level to keep that.

`Delete` asks first. The files go to `assets/people/deleted`. `Take back` brings the last one back.

![A new person, put into the level](pictures/people-new.jpg)

## Not good yet

- The file of a new person keeps its first name (`new_person`), also after you give another one.
- A person made here is a copy until the tools for body, face, hair and clothes are there.
- The level is visible for one picture when the window closes.
- When you take back a deleted person, the ones that stood in a level do not come back.
- A person who stands in a level only stands. Walking around comes with the tool `Life`.
