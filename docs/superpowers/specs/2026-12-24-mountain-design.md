# Mountains and erosion: design

2026-12-24. Approved 2026-12-25: "dont wait for my approval, get everything done". Only test code exists, in private copies of Carver. The two editor pictures are mockups over real engine renders. All other pictures of land are real renders of the test code.

**What is not good yet:**

- **Most pictures keep your lines only roughly.** At the 35 drawn crest points of the alpine land, the ground misses the drawn height by 6.3 m on average and 26 m at worst. The published method (Hnaidi 2010) brings this to 0.3 m and 1.5 m. I tried it last, so only the small mountain in section 2 shows it. Rock beside a crest can still stand higher than the crest.
- **Close up, the mountains are too smooth.** Rock walls look fluted, and scree is an even surface without stones. Section 6 has a new plan for that, but no picture yet. The cover it builds on was only tested on one cliff 13 m high, never on a mountain. The rock texture looks like crazy paving, for example at the lower right of the large alpine picture.
- **The small dark holes in the pictures are found and repaired, but only in the test build.** They were wrong shadows, not holes. Carver draws distant rock from a coarser copy, which can lie up to one pixel below the real rock, about 30 cm at 200 m. The sun check allowed only 3 cm, so the rock shaded itself. Your current Carver has the same fault. The large pictures below were made before the repair.
- **I show no canyon.** Its ledges are weak, and it was not looked at again after the repair.
- **From far away** some gullies at the foot run too parallel, and the square edge of the land is visible.
- **The rock does not add up.** Erosion cut 0.79 million m³ and laid down 1.02 million, more than there was. How much leaves over the edge was not measured.
- **10 to 11 % of the loose rock is steeper than 38 degrees** on the alpine land, 28 % in the canyon. Real scree stays below that.
- **Rivers.** Real ones have a value of 0.3 to 0.7 for how fast they get flatter downstream. The alpine land in the pictures has 0.26, the hills 0.78. With the drawn heights held it is 0.46, but two small pits remain.
- **Nothing was measured on your laptop.** All times are from the desktop.

