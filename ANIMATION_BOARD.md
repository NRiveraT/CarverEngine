# Animation Board

Animation Boards are the states of a body now. [docs/guide/states.md](docs/guide/states.md) explains the window, the ready sets and the nodes. Old boards open and are converted.

- Speed, Rise and Falling are measured for every actor in Play. Falling starts with a jump or a drop of more than 12 cm. **Bind Ground Speed in Logic Board** on a mesh is only needed when a board should set another speed.
- On a skeleton with two legs the feet decide how fast a walk plays: the importer measures at which speed they stand still on the ground.
- A state change takes over at once, and what the old pose differed from it dies away (inertial blending, D. Bollo, GDC 2018).
- With nothing selected, `Bones` in the window of the states chooses the bone that is kept in place, the bone that turns with Aim Pitch, the hand that reaches the IK target of the mesh, the bone that carries child meshes and whether the move carries the body. No vertical or rotational extraction.
- The Mesh component exposes playback rate, pause, restart, state signal, aim pitch, layer weight, IK target and weight to logic boards. IK solves a two-link chain toward a mesh-space target in metres.
- GPU skinning uses a bounded source and palette cache (16 MiB), the 32-pose / 16 MiB posed mesh cap and a CPU fallback.

## Keep a clip in place

Double-click the skeletal mesh in Content Browser. In Skeleton and animations select Run. Turn on **Override board root motion**, turn off **Enable Root Motion**, and turn on **Force Root Lock**. Start with **First frame** and **Automatic**. Choose the actual travelling bone if the rig has multiple roots. Repeat for Walk_F or any other travelling clip.

Enable Root Motion permits character displacement when the board drives the character. Force Root Lock holds the visual pose in place independently, before blending. Leave Preserve Vertical Motion off for a full translation lock. Use Lock Rotation to hold facing. Reference pose and Zero are available for rigs with an offset first frame. Settings save automatically per imported asset in assets/animation/<id>.motion.json. Clips without overrides follow the board.
