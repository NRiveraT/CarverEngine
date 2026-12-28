# Characters (prototype)

These scripts turn a short recipe into a clothed person with a skeleton that Carver can import. The result is one GLB file with body, clothes, hair, eyes and 53 bones. Blender and its free add-on MPFB do the work in the background, so you do not need to open Blender or know how to use it.

This is a prototype for a character workflow that is planned inside Carver. It shows what works and how long it takes, and it will change. The characters are good enough for the background and the middle distance, not for close-ups.

## Set up once

You need Windows, Python 3.9 or newer from python.org, and Blender 4.2 or newer. It was tested with Python 3.13 and 3.14 and with Blender 5.2.1. Open a terminal in this folder and run:

```
python -I setup.py
```

This downloads four files (327 MB), compares each with a checksum written in the script, and prepares a separate Blender profile in `%LOCALAPPDATA%/CarverEngine/blender`. Your own Blender settings are not touched. It took about a minute here and uses about 700 MB. You can delete the `downloads` folder in the profile afterwards, or delete the whole profile to undo the setup. Running the command again is safe.

Three options help in special cases: `--from FOLDER` uses files you already downloaded, `--profile FOLDER` puts the profile somewhere else, and `--blender PATH` picks a certain Blender.

## Make a character

```
python -I make.py recipes/dockhand.json out.glb --sheet out.png
```

This writes the model, `out.json` with its numbers, and a picture with front, side, face and a bent pose. The model takes 15 to 25 seconds, the picture about 15 more; leave out `--sheet` if you do not need it. Choose a path outside the project for results that should not end up in Git. If the recipe has a mistake, you get one line that says what is wrong. If a name does not exist, that line lists the names that do.

In Carver, press Import in the content browser and choose the GLB. The importer itself was tested with these files, but not yet through that button.

## The recipe

Copy a file from `recipes` and change it. The first seven fields are required.

| Field | Meaning |
|---|---|
| `name` | Name of the model |
| `gender` | `"male"`, `"female"`, or a number from 0 (female) to 1 (male) |
| `age` | 18 to 90. Everyone up to 25 gets the same adult body |
| `height` | In metres, 1.45 to 2.1 |
| `skin` | Name of a skin, such as `old_asian_male` |
| `hair` | Name of a hair style, or `""` for none |
| `clothes` | List with one full outfit (its name contains `suit`) and a pair of `shoes` |
| `build` | `muscle`, `weight` and `proportions` (0 is uncommon, 1 is ideal), each from 0 to 1. Default 0.5, 0.5 and 0.6 |
| `ethnicity` | Shares of `asian`, `caucasian` and `african`. This shapes the body; `skin` sets the colour. Default all caucasian |
| `hair_color` | Three numbers from 0 to 1 that darken or tint hair and eyebrows. Default no change |
| `eyes`, `eyebrows`, `eyelashes` | Names. Default `brown`, `eyebrow001` and `eyelashes01` |
| `rig` | `game_engine` (default) or `mixamo`. The contact sheet and the clip scripts need `game_engine`. MPFB has more rigs, which were not tried |
| `texture_size` | Largest texture side in pixels, at most 2048 (default) |

Only adults with an outfit and shoes can be made. The clothes check looks at names, so shorts or a short top count as an outfit.

## What Carver refuses

| Cause | Carver says | What the scripts do |
|---|---|---|
| Morph targets. MPFB's own export contains them, and Carver has no support for them. Blender stores them as sparse data, which is why the message does not name them | `Invalid or sparse accessor` | `character.py` bakes the body shape into the mesh |
| Textures larger than 2048 pixels. Seven of the CC0 outfits come with larger ones | `Expected a PNG/JPEG up to 2048 pixels per axis` | `character.py` shrinks them |
| Files with meshopt compression, which many free clips use | `Unsupported required glTF extension: EXT_meshopt_compression` | `clip.py` writes an uncompressed clip |
| A clip for a skeleton with other bone names | `No compatible skeletal animation channels` | Nothing. Use the same rig for both |

## One clip on several bodies

A clip stores the movement of the hips in metres, so it only fits the body it was made on. Measured with one walk, made for the dockhand:

| Body and clip | Height of the soles during the walk |
|---|---|
| Dockhand, 1.84 m | -0.8 to 1.7 cm, good |
| Engineer, 1.66 m, same clip | 10.9 to 12.5 cm, floats |
| Engineer after `hip.py` | 0 to 1.8 cm, good |

`hip.py` scales the hip movement by the ratio of the hip heights (0.847 here) and then moves it until the lowest sole touches the ground (3.8 cm up here). The step also gets shorter, 0.70 m instead of 0.82 m, so the walking speed in the game has to go down by the same ratio or the feet slide.

Clips must not contain bone lengths. Blender's plain export does, and with it the engineer stands on the ground but is stretched to the dockhand's proportions: thighs 18% longer, collarbones 27%. `clip.py` leaves the lengths out.

