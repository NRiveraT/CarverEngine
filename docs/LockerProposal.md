# Davy Jones’ Locker

**Production proposal for Nate · CarverEngine · PC**

A pirate thief is trapped beneath the wreck of the Flying Dutchman. Every room buys enough safety to read a dead sailor’s account. Every tunnel tests whether the player understood it. The wager is simple. A player who knows exactly where to go should still hesitate at the mouth of the passage.

**Recommendation** — Build a playable prototype through Hub 2 and Region A. Hold production art and the rest of the cave until players can navigate by testimony and explain why Davy caught them.

## A minute in the Locker

In the Armory you find a page tucked under a rack of rusted cutlasses. You recognize the landmark in the first line. You passed it on the way in.

> We started beneath the drowned bell. Old Will swore the tide had turned. I set my back to the clapper and took the eastern crack alone.

A low note travels through the stone. Something opened. There are two ways back to the bell. Your stakes mark the longer one. Your flame is low. You take the shortcut.

Halfway through a bend the compass starts spinning. A moment later it points behind you. You can run for the bell, duck behind the rock rib ahead, or turn and spend your only torch. You slip into the niche and wait. When the needle settles north again, you can work out which way is east.

This is a proposed L1 scene. The final bearing follows the authored exit from the Bell Chamber. The page can move between runs. The landmark, direction and seal it describes stay fixed. The distant sound confirms an opening without giving away its location.

## What to build first

### 1. Measure the chase

Build a disposable Carver gallery with three tunnel widths, low ceilings, 30°, 45° and 60° bends, an S, a fork and a blind dogleg. Include a cover lane, a working seal, a ladder, a torch spacing lane and 60, 120 and 200 metre loops. A dummy can appear ahead or behind and charge on command.

Start with the existing player’s 2.5 m/s walk, 4.5 m/s sprint, 1.3 m/s crouch and capsule with a 0.35 m radius and 1.8 m height. Measure the proposed 1.25 m/s crouch alongside it. Record the distance to cover when the compass first spins, time to contact and whether walking, sprinting or reversing saves the player. Repeat at low flame. A debug display tracks elapsed time, distance, speed, fuel and threat range.

**Exit condition** — Choose dimensions and warning times from recorded runs. Reject a spawn if a player responding immediately has no viable escape. Check that the intended one-way drops stay one-way with jumping enabled.

### 2. Prove the game in four rooms

Start with the essentials at the Hub 2 exit door. Build the ring through Bell Chamber, Armory and Wardrobe Vault back to Hub 2. Give each room a silhouette readable in the faintest player glow. Build short playable passages beyond the Bell and Wardrobe seals so a tester can verify each unlock. End the slice when both passages have been entered and the player gets back to Hub 2 alive.

Use the reference placement first. L1 in Armory opens the Bell route. L2 beneath the bell describes Wardrobe and opens its route. Let the player take the cutlass and coat, refuel with oil, relight at a standing torch, place stakes while lit and sacrifice a torch to drive Davy off. Standing torches always tell the truth. Death must exercise the actual deep-cave reset.

**Playtest** — Ask a fresh player to read the page aloud, name the room and choose a bearing. Give no directions. Watch a retreat into refuge, a successful hide, a torch defense and a death. On retry, confirm the two doors block passage, the logs are unread, the artifacts are back and the player has the essentials. Record wrong turns separately from deaths. Target 8–10 minutes on first exploration and 3–4 on a repeat, excluding the temporary return objective.

### What the cave is allowed to fake

I would test one lie in the slice. A faint bell sounds from the wrong passage when the flame is low. The real bell has a broken rim you can recognize even in silhouette. At the correct exit, a split iron seal hangs open with a fresh scrape across the floor. The cave can counterfeit a sound. It can never move that landmark, forge a log, change a seal or fake a standing flame. Keep the compass warning distinct from all deceptive cues.

Run the same crossing once with a full torch and again after taking the coat. Ask the player what changed and what they still trusted. If they think a bug moved the exit, remove the false cue and retest before adding further deceptions.

### Keep a charge survivable

Give Davy a route in the tunnels and a short sequence of observable actions. Test it from either direction.

| State | What the player knows | What the game must check |
|---|---|---|
| Stalking | The compass indicates north. | Pick a reachable position beyond sight, away from both room mouths. |
| Forming | The needle spins. | Leave enough time and space to reach cover or turn back. Cancel a blocked spawn. |
| Blocking | The needle tracks him. | Give retreat a chance to work before he charges. |
| Charging | He closes the gap. | Stop at the threshold. A broken sightline starts the withdrawal timer. |
| Withdrawing | The needle returns north when he disappears. | Give the player time to leave cover. Avoid an immediate repeat at the same mouth. |

Measure the time from the first spin to contact against the time to reach the nearest usable refuge or cover. **There must be a viable response even with the torch already spent.** Record the warning, nearest escape, player input and cause on death so a bad encounter can be replayed by seed.

## Proposed defaults to test

These choices remain open for Nate.

