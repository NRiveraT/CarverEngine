"""Makes assets/people/base from MakeHuman's core data: the base body, its shape changes, joints, weights and skins.

  python -I base.py <data folder with 3dobjs, targets, rigs> <its licence text> <system assets zip> <output folder>

Needs numpy and OpenImageIO, both are in the Python that comes with Blender. The core data is CC0. The base, the
weights and the skins say so themselves, the shape changes ("targets") in the licence text that comes with them. This
program stops when one does not. It was written from the file formats alone:
  target   lines of "point x y z" in decimetres, what a shape change adds to the base
  weights  for every bone a list of [point, weight]
  rig      a bone begins in the middle of a small cube of the base mesh ("joint-l-knee")
Output:
  base.json   names, counts and places in the two other files
  base.bin    points, corners (point and texture place), triangles, weights
  shapes.bin  shape changes: 16 bit offsets, only the points that move
  skins/*.jpg
"""
import gzip, json, os, re, sys, tempfile, zipfile
import numpy as np

# In the order of BodyBones() in src/engine/scene/BodyRig.cpp.
FINGERS = [f"{f}_0{n}" for f in ("thumb", "index", "middle", "ring", "pinky") for n in (1, 2, 3)]
ARM, LEG = ["clavicle", "upperarm", "lowerarm", "hand"] + FINGERS, ["thigh", "calf", "foot", "ball"]
BONES = ["Root", "pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head"] + \
        [b + "_l" for b in ARM] + [b + "_r" for b in ARM] + [b + "_l" for b in LEG] + [b + "_r" for b in LEG]
# Two opposite files and what their shape is called: nose-trans-down and nose-trans-up are "nose-trans-up" from -1 to 1.
ENDS = [("decr", "incr", ""), ("down", "up", "-up"), ("in", "out", "-out"), ("backward", "forward", "-forward"),
        ("concave", "convex", "-convex"), ("uncompress", "compress", "")]
# The colour every skin picture is brought to, linear: `tone` of a person only makes it darker. The dark pictures begin at
# tone 55, see Skin() in src/game/PersonLook.cpp.
LIGHT, DARK = (.80, .52, .40), (.36, .165, .09)
GROUPS = ["arms", "breast", "buttocks", "cheek", "chin", "ears", "eyebrows", "eyes", "feet", "forehead", "hands", "head",
          "hip", "legs", "mouth", "neck", "nose", "stomach", "torso"]
NEVER = re.compile(r"baby|child|genital|bulge|nipple|penis|vagina|breast-point")
SKINS = re.compile(r"skins/((young|middleage|old)_(african|asian|caucasian)_(female|male))/[^/]+\.png$")


def cc0(text, name):
    if "CC0" not in text:
        raise SystemExit(name + " does not say that it is CC0")


def read_base(path):
    points, places, groups, name = [], [], {}, None
    text = open(path, encoding="utf-8").read()
    cc0(text[:400], path)
    for line in text.splitlines():
        s = line.split()
        if not s:
            continue
        if s[0] == "v":
            points.append([float(x) for x in s[1:4]])
        elif s[0] == "vt":
            places.append([float(s[1]), 1 - float(s[2])])
        elif s[0] == "g":
            name = s[1]
        elif s[0] == "f":
            groups.setdefault(name, []).append([tuple(int(x) - 1 for x in c.split("/")[:2]) for c in s[1:]])
    return np.array(points), np.array(places), groups


def read_target(path, count):
    text = gzip.open(path, "rt", encoding="utf-8", errors="replace").read()
    out = np.zeros((count, 3))
    for line in text.splitlines():
        s = line.split()
        if len(s) == 4 and s[0].isdigit():
            out[int(s[0])] = [float(x) for x in s[1:]]
    return out


