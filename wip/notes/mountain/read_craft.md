## Mountain and erosion craft: research report

**How far to trust each line**
- **[R]** means I opened the page or paper and read the relevant part.
- **[S]** means I only saw a search summary. Check it before building on it.
- **[E]** is my own judgement or estimate.

I ran no engine and measured nothing. All timings below are other people's, on their hardware. None is a laptop number.

**Gaps first**
- I found very little published about mountains in shipped games.
- I found no sourced slope limit for grass or trees.
- The patent search was shallow.
- I did not get the Tzathas 2024 or Schott 2023 full texts.

### 0. What this means for Carver (all [E])

1. **Biggest visible gain for least work:** fine gullies by formula (step 4). It needs no simulation and works on top of today's heights. It does not fix the single straight ridge.
2. **Next:** drawn crest lines and river beds, then erosion over all connected land with sediment that stays.
3. **Last:** 3D rock layers and overhangs. This is what shows most at eye height, but it needs the rock field, not just heights.
4. **Keeping a finished valley still** is a design rule, not a solver feature:
   - Treat built footprints and protected paint as fixed heights inside the solver.
   - Water may still flow through them.
   - Save the eroded result. Recompute only when asked, and only inside the edited area plus a blend ring.
   - Check: heights under every built footprint are bit-identical before and after any mountain edit.

### 1. How people make mountains in other tools

| Tool | Steps | Controls that decide the look | Handed on |
|---|---|---|---|
| Gaea | Shape, then several erosion passes, then masks and colour | Feature scale, duration, rock softness, strength, downcutting, base level | Wear, deposits, flow |
| Houdini | Noise, then erode, then stack passes with distortion between | Feature size, spread (sediment amount), flow force | Sediment, debris, flow, flow direction |
| World Machine | Node graph around one erosion device | Not checked | Wear, flow, deposition [S] |
| World Creator | Real-time brushes, erosion filters, simulations | Not checked | Erosion, sediment, flow, snow, water maps |
| Unreal | Sculpt, then erosion brushes; or import from the tools above | Strength, rain, sediment cap, height threshold [S] | Height and paint layers |
| Blender A.N.T. | Noise mesh, then a separate eroder [S] | Noise settings | Slope weights [S] |

