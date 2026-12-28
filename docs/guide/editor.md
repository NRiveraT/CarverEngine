# The editor

![The editor at 1920 x 1080](pictures/editor-screen.jpg)

- **Left**: the tools. Only one is on at a time.
- **Top**: the bar in the middle has the settings of the tool, or the few main values of the selected thing. The bar at the right has the view, the light mode, what is shown, and snapping.
- **Bottom**: the hint line says what the mouse does right now.
- **Right**: the Outliner lists the level. Details shows the selected thing.
- **Lowest line**: a click on the checks, `Assets`, `Log` or `Stats` opens it. A second click closes it.

## The tools

| Key | Tool | What you do |
| --- | --- | --- |
| Esc | Select | Click a thing. Drag its dots to resize it. |
| 1 | Room | Drag the floor, or click for a room of 4 x 4 m. |
| 2 | Tunnel | Click its points. It opens rock and buildings, see [Building](building.md). |
| 3 | Block | Click for one block, or drag its base. Other shapes are in the top bar. |
| 4 | Opening | Click a wall. Near the floor you get a door, higher up a window. |
| 5 | Stairs | Click where they start. They rise away from you. |
| 6 | Land | Click to place natural ground or a whole [mountain](mountains.md). |
| 7 | Road | Click on land. |
| 8 | Sculpt | Drag on rock. Hold Shift to smooth. |
| 9 | Paint | Choose a material in the top bar, then drag on rock. |
| 0 | Scatter | Choose what to put down, then drag. |
|   | Light, Object | Click the tool, then click in the level. |

A tool stays on until you press Esc or choose another one. So you can place many things in a row. `Ctrl+Z` takes them back one by one.

## Build a small house

![Room, door, stairs, blocks](pictures/editor-build.jpg)

1. Press `1`. Drag over the ground. Let go.
2. Press `4`. Point at the wall. The yellow lines show the door. Click.
3. Press `5`. Set the steps, the rise and the width in the top bar. Click on the ground.
4. Press `3`. Click three times for three blocks.
5. Press `Esc`. Click a block and drag a dot, or change `Size` in the top bar.

## Change a value in the bar

![A block is drawn, typed to 5 x 3 m and dragged wider in the bar](pictures/editor-bar.jpg)

1. Press `Esc` until Select is on. Click a thing.
2. Drag a number in the top bar to the left or right. The thing changes while you drag.
3. Or click the number, type, and press `Tab` for the next one. `Enter` finishes.
4. `...` at the end of the bar opens Details with everything else.

## Esc goes back one step

Each press takes back one thing, in this order: the drag you hold, the shape you are drawing, the tool, the selected point, the selection.

- `Esc` while you drag puts everything back as it was before the drag. This works for arrows, dots, corners, lights, brushes and numbers.
- A finished drag is one step for `Ctrl+Z`.

## Good to know

- Fly: hold the right mouse button and use `W A S D`, `Q` and `E`.
- `W` moves, `E` turns and `R` scales the selected thing. The small icons below Select do the same. The last icon rounds the edges of a block.
- `[` and `]` change the size of a brush.
- `Ctrl+Space` opens and closes the assets.
- `Shift+A` opens the full list of things to place at the pointer, in the same groups as the tools.
- After Play your tool, your selection and the panel in front are as before.
- Raise and Lower move the ground up and down. A stroke that begins on a steep wall moves the wall out and in.
- The magnet turns snapping on and off. The number beside it opens the steps, the workplane and measuring.
- `View > Hide all helpers` hides lines and icons. Choose it again to bring them back.

## Your old panels

The new screen comes up at the first start. Your old arrangement is copied first, to `imgui.ini.old`.
`Window > My old panels` brings it back. The same entry leads to the new screen again.
`Window > Reset layout` puts the new screen back in order.

## Not good yet

- The tools for rounding edges and for measuring have no values in the top bar.
- While a tool is on, the bar has the settings for the next thing, not for the one you just placed. Press `Esc` first.
- An opening cuts only walls made of blocks and rooms, up to 3 m thick. Use Skylight or Alcove for rock.
- Sculpt cannot reach rock while the camera is inside it. It says so beside the pointer. Fly out first.
- After Undo nothing is selected.
- Land and Road are placed with a click. You cannot draw their outline yet.
- On a screen of 1366 x 768 the level gets about 69 percent of the window.
