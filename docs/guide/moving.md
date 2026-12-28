# Movement and camera of the player

![Aiming and walking sideways](pictures/moving-strafe.jpg)

## Try it

1. `File > Open level...`, choose `People`, press `Play`.
2. A small card at the lower left lists the keys for the first seconds.

| Key | Gamepad | What happens |
| --- | --- | --- |
| `W A S D` | left stick | walk; the stick pushed all the way runs |
| `Shift` | left shoulder button | run |
| `Left Alt` | left stick pressed | sprint |
| `Space` | `A` | jump, a longer press jumps higher |
| `Ctrl` or `C` | `B` | crouch. The person stays low while something is above |
| Right mouse button | left trigger | aim: the camera comes to the shoulder, the person walks sideways and backwards |
| Left mouse button, `Q` | right trigger | punch, wave |
| `V` | `Back` | from the eyes, or from behind |
| `X` | right stick pressed | over the other shoulder |
| `F2` | | tune all settings |
| `Esc` | | first closes the card, then stops the game |

The level has a place for each: three beams to crouch below, a tower for a hard landing on one knee, boxes to push, a slope that is too steep.

## Tune while you play

![The card Tune](pictures/moving-tune.jpg)

1. Press `F2` in Play. The mouse is free now. Hold the right mouse button to turn the view.
2. Move a slider and walk. Every value works at once. The line at the top shows the speed.
3. Press `Keep`. The values are saved for this person. `Back` returns to what was kept last.

What you did not keep is gone when the game stops.

`Ready sets` changes everything at once: `Realistic`, `Light platformer`, `Heavy`, `Sneaking`, `Fast shooter` and `Old school`. `Save as set...` puts your own values into this list for every person. Sets change neither the keys nor the size of the body.

## Tune in the window People

1. `Window > People`, choose a person at the top.
2. Choose `Movement` or `Camera` at the left. These are the same values as on the card.

Hold the mouse over a value to read what it does. The arrow beside it takes back the usual value. `Ctrl` + click on a slider lets you type a number, also one outside the slider. The important values come first, the others are below `All other movement settings` and `All other camera settings`.

A few that change the feeling most:

- `Speeding up`, `Braking`, `Turning`: small values make the person heavy, large ones quick.
- `Gravity` and `Falling faster`: a jump keeps its height, but gets shorter and firmer.
- `Body looks`: `where it walks` as in adventure games, `where you look` as in shooters.
- `Jumps in the air`: 1 gives a second jump.
- `Distance`, `To the side`, `Field of view`: where the camera is.

## Water

Any water of the level works: a pool, a lake, the sea. In shallow water the person wades and gets slower. Where it reaches the chest the person swims.

| Key | In water |
| --- | --- |
| `W A S D` | swim. Under water `W` goes to where you look |
| `Shift` or `Left Alt` | swim faster |
| `Space` | up |
| `Ctrl` or `C` | down, dive |
| none | the person comes up and floats |

Whoever dives, with `Ctrl` or `C` or by looking down under water, stays down while `W` is held and comes up when nothing is held. Whom a wave or a fall took under comes up with `W` held too.

To get out, swim to a shore or steps, or swim against an edge that is not too high. A fall into deep water hurts nothing.

The settings are in the group `Water` below `All other movement settings`, on the card `Tune` and in the window People: `Can swim`, `Swimming`, `Swimming fast`, `Up and down`, `Swims from`, `Wading`, `Comes up by itself`, `Water resistance`, `Eyes above water`, `Climbs out up to`.

The moves are `swim` and `swim_idle`, in the state `swim` of every ready set. Own sets can ask for the values `swim` and `water` (metres of water above the feet). A set without them shows the two moves by itself.

Things with `Simulate at start` float or sink by their size and `Mass (kg)`: 1000 kg per cubic metre is the limit. They lean with the waves and drift with them.

Whoever moves in water makes rings and a wake, a fall makes a splash of foam. How much foam there is follows the value `Foam` of the water. They are drawn up to 12 m around the camera, 6 m at the lowest water quality.

On a logic board: `Enters Water` and `Leaves Water` run once, for the actor itself or for the player. `Water Depth` gives the metres of water above a place. `Swimming` and `Water Depth` can be read from the player's Character Movement.

Try it in the level `CharacterLab`, station 11.

## Other keys

Select the player in the `Outliner` and open `Input`. An action can have several keys. `Pad a`, `Pad lefttrigger` and so on name buttons of the gamepad.

## Good to know

- The person walks sideways and backwards by turning the hips under a chest that looks ahead. The feet stay on the ground at any speed.
- From the eyes you see your own body, only the head is hidden. The shadow has no head then either.
