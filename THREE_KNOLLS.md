# Three Knolls · 34A and 34B

**Layout review only.** [Open the route map](ThreeKnolls.svg). Double-click OpenThreeKnolls.cmd from the project folder, or open ThreeKnolls in the Content Browser. The launcher uses the existing Release build. It opens in Edit mode and never rebuilds the engine. Let the terrain finish building before Play.

Start at (0, 0.09, 61) facing north along −Z. Use the launcher for the authored starting view. Opening a level in an existing editor can preserve the last camera heading. Flying the camera before pressing Play can change the spawn.

## First lap

1. Walk straight for 19 m. At the fork, check whether you can identify the west arch, the east tower and the summit flag without the map.
2. Follow teal left across the field and up through the arch. Continue north, then east onto the saddle. The whole route to the summit is designed to work without jumping.
3. Follow yellow northeast, around the back of the ridge and west, then turn in toward the flag. The crest is 30 m above the field.
4. Face south. Follow the blue markers down the terraces to the saddle and the meadow. These drops are for traversal testing with the current controller.

## Alternatives

- **Blue gallery.** Stay left of the center hills and aim between the two blue posts at (−29, 28) in XZ. The route goes underneath the west shelf, through two chambers and up a slot. It cuts about 41 m from the west route.
- **Orange terraces.** At the fork turn right. Sprint north along the four white pads. Jump the three gaps, then turn west at the tower and cross the bridge. Each landing rises 0.60 m. If you miss, leave the pads to the east and turn south around the lower bank to retry. Below the bridge the ravine slopes out to the south.
- **Test strip.** Southeast of the fork, near (48, 59) in XZ. The three inclines are 25°, 35° and 40°. The free-standing rises are 0.35, 0.80 and 1.00 m. The separate gaps measure 2, 3 and 4 m. The strip deliberately includes borderline and beyond-limit geometry.

## Edit scope

The paired scene and Carver files share the name ThreeKnolls. Carver owns the basin, perimeter, embankments, chambers, passage, hillside cuts, arch, tower, climb, ravine and return terraces. Use the W, E, N, Field, Rim and Return names to find individual forms. The terrain uses 0.5 m Surface Nets with low simplification error and no noise. Static objects supply the deck, precise jump surfaces, calibration strip, markers and landmark accents. The level reuses the player model references. Three fixed lights mark the gallery. Hybrid lighting, SSR and volumetric fog are off in this graybox.

## Validation boundary

- The existing CPU world lighting test loads both level files, meshes the Carver data and checks for lit rock in capture samples. Generic character tests separately cover stairs, jumping and crouching.
- An independent Python approximation sampled the authored distance fields, pre-simplification Surface Nets and static geometry along eight route sections, with center and ±0.65 m tracks. Its 7,365 samples include capsule clearance checks. The steepest sampled walking surface was about 30.1° against the 35° controller setting. The terrain-only recovery check used a 360 × 360 elevation grid with a maximum 0.36 m upward move between adjacent samples and unrestricted drops. It cannot detect every snag, overhang or final collision seam.
- At 4.5 m/s, a 1 m jump and a takeoff 0.45 m before the edge, a discrete 60 Hz gravity model predicts roughly 1.38, 1.18 and 0.98 m of travel onto the three receiving pads. The gaps are 1.40, 1.60 and 1.80 m. Walking speed is insufficient for that takeoff point.
- Sightline samples from the start and the fork reached the arch, tower and flag. The map represents the upper surface. The covered trail is drawn over its roof.

**Still to verify in Play** — actual Jolt contact at joins, jump timing, recovery after missed jumps, readability and route length. No physical GPU rendering, benchmark, C++ changes, gameplay actors or new board logic were used for these phases. Hold gameplay work until layout approval.
