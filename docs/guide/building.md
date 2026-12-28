# Building: one cut through everything

Rock, land and buildings obey the same cuts. A tunnel opens a hill and a house in one go.

![Drawing a tunnel through a house and a hill](pictures/building-tunnel.jpg)

## Draw a tunnel

1. Press `2`. The top bar shows its width and height.
2. Click where it starts. A click on a wall starts at the foot of that wall.
3. Click the next points. You see the hole after the second click. The floor never rises: a click on a roof means the way below it.
4. Press `Esc` to finish. `Ctrl+Z` takes back one click.

To change it later, click the inside of the tunnel. Then drag one of its yellow dots. Rock and house follow while you drag. `Esc` during the drag puts the dot back.

Rooms in rock, paths, shafts and blocks set to `Subtractive` cut the same way.

## The order

A cut opens what was there before it. What you place later stays whole. So stairs that you put into a tunnel are not cut by it.

The numbers in the Outliner show the order. Details says `Placed 8 of 9`.

![The tunnel after Apply last](pictures/building-order.jpg)

- You placed a room over an old tunnel and it closed the way? Select the tunnel and press `Apply last` in Details.
- For other changes, drag a row in the Outliner, or right-click it and choose `Move earlier` or `Move later`.

## What a cut opens

Select the cut. In Details:

| Field | What it does |
| --- | --- |
| Cuts | `Everything`, `Only rock`, `Only buildings` or `One object`. |
| Object | Shown for `One object`. That one is opened wherever it is in the order. |
| Inside | `Like what it cuts`, or `Own material` for the walls of the hole. |

## Old levels

They look as before: their cuts open only rock or only buildings. To change one, set `Cuts` to `Everything`. To change all of them, open World Settings and press `Let them cut everything`. `Ctrl+Z` takes it back.

To try all this, open the level `HillAndHouse`.

## Not good yet

- Where a tunnel leaves a rough hill, small dark splinters can stay at the edge.
- The rock looks rough while you drag and becomes clean when you let go.
- Objects with their own mesh are not cut. The same goes for blocks set to `Standalone`.
- Where a tunnel lies exactly at ground level, a little grass can show through its floor.
