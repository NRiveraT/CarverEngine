# Logic Board • component targeting and transforms

## Test four lights

1. In Player & Actors, open Level and choose Add four-light rig. Open Four Lights → Logic Board. The four Begin Play writes set 50, 100, 150 and 200 cd. Check the readouts in Viewport → Simulate.
2. Right-click empty canvas or use + Add node. Search for Set Intensity. One Light setter serves all four instances. Choose the intended lamp in Target. Alternatively, add a Light reference, choose its lamp, select its pink output and right-click the canvas. Pick Set Intensity to connect the target automatically. Supply a Float and an execution wire. Begin Play runs once and Tick repeats every frame.
3. Rename a lamp and save. Reopen and simulate. Its intensity should follow the component even when names match. Save older assets once to persist newly assigned IDs.
4. Remove the targeted lamp. Its node and wires should remain with a missing binding. A new lamp with the old name must not inherit the binding. Undo the edits to restore the original lamp or explicitly choose a replacement. Redo removal to check the diagnostic again.

Context sensitive search uses available component types and the selected output. Turn it off to browse the wider catalog. The compiler still requires compatible targets. Reflected fields expose getters and, where writable, setters. Component references belong to this actor. Physics shape dimensions are read-only.

## Split inputs

Open XYZ or TRS on an unwired socket and choose **Split into float pins**. The lower section of the card exposes X/Y/Z or all nine position, rotation and scale channels. A, B and C identify the parent input. Connect a number output to A X and edit A Y and A Z on the card. Click Split and choose Merge channels after disconnecting child wires. Stored constants survive both operations.

## Recipes

Edit unwired inputs directly on a node. Drag a number or Ctrl+click to type, toggle a checkbox, or open XYZ, TRS or Choose for compound values and component targets. A wire overrides the saved default until disconnected. Make vector starts each axis at zero. To double a value, connect it to Multiply and enter 2 in B. Divide returns zero for denominators within 0.000001 of zero. Multiply by factor keeps the original editable constant.

- **Move along X and Z.** Connect a vector to Set world position. Select the value wire and disable Y. The setter preserves the current Y. Transform wires allow separate channels for position, rotation and scale.
- **Aim a light.** Feed source and destination positions in the same coordinate space into Look at rotation. For a local rotation setter, first bring both points into parent space with Inverse transform point.
- **Orbit another object.** Choose the pivot in Get object transform. Connect Break position to Orbit actor's pivot. Connect Make vector (0, 90, 0) to the rotation delta and Begin Play to execution for a quarter turn. For continuous movement, drive Y with degrees per second multiplied by Delta seconds and execute on Tick. Orbit changes facing too. Use Rotate around pivot and Set world position to keep facing unchanged. Object IDs are level-specific. Other actors supply their pre-step poses during Play.
- **Project onto a floor.** Project point on plane takes a point, a point on the floor and the floor normal. Project on plane takes a displacement and a normal.
- **Build a pose.** Make transform takes position, rotation in degrees and scale. Supply (1, 1, 1) for unit scale. Transform point includes translation, rotation and scale. Transform vector omits translation. Transform direction applies rotation alone.

Actor local values are relative to the placed pose. Component fields reflect their own stored offsets and supported channels. Player world movement remains under the character controller. Rotations use Y-X-Z order with forward along negative Z. The transform representation cannot retain shear from arbitrary nonuniform scaling and rotation.

## Actor and math node reference

Exec rows also need an execution input. The table lists data inputs in order. Component-specific nodes and Get object transform are separate from this list.

| Node | Data inputs | Output |
|---|---|---|
| Add | Float, Float | Float |
| Subtract | Float, Float | Float |
| Multiply | Float, Float | Float |
| Divide | Float, Float | Float |
| Make vector | Float, Float, Float | Vector |
| Vector X | Vector | Float |
| Vector Y | Vector | Float |
| Vector Z | Vector | Float |
| Add vectors | Vector, Vector | Vector |
| Subtract vectors | Vector, Vector | Vector |
| Multiply vectors | Vector, Vector | Vector |
| Divide vectors | Vector, Vector | Vector |
| Scale vector | Vector, Float | Vector |
| Length | Vector | Float |
| Length squared | Vector | Float |
| Normalize | Vector | Vector |
| Dot product | Vector, Vector | Float |
| Cross product | Vector, Vector | Vector |
| Lerp vector | Vector, Vector, Float | Vector |
| Project on axis | Vector, Vector | Vector |
| Project on plane | Vector, Vector | Vector |
| Project point on plane | Vector, Vector, Vector | Vector |
| Reflect vector | Vector, Vector | Vector |
| Rotate vector | Vector, Vector | Vector |
| Unrotate vector | Vector, Vector | Vector |
| Rotate around pivot | Vector, Vector, Vector | Vector |
| Rotate around axis | Vector, Vector, Float | Vector |
| Look at rotation | Vector, Vector | Vector |
| Forward vector | Vector | Vector |
| Right vector | Vector | Vector |
| Up vector | Vector | Vector |
| Compose rotations | Vector, Vector | Vector |
| Inverse rotation | Vector | Vector |
| Make transform | Vector, Vector, Vector | Transform |
| Break position | Transform | Vector |
| Break rotation | Transform | Vector |
| Break scale | Transform | Vector |
| Transform point | Transform, Vector | Vector |
| Inverse transform point | Transform, Vector | Vector |
| Transform direction | Transform, Vector | Vector |
| Inverse transform direction | Transform, Vector | Vector |
| Transform vector | Transform, Vector | Vector |
| Inverse transform vector | Transform, Vector | Vector |
| Compose transforms | Transform, Transform | Transform |
| Relative transform | Transform, Transform | Transform |
| Blend transforms | Transform, Transform, Float | Transform |
| Get local position | — | Vector |
| Set local position | Vector | Exec |
| Add local position | Vector | Exec |
| Get local rotation | — | Vector |
| Set local rotation | Vector | Exec |
| Add local rotation | Vector | Exec |
| Get local scale | — | Vector |
| Set local scale | Vector | Exec |
| Add local scale | Vector | Exec |
| Get local transform | — | Transform |
| Set local transform | Transform | Exec |
| Add local transform | Transform | Exec |
| Get world position | — | Vector |
| Set world position | Vector | Exec |
| Add world position | Vector | Exec |
| Get world rotation | — | Vector |
| Set world rotation | Vector | Exec |
| Add world rotation | Vector | Exec |
| Get world scale | — | Vector |
| Set world scale | Vector | Exec |
| Add world scale | Vector | Exec |
| Get world transform | — | Transform |
| Set world transform | Transform | Exec |
| Add world transform | Transform | Exec |
| Orbit actor | Vector, Vector | Exec |
