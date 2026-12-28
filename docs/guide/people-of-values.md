# People made of values

A person can be made in Carver without any other program. Her body, face, skin and clothes are the block `look` in `assets/people/<file>.person.json`. The tools Body, Face, Hair and Clothes of the window People write this block. You, or an AI, can write it by hand just as well.

## Write one by hand

Save this as `assets/people/ida.person.json`:

```json
{
  "name": "Ida",
  "look": {
    "made": true,
    "female": 1, "age": 58, "height": 164, "weight": 0.6, "muscle": 0.4, "proportions": 0.5,
    "african": 0, "asian": 0.2, "european": 0.8,
    "tone": 22,
    "eyes": [0.12, 0.22, 0.33],
    "shape": { "shoulders": -0.3, "hips": 0.4, "nose_length": 0.5, "lip_upper": -0.2 },
    "worn": [
      { "item": "hair_bob", "colour": [0.3, 0.29, 0.28] },
      { "item": "striped_blouse" },
      { "item": "trousers" }
    ]
  },
  "states": "walker_crouch"
}
```

Then run `CarverEngine --person ida` and she walks in the level People. In the window People she is in the list. Everything you leave out keeps its usual value, so `"look": { "made": true }` is enough for a start.

## The big values

| Value | Range | What |
|---|---|---|
| `made` | true | her body comes from these values and not from a GLB file |
| `female` | 0 to 1 | 0 is a man, 1 is a woman |
| `age` | 18 to 90 | years. Everybody is an adult, a smaller number counts as 18 |
| `height` | 145 to 210 | centimetres without shoes and hair. The finished body has exactly this height |
| `weight`, `muscle`, `proportions` | 0 to 1 | 0.5 is average |
| `african`, `asian`, `european` | 0 to 1 | shares of the ancestry. Only how they compare counts, 1 and 1 is half and half |
| `tone` | 0 to 100 | skin, very light to very dark |
| `skin` | name | a picture of `assets/people/base/skins`, for example `old_asian_male`. Left out, Carver chooses by sex, age, ancestry and tone |
| `eyes` | red, green, blue | 0 to 1 each, linear: brown is about 0.10, 0.05, 0.03 |

## Shape

`shape` holds everything finer. Each value goes from -1 (small, narrow, thin, low) to 1 (large, wide, full, high). Values up to 0.5 look natural, 1 is as far as it goes. What is not named is 0.

| Tool | Group | Names |
|---|---|---|
| Body | Head and neck | `head_size`, `neck`, `neck_length` |
| Body | Upper body | `shoulders`, `chest`, `chest_muscle`, `back`, `taper`, `bust`, `bust_firm`, `torso_length` |
| Body | Middle | `waist`, `belly`, `belly_firm`, `hips`, `bottom` |
| Body | Arms | `arm_length`, `arms`, `arm_muscle`, `forearms`, `hands`, `fingers`, `finger_length` |
| Body | Legs | `leg_length`, `legs`, `leg_muscle`, `calves`, `ankles`, `feet` |
| Face | Shape of the head | `head_width`, `head_height`, `head_depth`, `head_back`, `face_full`, `face_age`, `face_oval` (0 to 1), `face_round` (0 to 1), `face_square` (0 to 1), `face_long` (0 to 1), `face_heart` (0 to 1), `face_pear` (0 to 1), `face_diamond` (0 to 1) |
| Face | Forehead | `forehead_height`, `forehead_slope`, `forehead_round`, `temples` |
| Face | Brows | `brow_height`, `brow_angle`, `brow_ridge` |
| Face | Eyes | `eye_size`, `eye_open`, `eye_distance`, `eye_height`, `eye_inner`, `eye_outer`, `eye_depth`, `eye_lid`, `eye_fold`, `eye_bags` |
| Face | Nose | `nose_size`, `nose_length`, `nose_width`, `nose_depth`, `nose_height`, `nose_bridge`, `nose_hump`, `nose_curve`, `nose_straight`, `nose_tip`, `nose_tip_width`, `nostrils` |
| Face | Mouth | `mouth_width`, `mouth_height`, `mouth_depth`, `lip_upper`, `lip_lower`, `mouth_corners`, `lip_bow`, `laugh_lines` |
| Face | Cheeks | `cheekbones`, `cheek_height`, `cheeks` |
| Face | Chin and jaw | `jaw`, `jaw_drop`, `chin_width`, `chin_height`, `chin_out`, `jaw_forward`, `chin_cleft`, `chin_double` |
| Face | Ears | `ear_size`, `ear_out`, `ear_height`, `ear_lobe`, `ear_point` (0 to 1) |

## Clothes

`worn` is a list of pieces from `assets/people/wear`, one for each place: hair, brows, lashes, hat, top, trousers (or one outfit for both), shoes, gloves. The names stand in `assets/people/wear/wear.json`. `colour` is linear red, green and blue, left out it stays as it was made. Nobody is undressed: a missing top, trousers or shoes become plain ones.

## What happens inside

`assets/people/base` holds one body and about 500 changes of it, from MakeHuman (CC0). A person is that body plus a weighted sum of the changes, scaled to the height. `ShapeBody` in `src/game/PersonLook.cpp` does it in a few milliseconds, `WriteLook` puts skin, clothes and the usual skeleton into one GLB. All moves of the library fit. `tools/people/base.py` makes the folder again.

## Not good yet

- The skin is a ready picture made lighter or darker, so freckles, beards and make-up cannot be chosen.
- The skin picture changes at 38 and 60 years, and at tone 55, all at once.
- Left and right are always the same.
