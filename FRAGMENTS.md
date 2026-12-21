# Learn fragments with the door and cup

A fragment is a reusable Logic Board graph. The **definition** is the shared asset. The **attachment** binds that asset to an actor and holds its local values. Each placed actor gets separate runtime state.

## Try these actors first

1. Search **Example Door** and **Example Cup** in the Content Browser. Drag both into a level as **Movable**. Place the door origin at its hinge on the floor. Place the cup centre about 13 cm above a flat table. The handle faces local +X.
2. Enter Play. Aim at the cup from within 3 m and press **Interact** (E on the supplied player). Move, aim and press E again to throw it. Aim at the door panel and press E to swing it. Aim at its new position and press E again to close.
3. Double-click an actor and open **Logic Board**. Click a fragment name to edit that actor’s copy. Double-click the name or use **Open definition** to edit the shared graph.

### Example Door

    On Event Interact ──exec──▶ Tween.Toggle
                                Tween.Update ───────────▶ Set Actor Local Pose.Exec
                                Tween.Alpha ─▶ Blend Transform ─▶ Set Actor Local Pose

**Swing Door** rotates the actor around the hinge. The panel is offset by 0.6 m. The tween supplies a normalized weight over 0.6 s and Blend Transform drives 0 to 90 degrees. The same transform moves collision. Press again mid-swing to reverse. No Tick wire required.

### Build the player side

Open **Player → Logic Board → Player Interaction** and frame the graph. For a new player, bind E to Interact on the Input tab and add a variable named Held Object of type Actor reference. The input action and the shared event happen to have the same display name. The board connects them.

1. Place **Input Action** and choose Interact. Wire **Pressed** to **Branch**. Feed the condition from Is Actor Valid on Get Held Object.
2. Wire Self to **Find Component**, enter the unique name Camera, and connect its component to **Component World Transform**. Use Position for Line Trace Start. Add Position to Forward multiplied by 3 for End.
3. Wire False to **Line Trace** with World + Actors. Connect its execution output to **Dispatch Event Interact**. Connect the hit actor to the recipient, Self to Initiator and the component, point and normal to the matching fields. A wall blocks the ray. There is no search for a door or cup class.
4. Wire True to **Dispatch Event Use Held**. Target Held Object and pass Self and the camera Forward vector.
5. Add **On Event Item Picked Up** and wire its Item to Set Held Object, including the execution wire. **On Event Item Released** runs another Set Held Object with **Clear reference** checked. The receiver controls when the player learns about a successful pickup.

### Example Cup

Create two definitions with **Content Browser → + Fragment**. Select shared events by name. To reuse the examples, open their definitions directly. In the actor Logic Board use **+ Fragment**, choose the definition, name the attachment, Attach and save.

- **Pick Up Cup** listens for **Interact**. Use Find Component on Initiator with Camera as the name. Attach Actor to Component with local position (0.18, -0.14, -1.15). Disable simulation and collision while held. Dispatch Item Picked Up back to Initiator with Self as Item.
- **Throw Cup** listens for **Use Held**. Detach, enable collision and simulation, multiply Direction by 7 and feed it to Add Impulse. Dispatch Item Released back to Initiator with Self as Item. Set the multiplier to zero to drop. The impulse is in N·s. Doubling mass halves the change in velocity.
- These are editable examples. Another actor can respond to **Interact** with the door tween or any other execution chain.

### Configure a rigid body

In the actor viewport select the mesh component and enable **Box collision → Rigid body**. Set placement mobility to Movable. Enable Simulate at start for a falling prop, or turn it on later with Set Physics Simulation. The example cup starts at rest until released. Use Play for physical contacts.

The first collision mesh supplies mass, friction, restitution, gravity scale, damping and world-axis locks for the whole actor. Fixed rotation freezes all angular axes. For a sliding weight lock two translation axes and fix rotation. All axes locked leaves a kinematic collider. Boxes use the component transforms when simulation starts. Stop and restart simulation to rebuild after changing the shape. Place the pivot near the center of mass for constrained props.

**Requirements** adds typed component slots. For an operation that writes to a mesh, add Mesh, rename it Panel and target Panel with Set Component Position. On attachment select the actual panel. A single compatible component is selected automatically. Multiple meshes require an explicit choice.

**Use inline** inserts a synchronous Run Fragment node. Start the definition with Inline function, wire Function Entry through a calculation to Return and connect the white execution path. Each call resets private values. Use an attachment for independent listeners, persistent state or tweens.

## Custom events with multiple values

Use **+ Event** in the browser. Give the definition a unique name and typed fields. Save it and search for On Event and Dispatch Event by name on different actors. Choose the shared definition at both ends. An unrelated local event with the same name is a different channel. Connect the white execution wires and the typed values separately. Shared fields follow their slot, so rename in place and append new values at the end. Check connected boards before removing a field.

Events queue work. Use a function for a synchronous result. Legacy trigger events are independent.

## Shared edits

Change a value on the actor graph to override it. Select an overridden node and choose **Reset node to definition** to inherit again. Change shared wiring and defaults in **Open definition → Save**. Loaded actors refresh immediately in Edit and refresh again on load. Save changed actors to persist the updated snapshots. Existing Play sessions use their startup state.

The merge compares saved defaults with local values per field, including individual XYZ components. It retains component IDs and variable identities. A changed requirement, removed override or independent rewiring can make a safe merge impossible. The editor reports the conflict and keeps the last usable actor graph. Back up the actor before removing and reattaching to resolve conflicting changes.

## Limits

One graph per definition, 48 nodes, 32 requirements, 32 variables, 256 KiB per definition and per attachment snapshot. The library reads up to 256 definitions. Each actor has 12 graphs, 64 variables and a 64-message inbox. Custom events support one primary and six extra values. Synchronous calls are bounded to eight nested levels. Play has 256 actor slots including retired slots.

Trace nodes take two world positions, Start and End. Choose World, Actors, Triggers or World + Actors. Actor queries use authored boxes. World queries use static physics collision. Jolt runs at 60 Hz with at most four catch-up steps, 256 dynamic actors, 32 boxes per compound and 1024 kinematic boxes. Unsupported bodies fall back to kinematic collision within the pool. The demo has no authored joints or mesh-shaped dynamic colliders.