![Today's mountain with the wrong shadows, and the same view after the repair](mountain-design/dark_holes.png)

## Goal

![Today's mountain and the new one, same size, light and cameras](mountain-design/compare.png)

| | Today | Goal |
|---|---|---|
| Shape | one straight ridge, always in the middle | crests, spurs and rivers where you draw them |
| Erosion | each landmass alone, and the cut rock vanishes | one water system over the whole land, and the rock settles in the valley |
| Steep rock | smooth, no overhangs | ledges, blocks and overhangs you can cut |
| Detail | at most 257 × 257 height points for a mountain | 1024 × 1024 tested in the engine |
| Things you built | not considered | stay exactly where they are |

## 1. What you see first

![Mockup: drawing a crest and a river](mountain-design/draw_crest.png)

Double-click a mountain. The level tools become its seven tools, and Esc goes back.

- **Crest:** click points and drag them up or down. The land keeps the line and its heights. Only lines from the generator may wander.
- **River:** click points from the mouth upward. The valley forms around it.
- **The file** on the right is the mountain. Drag a point and the blue line changes. Change the line and the point moves.

![Mockup: the erosion brush with a protected flat and road](mountain-design/erode_brush.png)

- **Erode, Deposit, Protect** are brushes. The light lines show where the water will run.
- **Green** stays fixed. Everything you built is green without any action from you.
- **White** is the border of the edit. Nothing changes outside it, neither height nor material.

## 2. From nothing to a mountain you can walk on

| | You | Actions | The computer |
|---|---|---|---|
| 1 | *Land*, pick *Alpine*, click on the ground | 3 | a rough shape at once |
| 2 | drag the peak higher | 1 | the rough shape follows |
| 3 | *Crest*: draw a spur down from the main crest | 5 | the same |
| 4 | *River*: draw the valley | 6 | the same |
| 5 | nothing, you can go on working | 0 | erosion in 13 to 20 s, then about 1.3 s to build the rock |
| 6 | Play, hold W | 2 | |
| | **1 to 2 minutes** (estimate) | **17**, or 5 with the preset alone | |

- **While you drag** you see main valleys and crests, without gullies or scree. The calculation takes 0.13 to 0.3 s. Drawing it live is not built.
- **After you let go**, a first eroded version takes about 3.5 s and the final one 13 to 20 s. Every edit solves the whole land again, even if only a small part is kept.

These times are from the test program, for 512 × 512 m.

![Three real renders of the test code](mountain-design/result.png)

These lands came from two text files, without any work by hand. They use voxels of 1 m.

![A mountain of 160 m, before and after the drawn heights were held](mountain-design/small.png)

This one is 160 m wide and 41 m high, closer to your levels, with the usual voxels of 0.5 m. **Erosion treats every land as if it were 10 km wide.** So a small mountain is a scale model of a whole range, with small valleys. A value *Feature size* should let you choose, but it is not built.

## 3. Lines, generator and presets

There is only one kind of thing: **lines and values**. Everything else makes them.

- **A preset** is a starting set. *Alpine* is 10 crests, 1 river and 6 values. After the click it is yours.
- **Lay out a range** draws crests and rivers inside an outline. It lets the river network grow from the edge inward, and crests lie between the valleys. You can drag them. Not built yet.
- **Your own** land can be saved as a preset.

## 4. Erosion

Water runs over the whole land, from every crest to the edge. Rivers cut, steep rock breaks off, loose rock slides and settles. Two mountains drawn on one land share their valley.

Five sliders decide the look:

| Slider | In the file | What it does |
|---|---|---|
| Rain | `water` | how deep the streams cut |
| Crumble | `scree` | how much steep rock breaks off and slides |
| Settle | `settle` | how much stays on slopes and valley floors |
| Patchy | `patchy` | how much the hardness changes from place to place, so that no two spurs are alike |
| Layers | `bands` | how strongly hard layers stand out as ledges |

Layer thickness, tilt, wander, roundness and seed are one fold below. Thickness and tilt will come from the list of section 6. The names in the file will be made the same as on the sliders.

**Fine gullies by formula** come on top, for detail smaller than the stored heights. They go down to about 1 m with voxels of 0.5 m, and stay coarser with larger ones. A first version with our own numbers ran on a copy of your AlpineStudy, but not on the new land.

**Brushes** run the same erosion only under the brush. They are stored as "more rain here" or "more sediment here", so they survive when you change a line. No brush is built yet.

**The check** says in words what is wrong: a pit without a way out, a river that runs uphill, scree that is too steep. On the alpine land in the pictures the test program found no pits and no uphill river.

## 5. What stays fixed, and how far an edit reaches

![What moves after one crest point was dragged 10 m](mountain-design/reach.png)

Orange is everything that moved by more than 10 cm, after I dragged one point of the main crest by 10 m.

| | Whole land solved again | Kept inside 120 m |
|---|---|---|
| Moved more than 10 cm | 54.8 % | 12.7 % |
| Moved more than 1 m | 16.3 % | 6.7 % |
| Farthest change | 353 m | 117 m |
| Flat and road, 5,679 points | 0 moved | 0 moved |

Inside the circle the ground moved by up to 22 m, more than the 10 m of the drag.

- **Built things win.** Rooms, buildings, roads, flats and cave entrances fix the ground below them, with a rim around it. Flats and roads are tested, the others are not. The pieces on the walls (section 6) must keep clear of them too, which is not tested either. Loose objects such as barrels will be set down again on the new ground, and sculpt strokes will move with it.
- **An edit stays near you.** The version in the picture kept only the heights: scree appeared or vanished far away, and the border left closed pits. A second version also keeps the four maps of section 8 and fills the pits. In one test, heights and maps outside the circle were the same to the last bit, and no pit was added.
- **The price:** a river below the edit does not adapt. *Erode all again* solves the whole land when you want that, and built things stay fixed even then.
- **Caves** stay at their place. If a valley cuts close to one, Carver warns you instead of opening it.

## 6. Hard rock, ledges and overhangs

**Decided 2026-12-25:** the broken shapes belong into Carver's solid rock with 25 cm voxels, made from a rock set that also gives the texture. The [rock design](2026-12-25-rock-design.md) has the pictures, the numbers and the method. It replaces my first try (blocks carved by formulas, which looked like soft boxes) and the plan to make the near rock as a mesh of its own.

![Relief in 25 cm voxels, the same rock set drawn on top](rock-design/cliff_voxel.jpg)

Erosion makes the large form: buttresses, gullies and long ledges. The rock set makes everything smaller. The rules below stay the measure for both.

### Rules for the look

| | Rule | Taken from |
|---|---|---|
| 1 | **Large shapes first.** With every piece switched off, the wall already has buttresses, recesses and ledges. | [advice of environment artists](https://80.lv/articles/how-to-build-an-atmospheric-environment-using-zbrush-unreal-engine-substance-3d) |
| 2 | **Few directions.** All layers share one tilt. Upright cracks run in two directions, nearly at right angles. The large ones go through the whole wall. The rock is softer along them, so gullies follow them. | [cracks in rock](https://en.wikipedia.org/wiki/Joint_%28geology%29) |
| 3 | **Uneven gaps.** Many cracks lie close together, few far apart. | [Priest and Hudson 1976](https://www.scribd.com/document/716692199/Priest-S-Hudson-J-1976), measured in three tunnels |
| 4 | **Calm faces and broken zones.** Thick layers break into large upright slabs, thin layers into small pieces. Small pieces also lie along large cracks and at the foot, and nowhere else. At least half of the wall stays calm (my start value). | [cracks in rock](https://en.wikipedia.org/wiki/Joint_%28geology%29), and [El Capitan](https://www.nps.gov/yose/learn/nature/geology.htm), a bold wall with few cracks |
| 5 | **Hard layers stand out, soft ones step back.** This makes the long ledge and the dark gap below it. | [Grand Canyon](https://www.nps.gov/grca/learn/nature/geologicformations.htm) |
| 6 | **A slab is missing only where it could fall out.** Once it is gone, its neighbours can follow, so whole groups are missing. They lie at the foot. | [block theory](https://web.unica.it/static/resources/cms/documents/BlocktheoryanditsapplicationGoodman1995.pdf), Goodman and Shi 1985 |
| 7 | **Loose rock has a source.** It lies in cones below gullies and missing slabs, at most 38 degrees steep, with the largest stones at the bottom. At a low cliff they stay near the wall, as in the tools design. Everywhere else the grass reaches the wall. | [scree](https://en.wikipedia.org/wiki/Scree) |
| 8 | **Sharp but chipped edges.** Corners wear first, then edges, then faces. Only some rock, such as granite, gets really round. | [round weathering](https://en.wikipedia.org/wiki/Spheroidal_weathering) |
| 9 | **The texture follows the layers.** Fine lines run parallel to the ledges, and every layer has its own shade. | your picture, and Far Cry 5 for the shades |

### Overhangs and openings

- **Below a hard layer** the soft rock steps back by up to 3 m (start value). This happens in the solid rock, so you can stand under it. It never happens below a road, a flat or a building.
- **Where a slab fell out,** a small roof is left. The cover makes it.
- **Arches and caves** you cut with the normal tools.
- **An opening gets one new setting.** *Natural* takes away whole slabs at its rim, and the broken rock goes on inside. *Clean* cuts straight through, for a door or a mine.

### From near to far

One hierarchy of triangle clusters for all rock removes what nobody can see. In the distance the large form stays, with the shades of its layers.

## 7. Where each part comes from

You asked for canonical methods instead of reinventing them. *Ported* means rewritten from the authors' own code, with its notice. *Paper* means written from the paper. *Formula* means a well-known formula, without reading the original paper for this work. *Planned* means not tried yet.

| Part | Published method | Licence of the code | How | What is our own, and why |
|---|---|---|---|---|
| Drawn heights held | [Hnaidi and others 2010](https://perso.liris.cnrs.fr/egalin/Articles/2010-terrain.pdf) | none used | paper | fixed heights only, not his slopes beside a line. Used for the small mountain |
| Rough heights between lines | Gortler and others 1996 (pull and push) | none used | formula | Hnaidi's method should replace it. My one try of that gave stepped walls |
| Mountain shape from rivers | [Steer 2021](https://doi.org/10.5194/esurf-9-1239-2021), [Saleve](https://github.com/philippesteer/Saleve) | MIT | paper | water splits over several neighbours, because one gives straight lines on a grid. A term for slopes near the crest, because rivers alone do not shape them. In the canyon a plain cut at plateau height |
| Age of the land, for canyons | [Tzathas and others 2024](https://diglib.eg.org/handle/10.1111/cgf15033) | not checked | planned | should replace that cut. Paper not obtained yet |
| Drawn height becomes uplift | Perron and Royden 2013 | none used | formula | turned around: the paper starts from the uplift, you start from the height |
| Every place drains | [Barnes and others 2014](https://arxiv.org/abs/1511.04463) | none used | paper | only pits below 1.5 m are filled |
| Water flow | Freeman 1991 | none used | formula | crests take no water from their sides |
| **Rivers, slides, deposits, more detail** | Schott and others 2024, [Multi-scale Erosion](https://github.com/H-Schott/MultiScaleErosion) | MIT | **ported** | runs on the processor. Hard and soft layers, which the released code lacks: hard rock may stand 3 times as steep, soft rock 0.6 times. The alpine land uses 60 % of its river steps, set by eye |
| Lines pushed up again during erosion | idea: Schott and others 2023, [paper](https://hal.science/hal-04049125v1), [code](https://github.com/H-Schott/StreamPowerErosion) | MIT | **own** | their code adds a given uplift, ours works out the missing height. I had only the code. The paper must be read before step 2 |
| Loose rock at its rest angle | Musgrave and others 1989, Beneš and Forsbach 2001 | none used | formula | nothing |
| **Rock that adds up, scree not too steep** | [Jain, Benes and Cordonnier 2024](https://doi.org/10.1145/3658213) | not checked, the page blocks automatic reading | planned, first choice | separate layers for rock, sediment and debris. Second choice: [Hergarten 2020](https://doi.org/10.5194/esurf-8-841-2020) |
| Large ledges in the erosion | none found that fits, but the search was not complete | | own | solving with layers directly gave lumps |
| **Pieces of the wall** | cliff tool of Far Cry 5, [notes on the talk of 2018](https://christianjmills.com/posts/procedural-tools-far-cry-5-notes/) | not public | own, same idea | theirs cuts tilted layers and pushes them out by different amounts. Ours also cuts the layers into pieces, belongs to the land and follows every edit |
| Gaps between cracks | [Priest and Hudson 1976](https://www.scribd.com/document/716692199/Priest-S-Hudson-J-1976) | none used | planned, formula | nothing. Only the summary was read |
| Which slab may fall | Goodman and Shi 1985, [block theory](https://web.unica.it/static/resources/cms/documents/BlocktheoryanditsapplicationGoodman1995.pdf) | none used | planned | replaces a rule of our own. Only summaries were read, because the linked text is a scan |
| Worn edges | [Beardall and others 2007](https://diglib.eg.org/handle/10.2312/NPH.NPH07.007-014), [Jones and others 2010](https://scholarsarchive.byu.edu/facpub/110) | not checked | planned | only the summaries were read |
| Blocks in the solid rock | Paris and others 2020, [Rock-fracturing](https://github.com/aparis69/Rock-fracturing) | MIT | ported, then **dropped** | in our voxels the blocks look like soft boxes |
| Undercuts below hard layers | Paris and others 2019, [paper](https://people.cs.uct.ac.za/~jgain/wp-content/papercite-data/pdf/paris2019.pdf), [code](https://github.com/aparis69/Implicit-Volumetric-Terrains) | MIT | ported | takes the layers from the list in section 6. Today they repeat without one |
| Piles of fallen rock | Peytavie and others 2009 is the standard | none used | planned | the cover only scatters single stones so far, by a rule of our own |
| Fine gullies | [Johansen 2026](https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html) | Mozilla | written from a description | our numbers, to be replaced by the published ones |
| Laying out a range | [Génevaux and others 2013](https://www.cs.purdue.edu/cgvlab/www/resources/papers/Genevaux-ACM_Trans_Graph-2013-Terrain_Generation_Using_Procedural_Models_Based_on_Hydrology.pdf) | none used | planned | |
| Lakes | [Cordonnier and others 2019](https://doi.org/10.5194/esurf-7-549-2019) | GPL, not used | planned, from the paper | |
| Winding rivers | Paris and others 2023, [paper](https://hal.science/hal-04227965), [code](https://github.com/aparis69/Meandering-rivers) | MIT | planned | |

Names without a link: none was checked today. The search for patents was short and is no clearance.

## 8. What the results give to the rest

Erosion leaves four maps: how much water passes, how thick the loose layer is, how much was worn away, and the height above the nearest stream.

| | Uses | State |
|---|---|---|
| Materials | rock where it is steep, scree where loose rock lies, grass where it is flat or damp | works in the pictures |
| Grass | grows where the grass material is | works in the pictures |
| Trees | deep ground, not in streams or fresh scree, up to about 35 degrees (my judgement, no source found) | for the foliage design |
| Streams and wet rock | much water passes | only the ground is there. Sloping water needs new geometry in the water work |
| Snow | today height and steepness; new: more in hollows | the new part is not built |
| Loose rock | the cover puts it where the loose layer is thick, with the largest stones at the bottom | not built. The cover was tested without this map |
| Sound | stream or wind at a place | Carver has no sound yet |

## 9. One text file for you and an AI

This is part of the real file behind the alpine pictures. The whole file has 24 lines and 925 bytes.

```text
# alpine massif: x runs right, y runs down in the shaded picture, metres
size 512
points 1024
crest 236 176 134  228 214 98  242 252 66  236 286 34
crest 318 176 120  332 222 82  326 262 50
river 500 330 1  430 338 3  370 326 6  310 342 9  250 330 12  190 344 15  136 330 20
flat 285 312 12.5 13
patchy 1.8
water .6
bands .7
```

Three numbers are one point: right, down, height. The spur in the first mockup is the second `crest` line. *"Make the east summit 20 m lower"* means changing the points that say 120 to 100.

The editor saves when you let go of the mouse, which is one step for Undo. It loads again when the file changed outside. A command (name is a proposal) runs the same erosion and the same check: `--land alpine.land.txt`.

## 10. What is stored

| | Size | |
|---|---|---|
| Lines and values | about 1 KB | text, beside the level |
| Heights, 1024 × 1024 | about 1 MB | packed; measured on artificial noise, not on this land |
| Four maps | up to 4 MB | calculated, before packing |
| One brush stroke in Undo | about 40 KB | estimate |

- **The result is stored, not only the recipe.** A level looks the same on every computer, and opening it never waits for erosion.
- **It is cut into tiles.** An edit saves and rebuilds only the tiles it touched. The test still writes one 21 MB file.
- **Old levels stay as they are.** A landmass without lines uses the old code. All 20 levels must give the same triangles.

## 11. What it costs

| Desktop, 512 × 512 m | Today's mountain | New land |
|---|---|---|
| Graphics per frame, 1280 × 720, middle value of three runs | 0.62 ms | 0.98 ms |
| Average, with slow frames | 0.65 ms | 1.6 to 1.9 ms |
| Triangles drawn | 256,000 | 887,000 |
| Erosion, all 32 threads / one thread | | 13 to 20 s, once 31 s / 111 s |
| Erosion with 2048 × 2048 points | | 69 s |

- **At 1080p there is no number for the new land.** The automatic run stops at its graphics memory limit. Today's mountain takes 1.09 ms.
- **The laptop is not measured.** The game needs only the finished land there. Erosion itself will take longer than on this desktop. The test code also needs AVX2, a set of fast processor instructions. Carver does not require that today and your laptop was not checked, so step 1 adds a plain path with the same result.
- **Size is the real limit.** 512 m with voxels of 1 m only just fits the memory limit of automatic runs. With the usual 0.5 m it does not (estimate). So near rock needs fine voxels and distant rock coarse ones.
- **Heavily sculpted rock builds too slowly.** One piece of your AlpineStudy, with all its sculpt strokes, took 11 s in the test, without any broken rock.
- **The 1024 m limit** of a landmass and the 257 points go away. Carver shows the memory a land needs instead.

## 12. Three ways to do it

| | Looks right from far | You can draw it | Built things stay | Main problem |
|---|---|---|---|---|
| Formula only | gullies stop on the slope and never join a river | yes | only if frozen | no valleys, no sediment |
| Heights from Gaea, Houdini or World Machine | yes | in the other program | no, each import replaces everything | another program for every change |
| **Real erosion, stored with the level** | **yes** | **yes** | **yes** | **the most work** |

**I recommend the last one.** The other two become parts of it: the formula for fine gullies, and an import of foreign heights that you can go on editing with the brushes.

## 13. What the engine needs

S is up to 300 lines, M up to 1,500, L more. All sizes are estimates.

| Step | Part | Size |
|---|---|---|
| 1 | Land from stored heights, bounds, materials from the maps (167 lines exist in the test) | S |
| 1 | The solver as a part of Carver (exists as a test program), a plain path without AVX2, the command with the check | M |
| 1 | The repair of the dark holes (done in the test build). The rock texture, *Feature size*, and the edge of the land | S |
| 1 | Rock that adds up and scree at its angle, after Jain 2024 | M |
| 2 | Tools Crest and River, held heights, handles, presets, file loads again | L |
| 2 | Preview while dragging: its own way to draw the rough heights | M |
| 2 | Tiles: save, Undo, recovery, rebuild only what changed. Fixed ground, limited edits, objects and sculpt strokes that follow, cave warning | L |
| 3 | One list of layers and cracks for erosion, solid rock and cover | S |
| 3 | Ledges and undercuts in the solid rock, softer rock along the large cracks | M |
| 3 | The rules of section 6 in the cover: upright slabs, larger pieces, calm and broken zones, missing slabs, cones of loose rock, natural openings | M |
| 3 | Fewer pieces with distance | M |
| 3 | Fine gullies with the published numbers | S |
| 3 | Coarser voxels for distant rock | L |
| 4 | Three brushes, erosion under a brush | M |
| 5 | Lay out a range, import of heights | M, S |
| 6 | Maps for trees, streams, snow and stones; lakes that stay lakes | M |

## 14. Order of work

What shows most comes first. "Tools 1" means step 1 of the tools design.

| | Step | What you can try | How it is checked | When |
|---|---|---|---|---|
| 1 | Proof | Walk through the alpine land, the hills and a small mountain. Change a number in the file and walk again | 20 levels unchanged. No dark holes. Cut rock equals settled rock plus what left the land, within 1 %. Under 1 % of the scree above 38 degrees. Laptop number. **You like the mountains** | now, but not at the same time as Tools 2, which changes the same files |
| 2 | Draw | The first mockup for real | A mountain in 17 scripted actions. The crest is within 1 m of its line and 1.5 m of its height, and no rock beside it is higher. Outside an edit, heights and materials are the same to the last bit, and there is no new pit. Flat, road, room and cave stay; objects and sculpt strokes follow. Shape follows the mouse in under 0.3 s | after Tools 1; uses the drawing of Tools 4 |
| 3 | Rock | First one test wall after your picture. Then upright slabs, long ledges and overhangs on your mountain, a natural tunnel through them, and sculpting on them | **You like the wall.** Nothing floats, an edit rebuilds under 1 s, and no piece enters a road, room, flat or clean opening. Ledges line up from far and near. Laptop number | after Tools 2 and 3, together with Tools 6, the rock of the cover |
| 4 | Brushes | The second mockup for real | Nothing moves outside the border, and the rock still adds up | after step 2 |
| 5 | Ranges | Draw an outline, get a range, drag its peaks | Ten ranges without a pit or an uphill river | after step 2 |
| 6 | Feeding | Streams, stones and trees where they belong | No tree in a stream, no grass on fresh scree | with Tools 7, foliage and water |

If you do not like step 1, the plan stops there and the look comes first. The land code of step 1 is in the test build, together with the water, the grass and the new rock edges. All 611 engine tests and 131 terrain tests pass there. The cover and the rock of step 3 are not in it. Nothing was tried on your working folder.

## 15. Not in this design

- **Later:** joining two separate lands, turning an old mountain into lines, glaciers, dunes, coasts, waterfalls, roads that find their own way.
- **Left out:** erosion while the game runs, and erosion on land that hangs from walls or ceilings. Water needs an up and a down.
- **Own design:** water surfaces, foliage, sound.
- **From NVIDIA's papers, for the rock material:** a second rock for layers, colour that changes over the size of a cliff, and a way to hide the repetition of a texture. All three run on any graphics card. They fit step 1, together with the rock texture. Their ray tracing needs an NVIDIA card and is left out.

## 16. Decided

You said not to wait, so my recommendations apply. Each one can still be changed.

1. The largest mountain level is 512 × 512 m in the first version.
2. The first rock set comes from a free scan of Poly Haven. Your own faces can replace it with the same tool.
3. An edit stays near the mouse. *Erode all again* solves the whole land.
