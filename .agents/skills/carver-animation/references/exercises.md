# Character animation exercises

Each example tests one thing. The timings are starting points for blocking. Footage, style, proportions, game rules and camera decide the final timing. Keep the same rig, view, travel speed and frame rate when comparing takes.

## 1 · Neutral walk

**Question.** Does the body accept weight on alternating feet?

Try one second at 24 frames per second, with the left heel leading. A drawing at frame 24 closes the curve. Play frames 0–23, then wrap. On a traditional exposure sheet numbered from 1, these same keys start at 1, 4, 7, 10 and 13.

| Frame | Pose | What to look for |
|---|---|---|
| 0 | Contact | Left heel meets ground, right toes finish pushing. Right arm leads. |
| 3 | Down | The front knee bends. The pelvis lowers as the left leg accepts weight. The trailing foot releases. |
| 6 | Passing | Right leg passes the supporting left leg. Check lateral balance in front view. |
| 9 | Up | The support leg extends and the heel rises. The free leg reaches forward. |
| 12 | Opposite contact | Right heel arrives. Left arm leads. |
| 15, 18, 21 | Down, passing, up | Switch sides. Keep any intended asymmetry. |
| 24 | Close | Match the pose at 0 and inspect the direction and speed across the seam. Account for one stride of travel. |

**Spacing test.** At 1.40 m/s with a one-second cycle, a full stride travels 1.40 m. A symmetric step travels 0.70 m. In a controller-driven test, an in-place contact point must move back relative to the body as the body moves forward. If a flat planted foot moves back at 1.40 m/s while the controller advances at 1.80 m/s for 0.25 s, the foot skates forward by 0.10 m before any correction. Test the mismatch before adding IK. Check the heel pivot, flat stance and toe pivot separately.

**Carver comparison.** The bundled walk has a nominal library speed of 1.35 m/s and duration of about 1.067 s. That implies roughly 1.44 m per cycle at nominal playback. Keep its actual rhythm when analyzing the source. Its two step events occur at phases 0 and 0.562. Neither event specifies a full contact window.

## 2 · Unarmed sidestep

**Question.** Can the viewer tell which foot is supporting the character even when the lower legs are hidden?

Start with the character facing forward and moving to their left. Film or use an authorized reference with a comparable stance, cadence and direction. Keep an eye-level target visible. In the continuous cycle, mark when the lead foot reaches, takes weight, the trail foot gathers and the trail foot supports the next reach. For the start from rest, separately show the push from the trailing side. A reversal has a braking action.

- **First pass.** Check the feet, knees, pelvis and travel together. Retain the ground contact of the loaded foot. In a moving sidestep the mass can move outside the support foot, so judge the momentum into the next contact.
- **Second pass.** Hold the leg tracks fixed to isolate the torso. Explore the rib cage leaning into the transfer, the arms responding with a slight delay and the eyes holding their target. Match the magnitude and direction to the reference. Keep the stronger silhouette at gameplay distance.
- **Armed variation.** Constrain the aim line and grips. Let the legs, hips and compliant spine explain the load. A steady upper body may be the right result.

**Review note.** “On the gather, the upper body keeps the same outline above the moving hips. Compare one take with the chest following the shift and one with the existing hold. Keep speed, foot placement and camera identical.” This is more actionable than asking for general realism.

## 3 · Jump and landing

**Question.** Can the player see the push, flight and load on landing, even on a short jump?

For an isolated study, choose a level floor, no drag, a takeoff speed of 5 m/s and a constant downward acceleration of 10 m/s². A free center of mass rises 1.25 m in 0.50 s and returns to its takeoff height after 1.00 s. These are illustrative mechanics. The center of mass and a pelvis joint follow different paths when limbs tuck. Foot contact depends on leg reach.

| Time at 24 fps | Pose or event | Decision |
|---|---|---|
| −6 to 0 | Load and drive | Lower, then extend through hip, knee and ankle. Put the last toe contact at release. |
| 4 | Flight | Let the limbs gather after the push. Keep the head, torso and feet on readable paths. |
| 12 | Apex | Vertical velocity is momentarily zero. The limbs can still move. |
| 20 | Prepare | Reach for the floor in time for the expected height. |
| Around 24 | First contact | Match the ground with the leading contact point. Use the actual event in game. |
| 26–28 | Compression | Show load after contact. Continue the torso’s motion as the legs bend. |
| 32 onward | Recovery | Settle, step or return to locomotion according to player intent. |

In game, keep the response to input immediate where required. Avoid adding six frames of input delay for the wind-up. Match release, falling and landing to the controller. Compare a tap, a held jump and a drop to a lower floor. A landing keyed only to the length of a clip will miss some of these.

## 4 · Light and heavy pickup

**Question.** Can the player tell which of two identical crates is heavier with the sound off?

Use the same character, crate, grip points and camera. For the light crate, reach and lift smoothly. For the heavy crate, bring the body close, establish the grip, load the legs and let effort build before the crate leaves its support. Keep the hands attached in crate space until release. Look for a small recovery as the load stops. Test the silhouette with a solid fill. A slower copy of the light take can still look weightless if the grip, balance and reaction stay unchanged.

## Source material and further study

- Frank Thomas and Ollie Johnston, [The Illusion of Life](https://books.disney.com/book/the-illusion-of-life/), and John Lasseter, [Principles of Traditional Animation Applied to 3D Computer Animation](https://graphics.cs.cmu.edu/nsp/course/15-464/Fall05/papers/lasseter.pdf). Apply staging, timing, arcs, anticipation and overlap to a specific acting problem.
- Richard Williams, [The Animator’s Survival Kit](https://www.faber.co.uk/product/9780571238347-the-animators-survival-kit/). See also the [St. Mary’s College walk assignment](https://sites.google.com/smcm.edu/character-animation-template/projects/walk-cycle) for pose construction.
- Animation Mentor’s [reference and blocking workshop](https://www.animationmentor.com/blog/free-workshop-using-video-reference-for-blocking/) and [jump and landing demonstration](https://www.animationmentor.com/blog/tutorial-animate-a-jump-and-land/) show the working process.
- Jonathan Cooper, [Game Anim, second edition](https://www.routledge.com/Game-Anim-Video-Game-Animation-Explained/Cooper/p/book/9780367707651), covers interactive animation production. Daniel Holden examines [animation and controller displacement](https://www.theorangeduck.com/page/code-vs-data-driven-displacement).
- Kovar, Schreiner and Gleicher, [Footskate Cleanup for Motion Capture Editing](https://research.cs.wisc.edu/graphics/Gallery/kovar.vol/Cleanup/), distinguish heel and ball constraints. Epic’s [animation sync groups](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-sync-groups-in-unreal-engine) illustrate phase matching through blends.
- Starke et al., [Motion In-Betweening with Phase Manifolds](https://arxiv.org/abs/2308.12751), demonstrate learned transitions between poses with constraints. This is research on a specialized motion model. Fable can use the same idea of specifying poses and contacts without assuming it has that model.
