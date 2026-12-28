# Carver tools: design

2026-12-24. Approved 2026-12-25: "dont wait for my approval, get everything done". Test code ([prototype](carver-tools/prototype/README.md)). The editor pictures are mockups over real engine renders. The rock and cover pictures are real renders of the test code.

## Goal

Level design with terrain and architecture should be easier in Carver than anywhere else. That means:

| | Today | Goal |
|---|---|---|
| Room with a door and a tunnel | 22 actions or more | 6 actions |
| Share of the window that shows the level | 41 % | 75 % or more |
| Things to choose from when placing | 31 | 12 tools |
| Rock and buildings cut by the same tunnel | not possible | one cut |
| Cliffs and their tops | one skin with a texture | broken rock, ground and plants that fit together and follow every edit |
| Your existing levels | | unchanged until you change them |

## 1. The screen

![Proposed editor](carver-tools/proposed.png)

- **Left:** the tools. One is active at a time. Keys 1 to 0.
- **Top middle:** the values you change most, for the active tool or the selected thing.
- **Top right:** camera, lighting, what is shown, snapping.
- **Bottom:** what the mouse does right now.
- **Right:** search, level tree, details. Rarely used settings stay under one fold.
- **Ctrl+Space:** assets. Log and stats open from the status bar.

Only the thing under the mouse and the selected thing get an outline. The 280 dots in BobOmb go away. *Show* brings back any helper you want.

Your current panel arrangement is kept. The first start offers the new one, and *Window > Reset layout* brings it back at any time.

## 2. One tool, one way to draw

A tool stays active until you pick another one or press Esc. Esc always goes back one step: the current drag, then the shape, then the tool, then the selection. The camera keeps working the whole time.

Every building tool uses the same three steps:

1. **Point** at any surface. The grid lies on it.
2. **Draw the outline.** Drag a rectangle, or click corner by corner.
3. **Pull.** Out of the surface adds, into the surface cuts. Click to finish.

You can type numbers at any step (`9 Tab 6 Enter`). Tools remember the last values.

| Key | Tool | What it makes |
|---|---|---|
| 1 | Room | Walls, floor and ceiling, a cave room, or just a line of walls. Clears its inside out of rock and older buildings |
| 2 | Tunnel | Click points; it cuts through rock and buildings alike |
| 3 | Block | Box, cylinder, ball or free outline, with flat, sloped or ridged top. Adds or cuts |
| 4 | Opening | Door, window or arch on the wall under the mouse. Moves with the wall |
| 5 | Stairs | Click the bottom, click the top |
| 6 | Land | Natural rock and ground with any outline, on any surface. Adds or cuts |
| 7 | Road | Click points on land |
| 8, 9, 0 | Sculpt, Paint, Scatter | Brushes |
| | Light, Object | Placed from the list or from assets |

First values: door 1.25 × 2.25 m, walls 0.25 m, room height 3.0 m, tunnel 2.0 × 2.5 m, steps 0.15 × 0.25 m, snapping 0.25 m.

![Room, door and tunnel in six actions](carver-tools/room_in_6.png)

## 3. One kind of shape behind all tools

Today every tool has its own object with its own settings. In the new design there are three forms and a few switches, and a tool is only a good starting point:

- **Forms:** *Block* (an outline with a depth), *Path* (a cross-section along a line), *Ball*.
- **Built or Rock:** exact edges, or natural rock that blends and can be sculpted.
- **Adds or Cuts.**
- **Hollow:** wall thickness, with or without floor and ceiling.

So a Room can become a Block, a Block can become a cut, and Land can become a cut, without starting again.

These leave the menus because one of the tools does the same job: Chamber, Passage, Shaft, Skylight, Alcove, Room (two spheres), Boulder, Sphere, Ellipsoid, Box, Cylinder, Cone, Capsule, Torus, Path, Extrude, Wedge, Roof, Sweep, Revolve, Pillar, Arch and Empty. Wall Path and Passage Wall become edits on the wall you selected. Levels that contain any of these still load, show and edit them.

## 4. One order, one cut

Everything solid gets a place in one order: the order in which you placed it. **A cut removes everything it touches that was there before it:** rock, land, buildings and covers. Things you place later stay whole.

- A tunnel through a hill and a room opens both.
- Stairs you put into that tunnel afterwards are not cut.
- If you place a room over an old tunnel and want the tunnel to win again, *Apply last* moves the cut to the end.
- A cut can be limited to rock, to buildings, or to one object. Openings start limited to their wall.

The two solid systems stay as they are, because each is good at its job: a distance field for rock, exact solids for buildings. Only the cut is new. It is given to both, to each in its own form. Measured in a test: 9 ms for a tunnel through a hill and a hollow room, 13 ms for 12 rooms with 24 openings.

