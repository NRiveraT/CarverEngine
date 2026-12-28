# Water in Carver: what is there and what is missing

2026-12-24. Hand-over. All times and memory figures are from the desktop (RTX 4070 SUPER). Nothing was measured on your laptop.

**Read these four first.**

- **The water is not in Carver yet, but it is safe.** `src/` and `shaders/` have no water. Its newest source is saved on the local Git branch `test-build`, together with the plants and the sharp rock edges, and is not on GitHub. The copy in `games/ElevenSeconds/wip/engine_water/` is older.
- **You cannot edit it.** There is no editor control. Water is written into the level file by hand or script.
- **Nothing can float or swim.** The wave height exists only on the graphics chip.
- **Do not save a water level with your normal Carver.** It does not know the water field and drops it (read in the code). `Water.cmd` uses copies.

## 1. How it looks

Try it: `build/Preview/Water.cmd` (level WaterCoast2). Both pictures are **older than the program** (taken 19:41, shader last changed 20:29, program built 20:34).

![Beach, from standing height](water-design/water_beach.png)

![The same coast from above](water-design/water_from_above.png)

My judgement from these two still pictures only. I did not see it move.

| Works | Weak |
|---|---|
| Depth colour: the bed shows in the shallows and fades out | Shore foam is one even net. It reads as lace, not surf |
| Small waves and reflections up close | The waterline on the sand is a hard white edge |
| Sea reaches the horizon | No wet sand and no wet rock. Rock meets water with a clean cut |
| Foam gathers around rocks and the beach | From above, a bright blue line runs where shaded stone meets water |
| Bridge, tower and water sit in one light | The far sea is very uniform |

## 2. What is there

Everything here was read in the code. None of it was tried in a running engine for this document.

| Feature | State | Detail |
|---|---|---|
| Waves set by height, length, sharpness and wind direction | there | 3 wave patches of 211, 43 and 8.7 m against visible repeats. No wind speed setting |
| Sea to the horizon, lakes, pools | there | Flat rectangle, any turn. Size 0 is a sea |
| Colour by depth, bent view of the bed | there | "Clarity" in metres sets how far you see into it |
| Reflections | partly | Screen, reflection captures, sky. No mirror camera. Land outside the picture is approximated |
| Sun, lamp shadows, clouds, fog | there | |
| Light patterns on the bed (caustics) | partly | Drawn only where the bed is seen through water |
| Foam that stays and fades | partly | Only for the body nearest your eye height, in a 256 m square around the camera |
| View from under water | partly | Haze, light beams, mirror, line across the lens. I saw no picture of it |
| Both renderers | partly | Code serves both. SDL's automated run stops at its memory limit |
| Short on graphics memory | there | Draws the level without water and asks again later |
| Saved in the level file | there | `render.water`: wind direction and a list of bodies |
| **Editor controls** | missing | Nothing in `src/live` or `src/carver_ui` |
| **Wave height for the game** | missing | No processor side, so no floating, swimming or wading |
| Several water bodies | partly | One shared wave field, shaped by the roughest. Ground map and lasting foam for one body only. One wind per level |
| Outline that follows the rock | missing | A sheet at one height. A cave below sea level inside it shows water |
| Rivers, waterfalls | missing | No flow and no slope |
| Wakes, splashes, spray, drops | missing | Nothing reacts to a moving thing |
| Wet shore | missing | |
| Glass under water | missing | It is hidden: glass is drawn after the water, which already claimed the depth |
| Wave motion for the temporal edge filter (T2x, Filmic) | missing | Moving glitter may smear. Not tested |
| Water quality setting | partly | Only the reflection step count changes (14 or 26) |
| Water in baked light | missing | The bake does not know it. The bed is lit live |
| Cooked levels (standalone game) | not checked | |
| Tests for water | missing | None in `tests/` |

**Your idea notes (13 parts).** There or partly there: transmission, absorption, reflections (not true planar), Fresnel (more mirror at flat angles), refraction, wave movement, fine surface detail, caustics, sun glints, foam. Missing: damping (nothing can disturb the water), spray, meniscus at objects.

**The six questions there** (answered from the code). Angle changes reflection and see-through: yes. Rocks distort under ripples: yes. Wave size fits the scene: by the numbers, not judged in motion. Wakes, meniscus, splash drops: none.

**ElevenSeconds notes.** R1 (no water), R7 (not seen from below) and R8 (light through a crest) are answered for water, not tried. A2 (smooth shape change) and A4 (standing on an animated surface) are not.

## 3. The parked shader and its defects

Your "ElevenSeconds water" did work as a base. Its wave method carried over and much around it is new. The parked folder's README names no defects. These come from the review of it, checked here in the new code.

| Parked defect | Now |
|---|---|
| Needed a special mesh from a game script | gone: the engine makes its own grid |
| Breaking wave half built (black crest) | gone: left out |
| Caustics written but never called | gone |
| View from below bent light the wrong way | gone |
| Refused memory stopped the engine | gone |
| Far water darkened by the level's ambient setting | gone |
| Jumps in the bent view at picture edges | changed to ease off. Not looked at |
| Clouds not reflected | partly: only clouds that are in the picture |
| Shore foam measured along the view, so it shifts as you turn | partly: a top-down map now drives shore foam, a small view-based term remains |
| Glass under water vanishes | **still there** |
| No controls, no tests, no flow, no wakes, no height query | **still there** |
| Waves are rebuilt on the main thread when wind or height change (40 ms in the parked version) | **still there**, new cost not measured |

## 4. How it is made

One frame, in order:

