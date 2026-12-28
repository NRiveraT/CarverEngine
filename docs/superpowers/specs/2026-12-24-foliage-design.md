# Foliage system: design

2026-12-24. Approved 2026-12-25: "dont wait for my approval, get everything done". The number from the laptop is still missing (section 3). This design replaces the [outline](2026-12-24-foliage-outline.md).

Marks: [M] measured on the desktop (RTX 4070 SUPER), [C] read or counted in the code, [E] calculated or estimated. Nothing was measured on the laptop.

## 1. What you get

Click a land, click *Meadow*, and it grows: grass and flowers first, then ferns, bushes and creepers, later trees. Carver makes the plants itself. They stand where the ground suits them and keep clear of rock, roads and doors. They bend in one wind and give way to the player. When you move a corner of the land, only the plants near it change. The laptop shows the same meadow with fewer and wider blades.

![The test meadow today](foliage-design/meadow_today.png)

*The test program today. Grass, flowers, wind and the green of the far hills come from new plant code. Trees and bushes are fixed models from a script, the yellow ball is the player. Weak spots: blades at middle distance look like flakes, hill crests look shaved, leaves are too dark.*

The test is not the design:

| Test program | Design |
|---|---|
| Blades made on the graphics card and never stored, ranked numbers, wind, giving way, light through blades, colour of the far ground | stays: 1,869 lines, plus about 100 in 13 other files [C] |
| One plant setting for the level, tied to a material name | each land has its own preset |
| Plants read their places from the finished terrain triangles | from the list of places (section 4) |
| Plants numbered on the world's grid | on the land's own grid (section 4) |
| A blade vanishes at 38 % of its height, a flower head at 32 % of its size [C] | both shrink to nothing first |
| Gusts sit at clock times speed, so they jump when the speed changes [C] | the distance travelled is added up |
| Each change rebuilds the plant ground of the whole level, 220 ms here [M] | only the 16 m pieces you touched |
| No editor, bushes, ferns, creepers, hanging grass, plants on walls, lamp light, collision or automatic checks | new |

## 2. How you use it

None of this exists yet. An action is one key press, click or drag. New counts are planned on paper [E], today's are counted in the code [C].

| Goal | Steps | Actions |
|---|---|---|
| Meadow with flowers | click the land, click *Meadow* | 2 |
| The same from an empty level | 6, drag the outline, click the height, click *Meadow* | 4 |
| Forest floor with a clearing | click the land, click *Forest floor*, 0, pick *All*, Ctrl+drag | 5 |
| One fern at one spot | 0, pick *Fern*, click | 3 |
| Overgrown ruin (step 5) | click the building, click *Overgrown*. Doors and windows stay free | 2 |
| *Today: four kinds of plants with Scatter* | *8 to 10 steps for each kind, at most 1,024 drawn at once* | *34* |

**Presets.** *Meadow*, *Forest floor*, *Grassy cliff* and *Dry canyon* first, *Overgrown* later. *Amount* lies on top. One fold below: *Height*, *Flowers*, *Wildness* (lawn to wild groups), *Colour* (fresh to dry). One fold deeper, for each kind: steepness, light, wetness, distance to edge and wall. Wind is one arrow for the level. Stylised grass uses the same numbers as natural grass, with fewer, wider and calmer blades.

- **Paint (key 9) changes the ground:** soil, path, moss, sand, snow. Plants follow by their own rules.
- **Scatter (key 0) changes only the plants.** Click: exactly one fern, bush, tree or creeper, shown before you click. With grass and flowers it is one dab. Drag: more of the chosen kind. Ctrl+drag: less, down to none. Shift+drag: back to the rules.
- Move a plant that the rules made, and it becomes your single plant. Delete it, and its spot stays empty even if you raise *Amount* later.
- The hint line explains a spot: "Grass and ferns grow here. Bushes: too steep, 48° of 40°."
- A preset, a slider drag, a stroke and a plant are one undo step each.

## 3. How many plants can the laptop draw at 30 FPS?

**Nobody knows yet.** To get the number, unpack `build/CarverTest.zip` on the laptop, plug in the charger, run `Measure.cmd` twice and send `results.txt`. The second start overwrites the first on purpose: a cool chip is faster than a warm one.

