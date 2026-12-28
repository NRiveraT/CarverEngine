# Foliage system: outline

2026-12-24. Not ready for approval. This collects what is settled and what the design still has to answer.

## Settled

- Carver makes the plants itself first: their shape, where they grow and how they move. Your own meshes and textures come after that and use the same places, the same wind and the same limits.
- Plants grow from the list of places that the ground layer of a cover hands over ([tools design, section 9](2026-12-24-carver-tools-design.md#the-plants)), or where you paint them.
- What grows is decided by a time budget, not by a fixed number of plants.

## First question: how many plants can the laptop draw?

Nobody knows yet. The laptop has to hold 1080p at 30 FPS, which leaves 33.3 ms for a whole frame. The project has no timing from it, only your report that most of the engine ran at about 30 FPS before the latest renderer work. There may be little room left.

Two runs on the laptop answer it:

1. **How much time is free?** `scripts\laptop-check.cmd` exists already and takes about a minute. It names the graphics chip and measures three levels.
2. **What does a plant cost?** A simple first version of the new drawing shows the same meadow with 0, 50,000, 100,000, 200,000 and 400,000 plants and writes the time of each into a file.

The design then states how many plants the laptop preset gets, and how many milliseconds they may take.

The design does not come up for approval before this number is in it.

For comparison, the desktop (RTX 4070 SUPER) at 1080p: 39,217 blades of grass and 386 larger plants, together 157,435 triangles, took 0.25 ms more per frame. They were fixed triangles for one camera and without wind, so this says nothing about the laptop.

If the laptop has less room, grass gets fewer but wider blades. The meadow stays closed and only looks coarser.

## What Carver lacks today

| Today | Needed |
|---|---|
| Scatter draws at most 1,024 objects, one by one from the processor and without shadows | The graphics card picks and draws the plants the camera sees |
| The back of a leaf turns its light around, which gives dark patches in round masses of leaves | Both sides of a leaf take the light of the whole plant |
| No light shines through leaves | Thin leaves glow against the sun |
| Nothing moves | Every plant bends from its root, by wind and by the player |
| Leaf textures are read at full size at any distance | Prepared smaller sizes, so that far leaves neither flicker nor disappear |
| Import drops vertex colours and the second set of texture coordinates, where other tools store how much a leaf moves | Import keeps them |

## Parts, in this order

1. **Drawing:** the measurement above, then plants drawn by the graphics card, with detail levels and shadows.
2. **Grass and flowers:** single blades, made on the graphics card for what the camera sees. No single blade is stored.
3. **Bushes, ferns, creepers:** each made from a few numbers, with prepared detail levels.
4. **Behaviour:** wind, giving way to the player, and preferences for slope, edge, wall and shade. Plants of one kind grow in groups.
5. **Your own meshes and textures:** in the same places as the plants above.
6. **Editor:** presets, amount, colours and painting.

## What the test already shows

The plants in the [cover pictures](carver-tools/one_cover_layers.png) come from test code. Grass keeps its density with distance, because far blades become fewer and wider. Creepers feel their way down the finished rock. Bushes have a dark core and take the light of their round shape.

It does not show movement, a walkable level, or detail levels that change without a jump.

## The linked project

[foliage-mass-prototype](https://github.com/koerye/foliage-mass-prototype) makes trees, bushes, ferns and ivy. Its licence draws a clear line:

- **The program and what it exports:** free to use, also in a commercial game.
- **Its source code and anything derived from it:** not in an engine, a game or other commercial software without written permission.

So its exports are welcome for part 5. Its code stays out, and Carver's version is written from scratch. One of its ivy plants already shows up in Carver with cut-out leaves and leaf shadows. The dark patches from the table above are visible on it.

## Questions for later

- Do trees with a trunk and branches belong to the first version, or do they come after it?
- Which look comes first: natural grass, stylised grass, or both from one set of numbers?
- Does the player only push plants aside, or also cut or burn them?
