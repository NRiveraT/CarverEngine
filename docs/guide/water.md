# Water: ponds, lakes, pools and the sea

![The Water tool fills a pool: what it will put there, and the water once it is there](pictures/water-tool.jpg)

Water is a thing of the level, like a block or a light. You put it down with the **Water** tool, pick it with a click, and move, size, copy and remove it like everything else.

## Put water into a hollow

1. Choose **Water** in the tool bar on the left, under *Land*.
2. Choose a **Kind** in the bar at the top: `Still pool`, `Calm lake`, `Open sea`, `Rough sea` or `Muddy water`. It sets the waves and the colour.
3. Point at the ground. Carver shows the water it would put there, with a yellow outline.
4. Click. The water is there and selected.

What you get depends on the ground under the pointer:

- In a hollow, such as a basin, a pit or a valley, the water fills it to 10 cm below the lowest place of its rim. The line at the bottom says *Water fills the hollow up to 1.10 m.*
- On open ground you get a pond: a flat sheet 30 cm above the ground, wider the further away you look from. The line says *No hollow holds water here*. Lower the ground under it or size it.

The tool stays on, so the next click puts down the next water. `Esc` ends it.

## Draw the size yourself

1. With the Water tool, press where one corner should be and pull to the opposite corner.
2. Let go. The water lies at the height the tool showed before you pressed.

`Esc` while the button is down takes it back. Nothing is put down and there is nothing to undo.

## A sea

1. With the Water tool, choose **Sea** in the bar at the top.
2. Click the place the water should rise to.

A sea has no end. Everything of the level below that height is under water.

With a sea in the level there is no empty place to start a selection box on. Hold `Shift` and drag, as over land.

## Move and size it

![Selected water while a corner is pulled: a dot on each side, a square on each corner, a dot in the middle, an arrow for its level, and the size at the pointer](pictures/water-dots.jpg)

With the Select tool, click the water or its row in the Outliner. A sea is listed as *Sea*, everything else as *Water*.

Water lies in front of what is under it, so a click on it picks the water. Press `Tab` to go on to the thing behind it under the pointer, and `Tab` again to come back to the water.

- **A dot on a side** pulls that side. The side across from it stays where it is.
- **A square on a corner** pulls two sides at once. The corner across from it stays where it is.
- With `Alt` held when you press a dot or a square, the middle stays and the sides across move too.
- **The dot in the middle** moves the water over the level.
- **The arrow** above the middle raises and lowers it. A sea has only the arrow.
- The one nearest the pointer turns white, and that one takes the press. Where a dot would cover the arrow, the arrow stands a little higher.
- While you pull, a note at the pointer shows the size, the place or the level in metres, and which part stays fixed.
- The bar at the top has **Level**, **Width X** and **Length Z** as numbers, and **Kind**, **Waves** and **Clear for** where the window is wide enough. In a narrow window the first three are named **Y**, **X** and **Z**. Click a number to type it, drag it to change it.
- A water with sides is between 0.5 m and 20,000 m wide and long.
- `W` moves it, `E` turns it, `Del` removes it.
- `Ctrl+D` makes a copy one metre to the side. It lies over the first and is selected: move it to its place.
- `Esc` during a pull puts everything back. `Ctrl+Z` takes back one step at a time, `Ctrl+Y` does it again.

Details has the same values and the rest, folded: **Place and size**, **Waves** and **Colour**. **Fit to the shore**, under *Place and size*, makes a water as wide as the hollow it stands in, at the level it has. The ground hides what lies in it, so a little too large does no harm.

## What all water shares

`World Settings > Water` has **Waves run towards**, for all water of the level, and a button that takes you to the Water tool.

## Levels from before

Water of older levels is where it was, with the same waves and colour. Each sea, lake and pool is now a row in the Outliner and can be picked in the view. Nothing is changed in the file until you save, and a save writes the water as it was written before.

The buttons *Add sea* and *Add lake* in World Settings are gone. The Water tool does what they did.

## Not good yet

- The tool reads the ground at points 25 cm apart within 8 m of the click, and twice as far apart for each doubling of the distance, up to 4 m apart at 128 m. A rim thinner than that may not hold the water, and a gap narrower than that may not be seen. Draw the size yourself where that happens.
- A hollow that is open at the bottom holds no water for the tool. The pool of the level `CharacterLab` is such a case: a click gives a pond there. Draw it yourself or pull its dots.
- A hollow wider than 128 m around the click is not found. Size that water by hand.
- A hollow whose rim lies more than 10 m above the place you point at is too deep for a click. You get a pond on its floor, or water that stops below the brim. Raise it with the arrow, then use **Fit to the shore**.
- On ground of very many small triangles the yellow outline can stutter while you point into a wide hollow. One search took 43 ms on a valley of 1.28 million triangles, and the tool searches up to ten times a second while the pointer moves.
- Seen almost level with its surface, a square on a corner cannot be pulled. The note says *View the water from above or below to drag in the XZ plane.* The dots on the sides and the arrow still work.
- The tool puts a second water into a hollow that already holds water at another height. Take it back with `Ctrl+Z`.
- Water is flat and has four straight sides. It does not follow a curved shore: make it a little larger and let the ground hide the rest.
- Water does not travel with a thing that moves in Play, such as a lift. Details says *Fixed in Play* for water with such a parent.
- An editor built before this change still opens and plays levels saved with the new one. When it saves such a level, the water stays, but the folder, group and parent of the water are forgotten.
- After `Ctrl+Z` nothing is selected, for water as for everything else. Click the water again.
