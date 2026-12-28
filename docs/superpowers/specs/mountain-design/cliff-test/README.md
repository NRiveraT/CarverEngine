# Cliff test: relief from a scan on a plain wall

A test picture from 2026-12-25, made in Blender 4.3. Nothing of it is in Carver.

![Plain wall, relief in 25 cm voxels, relief as its own mesh](cliff_test.jpg)

![The same two versions from about 20 m](cliff_test_near.jpg)

## The idea

The rough wall decides how far back each rock sits. The scan decides what the rocks look like.

1. **Measure** the scan from the front: height, colour and fine slopes for every point.
2. **Lay** patches of it onto the rough wall. Each patch is the one that fits the wall and its neighbours best, and it is joined along the least visible line.
3. **Find the blocks** between the scan's own cracks, and cut them at the ledges of the rough wall.
4. **Move** each block as one piece to where the rough wall is, with a small turn of its own.
5. **Mesh** it evenly and give the sides, which the scan never saw, the relief of the same rock.
6. **Simplify** it and keep the lost detail in a normal texture.

## Numbers

| | Triangles | Length of wall |
|---|---|---|
| Full mesh, 5 cm grid | 2,562,564 | 66 m |
| Simplified, shown in the pictures | 150,000 | 62 m |
| Pressed into 25 cm voxels | 101,334 | 73 m |

The wall is 15.5 to 18 m high. The scan is 20 m wide and has 194,080 triangles. It is enlarged 2 times in width and 2.8 times in height. Steps 2 to 6 took about two minutes in these slow scripts.

The voxel version and the mesh version use the same colours and the same fine surface detail, so only the shape differs. The simplified mesh also has a normal texture for what it lost. The rough wall is drawn by formulas here. No erosion ran for it.

## Not solved

- The test wall can be rolled out flat. Real Carver rock with corners, caves and overhangs cannot.
- Cuts, a moving camera, collision and speed in Carver are not tested.
- One scan of 20 m has to fill the whole wall, so some shapes come back, mirrored or turned.
- There is no gap behind a slab, because the scan was measured only from the front.
- Places with small rubble look soft from close up.

## Run it

Blender runs `measure.py`, `mesh.py`, `simplify.py` and `scene.py` with `blender -b --factory-startup --python <script> -- <values>`. Blender's own Python runs `lay.py` and `normalmap.py`. The scan and the models go into `assets/<name>/`.

```
measure.py    assets/namaqualand_cliff_02/namaqualand_cliff_02.gltf q 20 0 240
lay.py        {"out":"f1","tall":1.4,"off":0.13,"tilt":0.07,"seed":2,"wC":45,"wR":5}
mesh.py       f1 .05 .25 33 solid 20 .40 .12 2
mesh.py       f1 .25 0 37 voxel
normalmap.py  f1
simplify.py   f1 150000 31
scene.py      {"wall":"f1","out":"final","modes":["plain","voxel","relief","light"],"shots":["wide","near"],"w":1920,"h":832,"spp":80}
```

## Sources

| Part | Source | Licence |
|---|---|---|
| Scan, ground, grass, stones, fine grain of the rock | [Poly Haven](https://polyhaven.com/license): `namaqualand_cliff_02`, `aerial_grass_rock`, `grass_medium_01`, `namaqualand_boulder_02`, `_04`, `_05`, `rock_face_03` | CC0 |
| Patches chosen to fit a large shape | [Zhou, Sun, Turk, Rehg 2007](https://faculty.cc.gatech.edu/~turk/my_papers/terrain_synth_tvcg.pdf) | paper, own code |
| Joining along the least visible line | [Efros, Freeman 2001](https://people.csail.mit.edu/billf/papers/efrosFreeman.pdf) | paper, own code |
| Joining slopes instead of heights | screened Poisson equation, solved with a Fourier transform | textbook, own code |
| Splitting blocks at narrow necks | watershed of the distance to the nearest crack | textbook, own code |
| Flat faces with sharp edges | filter the face directions, then move the points, as in [Sun, Rosin, Martin, Langbein 2008](https://orca.cardiff.ac.uk/id/eprint/5284/) | paper, own code |
| Moving whole blocks to where the rough wall is | own idea, not tested beyond this picture | own |