## 5. Walls: inside and outside are separate

![Selecting a wall from inside and outside](carver-tools/wall_faces.png)

You can select both. Click selects the room. A second click selects the face under the mouse: inside, outside, top, floor, ceiling or the sides of an opening. Esc goes back to the room.

- **Material:** each face has its own. Dropping a material on a face changes that face, with Shift the whole inside or outside.
- **Moving:** dragging a wall face moves the wall. Its thickness stays and its openings move along.
- **Look inside:** for a closed room, one button hides the ceiling and the walls between you and the room.

Today this cannot work, because a solid has six material slots by direction. The inside of the left wall and the outside of the right wall share one of them. In the new design every wall has its own identity, which it keeps when you cut it or add a corner.

## 6. Land at any angle

You can draw land on the ground, a wall, a ceiling or a slope. Its depth goes away from that surface. Outline, height per corner, taper, rounded rim, relief and noise all work in that direction. Pull it out to add rock, push it in to cut the same shape out of rock and buildings.

Roads and the ground of a cover follow gravity instead. They use only the parts a player can stand on.

Inside, a landmass calculates in its own frame instead of on the world's ground plane, and takes its place in the order of section 4. All 226 landmasses in your levels stand upright, so they give the same result as before.

## 7. No limit on the number of landmasses

The limit of 64 landmasses and roads protects nothing. It only keeps a slow loop short: every measured point asks every landmass in the level. Instead, each piece of rock will ask only the landmasses near it. All 20 of your levels come out exactly the same, compared triangle by triangle, and building is faster:

| Landmasses | Today's method | Only the near ones |
|---|---|---|
| 64 | 2.2 s | 1.5 s |
| 128 | 6.1 s | 3.0 s |
| 256 | 18.7 s | 6.0 s |

These are complete builds. An edit rebuilds only the rock around it.

So there will be no fixed number. What remains are limits on size and memory, and each one tells you when you reach it. Two others change with it: the shared 4 MB for relief, and the limit on imported models, which today makes a model disappear without a word.

## 8. Straight rock edges

**Changed 2026-12-25:** how sharp an edge is can be set for each rock (*Edges*, 0 m to about 0.6 m), and the standard method (dual contouring) replaces the prototype below. Voxels are 25 cm, with one density for the whole level. See the [rock design](2026-12-25-rock-design.md).

![Rock edges today and in the prototype](carver-tools/clean_edges.png)

The teeth come from how the rock is turned into triangles. Today's method averages every edge away. A better one puts points exactly on the edge, splits triangles along it, and lights each side by itself, with the same 0.5 m voxels.

- New levels use straight edges. Old levels keep their look until you switch them, with one setting per level.
- Rounding stays under your control through *Rim*.
- Building must not take longer than today. The prototype does not reach that yet (BobOmb 0.95 s against 0.78 s, MiningPlazaV3 19.9 s against 10.2 s), because it solves every edge up to four times. The real version solves it once.
- A few small light corners remain in the prototype. They have to be gone too.

## 9. Cover: rock, ground and plants from one generation

**Changed 2026-12-25:** layer 1 (*Rock*) is no longer a mesh of its own. The broken shapes are part of the solid rock, see the [rock design](2026-12-25-rock-design.md). Loose rock, ground and plants stay as described here. They read the finished rock.

![The earlier version and three results of the new one](carver-tools/one_cover.png)

The same land from the same camera. Top left is my earlier proposal. Grass and rock came from two generators that did not know about each other, so stones stick through the grass. The other three pictures come from one generation: with the drawn grass edge, with natural grass, and as a dry canyon.

A cover turns the outside of a land into real geometry. A texture with displacement cannot do that. It only pushes a skin outward and never makes an overhang, a gap, a ledge or a broken edge. The cover also hides the steps of the voxels.

### Four layers, always in this order

| | Layer | What it does |
|---|---|---|
| 1 | Rock | breaks the outer metre of steep sides into pieces |
| 2 | Loose rock | lies on the ground, larger near the wall |
| 3 | Ground | puts soil, sand, snow, moss or paving on every place that is flat and wide enough, on the plateau and on ledges |
| 4 | Plants | grow where there is ground, and hang over its edge |

![Plain land, rock only, all layers, and a dry canyon](carver-tools/one_cover_layers.png)

Each layer reads the finished surface that the layers before it left. "Top" and "side" are no longer two tools, only the places where a layer works. You can switch any layer off, for example for a grass island without broken rock.

One number holds everything together, the *step height* (0.35 m in the test). A stone that rises less than that above the ground is covered by it. A higher one stands clearly out with its foot in the ground, and the ground closes around it.

I compared three ways to make rock and ground fit:

