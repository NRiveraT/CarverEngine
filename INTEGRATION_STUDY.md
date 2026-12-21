# Integration study

These are candidates for evaluation. No external code, assets, model weights or services have been added to the engine. The first two experiments can use our existing importer and test scenes. Verify the exact version, dependencies, content rights and required notices before shipping anything.

## First experiments

1. **Validate lighting on a known surface.** [Lightmap Baker By EnG](https://github.com/EmberNoGlow/lightmap-baker-byeng) documents a CPU baker with a UV-mapped OBJ input, UV rasterization, point and directional lighting and soft shadows. Its MIT code can inform a comparison fixture. Create a square with UVs covering the unit square, a thin occluder and one directional light. Compare the hard shadow boundary and lit fraction with Carver's direct visibility at the same world points. Disable ambient and match winding, texel centers and light direction. Compare linear values before tone mapping. The documented tool does not establish a multi-bounce reference. Keep the independent patch integral for that. Importing an OBJ into a second baker on every Carver edit would reintroduce the UV and scene conversion costs we avoided in [35O](OFFLINE_LIGHTING.md).
2. **Test a whole animated character import.** [Mesh2Motion](https://mesh2motion.org/) exports multiple clips in one GLB. Its site identifies MIT code and CC0 animations. Use an owned test mesh with idle, walk and run. Check bind pose, scale, names, root lock and transitions driven by Logic Board speed. Reimport with the clips reordered and verify that the animation board keeps the assigned clips. A user-supplied model retains its own terms.

## Rendering

- **Moving receivers.** The [Speedball GI showcase](https://github.com/norio/speedball-gi) is an MIT Three.js/WebGPU project with probe fitting, visibility diagnostics and temporal controls. Reproduce its simple colored-wall test with a moving receiver and a thin partition. Compare our fallback against the offline result at fixed stops. Record leakage, change at the coverage boundary and time to settle. Evaluate a small, capped moving probe volume only if these tests demonstrate a gap. Route the result through the existing coverage blend so static bounce is counted once.
- **Water.** [Clearwater](https://github.com/Aureliengmz/clearwater) separates FFT waves, local ripples, caustics and the Fresnel and absorption shader in an MIT WebGL2 example. Start with a single shallow plane, depth absorption and existing reflection probes. Check tile edges, shore intersections and shadowed fog before adding a bounded ripple grid. Measure additional targets and texture reads at 1080p before considering FFT waves or projected caustics. Keep the feature optional.

## Character authoring

- **Authoring outside the engine.** [Humanoit](https://github.com/azakhary/humanoit) offers a neutral GLB export with clips and a posed wardrobe export. Compare bone hierarchy, inverse bind transforms, skin weights and material slots. Keep Companion and native simulation external. Its [license inventory](https://github.com/azakhary/humanoit/blob/main/LICENSES.md) separates the MIT editor from much of the character data, artwork and third-party dependencies.
- **Finger quality comparison.** [AccuRIG](https://www.reallusion.com/auto-rig/accurig/) provides guided hand rigging and FBX export. Use the free standalone tool separately on the same owned mesh, convert through a DCC tool to GLB, and inspect finger spread and a closed fist. Check axis and scale after conversion. No installer or vendor content would ship with Carver.
- **Deferred automatic weights.** [SkinTokens](https://github.com/VAST-AI-Research/SkinTokens) predicts a skeleton and vertex weights. Its documented inference floor is a CUDA-capable NVIDIA GPU with 14 GB of memory. Keep this optional and offline on a suitable machine. Test influence truncation, normalization and fingers against the same poses. Review model checkpoint rights separately from the MIT code.

## Gameplay

[Bruno Simon's Folio](https://github.com/brunosimon/folio-2025) describes a useful vehicle update order. Sample inputs, apply forces before physics, read the simulated pose after physics, then update presentation and camera. Test one vehicle over a ramp with a variable render rate and a fixed simulation rate. Inspect jitter after a collision. Use the [MIT implementation](https://github.com/brunosimon/folio-2025/blob/main/license.md) as an ordering reference and keep gameplay in authored fragments and boards. Check for missing physics hooks before proposing engine work.