- **Gaea [R]** ([guide](https://docs.quadspinner.com/Guide/Using-Gaea/Erosion.html), [reference](https://docs.quadspinner.com/Reference/Erosion/Erosion.html)):
  - The docs show three passes: a selective one, a strong downcutting one, then a default one to smooth texture.
  - A mask can steer rainfall or softness while material still travels outside it.
  - The docs warn that the Flow map "tends to look artificial" for texturing.
  - Repeatable results need a slower single-core mode.
  - They claim the big features match from 512 preview to 8K build, but say [some shapes may change across several nodes](https://docs.quadspinner.com/Guide/Using-Gaea/Resolutions.html).
- **Houdini [R]** ([docs](https://www.sidefx.com/docs/houdini/heightfields/erosion.html)):
  - Every erosion setting takes a mask, which is how rock hardness is faked.
  - Big features come first, detail later.
  - Quality depends on grid resolution.
  - Lower flow force and spread keep terraces.
- **Unreal [R]:** [edit layers](https://dev.epicgames.com/documentation/unreal-engine/landscape-edit-layers-in-unreal-engine) keep hand edits separate and lockable. Its [hydro erosion](https://dev.epicgames.com/documentation/unreal-engine/landscape-hydroerosion-tool-in-unreal-engine) is a brush [S].
- **World Creator [R, vendor page]:** [features](https://www.bitethebytes.com/products/world-creator/features).

**What annoys users**
- **Resolution changes the result.** World Machine's erosion is called its most resolution-dependent device. The usual advice is to erode at one fixed resolution ([forum](https://forum.world-machine.com/t/how-to-mitigate-resolution-dependencies/6424)) [S].
- **Rivers fill with sediment and vanish**, so people mask them off ([forum](https://forum.world-machine.com/t/how-to-mitigate-resolution-dependencies/6424)) [S].
- **Placed objects do not follow changed ground** after a reimport ([example](https://www.github.com/dreadpon/godot_spatial_gardener/issues/46), [another](https://sidefx.com/forum/post/223150)) [S]. These are single reports, not a survey.
- **A finished valley moving again:** I found no tool that promises it will not. [E] Global simulation makes this hard, which is Carver's opening.

### 2. Methods, inputs, results, published cost

| Method | In, then out | Published cost | Use for Carver [E] |
|---|---|---|---|
| [Cordonnier 2016](https://www.cs.purdue.edu/homes/bbenes/papers/Cordonier16CGF.pdf): uplift and river erosion on a point graph, lakes handled [R] | Painted uplift → ridges, river network | CPU i7 3 GHz. 10k points: 6.4 s to settle. 90k: 78 s. 160k: 252 s | The base theory. Too slow as published |
| [Schott 2023](https://doi.org/10.1145/3592787): the same, interactive on a graphics card, with copy, warp, and point and curve height constraints ([abstract](https://api.crossref.org/works/10.1145%2F3592787) [R]) | Uplift and constraints → terrain | 1024²: 0.8 ms per step, about 9 s total [S]. Card unknown | The closest match to "draw it" |
| [Schott 2024](https://www.cs.purdue.edu/homes/bbenes/papers/Arymaan24ToG.pdf): river, debris-flow and deposit erosion across scales [R] | Coarse terrain → detailed terrain, layers for rock, sediment, debris, water | 1024², 1600 steps: 32 s on an RTX A6000 (PyTorch). Lake routing 1.8 ms vs 500 ms on CPU | Best model for slopes and fans |
| [FastFlow 2024](https://people.cs.uct.ac.za/~Jgain/wp-content/papercite-data/pdf/jain2024.pdf): water routing on the graphics card [R] | Heights → drainage area | 5x faster routing and 34 to 52x faster lake routing than earlier work at 1024². A6000 | The part that makes rivers live |
| [Tzathas 2024](https://diglib.eg.org/handle/10.1111/cgf15033): river erosion solved directly, not stepped [S] | Uplift and age → terrain, with slides and hill slopes | Not obtained | Attractive "age" slider. Read the paper first |
| [Mei 2007](http://www-evasion.imag.fr/Publications/2007/MDH07/FastErosion_PG07.pdf): shallow water through virtual pipes [R] | Heights, rain → gullies, deposits, water | GeForce 8800 GTX. Simulation per step: 6.7 ms at 1024², 22.9 ms at 2048². Authors note trouble on flat land | Erode and deposit brushes |
| [Stava 2008](https://www.cs.purdue.edu/cgvlab/www/resources/papers/Stava-2008-Interactive_Terrain_Modeling_Using_Hydraulic_Erosion.pdf): the same with material layers and bank slip [R] | Layered heights → eroded layers | 8800 GTX, 1024², total per step: 14 ms (1 layer), 29 ms (4 layers) | Hard and soft layers in 2.5D |
| [Beyer 2015](https://ardordeosis.github.io/implementation-of-a-method-for-hydraulic-erosion/thesis-beyer.pdf): water droplets [R] | Heights → ravines. Controls: inertia, capacity, erosion radius | 1024², 100k drops: 41 s (hardware not noted here) | Easy brush. Radius 1 gives needle ravines |
| [Cordonnier 2023](https://www.cs.purdue.edu/homes/bbenes/papers/Cordonnier23ToG.pdf): glaciers [R] | Mountains → U-shaped valleys, hanging valleys, lakes | Under 5 minutes for 16 × 16 km | Later, as a preset |
| [Hnaidi 2010](https://perso.liris.cnrs.fr/egalin/Articles/2010-terrain.pdf): terrain from drawn curves by diffusion [R] | Ridge, river, cliff curves → heights | 0.27 s at 1024², GeForce 8800 | Live preview while drawing |
| [Gain 2009](https://pubs.cs.uct.ac.za/id/eprint/516/1/terrsketch.pdf): drawn silhouettes and boundaries [R] | Strokes → deformed terrain | 512² under 2.3 s, one CPU core at 2.33 GHz | Draw the skyline from a viewpoint |
| [Genevaux 2013](https://www.cs.purdue.edu/cgvlab/www/resources/papers/Genevaux-ACM_Trans_Graph-2013-Terrain_Generation_Using_Procedural_Models_Based_on_Hydrology.pdf): grow the river network first [R] | Outline, river mouths → rivers, then land | Network in about 0.1 to 5 s, mesh about 1 s. Rivers only branch upstream, so no deltas | The range generator that outputs editable lines |
| [Paris 2019](https://people.cs.uct.ac.za/~jgain/wp-content/papercite-data/pdf/paris2019.pdf): 3D features as fields over a height map [R] | Terrain, geology → ledges, overhangs, arches, caves | 10 cm precision, under 7 s over 5 km², CPU | Fits Carver's distance field best |
| [Peytavie 2009](https://perso.liris.cnrs.fr/egalin/Articles/2009-arches.pdf): stacks of material layers including air [R partly] | Layers → overhangs, rock piles | Paris 2019 says its own form uses about 100x less memory | Less suited than a field |

**Loose rock slides.** The usual rule moves material downhill when a slope exceeds the rest angle. Give each material its own angle. It must keep the material as scree, not delete it, which Carver does today.

**Formula gullies** ([Johansen 2026](https://blog.runevision.com/2026/03/fast-and-gorgeous-erosion-filter.html)) [R]
- Stripes follow the downhill direction, in cells, over several octaves. Small gullies branch off large ones.
- Each point is computed alone, so it is sharp at any size and runs in chunks.
- It builds on Clay John (2018) and Felix "Fewes" Westin (2023).
- Limits he states: it is not real water flow, drainage lines can stop mid-slope, and the slope output is approximate.
- It reads the slope of the base shape. [E] So editing the base moves the gullies nearby. Apply it before building, or freeze it under built things.

**Licences and patents**
- [StreamPowerErosion](https://github.com/H-Schott/StreamPowerErosion) (Schott 2023) and [MultiScaleErosion](https://github.com/H-Schott/MultiScaleErosion) (Schott 2024) are MIT [R, GitHub API].
- Johansen's code is Mozilla Public License 2.0 [R]. Changes to those files must be shared. The rest of the engine need not be.
- Licences of Clay John's and Fewes' originals, and of the glacier and Paris code: not checked. Write from the description unless checked.
- Patents: I found none on these papers. [US8115765B2](https://patents.google.com/patent/US8115765B2/en) (rule-based terrain, mentions an erosion step) and [US7596418](https://patents.google.com/patent/US7596418) (river landscape design software) exist. I did not read their claims. This is not a clearance.

### 3. What real mountains do, as numbers a program can check

| Feature | Number | Source | Suggested check [E] |
|---|---|---|---|
| Loose rock (scree) slope | About 33 to 36°, up to about 37° | [angle of repose](https://www.wikipedia.org/wiki/Angle_of_repose), [DiBiase 2012](https://www.public.asu.edu/~aheimsat/publications/DiBiase%20et%20al%20ESPL%2012.pdf) [S] | No deposit steeper than 38° |
| Steep active ranges | Average slopes stop near 35 to 40°. Bare rock rises sharply above 30° | [DiBiase 2012](https://www.public.asu.edu/~aheimsat/publications/DiBiase%20et%20al%20ESPL%2012.pdf) [S] | Steeper ground shows rock, not soil |
| River long profile | Slope ∝ drainage area^-θ. θ usually 0.3 to 0.7 | [review](https://egusphere.copernicus.org/preprints/2024/egusphere-2024-808/egusphere-2024-808.pdf) [S] | Fit θ on the main rivers. Profile is concave, no uphill steps without a lake |
| Valley spacing | Even. Measured sites: 30, 54, 128, 163, 321 m | [Perron 2009](https://geodynamicsprogram.whoi.edu/wp-content/uploads/sites/14/2018/10/Perron09_75803.pdf) [R] | One clear spacing per flank, set by rock and climate |
| Main valley outlets on a long range | Half-width of range ÷ outlet spacing ≈ 1.9 to 2.2 | [Hovius 1996, as quoted](https://www.uni-potsdam.de/fileadmin/projects/geo/Avatar/Valley_Spacing.pdf) [S] | A 2 km flank has outlets about 1 km apart |
| Stream junction angle | About 72° in wet climates, 45° in dry | [Seybold 2017](https://www.osti.gov/pages/servlets/purl/1473898) [S] | Few right angles. No parallel combs |
| Branch counts | About 3 to 5 small streams per larger one | from memory, **not verified** | Count stream orders |
| Snow | Sheds often above 50°, hardly stays above 60° | [Utah Avalanche Center](https://utahavalanchecenter.org/blog/16386), [avalanche.org](https://avalanche.org/avalanche-encyclopedia/terrain/slope-characteristics/slope-angle/) [S] | No snow above 55 to 60°, more in hollows |
| Grass, soil, trees | No source found | [E] only | Soil and grass up to about 40°, trees up to about 35 to 40°, never in active gullies or fresh scree. Treeline as a height band, lower on the cold side |

**Ridges [E]**
- Ridges are the divides between valleys. They should form one connected tree.
- They branch downward from peaks into spurs.
- A crest is never a straight line of even height. It has peaks and saddles.

**Layers and joints**
- In flat layers, hard rock makes cliffs and soft rock makes benches. Tilted layers make one long gentle face and one steep scarp ([Columbia notes](https://www.columbia.edu/~vjd1/structure_landforms_basic.htm)) [S].
- Joints (natural cracks) control how cliffs break into blocks ([Durham thesis](https://etheses.durham.ac.uk/id/eprint/4910/1/4910_2379-vol1.PDF)) [S].
- [E] Layers must be continuous across the whole mountain and across neighbouring ones. Two or three joint directions, shared by one region. Rock piles under cliffs, with larger blocks furthest down.

### 4. What shipped games said

The evidence is thin. I watched no talk.
- **Far Cry 5** ([Ubisoft's own article](https://blog.playstation.com/2018/03/22/the-procedural-world-generation-of-far-cry-5/)) [R]:
  - Houdini tools made water networks, cliffs and vegetation as one connected system.
  - The tools had to survive many iterations.
  - Small gameplay places still needed hand tuning.
  - The full [GDC talk](https://gdcvault.com/play/1025557/Procedural-World-Generation-of-Far) is the thing to watch next.
- **Naughty Dog artists** ([breakdown](https://jaredsobotta.artstation.com/projects/8brNkO)) [S]: texture alone could not show thick erosion lines, so they displaced real geometry from the height map.
- Horizon and Wildlands turned up placement and tooling talks, nothing usable on erosion or cliffs.

### 5. Critic's checklist: what makes a mountain look computed [E]

**From 300 m (shape and skyline)**
1. One straight or centred ridge, or a cone. Peak in the middle of its footprint.
2. Skyline bumps of equal size and spacing.
3. Every mountain a sibling of the next: same noise, same gully width.
4. Mountains placed on a flat plane, with a hard crease at the foot. No fans, no valley floor.
5. Two mountains that cross without a shared saddle or river.
6. Gullies that stop mid-slope, run across the slope, or never join.
7. Comb gullies: parallel, evenly deep, right to the crest.
8. Both sides of a range identical. No prevailing weather or layer tilt.

**From 30 m (slopes and materials)**

9. Smooth, melted slopes where everything was eroded equally.
10. No difference between bare rock, scree and soil.
11. Material bands that follow height or slope exactly, like contour lines.
12. Scree steeper than about 38°, or scree with no cliff or gully above it.
13. Terraces at exactly even heights all round. Real layers vary in thickness and tilt.
14. No flat ground where water slows.
15. Flow maps painted as thin bright worms.
16. Stretched textures on steep faces.

**From eye height (rock and ground)**

17. Rounded noise blobs instead of flat faces with sharp edges from cracks.
18. No ledges, no overhangs, no shadow line under anything.
19. A cliff meeting the ground in a clean line, with no fallen blocks.
20. Boulders all one size, evenly spread, sitting on top of the ground.
21. Grass stopping in a sharp line, or growing on vertical rock.
22. Visible grid: stair steps, soft 1 to 2 m facets from bilinear reading, repeating tiles.
23. Detail that runs out: no new shape between 20 cm and 5 m.

**Look at each in a low sun and in overcast light.** A low sun exposes comb gullies and straight ridges. Overcast exposes flat materials.

**Automatic checks worth having [E]:**
- Pits with no outlet.
- Uphill river segments.
- Slope histogram per material.
- Ridge straightness.
- Total rock removed equals deposits plus what left the map.
- Protected heights unchanged.

Downloaded papers and their text versions are in `C:/carver-scratch/wt/work/mountain/web/pdf`. Some files there are bot-block or 404 pages saved under a .pdf name.