| | Stones through the grass | When a new kind of rock or ground is added | What you edit |
|---|---|---|---|
| Two covers, plus a rule for every meeting | wherever a rule is missing | every pair needs a rule again | two assets that have to match |
| Everything in the voxels | none | works | one asset, but nothing finer than about 1 m |
| **Layers in a fixed order** | **almost none** | **works** | **one asset** |

I recommend the third. The same check on the test cliff, 113 m long and 13 m high, counts the stones that end half way in the ground:

| | Stones | Area |
|---|---|---|
| Two generators | 5 | 4.0 m² |
| One generation, natural edge | 8 | 0.9 m² |
| One generation, drawn edge | 4 | 0.4 m² |

The ones that are left are small and lie at the outermost edge.

### What you set

A cover is an asset, such as *Grassy cliff*, *Dry canyon* or *Snowy slabs*. Drop it on a land to use it. Change it and every land that uses it changes. *Make unique* gives one land its own copy, and one side or one edge can have another cover or none.

You start from a preset and usually touch six sliders: *Size*, *Depth*, *Tilt* and *Wear* for the rock, *Thickness* for the ground, *Amount* for the plants. Everything else is one fold below. The two cliffs in the lower row above use the same steps. Only numbers and materials differ.

### The rock

| | Pieces smaller than 1 m | Follows cuts and edits | Where a piece meets the wall | Models of your own |
|---|---|---|---|---|
| Carve them into the voxels | no, the voxels are 0.5 m | yes | no seam | no |
| Place rock models on the wall | yes | they move along, but a cut cannot go through them | a visible line that has to be hidden | yes |
| **Break the outer layer of the wall into pieces** | **yes** | **yes** | **the pieces are the wall** | no |

I recommend the third for rock, and models as an extra pass for things with a shape of their own, such as roots, coral or one special rock.

Real cliffs break along layers and upright cracks, so the test does the same. It divides the outer metre of the wall into tilted layers and each layer into blocks. Every block ends at its own distance from the wall you drew: whole layers stand out or step back together, neighbours do so in groups, and each block a little by itself. The wall behind them steps back, so the gaps have depth and your outline stays in the middle. The texture is projected through the level, so it runs on from one piece to the next.

