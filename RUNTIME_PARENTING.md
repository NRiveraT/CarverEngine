# 35F. Runtime parenting and Play smoke test

Fable reviewed the architecture before implementation on December 19, 2026. Its conditional approval is incorporated below. The existing level file stays authoritative in world space. Folders and groups organize editor selections only.

1. Keep the carry owner separate. Level and board parenting use their own spatial links. Legacy component attachments retain authored offsets and child scale. A parented prop has normal interaction and collision and does not count as held. Simulating bodies must stop simulation before attaching. Free bodies stay independent.
2. Index typed level IDs at Begin. Verify the instance ID as well as the slot on every lookup. Slots are never recycled during a Play session. Destroying a parent detaches children in world space. New spawns have no level links.
3. Maintain a runtime transform overlay and discard it on Stop. Rendering, shadow and fog submission, collision and board queries use that overlay. The same mobility classification splits moving lights from the bake in Edit and Play. CarverSky receives only bake-eligible lights. Never write simulation poses to the scene.
4. Resolve parent-first before Begin Play, again after Begin Play, after logic and carry updates before kinematic synchronization, then refresh simulated branches after Jolt and synchronize affected collision. Keep platform riding coherent. Rebuild the order on structural changes. Bound work by the existing physics and level limits.
5. Compose translation with parent rotation and scale, compose orientation independently, multiply scales per axis. Shear is approximated by this TRS convention. Reject near-zero parent scales before inversion. Check the initial world pose round trip.
6. Share validation between tools and runtime in the engine. Reject cycles, remove missing parents, cap depth at 128. Fixed Carver, CSG and reflection captures remain stationary. A movable child of a fixed item starts in world space. A fixed child of a moving parent stays fixed with an editor warning. Offer undoable promotion for actors and standalone meshes.

Validation covers reversed placement order, invalid chains, runtime spawn and retirement without slot aliasing, board attachment and queries, a moving platform with a separately placed shadowed spotlight, fog, collision, physics and unchanged authored state after Play. Use a headless smoke command, CPU correctness tests and offline builds only. No GPU or benchmarks.

## Using the hierarchy

Drag the child's Outliner row onto the parent. Its current world pose is preserved. Expand **Relative transform** in Details to adjust the offset. Dropping on **World root** or pressing **Detach and keep world pose** releases it. Changes made during Play disappear on Stop.

A light under a moving actor follows automatically. A fixed light remains eligible for baking. The dynamic light keeps its range, intensity, fog and shadow controls. Parent scale affects its position. Mesh and actor children need Movable mobility under a moving parent. Static or Stationary children have an undoable **Make child movable** action. A simulated child must have simulation disabled before attachment. A simulated parent can drive attached children.

The engine uses kinematic boxes for moving standalone collision. Imported meshes use local model bounds. Spheres and cylinders use box proxies too. For a more precise solid, author multiple collision boxes as mesh components on an actor. The existing 1,024 box budget still applies. A fixed Carver parent leaves children in their initial world frame. A live CSG brush, procedural terrain or reflection probe under a moving parent stays fixed.

## Logic Board

- **Attach Actor to Actor** and **Attach Actor to Component** act on the actor running the board. Connect an actor reference or component reference to Parent. Select the node to change its rule. **Keep World** preserves the current placement. **Keep Relative** reuses the previous relative pose. **Snap** matches the parent frame. **Offset** exposes an editable transform input.
- **Detach Actor** keeps the world pose. To release a physics prop, detach before enabling simulation or applying an impulse.
- **Get Parent Actor**, **Get Root Actor**, **Get Child Count** and **Get Child Actor** default to Self. The child index starts at zero. Queries use actor references and skip intermediary non-actor nodes. Use **Is Actor Valid** when the requested actor might be absent.
- **Get Relative Transform** and **Set Relative Transform** read and write the full pose in the parent frame. Use split pins and field filters for individual axes. Existing local nodes still operate on the offset from placement. World nodes use the resolved world pose.
- Old unversioned carry sockets stay compatible with the cup board. New spatial attachments leave the held state alone.

## Scope of the smoke test

The deterministic CPU run loads PlatformSmoke and the Test Platform asset, creates Jolt physics, enters Play twice, steps the normal player and actor updates, checks the light list at the renderer boundary, checks fog inputs, traces collision and verifies the authored scene survives both sessions. Additional cases exercise reverse order, mixed chains, destroyed parents, simulation, disabled attachments, child queries and transform rules. It does not start SDL video, run ImGui or render shadows. Use the sample level for the visual check.
