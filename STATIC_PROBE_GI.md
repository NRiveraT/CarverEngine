# Static probe GI preview

Phase 36 is paused. Choose **World Settings → Indirect Lighting → Method → Static Probes**. Each level saves its method and bake settings. **Auto Bake** refreshes static lighting after edits settle. With it off, select **Bake Now** to rebuild lighting and reflections. A matching saved bake loads without tracing again. Changes to the placement algorithm invalidate old probe data.

In **Lit → Indirect Lighting**, use **Static Probe Bounce** to see the combined diffuse bounce and **Static Probe Coverage** to check which surfaces have usable samples. Green means good support, red means weak support and pink means none. The separate sky and reflection diagnostics still refer to their own systems.

### Preview controls

- **Spacing** sets the requested distance between samples, from 25 to 500 cm. Auto starts at 75 cm. The panel shows the actual spacing after the grid fits the level. Check this value when comparing settings.
- **Rays per probe** sets 32, 64, 96, 128 or 192 primary directions. The default is 96. More directions help noisy samples. A gap with no visible samples needs better placement.
- **Bounces** sets the maximum number of diffuse reflections from 1 to 4. The default is 1. Rays and bounces affect the CPU solve. They add no per-frame rays. **Brightness** scales the combined preview.
- **World Settings → Reflections → Rebake All Reflection Probes** forces a fresh capture for every enabled automatic and placed probe, even at unchanged positions. It retains valid diffuse lighting. A geometry or emitter edit can still independently invalidate the diffuse field.

### Inspecting probes in 3D

With Static Probes active, choose **Lit → Indirect Lighting → Static Probe Placement**. This replaces the Surfels view during preview. Sky Probe Placement still shows the separate sky grid. The placement view draws through walls to reveal rejected locations. It shows up to 343 nearby positions and adds no geometry to the level.

- **Captured light** shows each probe's directional response. Hover a sphere for its grid index, position in metres, and the six stored RGB values. Preview gain affects the inspector only. A black center inside a mint ring is a valid dark sample.
- **Placement status** shows where probes were accepted. Change **Show** to **All positions** or **Rejected** to inspect positions blocked by geometry (orange) and locations too close to a surface (violet). Gray means skipped empty space. Pink means the diagnostic record and shading data disagree.
- **Ray hits** shows the fraction of rays that met geometry. Zero hits can be legitimate outdoors. Choose a slice or disable **Follow camera** and enter a grid center to hold one part of the field in view.

## Scope