- **Davy** starts forming beyond a marked buffer at each room mouth. A continuous break in sight makes him withdraw. Tune the delay in the gallery. Each artifact shortens the warning within the measured escape window. Darkness brings the encounter closer.
- **Darkness** triggers one teleport on loss of flame, wipes stakes and raises aggression. Keep two distinct states. An empty torch can take oil. A sacrificed torch is gone and needs a replacement. Test one blackout for either transition, with a grace period after defense and a spare near a reliable flame. Choose destinations reachable through currently open paths, respecting one-way drops. Relighting rearms the trigger.
- **Run identity** keeps the placement seed through death so players can act on what they learned. A new game draws another seed. Require the compass, oil and stakes as well as Key 1 before leaving the safe zone, so a lucky first find cannot strand the player without tools. Save that progress at Hub 2.
- **Finale** plays once per Key 2 pickup in a run. Recesses along the straight corridor let the player break sight. Test the ledge as refuge and the drops as transitions with no spawns. If the Flooded Gauntlet is dangerous, give its log a dry, safe pocket. Reading must always be safe.

## A small game layer over the engine

| Existing code | Proposed addition |
|---|---|
| [Player](../src/game/Player.h) and [Play lifecycle](../src/engine/App.cpp) | Start a Locker run only on tagged levels. Bind compass, stake, torch defense and interact on mouse, keyboard and controller. Use a named Hub 2 spawn on retry. |
| [Actor interactions](../src/game/Interaction.inl) and [gameplay](../src/game/Gameplay.h) | Give log, seal and artifact actors stable IDs. A single run state handles reading, repeated interactions and reset. Reuse the [moving gate](../assets/crag_portcullis.actor.json) for the first seal. |
| [Passage geometry](../src/carver/PassageGeometry.h) and [physics](../src/engine/physics/Physics.h) | Author refuge thresholds, cover, drops and encounter markers. Derive the directed graph from centerlines. Test movement and sight against the actual colliders, including moving doors. |

Keep the tuning values together in one game config. Separate the save at Hub 2 from the current attempt. Retain the seed and safe-zone inventory on death. Reset the deep-cave actors, logs, artifacts, seals, keys, fuel, Davy and trail without changing static geometry or baking again.

Three engine constraints matter immediately.

- Passage centerlines extend **1.5 m inside chambers** for blending. Clip Davy's paths at the actual mouths. The cave mesh alone cannot enforce sanctuary.
- Play has **256 actor slots** and retains retired slots. Store stakes as marks grouped by passage, merge coincident marks and draw visible batches. The player should never be managing a stake inventory.
- Keep the memory guards enabled. Check the worst crossing with the handheld light, a standing torch, fog and Davy together at **1920 × 1080** on the laptop. Track frame time against **33.3 ms**, peak memory and memory after repeated deaths. Budget separately for positional sound and ladder traversal.

## Expand only after the slice passes

| Log | Reference pickup | Fixed origin and newly opened path |
|---|---|---|
| L1 | Armory | Bell Chamber → The Deceiver |
| L2 | Bell Chamber | Wardrobe Vault → Flooded Gauntlet |
| L3 | The Deceiver | Weapon Cache → Captain’s Quarters |
| L4 | Captain’s Quarters | Flooded Gauntlet → Treasure Sanctum |
| L5 | Treasure Sanctum | Climbing Death Trap → Vault of Liberation |

**Shuffle locations only.** Validate each candidate by starting at Hub 2 with all deep seals closed. Follow open passages, read available pages and open their doors immediately. Respect the drops from Captain’s to the ledge, the ledge to Deceiver and Treasure to Climbing. Reject a layout if the key cannot be reached. To decide whether a room is compulsory, try again with that room excluded. For the crossing cap, count transitions between regions on the cheapest valid route, with Hub 2 in A and the Vault in C.

| Filter | Layouts left |
|---|---|
| Distinct pickup rooms within each pool, three × two in A and seven × six × five deeper | 1,260 |
| Also exclude each writer’s starting room and require a solvable layout | 213 |
| Require both Captain’s Quarters and Treasure Sanctum on the key route | 36 |
| Allow a route with at most six region crossings | 24 |

I would trial the 24 first. Keep one hand-authored seed available for reproducing bugs. Separately check every allowed blackout destination for a route to relight and continued progress. A landing across a locked seal or in a one-way trap fails the layout.

Reading a log opens its seal remotely. The reference layout permits four reading orders, including L1 → L3 → L4 → L2 → L5. The player can read L4 before opening Region C. Using its newly opened passage still requires reaching the Gauntlet.

**Endings and intro.** Build Key 2, the 2–3 minute corridor and the Hub 2 exit. Verify the medallion route from the ledge with all five logs and artifacts both before and after Key 2. Taking the medallion first lets a player bypass the corridor entirely. Keep that reward for solving the harder route. Add Hub 1 and its four randomized spokes last.

Measure the successful route including backtracking. Eleven minutes walking at 2.5 m/s covers 1,650 metres. A 1.1 km tunnel network can serve that route if players retrace enough ground. Time the walk, hiding, reading and corridor separately. Aim for 45–60 minutes on first escape and 15–20 on a skilled repeat. Shorten a punishing backtrack before raising movement speed.