def main(data, licence, assets, out):
    words = " ".join(open(licence, encoding="utf-8").read().split())
    if "Targets and modifiers" not in words or "These assets have been released under CC0 1.0 Universal" not in words:
        raise SystemExit("The licence text does not say that the shape changes are CC0")
    os.makedirs(out + "/skins", exist_ok=True)
    points, places, groups = read_base(data + "/3dobjs/base.obj")
    count = len(points)
    info, main_bin, shape_bin = {"points": count, "bones": BONES}, bytearray(), bytearray()

    def put(name, array):
        while len(main_bin) % 4:
            main_bin.append(0)
        info[name] = {"at": len(main_bin), "count": len(array)}
        main_bin.extend(array.tobytes())

    # Weights, the four strongest bones of a point.
    rig = json.load(open(data + "/rigs/standard/weights.game_engine.json"))
    if rig["license"] != "CC0":
        raise SystemExit("The weights are not CC0")
    weight = np.zeros((count, len(BONES)))
    for bone, rows in rig["weights"].items():
        for point, w in rows:
            weight[point, BONES.index(bone)] = w
    bones = np.argsort(-weight, axis=1, kind="stable")[:, :4]
    best = np.take_along_axis(weight, bones, 1)
    best /= best.sum(1, keepdims=True)
    whole = np.floor(best * 65535).astype(np.int64)
    whole[:, 0] += 65535 - whole.sum(1)
    main_bone = bones[:, 0]

    # Parts: the skin, the smooth cover "tights", the eyeballs, then everything nobody ever draws.
    order = {"body": 0, "helper-tights": 1, "helper-l-eye": 2, "helper-r-eye": 3}
    corners, corner_of, triangles, parts = [], {}, [], []
    for name in sorted((g for g in groups if g in order), key=order.get):
        first = len(triangles)
        for face in groups[name]:
            ids = []
            for c in face:
                if c not in corner_of:
                    corner_of[c] = len(corners)
                    corners.append(c)
                ids.append(corner_of[c])
            for k in range(1, len(ids) - 1):
                triangles.append((ids[0], ids[k], ids[k + 1]))
        parts.append({"name": name.replace("helper-", ""), "first": first, "count": len(triangles) - first})
    info["parts"] = parts

    # What of the skin lies below the tights: 1 top, 2 trousers, 3 shoes. A band at neck and wrists stays, so that no gap opens.
    def place_of(bone):
        name = BONES[bone]
        if name in ("neck_01", "head") or name.startswith("hand") or name[:-2] in FINGERS:
            return 1
        if name.startswith(("foot", "ball")):
            return 3
        return 2 if name == "pelvis" or name.startswith(("thigh", "calf")) else 1
    of_point = np.array([place_of(b) for b in main_bone], np.uint8)
    tights = np.unique([c[0] for f in groups["helper-tights"] for c in f])
    edges = {}
    for f in groups["helper-tights"]:
        for a, b in zip(f, f[1:] + f[:1]):
            key = (min(a[0], b[0]), max(a[0], b[0]))
            edges[key] = edges.get(key, 0) + 1
    rim = points[sorted({p for k, n in edges.items() if n == 1 for p in k})]
    body = np.unique([c[0] for f in groups["body"] for c in f])
    region = np.zeros(count, np.uint8)
    region[tights] = of_point[tights]
    for p in body:
        near = np.linalg.norm(points[tights] - points[p], axis=1).min()
        edge = np.linalg.norm(rim - points[p], axis=1).min()
        bone = BONES[main_bone[p]]
        beyond = bone == "head" or bone[:-2] in FINGERS or (bone.startswith("hand") and edge > .4) or points[p][1] > 6
        if near < .6 and edge > .22 and not beyond:
            region[p] = of_point[p]
    print("skin points", len(body), "below the tights", int((region[body] > 0).sum()), "rim points", len(rim))

    put("at", points.astype(np.float32))
    put("corners", np.array([c[0] for c in corners], np.uint32))
    put("uv", np.array([places[c[1]] for c in corners], np.float32))
    put("triangles", np.array(triangles, np.uint32))
    put("boneOf", bones.astype(np.uint8))
    put("weightOf", whole.astype(np.uint16))
    put("region", region)
    skeleton = json.load(open(data + "/rigs/standard/rig.game_engine.json"))
    info["joints"] = []
    for bone in BONES:
        head = skeleton[bone]["head"]
        if head["strategy"] != "CUBE":
            raise SystemExit(bone + " does not begin in a cube")
        info["joints"].append(sorted({int(c[0]) for f in groups[head["cube_name"]] for c in f}))

    # Shape changes. Two opposite files are one shape with a less and a more, left and right are one shape.
    def shape(moved):
        moved = moved.astype(np.float64)
        most = np.abs(moved).max()
        if most <= 0:
            return None
        ids = np.where(np.abs(moved).max(1) > most / 32767 / 2)[0]
        entry = {"at": len(shape_bin), "count": 0, "scale": float(most / 32767)}
        if len(ids) < .75 * count:
            entry["count"] = len(ids)
            shape_bin.extend(ids.astype(np.uint16).tobytes())
        else:
            ids = np.arange(count)
        shape_bin.extend(np.rint(moved[ids] / entry["scale"]).astype(np.int16).tobytes())
        return entry

    info["big"], info["shapes"] = {}, {}
    big = [("macrodetails", ""), ("macrodetails/height", ""), ("macrodetails/proportions", ""), ("breast", "cup")]
    for folder, needs in big:
        for f in sorted(os.listdir(data + "/targets/" + folder)):
            name = f.removesuffix(".target.gz")
            if name == f or needs not in name or NEVER.search(name):
                continue
            entry = shape(read_target(f"{data}/targets/{folder}/{f}", count))
            if entry:
                info["big"][name.replace("caucasian", "european").replace("universal-", "")] = entry
    print("big", len(info["big"]), len(shape_bin) / 1e6, "MB")
    for folder in GROUPS:
        found = {}
        for f in sorted(os.listdir(data + "/targets/" + folder)):
            name = f.removesuffix(".target.gz")
            if name == f or NEVER.search(name) or re.search("(min|average|max)cup", name):
                continue
            stem, end = name[2:] if name[:2] in ("l-", "r-") else name, "more"
            for less, more, axis in ENDS:
                if stem.endswith("-" + less):
                    stem, end = stem[: -len(less) - 1] + axis, "less"
                    break
                if stem.endswith("-" + more):
                    stem = stem[: -len(more) - 1] + axis
                    break
            moved = read_target(f"{data}/targets/{folder}/{f}", count)
            slot = found.setdefault(stem, {})
            slot[end] = slot[end] + moved if end in slot else moved
        for stem, ends in found.items():
            made = {end: shape(m) for end, m in ends.items()}
            info["shapes"][stem] = {end: e for end, e in made.items() if e}
    print("all", len(info["big"]), len(info["shapes"]), len(shape_bin) / 1e6, "MB")

    # Skins, with the colour of the skin itself: the middle of all places on head, arms and hands.
    import OpenImageIO as oiio
    skin_ids = set(body.tolist())
    names = ("lowerarm", "hand", "neck", "head")
    look = np.array([places[c[1]] for c in corners if c[0] in skin_ids and BONES[main_bone[c[0]]].startswith(names)])
    info["skins"] = []
    with zipfile.ZipFile(assets) as z, tempfile.TemporaryDirectory() as temp:
        for entry in sorted(z.namelist()):
            m = SKINS.match(entry)
            if not m:
                continue
            note = next(n for n in z.namelist() if n.startswith(f"skins/{m[1]}/") and n.endswith(".mhmat"))
            cc0(z.read(note).decode("utf-8", "replace"), note)
            raw = os.path.join(temp, "raw.png")
            with open(raw, "wb") as f:
                f.write(z.read(entry))
            picture = oiio.ImageBufAlgo.channels(oiio.ImageBuf(raw), (0, 1, 2))
            small = oiio.ImageBufAlgo.resize(picture, roi=oiio.ROI(0, 1024, 0, 1024, 0, 1, 0, 3))
            name = m[1].replace("caucasian", "european").replace("middleage", "middle")
            pixels = np.clip(small.get_pixels(oiio.FLOAT), 0, 1)
            linear = np.where(pixels <= .04045, pixels / 12.92, ((pixels + .055) / 1.055) ** 2.4)
            x = np.clip((look * 1024).astype(int), 0, 1023)
            middle = np.median(linear[x[:, 1], x[:, 0]], 0)
            wanted = np.array(DARK if m[3] == "african" else LIGHT)
            # A curve that keeps black and white where they are. Not steeper than 7, or the steps of the picture show.
            gain = np.minimum(wanted * (1 - middle) / (middle * (1 - wanted)), 7)
            reached = middle * gain / (1 + middle * (gain - 1))
            linear = linear * gain / (1 + linear * (gain - 1))
            pixels = np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)
            spec = oiio.ImageSpec(1024, 1024, 3, "uint8")
            spec.attribute("Compression", "jpeg:88")
            file = oiio.ImageOutput.create(f"{out}/skins/{name}.jpg")
            if not file.open(f"{out}/skins/{name}.jpg", spec) or not file.write_image(np.rint(pixels * 255).astype(np.uint8)):
                raise SystemExit(file.geterror())
            file.close()
            info["skins"].append({"name": name, "age": m[2].replace("middleage", "middle"), "sex": m[4],
                                  "from": m[3].replace("caucasian", "european"), "colour": [round(float(c), 4) for c in reached]})
            print(name, "gain", np.round(gain, 2))

    open(out + "/base.bin", "wb").write(main_bin)
    open(out + "/shapes.bin", "wb").write(shape_bin)
    open(out + "/base.json", "w", newline="\n").write(json.dumps(info, separators=(",", ":")) + "\n")


if __name__ == "__main__":
    main(*sys.argv[1:5])
