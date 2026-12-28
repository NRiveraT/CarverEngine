# Rock: broken shapes, sharp edges, one density

2026-12-25. Decided by you, on the pictures below. This page replaces section 6 of the [mountain design](2026-12-24-mountain-design.md), and sections 8 and 9 ("The rock") of the [tools design](2026-12-24-carver-tools-design.md).

> The 25 cm voxel is perfectly fine. I just needed the break-up and silhouette, relatively sharp edges, and control. Edge sharpness can be tuned without increasing density. The overall resolution can be a global setting. Cluster LOD will play a good role here too. The same texture used for the deformation can still be used on top, and the normal maps will push through and enhance it.

My earlier conclusion, that the relief needs a mesh of its own, was wrong. It belongs into Carver's solid rock.

![Relief in 25 cm voxels, the same rock set drawn on top](rock-design/cliff_voxel.jpg)

## 1. What you can do

- **Rock set:** drop one on a landmass, a tunnel or a cave wall. Its height breaks the rock into blocks, ledges and cracks. Its colour and normals are drawn on top in the same place.
- Four values per object: **Depth** (how far blocks stand out), **Size**, **Tilt**, and **Edges** (0 m is razor sharp, 0.6 m is weathered). They follow every edit, because they are part of the rock.
- **Density:** one value for all rock of a level, in *World Settings*. Before it is applied, Carver says what it will cost in triangles and memory.
- Cutting, sculpting, blending, collision and shadows work as on plain rock. Nothing is a second mesh.

![Edges: today, 0 m, 0.15 m, 0.6 m](rock-design/cliff_voxel_edges.jpg)

![Density: 50 cm, 25 cm, 12.5 cm, and why texture and shape must share one mapping](rock-design/cliff_voxel_density.jpg)

The last picture is the trap: the shape comes from the set, but the texture lies on it by world axes, as Carver does today. The drawn cracks no longer meet the real ones. **Shape and texture must use the same mapping.**

## 2. How it works

1. **Make the set** (once, offline): patches of a scanned cliff are laid next to each other so that the result repeats without a seam. For every point the set knows its height, its colour, its fine normals, and the block it belongs to.
2. **Move the wall:** the distance field of the rock is moved in and out by the height. Every block is a solid of its own, joined with the others by minimum and maximum. This matters: when the steps between blocks are written as jumps in one height value, the light is wrong on 29 % of the surface. With solids it is 4 %.
3. **Edges:** the joints use a quadratic smooth minimum with radius *Edges*. This is the formula Carver already uses for its rim.
4. **Triangles:** dual contouring puts one point per voxel exactly onto the edge. The light is split along it, so each side is lit by itself. The number of triangles stays the same.
5. **Texture:** colour and normals are read at the same position of the set that shaped the rock.
6. **Distance:** a real hierarchy of clusters removes triangles that nobody can see.

![Left today, right the standard method, with the same number of triangles](rock-design/edges_standard.jpg)

## 3. Measured

One wall, 74 m long, in Blender. Nothing of this was measured in Carver yet.

| | Triangles |
|---|---|
| 50 cm voxels | 22,083 |
| **25 cm voxels** | **92,600** |
| 12.5 cm voxels | 380,826 |
| 25 cm, today's averaged edges | 92,584 |
| 25 cm, *Edges* 0.15 m, 0.3 m, 0.6 m | 93,145, 94,978, 100,129 |

- Finer voxels cost four times as much and show almost nothing more. Sharp edges cost almost nothing.
- Splitting the light needs more stored points: 68,643 instead of 46,735.
- Drawn straight edges in 25 cm voxels: today's method is off by 12 to 15 cm, the standard method by 0.1 to 1.0 cm.

## 4. Where each part comes from

| Part | Method | Licence | What is our own, and why |
|---|---|---|---|
| Points on the edge | [Ju, Losasso, Schaefer, Warren 2002, Dual Contouring of Hermite Data](https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf), with the numerically stable solver of the paper | paper, own code | nothing. It replaces the extra step that is in the test build |
| Rounded edges | [Quilez, smooth minimum](https://iquilezles.org/articles/smin/), quadratic, exact radius | formula | nothing |
| Laying patches of a scan | [Zhou, Sun, Turk, Rehg 2007](https://faculty.cc.gatech.edu/~turk/my_papers/terrain_synth_tvcg.pdf) | paper, own code | nothing |
| Joining patches | [Efros, Freeman 2001](https://people.csail.mit.edu/billf/papers/efrosFreeman.pdf), and a screened Poisson equation for the slopes | paper, own code | nothing |
| Finding blocks | watershed of the distance to the nearest crack | textbook | nothing |
| Hiding the repetition | [Heitz, Neyret 2018](https://inria.hal.science/hal-01824773) or [Mikkelsen 2022, hex tiling](https://jcgt.org/published/0011/03/05/) | paper | to be chosen by picture. It must move shape and texture together |
| Distance | [clusterlod.h of meshoptimizer](https://github.com/zeux/meshoptimizer/tree/master/demo), after Nanite | MIT | nothing |
| Scans | [Poly Haven](https://polyhaven.com/license), first `namaqualand_cliff_02` | CC0 | |

## 5. What the engine has to change

- **Reach:** the rock may move by about 0.6 m outside its drawn shape today (`TerrainColumns.h`). The relief needs more.
- **One wall formula:** `Terrain.cpp`, `Sdf.cpp` and `SculptProjection.cpp` each write down the wall. There must be one.
- **Mapping:** the position along a landmass outline exists (`OutlineParam` in `Sdf.cpp`). It has to reach the material. The material block (128 bytes) is full, and a wall position adds 6 to 8 bytes to a vertex of 28.
- **Density:** `voxelSize` is one value per level without a range or a check. Halving it can run into three hard limits (4,096 chunks, 96 MiB of triangles, 4,096 cluster records). They have to go, or say clearly what they need before anything changes.
- **Clusters:** today there are two coarser levels, and shadows always draw full detail.
- **Collision** must stay the same on every computer, so density is a value of the level and not of the graphics settings.

## 6. Checks

- An old level looks the same until somebody turns one of the new values.
- A straight drawn edge is straight within 1 cm at 25 cm voxels, in the engine.
- A film of *Depth*, *Size*, *Tilt* and *Edges* being dragged. A film of a flight along the wall. No swimming texture, no popping, no cracks.
- A tunnel cut through broken rock stays clean, and a stroke of the brush works on it.
- Building takes no longer than today for rock without a set.
- The laptop number.

## 7. Not solved yet

- Cracks narrower than about 50 cm are only in the texture.
- One set repeats every 33 × 17 m. The first scan has no tall upright slabs.
- Corners, caves, ceilings, baked light and speed in Carver are not tested.

## Run the test scripts

They run with Blender's own Python. `rockset.py` makes a set from a scan, `voxels.py` builds a wall from it, `scene_voxels.py` renders it, `edges.py` draws the comparison of the two methods. The measured scan comes from `measure.py` in [cliff-test](mountain-design/cliff-test/README.md).

```
rockset.py  {"out":"u1","tall":1.4,"seed":1,"wC":40,"wR":5}
voxels.py   {"tile":"u1","out":"v9","size":1.6}
edges.py    -- pair edges_pair.png
```
