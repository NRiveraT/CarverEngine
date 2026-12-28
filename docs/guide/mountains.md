# Mountains

A mountain in Carver is made of a few lines and values. Rivers then cut into it, steep rock breaks off, and loose rock comes to rest at its foot. You never paint a height.

![The small mountain](pictures/mountain-small.jpg)

## Look at the three ready levels

Open `levels/MountainSmall.scene.json`, `MountainAlpine.scene.json` or `MountainHills.scene.json` and press **Play**. The player starts in the valley.

| Level | Land | Rock is made in steps of |
|---|---|---|
| MountainSmall | 160 x 160 m, 43 m high | 0.5 m |
| MountainAlpine | 512 x 512 m, 133 m high, with snow | 1 m |
| MountainHills | 512 x 512 m, 77 m high | 1 m |

## Place or resize a Landmass

1. Press **6** for Land. Leave **Shape** on **Drawn outline**. The **Look** in the top bar sets up the next land you place. **Default** starts with the usual 20 m × 20 m footprint and 16 m depth. The other choices are Grassy cliff, Bare rock, Green hill, Rocky peak and Flat ground.
2. To place an exact square, open **…** in the bar and expand **Exact placement**. Set the top center in world metres. Enter **50** for X, the desired depth for Y and **50** for Z. Choose **Place at coordinates**. Pick the look first, as each choice starts with its own dimensions.
3. To change an existing land, press **Esc**, select it and use **Details → Landmass**. **Width (X)** and **Length (Z)** measure the local outline before the expanded foot, rounding, relief or cuts. Entering 50 in both keeps the center fixed, even on a rotated land.
4. Press **Q** for Resize. Drag a corner to scale the outline in both directions. The top handle changes height with the base fixed. **Depth below origin** in Details changes depth with the top reference plane fixed.

![Drawn Landmass, appearance choices and editable dimensions](pictures/land-look.png)

The **Look** in Details applies to the selected drawn outline. It changes the rock set, blending, base expansion, noise, relief, detail, material and plants. It keeps the outline, position, rotation and dimensions. A meadow tints the tops of rocks and leaves the walls rocky. Choosing a look adds just its missing material to this level. Existing named materials, world cliff settings and snow stay as you set them.

**Custom** means the saved settings differ from the presets. The level stores the settings themselves. **Ctrl+Z** undoes a change and restores the previous material list and sculpt data together. Where the relief or expanded foot cannot fit, the status line explains why and the land stays unchanged. A protected object can be inspected. A solved mountain has its own height data and uses **Shape**.

## Put a mountain into your level

1. Press **6** (Land). In the bar at the top, **Shape** says how the next land is made: *Drawn outline*, or one of the ready mountains *Alpine massif*, *Soft hills* and *Small mountain*.
2. Pick a mountain and click where its middle should stand. An outline shows how much room it needs.
3. The mountain grows in the background. You see its lines, the rough heights, the rivers, the slides and the finished land. You can go on working. **Stop** keeps it as it looks now.
4. Press **Ctrl+S**.

The first mountain brings its own rock, rubble, grass and snow as materials. Change them in Materials like any other. When the land is wide, Carver makes the rock of the whole level in coarser steps. The status line says what changed for the whole level: the steps, the rock and the snow. **Ctrl+Z** takes the mountain and these changes back together.

![Shape in the bar of the Land tool](pictures/land-shape-bar.jpg)

## Make a land you have into a mountain

Every land is one Landmass. Its **Shape** says how its heights come about: from the outline you draw, or from a mountain.

1. Select the land. In Details, under *Landmass*, open **Shape**.
2. Pick a ready mountain. The land is that mountain now. **Ctrl+Z** brings back what it was.

![Shape in Details](pictures/land-shape-details.jpg)

