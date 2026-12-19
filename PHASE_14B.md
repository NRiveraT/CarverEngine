# Carver fog guide

## A pool of mist in a dry cave

1. In World Settings → Fog, choose Clear haze. This leaves local volumes active.
2. Use Add → Fog volume. Select the box in the Outliner and position it with the viewport gizmo. Scale sets its full dimensions in metres. Put the bottom just below the floor and the top below the ceiling.
3. In Details, leave Follow floor on. Try Half visibility of 3 m and Half height of 0.4 m. At 0.8 m above the floor, density is one quarter of its floor value. The contrast strip illustrates base density before lighting, fade and noise.
4. Set Breakup to zero while placing the volume. Then try 0.5 with Wisp size 2 m and Wind X 0.15 m/s. Still air freezes drift. Turn off Follow floor for a filled box.
5. Duplicate with Ctrl+D to cover another patch. Overlaps add density. Game view hides editing guides.

Each box stores one 16 × 16 height field along its local up axis. It uses the highest static surface inside the box from Carver, evaluated CSG and standalone meshes. Empty columns start at the bottom. A bridge and the path below need separate boxes. Moving actors do not deform this field.

## Sun and flashlight

Choose Cave haze, enable Volumetric fog and start with Shaft range 30 m indoors. Shorter ranges improve nearby depth detail. Beyond the range, global haze continues analytically. The sky distance defaults to the volume range in volumetric mode. Low mist places the global base 1.6 m below the camera when clicked.

Sun, Flashlight and Other lights control scattering in air. Surface brightness stays independent. Lights need shadow maps. Player lights take priority among up to four local casters. Check the light range and shadow settings if there is no beam. Shadow diagnostics bypass volumes.

## Limits

Four local boxes. The shared 160 × 90 × 32 RGBA16F volume has a nominal 3.52 MiB payload before driver overhead. It is allocated once on demand, retained until shutdown and reused across viewport sizes. No history buffer or extra shadow atlas. Unsupported texture formats fall back to analytic haze. The fixed grid trades detail for bounded storage. Narrow beams or very thin distant mist may disappear between samples. Hardware performance and appearance have not been tested.

## Assets

Assets → Models → Edit beside a material slot opens its shared material. Search by name in Materials. Press Enter to rename. Changes affect other scene users of the same material. External actor files are not rewritten. The importer retains its 32 MiB source cap and rejects required glTF extensions.
