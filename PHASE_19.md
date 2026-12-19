# Sun shadows, translucent fog and colored transmission

## Laptop settings

Start at 1920 x 1080 with Cascaded sun shadows enabled, volumetric fog enabled
and screen-space fog disabled. The same depth-aware grid serves opaque
and translucent surfaces. High screen-space fog is optional. Its depth pass
skips panes, and a visible pane requests the grid in addition to High.
Frustum visibility is conservative and includes occluded panes.

In Material Editor lower Opacity below 1 to enable translucency. Zero hides
the draw. For stained glass pick a saturated base color and enable Colored
sunlight through glass in the fog settings. Move a pane between a sunlit
receiver and a skylight. Check both sides of the pane and move the camera
through the cascade transitions. These are manual visual checks.

## Implementation and budgets

The scene-wide projection fits opaque casters, including off-camera roofs.
The two camera-centered tiles cover light-space widths of 32 and 108 metres.
A tile is used only when its pitch improves the coarsest scene axis.
Depth is conventional, with a common Z range, snapped tile origins and
edge blends. Surface PCSS uses per-tile receiver-plane depth correction.
Fog has no receiver plane. The cache compares projection, geometry upload
revision, index range, transform and shell push. A change redraws the
affected target, including both active tiles when the detail atlas changes.
A cache with more than 16384 draws is bypassed.

| Allocation | Maximum raw texture size in MiB |
| --- | ---: |
| Scene-wide 1024 square D32 | 4 |
| Two 2048 square D32 tiles | 32 |
| Two optional 512 square RGBA16 UNORM tiles plus D32 | 6 |
| Volumetric grid and screen-space fog including histories | under 36 |

Driver overhead, frame targets, local shadows, scene geometry, lighting
and textures are additional. The engine retains allocated targets for reuse.
The existing memory guard still applies. The frame uniform occupies 4064 of
4096 bytes. Mesh shading uses nine samplers. Both fog injection paths use six.

Glass uses per-draw sorting and conventional alpha blending after tone mapping.
Intersecting geometry can sort incorrectly. Transmission uses the nearest
pane to the sun, material tint and scalar opacity. It affects direct sunlight
and volumetric scattering. It does not simulate refraction, stacked colored
layers, texture alpha, colored local lights or transmissive baked GI.
A device without the supported transmission format uses untinted sunlight.
