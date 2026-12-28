# Phase 10 • Logic Board and bake diagnostics

## Open the revised security light

Player & Actors → Level → Add security light creates **Security Light 10** four metres ahead or places another copy if you already created it. A Phase 9 asset named Security Light stays separate. Save both the actor and the level to retain asset edits and placement.

Open Logic Board → Canvas → Frame. Wheel zooms, middle drag pans, and dragging a card moves it. Click an output dot and then a matching input dot. Right click empty space to cancel. White pins carry execution. Color identifies the data type.

**Click a wire or its midpoint** to select the connection. The wire inspector allows disconnection and field filtering. Filtered wires have a ring. Vector and transform connections have independent checkboxes per axis. A masked pose write leaves those destination fields alone. For pure vector calculations, disabled axes use zero. To measure horizontal distance, uncheck Y on BOTH position wires feeding Distance. Scalar and Boolean wires have a transfer toggle.

## Build the example from scratch

Start with a new object actor. In Viewport add a Spot light component named Spot with pitch −55 degrees, an offset of (0, −0.15, 0) metres, and no toggle shortcut. Create a behavior called Patrol and alert. Add the cards below and connect their colored pins.

| Card | Data input | Settings |
| --- | --- | --- |
| Self position | — | Actor origin in world space |
| Player position | — | Player feet in world space |
| Distance | Self position and Player position | Metres |
| Input | — | Name Radius, Float, Local default 3 |
| Less or equal | Distance and Radius | Produces a Boolean |
| Ping pong | Less or equal | True pauses it. Set one way to 3 s |
| Smooth step | Ping pong | Smooth easing |
| Blend transform | Smooth step | Local endpoint (6,0,0), scale (1,1,1) |
| Set local pose | Blend transform | Click the incoming wire and leave only Location X enabled |
| Choose number | Less or equal | True 180, False 65 |
| Set intensity | Choose number | Choose Spot |
| Output | Less or equal | Name Alert, Bool |

Add **Tick** and connect its white output separately to Ping pong, Set local pose, Set intensity and Output. A white output can drive several actions. For a strict sequence, connect the white output of one action to the next. Compile validates the graph. Missing required inputs or execution wires, invalid bindings and cycles disable a behavior.

Simulate runs on the Viewport tab. Check **Simulate player at actor** to pause and brighten. Clear it to resume. The projected preview shows intensity numerically. Play uses the actual player. The radius check has no line of sight or collision test. Replace Player position with World point or a Vector Input to target another location.

## Compose behaviors

Add a second behavior. Create a Bool Input called Detected. Under Read from choose **Patrol and alert.Alert**. Connect Detected to Choose number. Drive a different lamp with Set intensity and a Tick wire. The producer must precede the consumer in the behavior list. Outputs retain the latest published value per instance. Before the first publication the dependent operation waits. Port name or type changes can require rebinding. Behaviors support Float, Bool, Vector and Transform values. Copy/Paste creates an independent copy.

To test lifetime events, connect Begin Play and End Play to separate Log message cards. Tick is optional. Delta seconds provides the clamped gameplay step. End Play fires before instance teardown. A graph with only Begin Play actions sleeps on Tick. Begin Play of a placed actor runs when Play is entered, before the player's first step. It knows where the player starts and which way she faces. A card that asks something of the player there (Teleport Player, Launch Player, Set Checkpoint, Respawn Player, Damage Player or Restart Level) is carried out once, at the end of her first step. Existing Phase 9 graphs use legacy implicit Tick until you explicitly wire the actions and clear that option. The old Player nearby operation remains loadable. The Rules tab remains independent.

The prototype caps execution at 12 behaviors and 48 cards per behavior. Local pose offsets affect the visual root and attached lights. They do not move a physics character or sweep collisions. Duplicate writes to an enabled field follow evaluation order.

## Inspect the bake

Use **Surfel Lighting** with Continuous sparse (4C). Compare requested spacing, RMS spacing (square root of area per surfel), and actual atlas cell size. Page retries indicate a coarser final grid. The payload figures describe CPU sample/light/path arrays and atlas bytes, excluding driver overhead, temporary buffers and prior snapshots.

* Cell grid shows the atlas grid on surfaces.
* Page occupancy blends directional pages. Red means sparse and green means full, including interpolation borders.
* Reconstruction coverage shows the blend weight after remapping. White means full surface weight.
* Probe fallback weight shows the complementary blend in red. This is a weight, not measured energy.

Under **Surfels**, select Transport noise, Sample spacing or Before local filter. Hover a marker for values. The noise estimate is approximate. Before local filter sums the two pre-filter bounce estimates, with the second still fed by the filtered first. For a fully unfiltered reference, set Bounce filter to zero and compare at the same completed ray count. Inspect direct lighting separately. These changes do not address the shadow seam.
