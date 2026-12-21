# Bob-omb Battlefield · 34B

[Route map](BobOmbBattlefield.svg) · [Scene](levels/BobOmbBattlefield.scene.json) · [Carver layout](levels/BobOmbBattlefield.carver.json)

Open **BobOmbBattlefield** in the Content Browser or double-click **OpenBobOmbBattlefield.cmd**. Wait for Carver to finish meshing before Play. For a view above the starting pad similar to the third supplied reference, run `OpenBobOmbBattlefield.cmd overview` from the project folder. Reopen normally for the walking start. Entering Play from a flying editor camera can change the spawn.

## First lap

1. From the octagonal pad take the dirt path on the right to the wooden bridge.
2. Turn left around the ravine edge. The dark sphere and tether mark the Chain Chomp clearing. Look for the barred pocket under the pale ridge.
3. Take the diagonal seesaw across the hollow. The four-stake yard is on the lower bench to the left. Continue past the outcrops and west cannon.
4. Curl right onto the stone ramp. Cross between the gate sections and follow the spiral around the mountain to the summit marker. The cannon turnout is off the uphill line. The floating island is reserved for later launch gameplay.

## Editing

The fifth reference sets the footprint and route. One plan pixel represents 0.5 m. The level is rotated 50 degrees so the default camera faces into the course. Heights, hidden slopes and clearances are estimates from the other views. The summit stands at 30.1 m. The course is approximately 563 m along the route in plan.

Carver owns the land, pale buttress, floating crag, connector slopes and cuts. Select **06 / Spiral | gate to summit** to edit the climb as one 38-point Surface Path. The approach trails grade the ground. The spiral has **Build solid tread** enabled so it carries its own thickness. CSG supplies the fixed bridge deck, supports, gate rails and cannon pads. Separate meshes provide planks, trees, fence details and landmark proxies.

The seesaw is level with its two landings and fixed for layout testing. Cannons, the barred gate, the Chomp and the boss are static placeholders. The scene uses the existing player and contains no gameplay actors. Volumetric fog, hybrid lighting, automatic reflections and SSR start off for this graybox.

## Checks

The CPU world-lighting test loaded the paired files, meshed the terrain and found lit surfaces in all 12 automatic test captures. The test enables captures independently of the scene settings. A separate analytical check sampled the centerline and tracks 0.65 m to either side against the authored shapes and deck positions. It found no blocking step on the planned route. The check approximates the shapes before voxel meshing, simplification and physics.

34C still needs a Play pass for the bridge joins, the gate, the two turns at the back of the mountain, fall recovery and spawn sightlines. Keep gameplay on hold until the layout is approved.
