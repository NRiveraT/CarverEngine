# Third-party notices

Code, models and moves in this repository that come from the work of others. Libraries that the build downloads carry their own licences.

## Persons and moves (`assets/people`, `assets/moves`)

| Files | Source |
|---|---|
| `assets/people/builder/builder.glb`, `assets/people/medic/medic.glb`, `assets/people/gardener/gardener.glb` | https://github.com/microsoft/Microsoft-Rocketbox, avatars Construction_Male_03, Medical_Female_01, Gardener_Male_01. Bones renamed and turned to the game_engine rig, pictures made smaller |
| `assets/people/`: `lawyer`, `banker`, `cook`, `surveyor`, `woodcutter`, `shopkeeper`, `librarian`, `teacher`, `doctor`, `farmer` | The same source, avatars Business_Female_01, Business_Male_01, Chef_Female_01, Construction_Female_01, Delivery_Male_01, Female_Adult_05, Female_Adult_09, Male_Adult_02, Medical_Male_03 (name badge painted over), Wood_Male_01. Bones renamed and turned to the game_engine rig, pictures made smaller |
| `assets/people/base` | Base body, shape changes, joints, weights and skins of MakeHuman, https://www.makehumancommunity.org, CC0. No notice is required, details in `assets/people/base/LICENSES.md` |
| `assets/moves`, moves with source `Rocketbox` | https://github.com/microsoft/Microsoft-Rocketbox, animations named in `assets/moves/library.json`. Cut, closed to loops, moved to the game_engine rig |
| `assets/moves`, moves with source `Mesh2Motion` | https://github.com/Mesh2Motion/mesh2motion-app, animations under CC0. No notice is required |
| `assets/moves`, moves with source `Quaternius` | Universal Animation Library, https://quaternius.com, CC0. No notice is required |
| `assets/moves`, moves with source `Carver` | Own work (`tools/characters/moves.py`). Those that start from a moment of `idle` contain a Rocketbox pose |

Microsoft Rocketbox is published under the MIT License below. Copyright (c) 2020 Microsoft

## Mountain erosion (`src/land`)

| Part | Source |
|---|---|
| River cutting (`LandKernels.inl`), doubling of the grid and the steps per size (`LandSolver.cpp`) | https://github.com/H-Schott/MultiScaleErosion, Schott, Galin, Guerin, Paris, Peytavie 2024, "Terrain Amplification using Multi-scale Erosion". Copyright (c) 2023 Schott |
| Uplift, slope term, softness map (`LandSolver.cpp`) | https://github.com/H-Schott/StreamPowerErosion, Schott, Paris, Fournier, Guerin, Galin 2023, "Large-scale Terrain Authoring through Interactive Erosion Simulation". Copyright (c) 2023 Schott |
| River profiles solved from the outlets upward (`LandSolver.cpp`) | https://github.com/philippesteer/Saleve, Steer 2021, "Short communication: Analytical models for 2D landscape evolution". Copyright (c) 2019 Philippe Steer |

All three are published under the MIT License below.

## Sky, air and tone curve (`shaders/air*.hlsl*`, `src/engine/scene/Atmosphere.cpp`, `ToPhoto` in `shaders/common.hlsli`)

| Part | Source |
|---|---|
| Tables of the atmosphere, light scattered many times, picture of the sky, haze by distance | https://github.com/sebh/UnrealEngineSkyAtmosphere, Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique". Written anew for this engine after the paper and that code. Copyright (c) 2020 Epic Games, Inc. |
| Photo tone curve (AgX): its two matrices, the range in stops and the fitted curve | https://github.com/mrdoob/three.js (`tonemapping_pars_fragment.glsl.js`), which follows Filament (https://github.com/google/filament/pull/7236, Apache License 2.0) and Blender's AgX by Troy Sobotka; the fit of the curve is by Benjamin Wrensch (iolite-engine.com, "Minimal AgX Implementation"). Copyright (c) 2010-2026 three.js authors |

Both are published under the MIT License below. The amounts of air, haze and ozone are those of Bruneton and Neyret 2008, "Precomputed Atmospheric Scattering".

## The MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## Written from papers, talks and articles, without their code

* `src/engine/scene/Motion.cpp`: Bollo, "Inertialization: High-Performance Animation Transitions in Gears of War", GDC 2018. Holden, "Spring-It-On: The Game Developer's Spring-Roll-Call", 2021.
* `src/land`: Barnes, Lehman, Mulla 2014 (Priority-Flood). Freeman 1991 (water that splits over several neighbours). Hnaidi and others 2010 (heights that spread from drawn lines). Gortler and others 1996 (pull and push). Perron and Royden 2013 (travel time along a river). Hergarten 2020 (where rivers lay down what they carry). Jain, Benes, Cordonnier 2024 (rock, loose rock and what rivers carry as one account, rock slides).
