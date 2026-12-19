# 20A, 20B and 15D

## Fog

Enable **Refine shaft edges and bright lights**. Start at eight samples per ray
and 0.88 history weight for High. Confirm the editor reports High active.
The viewport must fit 1920 x 1080. Larger viewports use the 120 x 68 x 64 grid.

High tests shared segment boundaries and spends up to eight further shadow
queries per ray locating a crossing. It jitters each interval independently.
The spatial resolve weighs nearby samples by log luminance and depth, then
checks each bilinear history tap against the current surface and sky flag.
The volume path takes a second sun sample per active slice when refinement is
enabled and filters neighboring radiance at similar densities. Both paths
respect History weight. Set it to zero to inspect a single frame.

The existing fog allocations and counters are unchanged. Extra shadow samples
and filter taps cost shader work. Very narrow beams can still fall between all
sample locations. Compare the main shaft at rest and in motion before changing
the laptop defaults.

## Material instances

1. In Content Browser right-click a material and choose **Create material instance**.
   Alternatively select a material in Material Editor and click **+ Instance**.
2. Give it a name. Check any property to edit that value locally. Uncheck to
   follow the parent again. For texture overrides enable the property before
   dropping the texture. An empty overridden map explicitly disables the map.
3. Switch between Plane and Sphere and drag to rotate the light. The cached
   88 x 88 CPU preview uses resident maps and approximate studio lighting.
   Use the scene to judge projection, shadows, reflections and fog.
4. Save the level to preserve its local material definitions. To reuse a chain
   across levels, save the parent to the project first, then the child.
   Imported model slots have level-local IDs. For a portable parent, save an
   independent copy of the imported material and create the instance from that
   copy. Detach and keep values converts an instance to a standalone material.

Parents resolve by stable ID. A level keeps its existing parent edits when
loading a project child. Missing, ambiguous, cyclic and overlong chains report
an error. The limit is 16 materials including the leaf. Rendering, material
page selection, glass, streaming and CPU baking consume the resolved fields.
The paint atlas and texture-driven transparency remain separate roadmap items.
