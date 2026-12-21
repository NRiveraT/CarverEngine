# Beacon Crag

Open BeaconCrag in the Content Browser. The project pairs levels/BeaconCrag.scene.json with levels/BeaconCrag.carver.json. Press Play. For direct play from the project root use the following command.

    .\build\Release\bin\CarverEngine.exe levels/BeaconCrag.scene.json --play

## Route

Follow the striped path through the south arch. Aim at the copper gate within 3 m and press E. Time the crossing past the rolling drum. Leave through the opposite opening. Turn right at the jade platform. Follow the brass strips around the outside of the tower. Watch for two more drums on the upper landings. Turn inward along the flat span at the top. Aim at the amber lantern and press E to raise and light it. Stop Play and start again to reset. Falling puts you back on the meadow.

## Authoring

- Player Interaction supplies the camera trace and Interact event. The existing player movement graph feeds the mannequin locomotion Anim Board.
- Crag Portcullis uses Raise gate (339101). Interact toggles a vertical tween. Its duration and end pose control travel.
- Crag Roller uses Sweep and roll (339102). Begin Play starts an infinite reversing tween. Edit the end pose to change travel and rotation. Each instance runs independently. The drums are moving colliders without damage.
- Crag Beacon uses Launch signal (339103). Interact runs Forward once. The local Ignite lantern graph sets Signal fire intensity. The raised light is the completion cue.
- Select the exposed chamber, flute fills and through cuts in Carver to change the mountain. The ramps, deck and trestles are standalone level geometry.
- No custom native gameplay or new character animation clips. No persistent score, HUD, end screen or automatic restart.

## Playtest checklist

Check gate clearance from both sides, drum contact at the ramps, landing joins, a fall and retry, the lantern before and after activation, and a fresh Play session. Compare the colored hearth shadows while moving and standing still. Check for stair steps, excess grain and detached contact shadows on the 256-pixel tiles.