1. The processor builds a wave recipe from wind and height, only when they change.
2. A compute shader moves the waves to the current time.
3. The small waves are turned into a light pattern for the bed.
4. A top-down picture of the ground is taken around the camera, only when it changed. It gives depth and shore.
5. Foam is carried over from the last frame and new foam added.
6. The finished solid scene is copied.
7. The water is drawn as a grid around the camera, fine near you, coarse far away. Glass follows.

Main places: `src/engine/scene/Water.h`, `src/engine/gpu/WaterPass.inl`, `src/engine/gpu/WaterSpectrum.h`, `shaders/water*.hlsl`.

| Part | Method | Source | Licence | What is our own |
|---|---|---|---|---|
| Wave shapes | Sum of many waves by Fourier transform | Tessendorf 2001, named in the code | published method. No copied code named | Code, three-patch split |
| Wave energy and direction | Measured sea statistics | Hasselmann 1973, Donelan 1985, Longuet-Higgins 1963, named | published method | Height-only control, pond handling |
| Random numbers | splitmix64 | named | unknown (not stated in file) | |
| Rough water reflects less | Published formula | Bruneton 2010, named | published method | Code |
| Sun glint | GGX, a standard highlight formula | named, no paper cited | published method | Code |
| Water colour from one setting | Kubelka-Munk, a paint and light formula | named | published method | Clarity control |
| Noise against banding | "Interleaved gradient noise" | name only | unknown | |
| Caustics | A grid of light rays bent at the waves | no source named | unknown | Code |
| Wave transform on the graphics chip, wave smoothing, foam, shore map, grid, reflections, under water | | no source named | unknown | Written for Carver as far as the files show |
| Demo from your notes (dxu/water-shader-lab) | | not named in any water file | **no licence: ideas only** | |

No water file carries a licence line. The code was not compared line by line with other projects. "Published method" means the idea is in the literature. No patent search, not legal advice. The starting point was your parked shader.

## 5. What it costs

Level WaterCoast (the earlier coast, not WaterCoast2), 1920x1080, Vulkan, Laptop preset, desktop. From `build/CarverTest/results.txt`, written 20:10, **before the last shader change**.

| Part | GPU time (mean) |
|---|---|
| Water surface | 0.64 ms |
| Ground picture | 0.24 ms |
| Caustics | 0.21 ms |
| Waves and foam | 0.18 ms |
| Scene copy | 0.05 ms |
| **Water total** | **1.32 ms** |
| Whole frame | 3.63 ms mean, 2.53 ms median |

The ground picture should only be redrawn when something changes, yet it averages 0.24 ms in this test. Why was not checked. A view filled with water was not measured. A laptop chip is several times slower (estimate), so do not read this as safe.

| Memory | Figure | Source |
|---|---|---|
| Water's own images and buffers at 1080p | about 51 MiB | computed from the code |
| Graphics memory, water level, Vulkan | 352 MiB | measured, desktop |
| Graphics memory, water level, SDL | 409 MiB | measured, desktop. Automated runs stop at 384 MiB |
| Process memory | about 700 MiB (730 in the timed run), above 768 MiB while the driver builds shaders at the very first start | measured, desktop |

**Laptop check, about 15 minutes of your time (estimate):** copy `build/CarverTest.zip` over, unpack it, plug in, run `Measure.cmd`, send `results.txt`. The goal is 33.3 ms per frame.

## 6. Steps

Times are **estimates of AI working hours**, without your review. Basis: the new water appeared in the working files within about 3 hours this evening (file times). That was drawing only. Editor and physics work has no such reference.

| | Step | You can then | Hours |
|---|---|---|---|
| 0 | Save the source (done, branch `test-build`). Laptop measurement (open) | know what it costs | your 15 minutes |
| 1 | Bring it into the project without the plant work. First water tests. Glass under water | use it in your own levels | 2 to 4 |
| 2 | Look pass: shore foam, wet band, waterline, blue line | like it, or say why not | 3 to 6 |
| 3 | Where water lives (decision 2). Outline filled from the rock | click a hollow or a cave and it fills | 4 to 8 |
| 4 | Editor tool: add, height handle, look panel, undo | build water without scripts | 4 to 8 |
| 5 | One question the game can ask: "what water is at this point?" Then wading, floating, swimming | play in it | 4 to 8 |
| 6 | Several bodies properly, then rivers with flow | lake beside sea, a river | 6 to 12 |
| 7 | Wakes, splashes, spray | see it react | not estimated |

Step 1 is not a plain copy. Your folder has unfinished changes in `Renderer.cpp`, `Renderer.h` and `mesh.hlsl`, which water changes too. Step 4 also waits for the unfinished editor files (`LiveEditor.cpp`, `LevelViewport.inl`, `LevelSelection.h`, `CarverEditor.h`) and a short design of the tool for your approval.

For step 5: the processor must compute the same waves as the graphics chip, only the larger ones. For step 3: a test program already filled rooms and lakes from the rock in 8 to 533 ms on one core (measured, desktop). A whole sea took 3.5 s, which needs work.

## 7. Checks

| Check | Passes when |
|---|---|
| Level without water | Same picture as before, within normal run-to-run noise |
| Save and load | Every water value comes back. A level without water saves unchanged |
| Fixed moment (`--water-time`) | Saved pictures of beach, above and below match |
| Glass under water | It shows |
| Closed cave under a lake | Stays dry. With a shaft it floods |
| Floating box | Its height matches the drawn wave within a few centimetres |
| Memory refused | The level draws without water, no crash |
| Laptop | 1080p under 33.3 ms with water filling the view |

## 8. Decided

You said not to wait, so my recommendations apply. Each one can still be changed.

1. Water comes into the project now.
2. Click a hollow and it fills to its rim. Water is stored with the rock layout.
3. Looks first, then the editor tool, then swimming.
