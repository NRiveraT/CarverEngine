# Phase 14A and 14B.1

## Inspect sunlight

World Settings → Shadows → Buried sun containment enables a direct-sun guard on Carver surfaces. This is separate from the existing sealed-chunk rejection. Changing sun direction updates the test per fragment without a lighting rebake. Changes to the cave regenerate the bounds with the compiled layout.

Compare Sun PCSS (raw shadow map result) and Sun Visibility (direct sun after facing and containment). Sun Single Tap and Sun Depth Gap still expose the original shadow tests. A light spot that disappears in Sun Visibility but remains in Lit may be baked bounce, ambient, a local light, or fog. Check with fog density at zero.

The terrain table has 32 × 32 lower bounds for ground height. It says only whether a fragment is safely below the exterior. The actual sun ray tests padded opening bounds in world space, including angular spread. Potential paths retain per-fragment PCSS and receiver-plane depth correction. Neither vertex lighting nor probe visibility determines shadow edges.

The extra cover data uses 4,624 bytes per frame uniform block. There is no new texture or shadow atlas. The new guard falls back to normal shadows for mixed exposed shells, insufficient cover, oversized bounds, more than 16 candidate openings, or points outside the table. Within a possible opening, any existing shadow-map errors can still show through.

## Try height fog

Under World Settings → Fog, use density as the extinction per metre at Base height. Height falloff of 0 gives uniform fog. A falloff of 0.1 makes the density 37% of the base density ten metres higher. Start distance skips the first metres along the view ray. Sky distance 0 leaves the sky unchanged.

For a first look from a cave floor near Y=0, try density 0.035, base height 0, falloff 0.18, start 1.5 m and sky distance 0. The analytic integral uses the same distance and world heights for all opaque surfaces. Fog color controls the scattered light. This phase has no local mist, animated noise or volumetric light shafts.

## Edit a promoted variable

Select the promoted Set node or any Get node for the variable. Edit Variable name and Default at Play start in the properties pane. Changes apply to the same variable across this actor's behaviors. Save the actor to persist the definition.

An initial value is read before Begin Play. Set executes a write, so an executing Set can immediately replace that value. Reference defaults use enabled actor instance IDs and typed component IDs. Missing targets remain unset. For a portable component default, choose a component on Self. Each spawned actor gets independent storage.
