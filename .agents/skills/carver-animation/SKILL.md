---
name: carver-animation
description: Author, review or debug Carver character animation, including movement clips, posing, gait, retargeting, jump timing, foot contacts and gameplay transitions. Use for animation work even if the owner names only a move.
---

# Character animation for Carver

Work on the action, rig and camera the owner named. A critique is read-only. For an authorized edit, preserve the original and work on a versioned copy in the intended project. Use disposable inputs for editor tests that can rewrite data.

## Establish intent

Write one sentence naming the action, motivation, stance, load, direction, speed and camera that matter. An unarmed sidestep and a rifle strafe have different shoulder constraints. Identify what the controller moves, what the clip moves and any aim, contact or prop layers.

Prefer the owner's approved take, footage or brief. Match side, phase, speed, load and intent. Record the source and useful time range. For borrowed motion, verify provenance and reuse rights. Without a matched performance, label new timing and poses as a study. Keep departures from the brief separate for review. The [walk, sidestep, jump and lift exercises](references/exercises.md) illustrate principles. Their timings are examples.

Verify clip names, rig nodes, rest pose, units, axes, events and engine features against the selected asset and current code before relying on them. Use the [source probe](references/carver.md) for supported GLBs. A missing or ambiguous mapping stays unresolved until checked. Never invent a joint, API, capture, reference, approval or measurement to fill a gap.

## Find the first place the motion goes wrong

Compare the source clip, the fitted target in People → Moves, then gameplay with the actual state transitions, collision, layers and foot placement. Inspect only as far as the task needs. Use [Carver checks](references/carver.md) for playback and evidence.

- If the source already reads poorly, address pose, support, silhouette or spacing first.
- If the fitted body introduces the error, check rest pose, axes, scale, bone mapping and reach.
- If the error starts in Play, inspect speed, phase, blends, displacement ownership and constraints before changing keys.

## Revise one observable problem at a time

1. Mark the reference at contact, load, change of direction, release and recovery as applicable. Record times, supporting foot or prop, and what has to stay fixed. Use heel and forefoot separately when the foot rolls.
2. Block the action in stepped poses. Check balance, line of action, opposing hips and shoulders, and the silhouette at gameplay scale. Inspect a pose strip against the reference before smoothing. Respect any owner-requested approval point.
3. Add breakdowns to control paths and spacing. Compare equal-time samples and trace the hips, head, wrists or feet. Spline after the poses read. Offset follow-through only where inertia, the task and reference support it. Avoid adding noise to a rigid pose.
4. Fit contacts on the target rig. Preserve intended pivots and releases. Check the engine result at normal speed first, then slow playback or frame steps for diagnosis. Test entry, loop and exit, including a reversal or interrupted action if relevant.

## Report

Separate **observed** (asset or capture, time or phase, values and units), **proposed** (creative choice or hypothesis) and **unverified** (missing view, test or reference). Give the owner the matched before/after view for an edit. If unavailable, say what is missing. Claim a gameplay improvement only after reviewing the changed motion in Play at the intended speed and camera. A source probe, still frame or successful build alone cannot establish that. Keep the next experiment to one testable change.
