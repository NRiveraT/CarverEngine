# Rock: edges, rock sets and density

![The same rock with sharper and rounder edges](pictures/rock-edges.jpg)

## Sharp or round, for each rock

1. Click land, a solid road, a cave room or a tunnel.
2. Drag **Edges** in the bar at the top. The same slider is in Details.

Left is razor sharp. 0.6 m looks weathered, more than 1 m looks like a boulder. `Ctrl+click` on the slider lets you type metres.

- New rock starts with 15 cm, a new cave room with 40 cm.
- Rock from an older level says *soft, as in older levels* and looks as it always did. Move the slider once and it gets exact edges.

## Break the walls into blocks

![Blocks, ledges, columns and boulders](pictures/rock-sets.jpg)

1. Click land, a cave room or a tunnel.
2. Choose a **Rock set** in the bar at the top: `Blocks`, `Ledges`, `Columns` or `Boulders`. `None` takes it away again.
3. **Depth**, **Size** and **Tilt** are in Details, below Edges. **Edges** rounds the blocks.

The blocks are real rock. You can stand on them, cut them and sculpt them. A rock set only takes rock away: the outline you drew stays the outside, and the top of land and the floor of a room stay as they are.

Blocks should be at least 6 voxels wide, so 1.5 m at a density of 25 cm. Details says when they are too small.
The level `RockSets` shows all four next to each other.

## How fine all rock of a level is

`World Settings > Carver world > Density` has four sizes: `1 m`, `50 cm`, `25 cm` and `12.5 cm`. Smaller shows finer breaks and costs more.

1. Click a size. Nothing changes yet. Carver measures a sample of your level on your computer and shows triangles, memory and build time, now and with the new size.
2. **Apply density** builds all rock again. **Cancel** leaves everything as it is. `Ctrl+Z` brings the old density back.

When the new size needs more graphics memory than is free, Carver says so and the button stays off.
A level that is too much for the computer it is opened on is shown coarser, with a message. The level itself does not change.

## Not good yet

- Rock sets are calculated, not scanned. They bring a shape only; colour and small bumps come from the material of the rock.
- A rock set breaks all walls of one rock the same way. It cannot be painted onto a part of a wall yet.
- 12.5 cm is for small levels. Look at the forecast first.
