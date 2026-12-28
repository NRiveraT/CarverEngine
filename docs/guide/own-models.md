# People from other programs

A model made somewhere else becomes a person of Carver. Afterwards it can use every move of the library, be the player of a level or stand in one.

![The question after a file was dropped](pictures/own-model-question.jpg)

## Bring a model in

1. Choose `Window > People`.
2. Drop the file on the window, or press `Own model` at the top and choose it.
3. Look at the picture, write a name and press `This is a person`.

With the tool `Moves` open a dropped file becomes a move instead, so choose another tool first or use `Own model`.

The person appears in the list, and the tool `Rig` opens. Press `Walk`, `Run` or `Wave` under `Try it`.

Carver reads `.glb` and `.vrm` itself. `.fbx`, `.blend`, `.gltf`, `.obj` and `.dae` go through Blender in the background, which takes some seconds. Blender is free, from blender.org. Without it Carver says so. Then open the file in the program it comes from and export it as GLB.

Bones are recognised by their names when they come from Mixamo, Unreal and MetaHuman, Rocketbox, VRM, Rigify, MakeHuman, Mesh2Motion or Quaternius. When the names say nothing, the shape of the skeleton decides.

## When a part bends in the wrong place

![A wrong bone and the same arm after the correction](pictures/own-model-rig.jpg)

1. Open the tool `Rig`. The list shows each part of the body and the bone that was found for it.
2. Click the part, for example `Left forearm`.
3. Click the dot of the right bone in the picture. Or choose it by name under the list.

The arrow at the end of a line takes the correction back. `All as Carver found them` takes all of them back.

## A model without a skeleton

![A model without bones waves](pictures/own-model-points.jpg)

It gets one. Orange dots show where Carver believes the chin, elbows, wrists, hips, knees and ankles to be. Drag a dot to the middle of its joint. With `Both sides alike` the other side follows. Check with `Walk`, `Wave` and `Crouch`. The arms should stand away from the body in the file, otherwise they stick to it.

## Stance and size

| Value | What it does |
| --- | --- |
| `Straight A`, `Straight T` | sets arms and legs straight, when the model was made in a stance of its own |
| `Correct with rings` | choose a bone, drag a ring in the picture. `Shift` goes in steps of 5 degrees |
| `Height` | centimetres |
| `Foot height` | up or down, when the soles are not on the ground |
| `Front`, `Turn a quarter` | when the person looks to the side |
| `Fingers` | off: the hands stay as they were made |

Everything is kept in the block `rig` of the person file, `assets/people/<name>.person.json`. The file you dropped is copied to `assets/people/<name>/` and is never changed.

## Not good yet

- After each change the person is made again. That takes about two seconds.
- Twist bones and other extra bones are kept, but they do not turn by themselves.
- Shape keys for blinking and for the mouth become the clips `face_blink` and `face_mouth`. All other shape keys are dropped.
- Clothes that hang free, long skirts and hair move stiffly with the nearest bone.
- MetaHuman names are known, but no MetaHuman was tried.
