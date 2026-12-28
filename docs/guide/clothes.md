# Hair and clothes

For people made in Carver (`Window > People`, a person whose body is made of values). Models from other programs keep their own clothes.

## What there is

![All pieces](pictures/clothes.jpg)

| Place | Pieces |
|---|---|
| Hair | Short curls, Short and messy, Side parting, Combed forward, Afro, Bob with fringe, Smooth bob, Ponytail, Long braid, Long and straight |
| Hat | Checked hat, the same tilted, Cap |
| Top | Plain T-shirt, Long-sleeved shirt, Striped shirt, Striped blouse, Short sports shirt, Field jacket, Suit jacket with tie |
| Trousers | Plain trousers, Plain shorts, Blue jeans, Slim jeans, Jeans shorts, Sports leggings, Suit trousers, Plain skirt, Narrow skirt |
| Outfit | Plain dress, Dungarees, Blue shirt and dark jeans |
| Shoes | Canvas trainers, Worn leather trainers, Black, brown and smart leather shoes, Leather boots |
| Gloves | Leather gloves |
| Brows, lashes | six kinds of brows, two of lashes |

- There is one piece for each place. A new top takes the old one off. An outfit takes the place of top and trousers.
- Nobody is undressed. Whoever has no top, trousers or shoes gets a plain T-shirt, plain trousers and black shoes.
- What lies under another piece is drawn in: hair under a hat, trousers under a shirt, socks and boots under wide trousers. Leggings and slim jeans go into boots.
- Every piece follows the body. When you change height, weight or muscles, it changes with them.

## Colours

White means: as it was made. Any other colour replaces the colour of the piece. Folds, seams and stripes stay, because they come from a second picture without colour. White shirts and black shoes both become a clean red. Very light colours come out a little darker than chosen.

Hair works the same way. Brows take the colour of the hair, a little darker, until you choose one. The colour of the eyes is a value of the face.

*Rough* says how dull a piece is: 0.3 is polished leather, 0.9 is wool.

## A piece of your own, from Blender

You need Blender and MakeHuman's core data, the folder `data` of the free add-on MPFB. In the commands, `PY` is Blender's own Python, for example `"C:/Program Files/Blender Foundation/Blender 4.3/4.3/python/bin/python.exe"`.

1. Write the body to model on:
   `PY -I tools/people/wear.py --data <mpfb data> --figure figure.obj`
2. In Blender: `File > Import > Wavefront (.obj)`. Keep the axes as they are offered. Do not move, turn or scale the figure.
3. Model your piece on it, for example a scarf: a ring around the neck, about 1 cm away from the skin. Close the outside, the inside may stay open. Unwrap it (`UV > Smart UV Project`) and give it one material with a colour or a picture.
4. Apply everything: `Ctrl+A > All Transforms`. Select only your piece.
5. `File > Export > glTF 2.0`, format `.glb`, tick `Selected Objects`, no compression.
6. Hang it on the body:
   `PY -I tools/people/wear.py --data <mpfb data> --out assets/people/wear --glb scarf.glb --id scarf --name "Red scarf" --place hat`
7. Make its picture for the list (Blender works in the background):
   `blender -b --factory-startup --python tools/people/wear_pictures.py -- --data <mpfb data> --wear assets/people/wear --only scarf`
8. Start Carver again. The piece is in the list.

Each point of your piece is tied to the nearest triangle of the body. It takes over the bones of that place, so it bends with the body without any painting of weights. Use `--place top`, `trousers`, `outfit`, `shoes` or `gloves` when skin under it must disappear. `--suits female` or `male` is a hint for the lists, everybody can wear everything. `--cut-out` is for pictures with holes, such as lace.

`wear.py --data <mpfb data> --pack <unpacked pack> --out assets/people/wear` makes everything again from the sources. It starts a new list, so add your own pieces again after that.

## Not good yet

- Cloth does not swing. A skirt moves with the legs and stretches when somebody runs.
- On very thin people the plain trousers fold between the legs.
- Two trainers of the free pack are missing, because their pictures show the signs of shoe brands.
