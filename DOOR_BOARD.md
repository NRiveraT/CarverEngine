# Build a door from an empty board

Use two ordinary Object actors. This keeps the trigger stationary when the door swings. No Tick node or movement rule is required.

## 1. Place the sensor

Create an Object actor named Doorway. On its default Mesh, choose Box, turn off Visible and enable Trigger box. Set local offset to (0, 1, 0) and scale to (3, 2, 3). Save and place it at floor height in the center of the opening. The green wire box shows its extent in edit mode.

Alternatively use Add Component → Trigger Box on an existing actor such as a wall switch. Select it in the component tree to edit the transform. Its box follows its parent. Rename it for easy selection. Moving collision is independent and should normally stay off for sensors.

## 2. Build the panel

Create another Object named Door. Its origin will be the hinge. On its Box mesh set offset to (1, 1, 0), scale to (2, 2, 0.1) and enable Moving collision. Place the actor at the left jamb, at floor height. This puts the panel center one metre from the pivot. Use unit scale on the actor. For an imported panel, fit a separate invisible box to the panel if its model bounds differ from the unit box.

## 3. Wire the behavior

In the Door Logic Board add Begin overlap and End overlap. Select each and choose the same Doorway instance and mesh in Listen to trigger. The instance number distinguishes copies. Add Tween, Blend transform, and Set local pose.

| Output | Input |
| --- | --- |
| Begin overlap · Exec | Tween · Forward |
| End overlap · Exec | Tween · Reverse |
| Tween · Update | Set local pose · Exec |
| Tween · Alpha | Blend transform · Float |
| Blend transform · TRS | Set local pose · TRS |

In Tween choose 0.8 seconds, Smooth step, zero additional legs. In Blend transform set Rotation Y to 90 degrees, position to zero and scale to one. Use −90 to open the other way. For a sliding door leave rotation at zero and set Position X to the travel distance. Compile, save and test in level Play. The asset preview has no other placed actors.

## 4. Filter the event before driving the tween

With no filter, each actor that enters or leaves fires its own event. A solid panel touching a separate doorway sensor can itself be an occupant. For a player-only door, insert Filter actor on both paths and choose Player. For a pressure plate:

1. Place a separate plate actor with a thin Trigger box. Put its top slightly above the floor so the resting crate intersects it. Choose the plate in both events under Listen to trigger.
2. Create an Object actor named Crate. Give its mesh Moving collision for a solid box, or Overlap participant for a query-only box. Scale controls the box dimensions. Place one or more instances. This does not simulate gravity or pushing.
3. Drag from Begin overlap → Overlapping Actor and search for Filter actor. The editor connects the Exec and Actor inputs together. Choose Class, select Crate, and turn on First in / last out. Connect the filter's Exec output to Forward, replacing the direct connection.
4. Repeat for End overlap with the same settings and wire the filter to Reverse. The first crate opens the door. The last crate leaving closes it, even if the player stays on the plate.
5. Use Instance to require a specific crate, or Any to include all participants. Exclude matches inverts the selection. Actor position reads the event actor's root position. Each actor counts once even when several boxes overlap. The trigger owner's own boxes are excluded.

## Variations

- Hold to open. Replace the two overlap events with Interact pressed and Interact released using the same trigger. Check Player → Input → Interact (default E). Leaving while holding releases it.
- Press to toggle. Connect only Interact pressed to Toggle. Reverse mid-travel preserves the current phase.
- Add feedback. Wire Started, Reversed or Finished to separate Log message nodes. Select an execution wire to change which tween signal fires it.
- Make a looping light. Wire Begin Play to Forward, enable Loop forever and Ping pong. Multiply Alpha by peak intensity and use Update for Set Intensity. Loop fires on each leg that repeats. Finished fires at the final endpoint in either direction. Pause retains the phase. Resume continues it and emits Started. Stop resets to zero and emits Update then Stopped.

## Scope

Trigger sources use persistent component IDs and placed instance IDs. Place and bind a new source when moving a behavior to another level. Overlap events include the player capsule and up to 1,024 participating actor boxes. Interact pressed and released use player input, so overlapping interaction zones can both fire. A trigger checks occupancy each simulation step. It does not sweep between frames or test line of sight.

Moving collision follows rigid box poses in Play. Avoid shearing a child by rotating it beneath a nonuniformly scaled parent. The pool is capped at 1,024 boxes. The panel has no automatic obstruction stop, crush response or swept push. Keep the sensor large enough to cover the swing area.