| Run, 1080p, laptop quality | Plants drawn | Narrowest blade, last blade | Desktop: whole frame, plants alone [M] | Laptop: whole frame, plants alone |
|---|---|---|---|---|
| Meadow, no plants | 0 | | 1.28 ms, 0 | open |
| Meadow, laptop preset | 26,620 | 2.3 pixels, 38 m | 1.24 ms, 0.10 ms | open |
| Meadow, full | 74,418 | 1.3 pixels, 52 m | 1.32 ms, 0.21 ms | open |
| Meadow, double | 280,214 | 0.8 pixels, 69 m | 1.56 ms, 0.55 ms | open |
| Water | | | 2.53 ms | open |
| Rock | | | 0.61 ms | open |

Times are for the graphics card: the median for the whole frame, the mean for the plants.

- **Only the whole frame counts.** Blades hide the ground, and the step that draws the ground fell from 0.64 to 0.41 ms. So the laptop preset cost nothing measurable on the desktop.
- **The desktop column must be repeated.** It is older than the program and the level in the zip, and its pictures show the cliffs without their rock texture.

**From these runs to the plant budget:**

1. **Is the run valid?** The laptop must draw as many plants as the repeated desktop run, within 1 %. The pictures in the folder `measured` must show grass and rock texture. If `results.txt` says `no` beside *Carver Vulkan backend*, or *Shaders did not get ready*, there are no runs, and I have to send a version for SDL. *Exit 24* means that loading and 150 frames took more than 15 seconds together. That says nothing about plants; the run then needs fewer frames.
2. **Free time** = 30 ms minus the frame without plants. The step from 33.3 to 30 ms is a reserve for slow frames.
3. **Plant time** = one third of the free time, for all plants together (question 1).
4. **Richness** is the one number behind amount, blade width and reach: 0.45 in the laptop preset, 1 for full, 2 for double [C]. I join the extra frame times of the three plant runs with straight lines. Where they cross the plant time, I read off the richness.
5. **Confirm.** One more laptop run with `--plant-level` at that value. Only its result enters this design: number of plants, milliseconds, narrowest blade, last metre.

If the frame takes more than 30 ms without plants, there are none until the engine is faster. If *Double* fits, the rest of the plant time is kept for bushes. If not even today's laptop preset fits, blades get wider and end sooner, and you see that picture before anything is built on it.

The number covers grass and flowers only. Bushes, ferns and creepers are measured the same way in step 4 (section 11). In the game, a controller keeps the plants inside their time. It thins distant grass in steps of at most 2 % per frame and brings it back about ten times more slowly. NVIDIA's forest sample does this for the number of plants; steering by time is our change. It never removes a trunk or a plant you placed.

## 4. Where plants grow

Your hanging grass and the cliff rocks came from two generators that did not know each other. So there is one order, and each layer reads the finished surface of the one before it.

![Two generators at the top left, one common order in the others](foliage-design/one_plan.png)

*Top left: two generators. The others: one order, test code outside the engine.*

1. **Rock and loose rock** come first.
2. **Ground** closes around the stones. A stone that rises less than 35 cm is covered, a higher one stands clearly out (test value in the tools design).
3. **The ground hands over a list of places.** Where rock sticks out there is no ground and no place, so nothing can root in a stone. A bush also needs its own width free.
4. **What leaves the ground is laid on the finished rock.** Hanging blades and creepers ask at each step how far the rock is.
5. **The drawn, stylised edge is ground, not plants.** It follows the same border, and blades start behind it.

Point 4 is only half proven. In the test, creepers felt their way down the finished rock, but hanging blades checked only their root. In the meadow nothing hangs at all:

![A cliff top in the test meadow](foliage-design/cliff_top_today.png)

### The list of places

