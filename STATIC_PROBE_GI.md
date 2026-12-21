# Static probe GI preview

Phase 36 is paused. Choose **World Settings → Indirect Lighting → Method → Static Probes (Preview)**. This is a session override. Selecting it leaves the saved method and surface bake alone. Wait for **Static probes ready**. Switch back to Path Traced or Approximate to compare.

In **Lit → Indirect Lighting**, use **Static Probe Bounce** to isolate the first diffuse bounce and **Static Probe Coverage** to check which surfaces have usable samples. Green means good support, red means weak support and pink means none. The separate sky and reflection diagnostics still refer to their own systems.

### Inspecting probes in 3D

With Static Probes active, choose **Lit → Indirect Lighting → Static Probe Placement**. This replaces the Surfels view during preview. Sky Probe Placement still shows the separate sky grid. The placement view draws through walls to reveal rejected locations. It shows up to 343 nearby positions and adds no geometry to the level.

- **Captured light** shows each probe's directional response. Hover a sphere for its grid index, position in metres, and the six stored RGB values. Preview gain affects the inspector only. A black center inside a mint ring is a valid dark sample.
- **Placement status** shows where probes were accepted. Change **Show** to **All positions** or **Rejected** to inspect rock (red), solids (orange), and locations too close to a surface (violet). Gray means skipped empty space. Pink means the diagnostic record and shading data disagree.
- **Ray hits** shows the fraction of rays that met geometry. Zero hits can be legitimate outdoors. Choose a slice or disable **Follow camera** and enter a grid center to hold one part of the field in view.

## Scope

The prototype uses the world-space grid and directional visibility ideas from [Speedball GI](https://github.com/norio/speedball-gi) and its [probe settings](https://github.com/norio/speedball-gi/blob/main/src/gi_settings.js). Carver computes a deterministic static field on the CPU and gathers it on the GPU. There is no WebGPU dependency or per-frame probe tracing.

- Static bake geometry includes fixed shadow casters, terrain, CSG and eligible placed actor parts. The existing bake traversal respects alpha masking. Moving objects can receive the field. Their motion does not feed light back into the field. Moving emitters retain direct lighting only.
- A change to static geometry or emitters triggers a fresh solve after edits settle. The existing worker handles cancellation and rejects stale revisions. Moving a reflection probe can reuse the diffuse field. Specular captures continue to use their own direct-light solve.
- Each valid probe traces 96 sphere directions. The first hit contributes emission and reflected sun, fixed lamps and sky. Sky misses are omitted because direct sky is evaluated separately. The new field supplies the diffuse bounce exclusively while active.
- Six cosine-weighted RGB lobes store directionality. A single denoising pass averages adjacent probes only along unblocked segments. The GPU gathers eight neighbours, checks the surface hemisphere and uses 16 directional bins of normalized distance moments. Thin broad axis-aligned blockers also carry six measured distance bounds. Unsupported points return zero bounce.
- The grid starts at 1.25 m spacing, fits all axes together and coarsens for larger levels. There are at most 65,536 positions. The RGBA8 texture takes at most 4 MiB. Temporary linear lobes plus packed field fit within 12 MiB, separate from the existing world geometry, sky and reflection budgets. A paged geometry snapshot uses one worker. The shader reuses the existing surface binding and needs at most 40 point loads per shaded fragment.
- This is a one-bounce, low-frequency approximation. Small openings can be undersampled, oblique or curved thin walls depend on statistical visibility, and tight details may lack nearby free space. A very distant fixed object can reduce detail throughout the level. There is no streaming, diffuse probe disk cache, dynamic relighting or automatic switch to this method.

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

## Prototype check

The Release build ran offscreen on an RTX 4070 SUPER at 1920 × 1080. These are single-view comparisons with local reflection captures excluded from both sides (check 1). Each median covers 38–47 measured frames. These numbers include CPU submission and queue drain. They cannot predict laptop performance. The original level and layout JSON matched each staged pair. Beacon Crag needed fresh lighting caches in the staging directory.

| View | Saved path bake | Static probes | Active probes | Field | Missing pixels |
| --- | ---: | ---: | ---: | ---: | ---: |
| Main, Chamber B | 3.97 ms | 2.52 ms | 7,138 | 3.24 MiB | 0 |
| Test, Chamber 9 | 2.12 ms | 2.96 ms | 10,757 | 3.58 MiB | 0 |
| Beacon Crag | 4.28 ms | 5.11 ms | 14,952 | 3.52 MiB | 1,025 |

The missing count is the number of magenta pixels (red and blue above 220, green below 20) in the 1080p coverage view. The controlled divider passed on both CPU and GPU in every level. The GPU cluster and Hi-Z checks reported no overflows. Full Lit with local reflections (check 17) also ran in Main and Test. Beacon Crag has no reflection captures enabled, so check 17 refuses it as expected. Cold launches hit the 15-second limit during validation and succeeded on retry. The memory, frame and time guards stayed in place.

Keep the prototype opt-in. Beacon Crag needs more work on small details. Compare the cost and visibility on laptop hardware and test oblique partitions before considering a default change.
