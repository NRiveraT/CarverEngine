# Reviewing a Carver move

Use the paths below relative to the active Carver checkout. The worked snapshot matches the local strafe and walk assets and their generator on `carver-next` at `2a0baed`. Verify the current rig and runtime before applying its observations elsewhere.

## Source clip

The optional [Python probe](../scripts/inspect_clip.py) only reads binary glTF moves. From the checkout root, with the shared skill in its normal location, run

```powershell
python -B .agents/skills/carver-animation/scripts/inspect_clip.py --require-node spine_01 --require-node upperarm_l assets/moves/strafe_left.glb assets/moves/strafe_right.glb assets/moves/walk.glb
```

Use the selected project's paths and node names. Python 3 with the standard library is sufficient. The script accepts one animation per GLB with named skeletal channels, embedded dense float keys and linear or stepped interpolation. It does not inspect style files, call Blender or launch Carver.

Repeat `--require-node` for any specific names used in a diagnosis. The check requires exactly one matching GLB node per name in each file. Under `verified_nodes`, `tracks` lists authored channels. A missing rotation channel yields `null`. A constant one yields zero. A node in the source file still needs a confirmed target mapping. If the command fails, report the error and withhold the affected comparison.

Each output line names the file, hash, last key time, changing translations and scales, and largest local orientation change at any stored key relative to that track’s first key. The comparison treats opposite quaternion signs as identical. The optional `--threshold-deg` filters roundoff in this report only. No joint count is a quality target.

| Bundled move | Changing local rotations above 0.001° | What to inspect |
|---|---|---|
| strafe_left, strafe_right | 6 of 49 each | Only thighs, calves and feet rotate. The pelvis translates. Spine, head and arms hold their local orientations. |
| walk | 21 of 52 | The left upper arm departs from the first key by up to 38.1°. The lowest spine joint reaches 10.5°. These are comparisons for this walk only. |
| jump | 15 of 48 | The 0.8 s source is only one state. Inspect its handoff to falling or landing. |
| land | 17 of 50 | The 0.467 s recovery is a separate clip. Check the first contact against the controller. |

The strafe result follows from `make_strafe` in `tools/characters/moves.py`. Its leg targets and pelvis position vary, while its arm, head and spine angles repeat. Inspect `tools/characters/moves.json` for the recipe and `assets/moves/library.json` for event and source metadata. Rebuilding the library rewrites content. A review does not need that step.

For example, an observation is “The source left strafe holds the local upper-arm rotation throughout the clip.” A proposal is “Test a delayed arm response for an unarmed stance.” The amount of visible stiffness on the player remains unverified until the target and its layers have been viewed in motion.

## Target and gameplay

1. Inspect the intended person and move in **Window → People → Moves**. Confirm the clip actually selected, including fallbacks, active styles, layers and prop attachment. Check the raw, fitted and gameplay poses at the same phase. A static local rotation can still move in world space through its parent.
2. Use the move warnings as leads. `CheckMove` in `src/engine/scene/MoveLibrary.cpp` estimates motion under a stationary clip, then checks ball drift, floor penetration, loop closure and joint-speed changes. Its 4 cm slide and 2 cm floor warnings belong to this diagnostic. The floor estimate uses joint height relative to rest. A move without a compatible rig may return no warnings.
3. In Play, use the same rig and test surface. Compare start, sustained motion, reversal and stop. `GaitOf` in `src/engine/scene/Animation.inl` estimates speed and foot contact from the pose. The step-driven path in `src/engine/scene/States.cpp` uses that gait for phase and rate. Inspect the active state and actual speed before changing the nominal metadata. Jump, fall and landing transitions also live in `States.cpp`.
4. `BodyMotion::Plant` in `src/engine/scene/Motion.cpp` adjusts the legs. The `player.slide` field in `src/engine/App.cpp`, when available, reports the largest accumulated horizontal ball-of-foot travel during a tracked plant since Play began, in millimetres. Compare fresh runs. This is a running maximum, so an earlier bad plant can hide a later improvement. It cannot isolate the bad frame or diagnose heel lift alone.
5. For a closer test, track the intended contact point relative to the supporting surface. During a fixed interval measure the largest horizontal distance from its first position, then separately measure maximum penetration normal to the surface. On a moving or tilted surface, use support-local coordinates and the contact plane. A pivot changes the anchor. Exclude intentional sliding. For loops compare pose and velocity on either side of the seam at the same phase. Derive tolerances from scale, camera and the accepted reference.

## Small review package

- One agreed action and source, target rig, state, travel speed, camera, ground and any aim layer.
- A few labeled key poses and a matched, real-time gameplay comparison. Slow playback helps isolate a suspect interval. For gait, use front and side views to diagnose the issue. For a grab include the prop and the hands.
- One observation with time or phase, one plausible cause, one change to test and its outcome. Mark each view or measurement that is missing. If only source data is available, stop the claims there.

**Example instruction for Fable**

> Review the unarmed left strafe at its nominal 1 m/s. Compare the source, fitted rig and actual gameplay where available. Show the lead contact, weight acceptance, trailing-foot gather and push. Keep the ground, speed and camera matched. In a separate study, hold the legs fixed and test a chest response with delayed forearms and a stable gaze. Compare against a real sidestep and report any new foot slip or aim error. Leave the original intact. Show blocking before polishing.
