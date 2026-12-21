# Animation Board

## Try Mannequin Locomotion

Open main, then Player > Viewport. Select SK_Mannequin and choose Mannequin Locomotion in Anim Board. Click **Bind Ground Speed in Logic Board**. Inspect the generated behavior and save the Player. This action creates ordinary editable Tick and component read/write nodes. It does not change the level. The supplied board matches the current project's Mannequin asset ID. The original Player file is unchanged.

The player controller measures horizontal displacement after collision at each physics step. The next gameplay update samples that speed, filters it over 0.12 seconds and evaluates Idle at rest, Walk_F at 2.5 m/s and Run at 4.5 m/s. Adjacent clips share normalized stride phase. Crouch blends toward walk. Edit speed thresholds to match your controller. Existing Player mesh offsets are camera-relative.

## Authoring

Double-click a board under Content Browser > Anim Boards, or use Create Anim Board in a skeletal mesh. Save writes a project .animboard. Compile validates clip and joint references and transition endpoints. Preview evaluates the unsaved draft.

- Pose page controls the base pair or three-point speed blend. The state machine page supports draggable state headers and ordered From / To rules. Zero is the base pose. Conditions use ground speed, State Signal or Falling (Boolean). Use Falling == True from locomotion to the airborne state and Falling == False to return. The player supplies this flag from character ground contact. Old Falling comparisons use >= for True and < for False. Numeric thresholds on those edges are ignored. State changes crossfade the dominant outgoing clip into the destination. Use State Signal for custom gameplay decisions.
- The Mesh component exposes playback rate, pause, restart, state signal, aim pitch, layer weight, IK target and weight through the field registry. The single normalized marker produces a one-update Animation Marker boolean readable on the next logic step. Read it before driving effects. This is not a multi-track event editor.
- Select a Child socket bone to attach direct descendants to that joint in Play. One socket per animated parent. Root lock holds position and orientation at frame zero. Drive character uses horizontal distance from the locked bone along movement input, through character collision. No vertical or rotational extraction. Leave it disabled for in-place clips.
- Layer clip overrides the selected bone and descendants. Aim rotates one joint around local X. IK solves a two-link chain toward a mesh-space target in metres. Feed targets externally. Automatic terrain traces are not included.
- A standalone mesh can select a board and uses base defaults. Character and per-instance board inputs are actor features. The pose page uses a fixed processing order. The state machine supports up to 16 added states and 48 transitions.
- GPU skinning uses a bounded source and palette cache (16 MiB), the existing 32-pose / 16 MiB posed mesh cap and CPU fallback. One visible skeletal editor view gets a shared 512 square depth-tested preview. Additional views use the bounded CPU path. Preview shading is simplified. Validate materials, frame pacing, shadow motion, collisions, camera-relative placement and GPU output on hardware separately.

## Original layout target

```text
┌──────────────────────────────────────────────────────────────────┐
│ Character.animboard                Save   Compile   Preview     │
├───────────────┬──────────────────────────────────────────────────┤
│               │                                                  │
│  3D PREVIEW   │   ┌──────────────┐     ┌──────────────────┐      │
│               │   │ Locomotion   │────▶│ Layered Blend    │──┐   │
│      O        │   │ State Machine│     │ Spine and above  │  │   │
│     /|\       │   └──────────────┘     └────────▲─────────┘  │   │
│     / \       │                                 │            │   │
├───────────────┤   ┌──────────────┐              │            │   │
│ PARAMETERS    │   │ Aim Offset   │──────────────┘            │   │
│               │   └──────────────┘                           │   │
│ Speed    320  │                                              ▼   │
│ Falling   □   │   ┌──────────────┐     ┌──────────────────────┐  │
│ Aiming    ☑   │   │ Final Pose   │◀────│ Foot IK              │  │
│ Pitch     12  │   └──────────────┘     └──────────────────────┘  │
├───────────────┴──────────────────────────────────────────────────┤
│ ▶  ▮▮    ───────────────●──────────────────────    0.72 / 1.40  │
└──────────────────────────────────────────────────────────────────┘
```

## Keep a clip in place

Double-click the skeletal mesh in Content Browser. In Skeleton and animations select Run. Turn on **Override board root motion**, turn off **Enable Root Motion**, and turn on **Force Root Lock**. Start with **First frame** and **Automatic**. Choose the actual travelling bone if the rig has multiple roots. Repeat for Walk_F or any other travelling clip.

Enable Root Motion permits character displacement when the board drives the character. Force Root Lock holds the visual pose in place independently, before blending. Leave Preserve Vertical Motion off for a full translation lock. Use Lock Rotation to hold facing. Reference pose and Zero are available for rigs with an offset first frame. Settings save automatically per imported asset in assets/animation/<id>.motion.json. Clips without overrides follow the board.