The prototype uses the world-space grid and directional visibility ideas from [Speedball GI](https://github.com/norio/speedball-gi) and its [probe settings](https://github.com/norio/speedball-gi/blob/main/src/gi_settings.js). Carver computes a deterministic static field on the CPU and gathers it on the GPU. There is no WebGPU dependency or per-frame probe tracing.

- Static bake geometry includes fixed shadow casters, terrain, CSG and eligible placed actor parts. The existing bake traversal respects alpha masking. Moving objects can receive the field. Their motion does not feed light back into the field. Moving emitters retain direct lighting only.
- Static GI uses the same oriented triangles for Carver chunks, CSG and standard meshes. Six axis rays and eight diagonal rays check for solid backfaces and nearby surfaces. When possible, a probe moves along an axis into open space by at most 0.45 cells. The baker rechecks the quantized position before using it. Two-sided sheets block movement from both sides.
- Per-level files ending in `.probegi` store the diffuse field. Files ending in `.probegi.reflections` store captures that include the final filtered GI. Moving a reflection probe can reuse the diffuse field.
- Each probe samples the sphere and normalizes the six cosine-weighted sums over valid directions, including zero-valued misses. Solid backfaces block visibility and are excluded from the radiance average. Shaded hits contribute emission. Each continuing path multiplies its weight by the diffuse reflectance, evaluates the sun and fixed lamps, then samples a cosine-weighted direction. The last ray can still see emission. Direct sky is evaluated separately and only later sky escapes enter the probe field. The new field supplies the diffuse bounce exclusively while active.
- Six cosine-weighted RGB lobes store directionality. A single denoising pass averages adjacent probes only along unblocked segments. The GPU gathers eight neighbours, weights facing smoothly and bilinearly filters each probe's 16 directional distance samples before computing visibility. Thin broad axis-aligned blockers also carry six measured distance bounds. The inspector, CPU filter and GPU visibility tests use the same quantized offset. Accepted weights are normalized once. Confidence is diagnostic. Unsupported points return zero bounce.
- Small fields have up to 65,536 dense positions. Larger grids can use up to 262,144 logical addresses with a four-byte table entry per position and 96 bytes per candidate. Empty regions need only the index. The solver widens the whole grid if the table plus candidates would exceed the budget. The RGBA8 texture takes at most 4 MiB. Temporary linear lobes plus packed field fit within 12 MiB, separate from the existing world geometry, sky and reflection budgets. A paged geometry snapshot uses one worker. The shader reuses the existing surface binding and needs at most 40 point loads per shaded fragment.
- The field is a low-frequency approximation. The renderer defines light intensities in its own diffuse units. The model uses a finite lamp range, smoothed attenuation, approximate sky, material AO, six directional lobes, quantized distances and a finite path length. The closed diffuse cavity test checks a known energy series for all 20 ray and bounce settings. This does not establish photometric accuracy. Small openings can be undersampled, oblique or curved thin walls depend on statistical visibility, and tight details may lack nearby free space. A very distant fixed object can reduce detail throughout the level. There is no streaming, dynamic relighting or automatic switch to this method.

## Reproducing the checks

Build the Release editor and CarverEngineTests. Run the normal test suite from the repository root. For optional scene checks, stage copies of main, Test and BeaconCrag under `build/Release/LightingChecks` as `PGmain`, `PGTest`, and `PGBeaconCrag`, retaining the `.scene.json` and `.carver.json` suffixes.

```powershell
$env:CARVER_STATIC_PROBE_TEST='1'
$env:CARVER_STATIC_PROBE_FIXTURES='1'
& build/Release/bin/CarverEngineTests.exe '--test-case=Static probe GI*'
```

The fixture option writes isolated Wallmain, WallTest and WallBeaconCrag scenes, ordinary sky caches and camera pairs under the build folder. Each has two enclosed rooms outside the source level with a 2 cm wall between them. Only one side has a lamp. Use the two lines of each `Wall*.camera.txt` as dark and bright cameras with the following flags.

```powershell
foreach ($tag in 'Wallmain','WallTest','WallBeaconCrag') {
  $cameras=Get-Content "build/Release/$tag.camera.txt"
  $index=0
  foreach ($side in 'dark','bright') {
    & build/Release/bin/CarverEngine.exe "build/Release/LightingChecks/$tag.scene.json" --offscreen --hide-ui --frames 60 --tile-clusters --tile-check 7 --static-probe-gi --carver-debug nooverlay --camera $cameras[$index] --screenshot "build/Release/$tag-$side.bmp"
    if ($LASTEXITCODE) { throw "Capture failed for $tag $side" }
    $index++
  }
  python -B scripts/check_static_probes.py "build/Release/$tag-dark.bmp" "build/Release/$tag-bright.bmp"
  if ($LASTEXITCODE) { throw "Divider failed for $tag" }
}
```

The checker requires less than 1% of the lower third of the dark-side image to exceed 8/255 in green, at least 50% of the bright side above that level, and under 1% missing support in each whole image. These controls test a known flat partition. They do not establish that every wall shape is light-tight.

For unmodified staged levels, use the same flags with a matching sky cache in `build/Release/<stem>.lighting`. Check 1 renders Lit without local reflection captures, 7 isolates bounce, 8 draws 3D placements in probe mode, 12 shows support, and 17 renders Lit with local reflection captures and requires at least one capture. Omit `--static-probe-gi` for the saved path comparison using a matching `<stem>.lighttiles`. Each timing file reports the measured render section including CPU submission and waiting for the GPU. Startup and the solve are excluded.

| View | Camera (x, y, z, yaw, pitch) |
| --- | --- |
| Main, Chamber B | `31,1.55,-4,-90,18` |
| Test, Chamber 9 | `30,0.9,-38,-166,6` |
| Beacon Crag | `0,7,25,0,-10` |

### Paired cost checks

For check 1 with static GI and clusters, append `--compare-cost gather`, `local`, `fog`, `hiz` or `lod`. The engine alternates full and reduced frames in the same run. Warmup and the screenshot are excluded from timings. Use `--probe-rays 64 --probe-bounces 2 --probe-spacing-cm 100` to set the preview explicitly. Check 9 shows green support, red plane rejection, yellow insufficient visibility or weight, blue inactive points and magenta outside the grid or hemisphere. A pixel can encounter several rejections. The color indicates the furthest stage reached by any corner.

The capture's `.clusters.txt` reports camera command counts after selection. Source triangles cover linked leaves only. Drawn triangles include surviving parents and leaves. Other draws and shadow passes are separate. Offscreen checks disable SSR and temporal history. Check 1 also omits local reflection captures. The cluster test enables camera culling, Hi-Z and LOD with GPU shadow and local list options disabled. Use these comparisons to isolate costs and verify coverage, not to predict play FPS.

## Initial prototype baseline

The Release build ran offscreen on an RTX 4070 SUPER at 1920 × 1080. These are single-view comparisons with local reflection captures excluded from both sides (check 1). Each median covers 38–47 measured frames. These numbers include CPU submission and queue drain. They cannot predict laptop performance. The original level and layout JSON matched each staged pair. Beacon Crag needed fresh lighting caches in the staging directory.

| View | Saved path bake | Static probes | Active probes | Field | Missing pixels |
| --- | ---: | ---: | ---: | ---: | ---: |
| Main, Chamber B | 3.97 ms | 2.52 ms | 7,138 | 3.24 MiB | 0 |
| Test, Chamber 9 | 2.12 ms | 2.96 ms | 10,757 | 3.58 MiB | 0 |
| Beacon Crag | 4.28 ms | 5.11 ms | 14,952 | 3.52 MiB | 1,025 |

The missing count is the number of magenta pixels (red and blue above 220, green below 20) in the 1080p coverage view. The controlled divider passed on both CPU and GPU in every level. The GPU cluster and Hi-Z checks reported no overflows. Full Lit with local reflections (check 17) also ran in Main and Test. Beacon Crag has no reflection captures enabled, so check 17 refuses it as expected. Cold launches hit the 15-second limit during validation and succeeded on retry. The memory, frame and time guards stayed in place.

Keep the prototype opt-in. Beacon Crag needs more work on small details. Compare the cost and visibility on laptop hardware and test oblique partitions before considering a default change.

## Compact preview checks at 1080p

The rebuilt Release editor on an RTX 4070 SUPER used Auto, 96 rays and one bounce. Each missing count is a measurement of one camera, out of 2,073,600 pixels. The divider tests passed both on the original dense field and with compact storage at 32 rays and two bounces. CPU checks also covered a closed cavity with unit red emission and 50% diffuse reflectance. Every lobe stayed within 3% of the expected geometric series across five ray counts and four path lengths.

| View | Actual spacing | Active | Uploaded | Missing | Gather delta |
| --- | ---: | ---: | ---: | ---: | ---: |
| Main, Chamber B | 75.0 cm | 27,338 | 3.50 MiB | 0 | 1.43 ms |
| Test, Chamber 9 | 106.8 cm | 25,822 | 3.25 MiB | 0 | 1.95 ms |
| Beacon Crag | 120.1 cm | 22,607 | 3.00 MiB | 534 | 2.77 ms |

The gather delta compares full frames with the GI lookup omitted in the same run. It includes the effect of dependent texture reads and shader work. Bake ray counts affect CPU generation cost, while grid spacing changes both placement and texture locality.

In Beacon Crag, check 9 attributed 459 pixels to inactive corners and 75 to axial blockers. The old grid left 1,025 pixels unsupported. No cross-wall fallback was added. The smooth sphere beside the pink wall in Test went from 6,874 missing pixels to zero at `-21.35,0.56,-27.94,0,-21`. The cut sphere at `-4.4,1,6.25,-34,-8` also had zero missing pixels. It still had 5,496 weak pixels. Very narrow spaces and oblique partitions need more testing.

### Sponza

The camera at `10.5,0.72,-0.9,86,9` produced the same final draw counts in ten runs. From 1,797 linked leaves and 275 possible parents, 788 leaves and 171 parents drew 145,329 triangles versus 229,207 at full leaf detail. Other indirect draws added 44,303 triangles. These counts exclude direct draws and shadow passes. The 547,020 figure in the timing file is an upper bound before indirect rejection.

Two paired runs per feature used 250 cm spacing, 32 rays and one bounce to fit within the validation timeout. Each pair included 22 full frames and 22 frames omitting one feature. The differences between medians were 2.34–2.98 ms for local lights, 1.49–2.04 ms for fog and 0.49–0.84 ms for the GI lookup. Hi-Z and LOD individually moved the medians by less than 0.12 ms in either direction. Local lights feed fog, so these differences overlap. Absolute frame times varied substantially across runs. Compare within a pair only. These offscreen figures cannot assign costs to interactive SSR or local reflection captures.

Next, separate fog lighting, shadow map updates and PCSS filtering for the two point lights before changing shadow quality or cluster sizes.