The idea is common in Houdini, where a rock shape is broken up with nodes such as [Voronoi Fracture](https://www.sidefx.com/docs/houdini/nodes/sop/voronoifracture.html) and then exported to the game engine. Here it stays part of the level and changes while you drag a corner.

The rock is a list of passes from large to small. Each pass fills what the one before it left open. The grassy cliff has pieces of about 6 m, 3 m, 1.5 m and 0.8 m.

| Setting | What it decides |
|---|---|
| Kind | Broken rock, loose rock, or your own models |
| Where | Steepness, height, near the foot or the upper edge, or only where you paint |
| Size and amount | Smallest and largest piece, how much of the wall, evenly or in groups |
| Shape | Thickness and tilt of the layers, how far pieces stand out, how worn the edges are |

![Blocks from close up, slabs, columns, and boulders on a slope](carver-tools/side_cover_styles.png)

These are four rock presets, still with the earlier grass. *Blocks* and *Slabs* come first, the other two later. The last picture shows that this is not only for cliffs. Cave walls, ceilings and tilted land should work the same way, but I have not tested them.

### The ground

Its edge comes in two kinds:

- **Natural:** it gets thinner until it ends, and plants hang over it.
- **Drawn:** it hangs over with a curve. You draw that curve over a cross-section of the real rock, or drag it in the level. *Along edge* sets the pattern from the front: smooth, wavy, scallops, tufts or bricks. Scallops and bricks are not tested yet.

![Editing a drawn edge](carver-tools/top_cover.png)

![Five drawn edges on the same island](carver-tools/top_cover_styles.png)

Both kinds follow the same border, and that border is read from the finished rock. So the ground follows cuts, blends and sculpting. It has its own fine triangles, 529 to 9,124 for the island above. Finer voxels would need about 13 times today's triangles there (estimate).

The other settings are bumps, steepest slope, narrowest place, detail and material. *Follows* chooses whether the ground follows the rock or lies level.

### The plants

The ground hands over a list of places, in the test one every 12.5 cm. Each has a position, a slope, the depth of the ground, the distance to the free edge and to the next wall, the width of the spot, the direction in which the land falls away, and what you painted there. The foliage system decides from this list what grows where. Nothing else passes between the two, so each can be built and tested by itself.

### At the borders

| Border | Rock | Ground |
|---|---|---|
| Upper edge | ends below the ground, some stones stand clearly out | gets thinner or hangs over |
| Foot of a wall | loose rock, larger near the wall | rises a little against it |
| Ledge | | gets its own patch if it is wide enough (0.24 m in the test) |
| Cut or opening, made before or after | stays free: a piece that would reach into it is shortened or left out | is cut with it |
| Road | stays free | gets thinner and ends |
| Building | stays free | is cut flush |
| Other land with the same cover | runs on | runs on without a seam |

The test handles the first three. For the ground alone an earlier test also handled roads, holes and other land. Cuts, openings and buildings are not tested yet.

### In the game

- **Solid:** the player walks on the ground and on ledges and bumps into the pieces. Hanging parts, plants and loose rock below about 0.5 m are not solid, so nobody gets caught on them.
- **Nothing floats:** every piece must touch the wall, or another piece that does. The rest is removed, on the test cliff 111 of 4,251. A stone may stand above the ground only if its foot is at least 0.3 m deep in it.
- **Edits stay local:** I moved one corner of the cliff by 2 m. 2,918 of 3,401 visible pieces stayed the same to within 2 mm, and nothing changed more than 4.3 m away from the two moved edges. The ground has to do the same. The test still builds it completely every time.
- **Part of the land:** rock and ground belong to the land's own mesh and are not placed objects. A level may hold 64 models with 500,000 placed triangles, and a few cliffs would use that up.

The grassy cliff. The last row counts each layer together with everything to the left of it:

| | Plain | Rock | Ground | Plants |
|---|---|---|---|---|
| Triangles added | | 134,140 | 18,359 | 157,435 for this camera |
| Building it from nothing | | 0.4 s | 1.0 s | not measured |
| Drawing a frame at 1080p on the desktop | 1.41 ms | 1.65 ms | 1.69 ms | 1.94 ms |

### Still open

- **Laptop:** not measured. It has to keep 1080p at 30 FPS, so a detail setting will drop the smallest pass first.
- **Not tested:** a moving camera, collision, baked light, tilted land.
- **Visible faults:** small pointed flaps of ground on a few narrow ledges, kinks in the drawn edge where the border turns sharply, and *Blocks* looks a little like a stone wall built by hand where many small pieces lie side by side.
- **Grass in the pictures:** only 55 to 71 % of what should grow there, because Carver's automatic runs stop at a memory limit.

## 10. Foliage

Foliage is a system of its own and gets its own design. The [outline](2026-12-24-foliage-outline.md) says what is settled and what is open. Carver makes the plants and their movement itself first. Your own meshes and textures come after that and use the same places.

The cover does not wait for it. Rock and ground work without plants, and plants join as soon as they exist.

The foliage design comes up for approval only with a number from your laptop: how many plants it can draw at 1080p and 30 FPS.

## 11. Old levels

- All 20 levels must give exactly the same geometry after each step. An automatic check compares them.
- Old cuts keep working only on their own kind, rock or buildings. One click lets a cut work on everything.
- The files stay the same two files with a few new fields. A level saved by the new version will not open in an older Carver.

## 12. Order of work

Every step is usable by itself and ends with something you can try.

| | Step | What you get | How it is checked |
|---|---|---|---|
| 1 | One tool at a time | Tool bar, value bar, hints, Esc, clean view, new panel layout | Scripted run through every tool and every Esc step |
| 2 | Rock | No landmass limit (done), *Edges* per rock, one density, rock sets in the solid rock ([rock design](2026-12-25-rock-design.md)) | Old levels look the same; a straight edge is straight within 1 cm; not slower than today |
| 3 | One cut, separate faces | Tunnel through hill and room, materials inside and outside | Unit tests, plus all 20 levels unchanged |
| 4 | Drawing | Room, Block, Opening, Tunnel, Stairs | Room, door and tunnel in 6 scripted actions |
| 5 | Land at any angle | Land on walls and ceilings, land as a cut | The same land upright and tilted gives the same shape |
| 6 | Cover: loose rock | Loose rock, presets, solid pieces | Nothing floats; an edit changes only pieces near it; nothing reaches into a cut, opening or road; frame time on the laptop |
| 7 | Cover: ground | Soil, sand, snow and paving on tops and ledges, natural and drawn edge, curve editor | Every border kind; no stone wider than 0.5 m ends half way in the ground; edit time while dragging |
| 8 | Tree, details, assets | The same look everywhere, drop on a face | Scripted run |
| 9 | Commands and style guide | Every tool action is one command with plain values, used by buttons, tests and AI | The scripted runs use these commands |

Steps 1 and 2 touch different files and can run side by side. Step 1 changes the same files as the unfinished inspector work of your other session, so that has to be committed first.

Foliage gets its own steps. It can be designed while steps 1 to 5 are built, and it joins the cover after step 7.

## 13. Not in this design

Characters and animation get their own design. So do water, sound, streaming and enemy navigation. Navigation can later use the walkable surface that the ground layer finds anyway.