| The mountain replaces | The land keeps |
|---|---|
| the outline: it becomes the square of the mountain, around the middle of the old outline and turned as the land is | its name, its place and its turn |
| the edges of the old points | *Depth below origin*, *Base expansion*, *Blend with other land*, material, plants and rock set |
| *Mountain relief*, the ridge of a drawn land, or the mountain it was | its layer, its order and its sculpt strokes |

*Drawn outline* takes the mountain away again. The land keeps the square and everything else, and you draw on from there.

* A mountain may give the whole level coarser steps of rock, its rock and its snow, as placing one does. The status line says what changed. The level keeps them when the land becomes drawn land again.
* Sculpt strokes stay where they were drawn, on a surface that is another one now. The status line says so. Look at them, and use **Clear edits** in Sculpt when they no longer fit.
* A land that cannot hold the mountain stays as it is, and the status line says why. A tilted land may need more *Depth below origin* for the wide square.
* A land on a locked or hidden layer is shown read-only and has no Shape to choose.
* A mountain made from a text of your own shows *Own lines*. Another shape replaces those lines.

## Change it

Select the mountain. The bar at the top shows five values.

| Value | More of it |
|---|---|
| Rain | deeper valleys and gullies |
| Crumble | more steep rock breaks off, slopes get gentler |
| Settle | more rubble and soil stays on slopes and valley floors |
| Patchy | harder and softer places, so more towers and hollows |
| Layers | hard layers stand out as steps |

The mountain is made again when you let go. The old one stays until the new one is ready. **Ctrl+Z** brings the old one back at once.

More values (*Round*, *Seed*, *Layer height*, *Tilt*, *Border*) are in Details, in the section *Mountain*, under *More*.

## Draw it as text

In Details press **Open text file**. It is saved beside the level as `<level>.land.txt`:

```
size 160
rain .6
# the main crest: right, down, height, for every point
crest 30 66 14  48 60 25  70 58 41  92 62 33
river 156 116 .6  128 112 1.5
road 5  20 140 1  60 130 2
flat 92 122 1.6 5
```

* All numbers are metres. `0 0` is one corner of the land. The first number goes right, the second down, the third is the height.
* A `crest` is held at the heights you give. A `river` runs from its mouth upward.
* A `road` starts with its width, a `flat` ends with its radius. Erosion does not touch them, so you can build there.
* Save the file and the mountain in the open level follows. When a line is wrong, the status line names it and the mountain stays as it was.
* `feature` is the width that holds one whole range. A larger number than `size` gives fewer and broader valleys.

Without the editor: `CarverEngine --land levels/MyLevel.land.txt` makes the land and prints what was measured on it.

The heights of a mountain live in `levels/MyLevel.land`, beside the level. Keep that file with the level. Cooking terrain regions and Play with `--stream-regions` take the finished land only. While the mountain is still being made, or after its text changed and the land was not made again, they stop and name the mountain. Wait for the mountain in the editor and save, or run the command above, then cook.

To copy a level with a finished mountain, choose **Save level as…** (**Ctrl+Shift+S**) and enter a new level name. The editor gives the copy its own heights and text. Renaming just the two JSON files can leave the editor rebuilding the mountain when you press Play.

## Rebuild older streamed mountains

Carver now interpolates the saved heights continuously at grid lines. Keep the original `.land` file. Recook existing `.regions` packages for levels with active solved mountains before using **--stream-regions**. An older package can contain collision at different heights, so the runtime rejects it. Ordinary standalone Play builds the surface from the saved level and does not require a region package.

## Not good yet

* You cannot draw crests and rivers in the level yet, only as text. Brushes and imported heights are missing too.
* Overhangs, caves and cracks are not part of a mountain. Cut them into it with the usual tools.
* Snow follows height and slope. Wind and shade do not matter.
* A land of 512 m takes 10 to 30 seconds and needs about 200 MB more memory while it is made.
* The two ready levels of 512 m need more than 768 MB of memory. That is the limit of automated runs, so only a normal start opens them.