[The tools design](2026-12-24-carver-tools-design.md#the-plants) already gives position, slope, depth of the ground, distance to the free edge and to the wall, width of the spot, the direction in which the land falls away, and paint. This has to be added:

| New value | What it is for | Looks how far |
|---|---|---|
| Kind of ground | soil, moss, sand or paving decide what grows | 0 |
| Land, and position in that land's own frame | numbering | 0 |
| How deep the edge drops, and the rock 20, 40 and 60 cm below it | hanging grass. In a test, a hole 3 m wide counted as a cliff edge | 4 m |
| How high the wall is | creepers and moss at its foot | 4 m |
| Distance to road, opening, building, water | stays free, crowns included | 4 m |
| Wetness | reeds and moss | 4 m |
| Free height, open sky | no tree in a cave. Meadow, fern or moss | 12 m |
| A second list for walls and ceilings | creepers, ruins, cave walls | as above |

**The reach is fixed on purpose.** The old values get limits too: slope 0.5 m, width of the spot 1 m (today the whole patch), edge and wall 4 m. No value looks farther than its number, so an edit cannot change plants on the other side of the map. Baked light is not used, because it changes with the sun.

### Numbered with the land

Each kind has numbered points on a 16 m square that belongs to the land. A point grows if its number is below the amount for that spot. If two plants want the same room, the bigger kind wins, then the lower number. So the order of calculation does not matter. More *Amount* moves no plant, but a new bush can take the place of a fern: 93 % stayed from half to full [M].

![Which bushes and ferns stay after an edit](foliage-design/edits.png)

*Measured outside the engine. Left the test code, right this rule. After moving the corner, nothing changed farther than 3.3 m away. All plants stay only at bottom right, where the rock pieces move too.*

This changes three things in the tools design: the list above, the sentence "Nothing else passes between the two" (plants also ask how far the rock is), and the rock pieces, which must be numbered with their land too.

## 5. How plants are made

**Grass and flowers.** Each blade is 2, 3 or 7 triangles, bent on the graphics card. The number of a blade is also its rank. With distance the highest numbers shrink away and the others get wider, so the ground stays covered. On flat ground blades hide each other. The test code already uses this: by calculation a meadow to 30 m needs 108,000 blades one pixel wide instead of 219,000 without it [E].

**Everything larger** grows once in the editor from a few numbers.

| Kind | How it grows | You set |
|---|---|---|
| Bush | branches grow towards points that fill its outline | height, width, density, leaf size |
| Fern | fronds around a centre, leaflets in pairs | number, length, arch |
| Creeper | the tip follows rock or wall, light and gravity | length, branching, hug, hang |
| Tree | like the bush, with a trunk, and buds that compete for light | height, crown, trunk, age |

Leaves are triangles, not pictures with holes. Carver draws such pictures one by one and twice per frame [C]. That triangles are faster on your laptop is not proven.

**Detail without a jump.** Leaves are stored in rank order. A far bush draws the first part of the same list with larger leaves, and a leaf has shrunk to nothing before it is left out. The distance follows from an error of one pixel.

**Far grass melts into the ground.** Between 2.5 and 13 m the ground takes the average colour of the meadow, with its light and dark tufts [C]. Blades take that colour too and sink where they end. Height is missing: the laptop preset ends at 38 m, where a full blade would still be about 6 pixels tall [E], so crests look shaved. The far ground will therefore rise by the height of the meadow. NVIDIA's forest sample does this with a height map baked by ray tracing. Our simpler version is not tested.

## 6. How they move

- **One wind for the level.** Gusts of about 27, 8 and 2 m travel over the land [C]. Clouds and fog zones have their own winds today and will follow this one.
- **Grass** bends from its root and keeps its length. A gust draws them paler, so it runs over the meadow as a band of light [C].
- **Bushes and trees** turn at trunk, branch and leaf. NVIDIA's formula needs no memory per plant: a trunk swings once in 6 to 9 seconds, a leaf in 1.2 to 1.8. Far away the movement fades out by the same kind of pixel rule as the shape.
- **The player** presses plants away. A window of 32 x 32 m around the camera remembers direction, strength and height every 12.5 cm [C]. Each cell is a damped spring, so plants swing past their rest and stay a little bent for seconds. Someone on a bridge does not bend the grass below.

## 7. How they are drawn and lit

The graphics card places, counts and draws, with nothing only recent cards have. The test ran on both renderers with the same camera: 99,812 plants on Vulkan, 99,815 on SDL [M]. The pictures were not compared point by point, because the wind stood at different moments. Blades are drawn before the ground, so hidden ground costs little.

![Grass against the sun](foliage-design/against_the_sun.png)

*Light comes through the grass. The trees use the old surface shader and stay nearly black.*

- **Leaves.** Today the back of a leaf is 3 to 4.6 times darker than its front [M]. Carver's plants light both sides. Light through a leaf is yellower and about two thirds as strong. Leaves of a round bush take the direction of the whole bush.
- **Shadows on plants.** Each blade asks the sun's shadow map itself, because the finished shadow image holds no light for surfaces turned more than 120° away from the sun [C].
- **Shadows from plants.** Grass casts none, and its dark foot is calculated. Bushes and trees cast a still shape. Moving shadows come only near the camera and only on strong computers, because today one moving object redraws whole shadow maps [C].
- **Lamps** do not light plants in the test. They will, once per blade.
- **Smooth edges without smearing.** The laptop uses SMAA 1x, which knows no earlier frames. Plants must look calm with it: no blade thinner than 3/4 pixel, blades shrink instead of blinking, nothing fades in a grainy pattern. The modes T2x and Filmic mix in earlier frames, and far blades do not report their movement to them today [C]. I will keep plants out of that mixing. They then cannot smear, but may shimmer more, and the test's code for blade movement goes. Not tested; step 1 shows both side by side.

## 8. Your own meshes and textures

Drop a file into the assets. Carver finds foot, height and trunk and makes the detail levels. Drop it on a row of the plant list, and it replaces that kind. Places, amount, paint, wind and time budget stay. A leaf picture dropped on a Carver plant becomes its leaf.

Import has to be repaired first [C]. It drops vertex colours and the second texture coordinates, where other tools store how a leaf bends. It ignores "visible from both sides", and it reads leaf shapes from a copy of 128 x 128 pixels at any distance. Plants must also not count towards the 64 models and 500,000 placed triangles of a level.

**[foliage-mass-prototype](https://github.com/koerye/foliage-mass-prototype):** its program and exports may be used, its source code and anything derived from it may not.

## 9. What is saved in the level

| Saved | Size |
|---|---|
| With the land: preset, changed sliders, pattern number, version of the rules | a few hundred bytes [E] |
| With the land: painted amount, one value per 0.5 m | at most 0.55 MB for a fully painted hectare [E] |
| With the land: single plants and emptied spots | about 120 bytes each [E] |
| With the level: wind | tiny |

Places, light, chosen plants, blades and collision are never saved. The rule version keeps old levels unchanged when rules improve. Painted amount needs new storage, because today's paint is full after 538 to 1,274 m² per level [M].

## 10. Methods and sources

| Part | Method and source | Licence | Our own |
|---|---|---|---|
| Even spread, any first part | R2 sequence, Roberts | formula | tied to the land |
| Rules for larger plants | numbered pattern: [Horizon Zero Dawn](https://www.guerrilla-games.com/media/News/Files/GDC2017_VanMuijden_GPUBasedProceduralPlacementInHorizonZeroDawn.pdf), [Kopf](https://kops.uni-konstanz.de/bitstreams/6d550d01-1478-4374-969a-ae01e45fb8a3/download) | papers | several floors, fixed reach |
| Room between plants | circles, the stronger wins: [Deussen](http://algorithmicbotany.org/papers/ecosys.sig98.pdf) | paper | fixed order |
| Blades | [Jahrmann and Wimmer](https://www.cg.tuwien.ac.at/research/publications/2017/JAHRMANN-2017-RRTG/JAHRMANN-2017-RRTG-draft.pdf) | paper | arc, shapes, hanging blades |
| Fewer and wider | [Pixar](https://web.archive.org/web/2016id_/http://graphics.pixar.com/library/StochasticPruning/paper.pdf) | paper | rule by angle of view |
| Bush and tree | [Runions](http://algorithmicbotany.org/papers/colonization.egwnp2007.pdf), [Pałubicki](http://algorithmicbotany.org/papers/selforg.sig2009.pdf) | papers | code |
| Creeper | [Hädrich](https://www.cs.purdue.edu/homes/bbenes/papers/Haedrich2017EG.pdf) | paper | on Carver's rock |
| Branch and movement detail, budget controller, far heights | [NVIDIA forest sample](https://github.com/nvpro-samples/vk_forest_ray_tracing) | Apache 2.0, notice ships along | versions without ray tracing |
| Giving way | damped spring per cell, as in NVIDIA's wind grid | idea only | code, runs in the test |
| Gusts, colour of far ground | moving noise, meadow average | none needed | code, runs in the test |
| Length, light through leaves | [Crysis, GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-16-vegetation-procedural-animation-and-shading-crysis) | text | shader |
| Round masses | [Luft](https://kops.uni-konstanz.de/server/api/core/bitstreams/80b5e354-bffb-42be-8d48-04a96562c7b9/content) | paper | code |
| Far leaf shapes | [Castaño](http://the-witness.net/news/2010/09/computing-alpha-mipmaps/) | article | code |
| Simpler trunks, smooth edges | meshoptimizer, SMAA, both already in Carver | MIT | nothing |

From papers only the method is used, no code. Public guides gave ideas, but no code and no wording.

## 11. Steps

**Basis for the hours:** the plant code of the test and its level script, 2,184 lines, took 2 h 41 min from the first file to the last fix, with builds and pictures (read from file times). That is about 800 lines an hour. I count half that speed, because checks, both renderers and your existing levels come on top. Lines are estimates. The hours are my working time, and your part is to try each step.

| | Step | What you can try | New lines, hours | A check fails if |
|---|---|---|---|---|
| 0 | Laptop number | `Measure.cmd` | script exists, run open | a run is not valid (section 3) |
| 1 | Meadow in Carver | pick *Meadow* in the details of a land in BobOmbBattlefield and walk through it. Smoothing side by side | 600, 1.5 h | the same level gives other plants; a blade vanishes before it reached zero height; a level without plants changes |
| 2 | Places and rules | move a corner, lift the land, draw a road | 900, 2.3 h | a plant changes beyond the reach; one stands in a cut, opening, road or building, or more than 2 cm off its ground |
| 3 | Editor | meadow in 2 actions, clearing in 5 | 1,000, 2.5 h | a scripted path needs more actions; undo gives other plants |
| 4 | Ferns, bushes, creepers | walk around a bush against the sun. Second laptop run | 1,200, 3 h | the back of a leaf is more than 1.5 times darker than its front; brightness or covered area changes by more than 5 % with the detail level |
| 5 | Cliffs and ruins | hanging grass, ledges, ivy on a wall | 600, 1.5 h | a plant is more than 2 cm inside rock |
| 6 | Your own meshes | drop a fern export on the row *Fern* | 700, 1.8 h | places change with the mesh; far leaves lose more than 5 % of their cover |
| 7 | Trees | a small wood. Trunks are solid. Third laptop run | 900, 2.3 h | a trunk stands elsewhere than step 2 reserved it |

In all about 5,900 lines and 15 hours, 7 at the test's speed. Steps 1 and 2 work on plain land today. Step 3 needs the new tool bar (level tools step 1), which waits for your go. Step 5 needs their cover (step 7) and walls with an identity (step 3). The check limits are proposals.

## 12. What is not solved

- **The laptop:** no number, graphics chip unknown.
- **Hanging grass** along real rock was never built.
- **Not tested:** tilted land, two lands side by side, openings and buildings, plants on walls, the raised far ground. Nobody has checked whether the 16 m pattern shows, or whether laptop and desktop choose the same bushes.
- **Forests to the horizon** need flat cards for leaf clusters (NVIDIA's way) or pictures of trees and groups. Not designed. They come after step 7.
- **The controller** needs timers on the graphics card. Without them the preset stays fixed.
- **Not planned here:** hiding in tall grass, sound, cutting, burning.

## 13. Decided

You said not to wait, so my recommendations apply. Each one can still be changed.

1. Plants may take one third of the free time on the laptop.
2. The places of trees are reserved early, their shapes come last.
3. Natural grass comes first. Stylised grass is a preset of the same numbers.