`setup.py` puts a walk and an idle into the `clips` folder of the profile. To use the walk on both bodies, in PowerShell:

```
$blender = "C:/Program Files/Blender Foundation/Blender 5.2"
$python = "$blender/5.2/python/bin/python.exe"
$walk = "$env:LOCALAPPDATA/CarverEngine/blender/clips/walk.glb"
& "$blender/blender.exe" --factory-startup -b -t 4 -P clip.py -- dockhand.glb $walk walk walk_full.glb walk_dockhand.glb
& $python -I hip.py engineer.glb dockhand.glb walk_dockhand.glb walk_engineer.glb
& $python -I fit.py engineer.glb walk_engineer.glb
```

## Ready-made people and moves for Carver

`adopt.py` gives an avatar of Microsoft Rocketbox (MIT licence) the bones of the `game_engine` rig and makes its pictures smaller. `moves.py` turns free clips into the files in `assets/moves` and writes `library.json`, as listed in `moves.json`. Carver fits a move to every body by itself, so `hip.py` is not needed for them. See [docs/guide/moves.md](../../docs/guide/moves.md) and [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md).

To make the moves again you need the clips in one folder: the Rocketbox FBX files named in `moves.json` (from `Assets/Animations` of its repository), Mesh2Motion clips moved to the game_engine rig with `clip.py` in `m2m/`, and Quaternius clips in `ual/`. Then, with Blender 4.5 or newer:

```
blender -b --factory-startup -P moves.py -- TAKES ../../assets/moves ../../assets/people/builder/builder.glb PERSON.fbx [MOVE ...]
blender -b --factory-startup -P move_sheet.py -- ../../assets/moves ../../assets/people/builder/builder.glb SHEETS [GROUP or MOVE ...]
```

`PERSON.fbx` is any Rocketbox avatar; it says how a person of that library stands. The first command takes about a minute. The second draws one contact sheet per group, to see which moves are broken.

## The scripts

| Script | What it does |
|---|---|
| `setup.py` | Prepares the Blender profile |
| `make.py` | Makes one character. The only script you need every day |
| `character.py` | Builds the character inside Blender. Started by `make.py` |
| `sheet.py` | Takes the pictures inside Blender. Started by `make.py --sheet` |
| `adopt.py` | Gives a ready-made person the `game_engine` rig, inside Blender |
| `moves.py` | Makes the moves in `assets/moves` and their list, inside Blender |
| `move_sheet.py` | Draws contact sheets of the moves, inside Blender |
| `clip.py` | Moves a clip to the `game_engine` rig, inside Blender |
| `hip.py` | Fits a clip to a body of another size |
| `fit.py` | Measures how well a clip fits a body: sole height, bone lengths, stride |
| `stage.py` | Shared parts of `sheet.py` and `clip.py` |

`hip.py` and `fit.py` need numpy, which the Python inside Blender has.

## Known weak points

- Skin looks waxy. It has no pores, and age hardly shows: a man of 52 looks about 30.
- Hair is a solid shell with an angular outline.
- Eyes are flat and too colourful, lashes are spiky, and eyebrows look drawn on.
- Clothes fit well but look dated. The T-shirts carry the MakeHuman logo.
- The armpits tear when an arm goes overhead. Walking looks fine; in the idle, the engineer's hands sink up to 0.7 cm into the clothes.
- There are no face bones, so no expressions, and no simpler versions for the distance. One character has about 40,000 triangles.
- In direct sun, the coarse mesh of the trousers gets jagged shadows.

## Licences

All assets are CC0, which allows any use: the body and rigs that come with MPFB, the MakeHuman system asset pack (all 94 entries in its list and all 140 of its description files say so), and the two clips from Mesh2Motion. CC0 does not cover trademarks, so replace the logo on the T-shirts before you publish a game.

Blender is a GPL program and MPFB is licensed under GPL version 3 or later. Both are only used as external tools: none of their code ends up in Carver or in the GLB, and Blender's manual says that the GPL does not apply to artwork made with it. `character.py`, `clip.py`, `sheet.py` and `stage.py` run inside Blender and use its Python interface. [Blender's licence page](https://www.blender.org/about/license/) asks for a GPL-compatible licence for such scripts, so these four, `adopt.py`, `moves.py` and `move_sheet.py` are under GPL version 3 or later. The same goes for the short check in `setup.py` that runs inside Blender. The full text is in [LICENSE-GPL-3.0.txt](LICENSE-GPL-3.0.txt).

The GPL covers only these scripts. The other files here start Blender as a separate program, and nothing in Carver contains or loads any of them, so the engine and your games are not affected.

## A file that is not a GLB

`to_glb.py` turns `.fbx`, `.blend`, `.obj`, `.dae` and `.gltf` files into one GLB. Carver runs it in the background when such a file is dropped on the window `People`. By hand: `blender -b --factory-startup -P to_glb.py -- model.fbx out.glb`.
