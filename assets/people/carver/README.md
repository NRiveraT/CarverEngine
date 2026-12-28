# Carver

The template character of the engine: a new level begins with him, and a project without a player of its own plays as him.

- `carver.glb`: 89,986 triangles, two materials (`Shell`, `Joints`), pictures of 2048 and 1024 pixels, 1.83 m tall, the `game_engine` skeleton
  of 81 joints, so every stock move fits him.
- `../carver.person.json`: his name, his body, how fast he walks and runs, how high he jumps.

Where he comes from: concept pictures and the fine model were generated with Tripo on a paid plan, for this project. The fine model
(5 million triangles) was then reduced, unwrapped, baked and given the skeleton with Blender scripts. Those scripts are not in the
project yet.

Known weak spot: when both arms rise above the shoulders, the chest shell is pulled along. Walking, running, jumping and crouching do not show it.
