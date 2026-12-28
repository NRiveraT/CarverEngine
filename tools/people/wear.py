"""Makes assets/people/wear: hair, brows, lashes, eyes, teeth, clothes and shoes for people made of values.

  python -I wear.py --data <mpfb data> --pack <unpacked asset pack> --out assets/people/wear [--only id,id]
  python -I wear.py --data <mpfb data> --figure figure.obj          the body to model on, in Blender
  python -I wear.py --data <mpfb data> --out assets/people/wear --glb scarf.glb --id scarf --name "Red scarf"
                    --place hat [--suits female] [--rough .8] [--cut-out]

Run it with the Python of Blender, which has numpy and OpenImageIO. <mpfb data> holds 3dobjs/base.obj and
rigs/standard/weights.game_engine.json, the asset pack holds clothes, hair, eyebrows ... Both are MakeHuman's own data, CC0.

wear.json lists all items. An item is a folder with wear.bin (little endian):
  u32   0x31525743 ("CWR1"), points, corners, triangles, covered, flags (1: offsets go along the surface)
  scale 3 x (u32 point a, u32 point b, f32 size): an offset in x grows with |x of a - x of b| / size, then y, z
  u16   points*3   three points of the base body
  f32   points*3   their shares, they sum to one
  f32   points*3   offset from there. Flag 1: (metres outwards, number of the point whose normal counts, 0)
  u16   corners    point of each corner
  f32   corners*2  texture coordinates, v runs down
  u16   triangles*3 corners, counter-clockwise seen from outside
  u16   covered    points of the base body that nobody sees under this piece
"""
import argparse, json, math, os, shutil, struct, sys
import numpy as np
import OpenImageIO as oiio

parser = argparse.ArgumentParser()
parser.add_argument('--data', required=True)
parser.add_argument('--pack')
parser.add_argument('--out')
parser.add_argument('--figure')
parser.add_argument('--only', default='')
parser.add_argument('--glb')
parser.add_argument('--id')
parser.add_argument('--name')
parser.add_argument('--place', default='top')
parser.add_argument('--suits', default='')
parser.add_argument('--rough', type=float, default=.85)
parser.add_argument('--cut-out', action='store_true')
args = parser.parse_args()
SIZE = 1024


# ---------------------------------------------------------------- meshes

def read_obj(path):
    points, uvs, faces, groups, group = [], [], [], [], ''
    for line in open(path, encoding='utf-8', errors='replace'):
        word = line.split()
        if not word: continue
        if word[0] == 'v': points.append([float(x) for x in word[1:4]])
        elif word[0] == 'vt': uvs.append([float(word[1]), 1 - float(word[2])])
        elif word[0] in 'go': group = word[1] if len(word) > 1 else ''
        elif word[0] == 'f':
            faces.append([(int(c.split('/')[0]) - 1, int(c.split('/')[1]) - 1) for c in word[1:]])
            groups.append(group)
    return np.array(points), np.array(uvs), faces, groups


BASE, BASE_UV, BASE_FACES, BASE_GROUPS = read_obj(os.path.join(args.data, '3dobjs', 'base.obj'))
BASE = BASE * .1  # decimetres to metres
SKIN = 13380      # the visible body comes first, helper shapes for clothes follow
WEIGHTS = json.load(open(os.path.join(args.data, 'rigs', 'standard', 'weights.game_engine.json')))['weights']


def group_faces(*names):
    return [[c[0] for c in f] for f, g in zip(BASE_FACES, BASE_GROUPS) if g in names]


def triangles_of(faces):
    return np.array([(f[0], f[i], f[i + 1]) for f in faces for i in range(1, len(f) - 1)], np.int64)


def point_normals(points, tris):
    a, b, c = points[tris[:, 0]], points[tris[:, 1]], points[tris[:, 2]]
    flat = np.cross(b - a, c - a)
    out = np.zeros_like(points)
    for k in range(3): np.add.at(out, tris[:, k], flat)
    return out / np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-12)


SKIN_TRIS = triangles_of(group_faces('body'))
SKIN_NORMALS = point_normals(BASE, SKIN_TRIS)[:SKIN]


class Piece:
    """refs, shares and offset per point; faces hold (point, uv number)."""
    def __init__(self):
        self.scale = [(0, 0, 0.)] * 3
        self.along = False

    def places(self):
        at = (BASE[self.refs] * self.shares[:, :, None]).sum(1)
        if self.along:
            flat = point_normals(at, triangles_of([[c[0] for c in f] for f in self.faces]))
            return at + flat[self.offset[:, 1].astype(int)] * self.offset[:, :1]
        grow = np.array([abs(BASE[a][k] - BASE[b][k]) / s if s else 1 for k, (a, b, s) in enumerate(self.scale)])
        return at + self.offset * grow

    def keep(self, wanted):
        """A new piece with only these faces."""
        out = Piece()
        out.scale, out.along = self.scale, self.along
        faces = [self.faces[i] for i in wanted]
        used = sorted({c[0] for f in faces for c in f})
        new = {old: i for i, old in enumerate(used)}
        out.refs, out.shares, out.offset = self.refs[used], self.shares[used], self.offset[used].copy()
        if out.along: out.offset[:, 1] = [new.get(int(o), i) for i, o in enumerate(out.offset[:, 1])]
        out.uvs = self.uvs
        out.faces = [[(new[p], t) for p, t in f] for f in faces]
        return out

    def parts(self):
        """Faces that hang together, as lists of face numbers, the biggest first."""
        up = list(range(len(self.refs)))
        def root(a):
            while up[a] != a:
                up[a] = up[up[a]]
                a = up[a]
            return a
        for f in self.faces:
            for p, _ in f[1:]: up[root(p)] = root(f[0][0])
        found = {}
        for i, f in enumerate(self.faces): found.setdefault(root(f[0][0]), []).append(i)
        return sorted(found.values(), key=len, reverse=True)


def read_pack(folder, name):
    """One piece of the pack. The .mhclo is plain text: names, scales, then one line for each point."""
    piece = Piece()
    rows, deep, obj, in_points = [], False, None, False
    for line in open(os.path.join(args.pack, folder, name, name + '.mhclo'), encoding='utf-8', errors='replace'):
        word = line.split()
        if not word or word[0][0] == '#': continue
        if word[0] == 'verts': in_points = True
        elif in_points and word[0].lstrip('-').isdigit(): rows.append([float(x) for x in word])
        else:
            if word[0] == 'delete_verts': in_points = False
            if word[0] == 'obj_file': obj = word[1]
            if word[0] in ('x_scale', 'y_scale', 'z_scale'):
                k = 'xyz'.index(word[0][0])
                piece.scale[k] = (int(word[1]), int(word[2]), float(word[3]))
    refs, shares, offset = [], [], []
    for r in rows:
        if len(r) == 1:
            refs.append([int(r[0])] * 3); shares.append([1, 0, 0]); offset.append([0, 0, 0])
        else:
            refs.append([int(x) for x in r[:3]]); shares.append(r[3:6]); offset.append(r[6:9] if len(r) > 8 else [0, 0, 0])
    points, piece.uvs, piece.faces, _ = read_obj(os.path.join(args.pack, folder, name, obj))
    piece.refs, piece.shares, piece.offset = np.array(refs), np.array(shares, float), np.array(offset, float)
    piece.shares /= piece.shares.sum(1, keepdims=True)
    assert len(points) == len(refs), name
    return piece


def seen_through(at, normal, piece, far=.10):
    """Which skin points look straight at the inside of this piece."""
    tris = triangles_of([[c[0] for c in f] for f in piece.faces])
    p = piece.places()
    a, e1, e2 = p[tris[:, 0]], p[tris[:, 1]] - p[tris[:, 0]], p[tris[:, 2]] - p[tris[:, 0]]
    hit = np.zeros(len(at), bool)
    low, high = p.min(0) - far, p.max(0) + far
    maybe = np.where(((at > low) & (at < high)).all(1))[0]
    for start in range(0, len(maybe), 256):
        i = maybe[start:start + 256]
        # Points a little inside the cloth count too: they are what must be hidden most.
        o, d = (at[i] - normal[i] * .012)[:, None], normal[i][:, None]
        h = np.cross(d, e2[None])
        det = (e1[None] * h).sum(2)
        with np.errstate(all='ignore'):
            f = 1 / det
            s = o - a[None]
            u = f * (s * h).sum(2)
            q = np.cross(s, e1[None])
            v = f * (d * q).sum(2)
            t = f * (e2[None] * q).sum(2)
            hit[i] = ((abs(det) > 1e-14) & (u >= -.001) & (v >= -.001) & (u + v <= 1.001) & (t > 0) & (t < far)).any(1)
    return hit


def covered_by(piece, far=.10):
    hit = seen_through(BASE[:SKIN], SKIN_NORMALS, piece, far)
    # Two rings of skin stay under the edge, so that no gap opens when she moves.
    for _ in range(2):
        bare = ~hit[SKIN_TRIS].all(1)
        hit[np.unique(SKIN_TRIS[bare])] = False
    return np.where(hit)[0]


# ---------------------------------------------------------------- pictures

def linear(x): return np.where(x <= .04045, x / 12.92, ((x + .055) / 1.055) ** 2.4)
def srgb(x): return np.where(x <= .0031308, x * 12.92, 1.055 * np.maximum(x, 1e-9) ** (1 / 2.4) - .055)


def read_picture(path):
    b = oiio.ImageBuf(path)
    a = b.get_pixels(oiio.FLOAT)
    if a.shape[2] == 1: a = np.repeat(a, 3, 2)
    if a.shape[2] == 3: a = np.concatenate([a, np.ones_like(a[:, :, :1])], 2)
    return a


def resized(a, width, height):
    b = oiio.ImageBuf(oiio.ImageSpec(a.shape[1], a.shape[0], a.shape[2], oiio.FLOAT))
    b.set_pixels(oiio.ROI(), np.ascontiguousarray(a, np.float32))
    r = oiio.ImageBufAlgo.resize(b, roi=oiio.ROI(0, width, 0, height, 0, 1, 0, a.shape[2]))
    return r.get_pixels(oiio.FLOAT).reshape(height, width, a.shape[2])


def write_picture(path, a, quality=86):
    a = np.clip(a, 0, 1)
    spec = oiio.ImageSpec(a.shape[1], a.shape[0], a.shape[2], oiio.UINT8)
    if path.endswith('.jpg'): spec.attribute('compression', 'jpeg:%d' % quality)
    else:
        spec.attribute('png:compressionLevel', 9)
        if a.shape[2] in (2, 4): spec.alpha_channel = a.shape[2] - 1
        spec.attribute('oiio:UnassociatedAlpha', 1)
    b = oiio.ImageBuf(spec)
    b.set_pixels(oiio.ROI(), np.ascontiguousarray(a, np.float32))
    if not b.write(path): raise SystemExit(b.geterror())


def used_area(uvs, faces, width, height, grow=2):
    """The part of a picture that lies on the piece."""
    mask = np.zeros((height, width), bool)
    for f in faces:
        q = np.array([uvs[t] for _, t in f]) * [width, height] - .5
        for k in range(1, len(q) - 1):
            a, b, c = q[0], q[k], q[k + 1]
            x0, x1 = int(max(min(a[0], b[0], c[0]), 0)), int(min(math.ceil(max(a[0], b[0], c[0])), width - 1))
            y0, y1 = int(max(min(a[1], b[1], c[1]), 0)), int(min(math.ceil(max(a[1], b[1], c[1])), height - 1))
            if x1 < x0 or y1 < y0: continue
            x, y = np.meshgrid(np.arange(x0, x1 + 1), np.arange(y0, y1 + 1))
            area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
            if abs(area) < 1e-9: continue
            u = ((x - a[0]) * (c[1] - a[1]) - (y - a[1]) * (c[0] - a[0])) / area
            v = ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0])) / area
            mask[y0:y1 + 1, x0:x1 + 1] |= (u >= -.02) & (v >= -.02) & (u + v <= 1.02)
    for _ in range(grow):
        m = mask.copy()
        m[1:] |= mask[:-1]; m[:-1] |= mask[1:]; m[:, 1:] |= mask[:, :-1]; m[:, :-1] |= mask[:, 1:]
        mask = m
    return mask


def spread(uvs, faces, values, size):
    """Values of the points as a picture over the texture coordinates, NaN where there is no surface."""
    out = np.full((size, size, values.shape[1]), np.nan)
    for f in faces:
        q = np.array([uvs[t] for _, t in f]) * size - .5
        g = values[[p for p, _ in f]]
        for k in range(1, len(q) - 1):
            a, b, c = q[0], q[k], q[k + 1]
            x0, x1 = int(max(min(a[0], b[0], c[0]) - 1, 0)), int(min(max(a[0], b[0], c[0]) + 2, size - 1))
            y0, y1 = int(max(min(a[1], b[1], c[1]) - 1, 0)), int(min(max(a[1], b[1], c[1]) + 2, size - 1))
            area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
            if x1 < x0 or y1 < y0 or abs(area) < 1e-9: continue
            x, y = np.meshgrid(np.arange(x0, x1 + 1), np.arange(y0, y1 + 1))
            u = ((x - a[0]) * (c[1] - a[1]) - (y - a[1]) * (c[0] - a[0])) / area
            v = ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0])) / area
            i = (u >= -.02) & (v >= -.02) & (u + v <= 1.02)
            out[y0:y1 + 1, x0:x1 + 1][i] = (g[0] + (g[k] - g[0]) * u[:, :, None] + (g[k + 1] - g[0]) * v[:, :, None])[i]
    return out


def filled(a, mask):
    """What nobody uses gets the colour of its neighbours: small levels of the picture stay clean, nothing else is kept."""
    levels = [(a * mask[:, :, None], mask.astype(float))]
    while min(levels[-1][1].shape) > 1:
        c, w = levels[-1]
        h2, w2 = (c.shape[0] + 1) // 2, (c.shape[1] + 1) // 2
        c = np.pad(c, ((0, h2 * 2 - c.shape[0]), (0, w2 * 2 - c.shape[1]), (0, 0)), 'edge')
        w = np.pad(w, ((0, h2 * 2 - w.shape[0]), (0, w2 * 2 - w.shape[1])), 'edge')
        levels.append((c.reshape(h2, 2, w2, 2, -1).sum((1, 3)), w.reshape(h2, 2, w2, 2).sum((1, 3))))
    c, w = levels[-1]
    low = c / np.maximum(w, 1e-9)[:, :, None]
    for c, w in reversed(levels[:-1]):
        up = np.repeat(np.repeat(low, 2, 0), 2, 1)[:c.shape[0], :c.shape[1]]
        k = np.minimum(w, 1)[:, :, None]
        low = up * (1 - k) + c / np.maximum(w, 1e-9)[:, :, None] * k
    return low


def dress_up(piece, folder, colour, normal, cut, size, plain_only, flat=False):
    """Cuts the used part out of the pictures of the pack, writes them and moves the texture coordinates to it."""
    a = read_picture(colour)
    used = sorted({t for f in piece.faces for _, t in f})
    low = np.clip(piece.uvs[used].min(0) - .004, 0, 1)
    high = np.clip(piece.uvs[used].max(0) + .004, 0, 1)
    h, w = a.shape[:2]
    x0, y0, x1, y1 = int(low[0] * w), int(low[1] * h), math.ceil(high[0] * w), math.ceil(high[1] * h)
    k = min(1, size / max(x1 - x0, y1 - y0))
    width, height = max(4, round((x1 - x0) * k / 4) * 4), max(4, round((y1 - y0) * k / 4) * 4)
    piece.uvs = (piece.uvs * [w, h] - [x0, y0]) / [x1 - x0, y1 - y0]
    mask = used_area(piece.uvs, piece.faces, width, height)
    alpha = a[:, :, 3:]
    soft = resized(np.concatenate([linear(a[:, :, :3]) * (alpha if cut else 1), alpha], 2)[y0:y1, x0:x1], width, height)
    alpha = np.clip(soft[:, :, 3], 0, 1)
    rgb = np.clip(soft[:, :, :3] / (np.maximum(alpha, 1e-4)[:, :, None] if cut else 1), 0, 1)
    inside = mask & (alpha > .3) if cut else mask
    rgb = filled(rgb, inside)
    grey = rgb @ np.array([.2126, .7152, .0722])
    middle = max(float(np.median(grey[inside])), .001)
    top = np.clip(float(np.quantile(grey[inside], .97)), 1.3 * middle, 2.5 * middle)
    even = np.clip(grey / top, 0, 1)
    if flat: even = np.ones_like(even)
    look = {'tint': [round(float(x), 4) for x in rgb[inside].mean(0)], 'bright': round(float(even[inside].mean()), 4)}
    alpha = alpha * mask
    if cut:
        write_picture(folder + '/plain.png', np.dstack([srgb(even), alpha]))
        look['plain'] = 'plain.png'
        if not plain_only:
            write_picture(folder + '/colour.png', np.dstack([srgb(rgb), alpha]))
            look['colour'] = 'colour.png'
    else:
        write_picture(folder + '/plain.jpg', srgb(even)[:, :, None], 82)
        look['plain'] = 'plain.jpg'
        if not plain_only:
            write_picture(folder + '/colour.jpg', srgb(rgb))
            look['colour'] = 'colour.jpg'
    if normal:
        n = read_picture(normal)[:, :, :3]
        k = n.shape[1] / w
        n = resized(n[int(y0 * k):int(y1 * k), int(x0 * k):int(x1 * k)], width, height)
        n = np.where(mask[:, :, None], n, [.5, .5, 1])
        write_picture(folder + '/normal.jpg', n, 88)
        look['normal'] = 'normal.jpg'
    return look


# ---------------------------------------------------------------- writing

ITEMS = []


def write_item(piece, id, name, place, suits='', rough=.85, cut=False, two=True, cover=True, far=.10, look=None):
    folder = os.path.join(args.out, id)
    os.makedirs(folder, exist_ok=True)
    corner, corners, tris = {}, [], []
    for f in piece.faces:
        n = []
        for p, t in f:
            key = (p, round(float(piece.uvs[t][0]), 5), round(float(piece.uvs[t][1]), 5))
            if key not in corner:
                corner[key] = len(corners)
                corners.append(key)
            n.append(corner[key])
        for i in range(1, len(n) - 1):
            if len({corners[n[0]][0], corners[n[i]][0], corners[n[i + 1]][0]}) == 3: tris.append((n[0], n[i], n[i + 1]))
    assert len(corners) < 65536, id
    hidden = covered_by(piece, far) if cover else np.zeros(0, int)
    if place == 'shoes':  # between the toes nothing looks straight at the shoe
        foot = np.zeros(len(BASE))
        for bone in ('foot_l', 'foot_r', 'ball_l', 'ball_r'):
            for p, x in WEIGHTS[bone]: foot[p] += x
        hidden = np.union1d(hidden, np.where((foot[:SKIN] > .5) & (BASE[:SKIN, 1] < ANKLE[1] - .02))[0])
    with open(folder + '/wear.bin', 'wb') as out:
        out.write(struct.pack('<6I', 0x31525743, len(piece.refs), len(corners), len(tris), len(hidden), int(piece.along)))
        for a, b, s in piece.scale: out.write(struct.pack('<IIf', a, b, s * .1))
        out.write(np.asarray(piece.refs, '<u2').tobytes())
        out.write(np.asarray(piece.shares, '<f4').tobytes())
        # The pack counts in decimetres, as its scales do.
        out.write(np.asarray(piece.offset * ([1, 1, 1] if piece.along or not piece.scale[0][2] else .1), '<f4').tobytes())
        out.write(np.array([c[0] for c in corners], '<u2').tobytes())
        out.write(np.array([c[1:] for c in corners], '<f4').tobytes())
        out.write(np.array(tris, '<u2').tobytes())
        out.write(np.asarray(hidden, '<u2').tobytes())
    item = {'id': id, 'name': name, 'place': place, 'suits': suits, 'rough': rough, 'cutOut': cut, 'twoSided': two}
    item.update(look or {})
    if id in ('leggings', 'slim_jeans'): item['narrow'] = True  # these go into boots
    if os.path.exists(folder + '/picture.jpg'): item['picture'] = id + '/picture.jpg'
    ITEMS.append(item)
    print('%-18s %-9s %5d points %5d triangles %5d covered %s' % (id, place, len(piece.refs), len(tris), len(hidden), {k: v for k, v in (look or {}).items() if k in ('tint', 'bright')}))


# ---------------------------------------------------------------- own pieces, cut from the surface of the base body

def joint(name): return BASE[np.unique(np.array(group_faces('joint-' + name)))].mean(0)


class Cloth:
    """Faces of the base with a height over the surface for each point. Points may lie on edges, so cuts are straight."""
    def __init__(self, faces):
        used = np.unique(np.concatenate([np.array(f) for f in faces]))
        new = {int(o): i for i, o in enumerate(used)}
        self.mix = [{int(o): 1.} for o in used]          # shares of base points
        self.faces = [[new[int(p)] for p in f] for f in faces]

    def at(self): return np.array([sum(BASE[p] * s for p, s in m.items()) for m in self.mix])

    def bones(self, *names):
        table = {}
        for n in names:
            for p, s in WEIGHTS[n]: table[p] = table.get(p, 0) + s
        return np.array([sum(table.get(p, 0) * s for p, s in m.items()) for m in self.mix])

    def cut(self, value):
        """Keeps what is above zero."""
        value = np.where(abs(value) < 1e-9, 1e-9, value)
        made, faces = {}, []
        def between(a, b):
            key = (min(a, b), max(a, b))
            if key not in made:
                t = value[a] / (value[a] - value[b])
                m = {}
                for n, s in ((a, 1 - t), (b, t)):
                    for p, x in self.mix[n].items(): m[p] = m.get(p, 0) + x * s
                m = dict(sorted(m.items(), key=lambda x: -x[1])[:3])
                total = sum(m.values())
                made[key] = len(self.mix)
                self.mix.append({p: x / total for p, x in m.items()})
            return made[key]
        for f in self.faces:
            out = []
            for a, b in zip(f, f[1:] + f[:1]):
                if value[a] > 0: out.append(a)
                if (value[a] > 0) != (value[b] > 0): out.append(between(a, b))
            if len(out) > 2: faces.append(out)
        used = sorted({p for f in faces for p in f})
        new = {o: i for i, o in enumerate(used)}
        self.mix = [self.mix[o] for o in used]
        self.faces = [[new[p] for p in f] for f in faces]
        return self

    def largest(self, count=1):
        p = Piece()
        p.refs = np.zeros((len(self.mix), 3))
        p.faces = [[(q, 0) for q in f] for f in self.faces]
        keep = sorted(i for part in p.parts()[:count] for i in part)
        self.faces = [self.faces[i] for i in keep]
        return self.cut(np.ones(len(self.mix)))

    def piece(self, height, wrap, smooth=6, rim=.004, tile=.05):
        """height: metres over the surface for each point. wrap: which way the threads run, a function of places."""
        at = self.at()
        tris = triangles_of(self.faces)
        flat = point_normals(at, tris)
        up = at + flat * height[:, None]
        near = [set() for _ in at]
        edges = {}
        for f in self.faces:
            for a, b in zip(f, f[1:] + f[:1]):
                near[a].add(b); near[b].add(a)
                edges[(a, b)] = 1
        open_edges = [(a, b) for a, b in edges if (b, a) not in edges]
        rimmed = {a for e in open_edges for a in e}
        # Cloth spans hollows: it is smoothed, but never comes nearer to the body than half its height.
        lift = height.copy()
        for _ in range(smooth):
            mean = np.array([np.mean([up[j] for j in n], 0) if n else up[i] for i, n in enumerate(near)])
            aim = up * .4 + mean * .6
            lift = np.maximum(((aim - at) * flat).sum(1), height * .55)
            for i in rimmed: lift[i] = max(height[i] * .8, min(lift[i], height[i] * 1.5))
            up = at + flat * lift[:, None]
        out = Piece()
        out.along = True
        mixes = [list(m.items()) + [(next(iter(m)), 0.)] * (3 - len(m)) for m in self.mix]
        out.refs = np.array([[p for p, _ in m] for m in mixes])
        out.shares = np.array([[s for _, s in m] for m in mixes])
        out.offset = np.stack([lift, np.arange(len(at)), np.zeros(len(at))], 1)
        out.uvs, out.faces = [], []
        for f in self.faces:
            uv = wrap(at[f], flat[f]) / tile
            out.uvs += list(uv)
            out.faces.append([(p, len(out.uvs) - len(f) + i) for i, p in enumerate(f)])
        if rim and open_edges:
            inner = {}
            for p in sorted(rimmed):
                inner[p] = len(out.refs) + len(inner)
            order = sorted(rimmed)
            out.refs = np.concatenate([out.refs, out.refs[order]])
            out.shares = np.concatenate([out.shares, out.shares[order]])
            out.offset = np.concatenate([out.offset, np.stack([np.maximum(lift[order] - rim, .001), np.array(order, float), np.zeros(len(order))], 1)])
            for a, b in open_edges:
                n = len(out.uvs)
                out.uvs += [np.array([0, 0.]), np.array([.1, 0]), np.array([.1, .08]), np.array([0, .08])]
                out.faces.append([(b, n), (a, n + 1), (inner[a], n + 2), (inner[b], n + 3)])
        out.uvs = np.array(out.uvs)
        return out


def around(centre, way, radius):
    """Threads run around a line: a sleeve, a leg, the chest."""
    way = way / np.linalg.norm(way)
    side = np.cross(way, [0, 0, 1.]); side /= np.linalg.norm(side)
    front = np.cross(side, way)
    def wrap(at, flat):
        d = at - centre
        x, y = d @ side, d @ front
        angle = np.arctan2(x, y)
        angle = angle[0] + (angle - angle[0] + math.pi) % (2 * math.pi) - math.pi
        return np.stack([angle * radius, -d @ way], 1)
    return wrap


def cloth_pictures():
    """Small tiles made by a formula: woven threads, knitted loops, leather."""
    folder = os.path.join(args.out, 'cloth')
    os.makedirs(folder, exist_ok=True)
    n = 256
    y, x = np.mgrid[0:n, 0:n] / n
    rng = np.random.default_rng(7)
    def noise(cells):
        g = rng.random((cells, cells))
        u, v = x * cells, y * cells
        i, j = u.astype(int), v.astype(int)
        a, b = u - i, v - j
        a, b = a * a * (3 - 2 * a), b * b * (3 - 2 * b)
        p = lambda r, c: g[r % cells, c % cells]
        return (p(j, i) * (1 - a) + p(j, i + 1) * a) * (1 - b) + (p(j + 1, i) * (1 - a) + p(j + 1, i + 1) * a) * b
    count = 32
    u, v = x * count, y * count
    over = (u.astype(int) + v.astype(int)) % 2
    woven = np.where(over, np.sin(math.pi * (v % 1)) * (.6 + .4 * np.sin(math.pi * (u % 1))),
                     np.sin(math.pi * (u % 1)) * (.6 + .4 * np.sin(math.pi * (v % 1))))
    cols = 20
    u, v = (x * cols) % 1, y * cols
    slope = (v + abs(u - .5) * 1.1) % 1
    knit = np.sin(math.pi * slope) ** .7 * np.sin(math.pi * ((u * 2) % 1)) ** .5
    leather = np.zeros_like(x)
    seeds = rng.random((420, 2))
    near = np.full((2, n, n), 9.)
    for s in seeds:
        dx, dy = abs(x - s[0]), abs(y - s[1])
        d = np.hypot(np.minimum(dx, 1 - dx), np.minimum(dy, 1 - dy))
        near[1] = np.minimum(near[1], np.maximum(d, near[0])); near[0] = np.minimum(near[0], d)
    leather = np.clip((near[1] - near[0]) * 60, 0, 1) ** .5
    for name, high, depth, shade in (('woven', woven, .6, .22), ('knit', knit, .7, .25), ('leather', leather, .7, .12)):
        high = high + .25 * noise(64)
        dx = (np.roll(high, -1, 1) - np.roll(high, 1, 1)) * depth
        dy = (np.roll(high, -1, 0) - np.roll(high, 1, 0)) * depth
        size = np.sqrt(dx * dx + dy * dy + 1)
        write_picture(folder + '/' + name + '_normal.jpg', np.dstack([-dx / size, dy / size, 1 / size]) * .5 + .5, 90)
        c = 1 - shade * (1 - np.clip(high, 0, 1)) - .06 * noise(16)
        write_picture(folder + '/' + name + '.jpg', srgb(c)[:, :, None], 88)
    return {k: {'plain': 'cloth/%s.jpg' % k, 'normal': 'cloth/%s_normal.jpg' % k, 'bright': .85} for k in ('woven', 'knit', 'leather')}


NECK, SHOULDER, ELBOW, WRIST = joint('neck'), joint('l-shoulder'), joint('l-elbow'), joint('l-hand')
HIP, KNEE, ANKLE = joint('l-upper-leg'), joint('l-knee'), joint('l-ankle')
mirror = np.array([-1, 1, 1.])


def ramp(x, a, b): return np.clip((x - a) / (b - a), 0, 1)


def shirt(hem, sleeve, thick=.010, loose=.012, neck=.075):
    """hem: height where it ends. sleeve: 0 at the shoulder, 1 at the elbow, 2 at the wrist."""
    c = Cloth(group_faces('helper-tights'))
    c.cut(c.at()[:, 1] - hem)
    p = c.at()
    c.cut(np.maximum(np.linalg.norm((p - NECK - [0, .012, .006]) * [1, .75, .72], axis=1) - neck, (NECK[1] - .12) - p[:, 1]) if neck else (NECK[1] + .02 - p[:, 1]))
    c.largest()
    for s in (1, -1):
        m = mirror if s < 0 else np.ones(3)
        side = 'l' if s > 0 else 'r'
        arm = c.bones('upperarm_' + side, 'lowerarm_' + side, 'hand_' + side) > .5
        a, b, w = SHOULDER * m, ELBOW * m, WRIST * m
        p = c.at()
        up = ((p - a) @ (b - a)) / ((b - a) @ (b - a))
        low = 1 + ((p - b) @ (w - b)) / ((w - b) @ (w - b))
        along = np.where(low > 1, low, np.minimum(up, 1))
        c.cut(np.where(arm, sleeve - along, 1.))
    c.largest()
    p = c.at()
    arm = c.bones('upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r')
    height = thick + loose * ramp(p[:, 1], NECK[1] - .15, HIP[1]) * (1 - arm) + arm * loose * .5
    body, left, right = around(np.array([0, 0, 0.]), np.array([0, 1., 0]), .16), around(SHOULDER, SHOULDER - WRIST, .06), around(SHOULDER * mirror, (SHOULDER - WRIST) * mirror, .06)
    line = SHOULDER[0] * 1.02
    def wrap(at, flat):
        x = at[:, 0].mean()
        slope = abs(x) + (at[:, 1].mean() - SHOULDER[1]) * -.45
        return left(at, flat) if x > line and slope > line else right(at, flat) if x < -line and slope > line else body(at, flat)
    return c, height, wrap


def trousers(low, waist, thick=.008, wide=.014):
    c = Cloth(group_faces('helper-tights'))
    c.cut(waist - c.at()[:, 1])
    c.cut(c.at()[:, 1] - low)
    arm = c.bones('upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r')
    c.cut(.5 - arm)
    c.largest()
    p = c.at()
    height = thick + wide * ramp(p[:, 1], HIP[1], KNEE[1])
    left, right = around(HIP * [1, 0, 1], np.array([0, 1., 0]), .09), around(HIP * [-1, 0, 1], np.array([0, 1., 0]), .09)
    return c, height, lambda at, flat: left(at, flat) if at[:, 0].mean() > 0 else right(at, flat)


def joined(*pieces):
    out = Piece()
    out.along, out.scale = pieces[0].along, pieces[0].scale
    out.refs = np.concatenate([p.refs for p in pieces])
    out.shares = np.concatenate([p.shares for p in pieces])
    out.uvs = np.concatenate([p.uvs for p in pieces])
    offsets, out.faces, n, t = [], [], 0, 0
    for p in pieces:
        o = p.offset.copy()
        if out.along: o[:, 1] += n
        offsets.append(o)
        out.faces += [[(a + n, b + t) for a, b in f] for f in p.faces]
        n += len(p.refs); t += len(p.uvs)
    out.offset = np.concatenate(offsets)
    return out


def wanted(id): return not args.only or id in args.only.split(',')


def own_pieces():
    look = cloth_pictures()
    crotch = joint('pelvis')[1]
    def add(id, name, place, piece, cloth, tint, suits='', rough=.9, far=.10):
        write_item(piece, id, name, place, suits, rough, look=dict(look[cloth], tint=tint), far=far)
    if wanted('tshirt'):
        c, h, w = shirt(HIP[1] - .02, .62)
        add('tshirt', 'Plain T-shirt', 'top', c.piece(h, w), 'knit', [.62, .62, .60])
    if wanted('longsleeve'):
        c, h, w = shirt(HIP[1] - .02, 1.93)
        add('longsleeve', 'Long-sleeved shirt', 'top', c.piece(h, w), 'knit', [.10, .16, .20])
    if wanted('trousers'):
        c, h, w = trousers(ANKLE[1] + .012, HIP[1] + .11)
        add('trousers', 'Plain trousers', 'trousers', c.piece(h, w), 'woven', [.055, .06, .075])
    if wanted('shorts'):
        c, h, w = trousers(KNEE[1] + .06, HIP[1] + .11, wide=.022)
        add('shorts', 'Plain shorts', 'trousers', c.piece(h, w), 'woven', [.20, .17, .12])
    if wanted('skirt'):
        c = Cloth(group_faces('helper-skirt'))
        c.cut(c.at()[:, 1] - KNEE[1] - .02)
        h = np.full(len(c.mix), .010)
        add('skirt', 'Plain skirt', 'trousers', c.piece(h, around(np.zeros(3), np.array([0, 1., 0]), .16), smooth=2), 'woven', [.13, .035, .045], 'female', far=.16)
    if wanted('dress'):
        c, h, w = shirt(HIP[1] + .10, .45, neck=.09)
        upper = c.piece(h, w, rim=0)
        c = Cloth(group_faces('helper-skirt'))
        c.cut(c.at()[:, 1] - KNEE[1] - .02)
        lower = c.piece(np.full(len(c.mix), .012), around(np.zeros(3), np.array([0, 1., 0]), .16), smooth=2)
        add('dress', 'Plain dress', 'outfit', joined(upper, lower), 'woven', [.05, .14, .13], 'female', far=.16)
    if wanted('gloves'):
        both = []
        for side, m in (('l', np.ones(3)), ('r', mirror)):
            c = Cloth(group_faces('body'))
            hand = c.bones('hand_' + side, 'lowerarm_' + side, *[f + '_0' + str(k) + '_' + side for f in ('thumb', 'index', 'middle', 'ring', 'pinky') for k in (1, 2, 3)])
            way = (WRIST - ELBOW) * m
            c.cut(np.where(hand > .5, (c.at() - WRIST * m) @ way / np.linalg.norm(way) + .035, -1))
            c.largest()
            both.append(c.piece(np.full(len(c.mix), .0028), around(WRIST * m, -way, .035), smooth=1, rim=.002))
        add('gloves', 'Leather gloves', 'gloves', joined(*both), 'leather', [.09, .045, .025], rough=.55, far=.02)
    if wanted('cap'): cap(add)


def cap(add):
    """The top of the head, smoothed until ears and brow are gone, and a peak."""
    c = Cloth(group_faces('body'))
    head = joint('head-2')
    p = c.at()
    top = p[:, 1].max()
    level = top - .105
    c.cut(np.where(c.bones('head') > .5, p[:, 1] - level - p[:, 2] * .12, -1))
    c.largest()
    crown = c.piece(np.full(len(c.mix), .013), around(np.zeros(3), np.array([0, 1., 0]), .16), smooth=30, rim=.005)
    at = crown.places()
    rim = [i for i in range(len(at)) if at[i, 1] < level + at[i, 2] * .12 + .006]
    angle = lambda q: np.arctan2(q[:, 0], q[:, 2] - .02)
    edge = at[rim]
    order = np.argsort(angle(edge))
    steps, rows = 17, 5
    peak, faces = [], []
    for low in (0., -.0035):
        for r in range(rows):
            for k in range(steps):
                a = math.radians(-58 + 116 * k / (steps - 1))
                near = edge[np.argmin(abs(angle(edge) - a))]
                away = np.array([math.sin(a), 0, math.cos(a)])
                far = .072 * r / (rows - 1) * math.cos(a * 1.35) ** .6
                q = near + np.array([0, 0, far * 1.0]) + away * -.002
                q[1] += low + .004 - .22 * far - 1.8 * q[0] ** 2 * r / (rows - 1)
                peak.append(q)
    for s in range(2):
        for r in range(rows - 1):
            for k in range(steps - 1):
                a = s * rows * steps + r * steps + k
                f = [a, a + 1, a + steps + 1, a + steps]
                faces.append(f[::-1] if s else f)
    for k in range(steps - 1):
        a = (rows - 1) * steps + k
        faces.append([a, a + 1, a + 1 + rows * steps, a + rows * steps])
    peak = np.array(peak)
    uvs = [q[[0, 2]] / .05 for q in peak]
    peak = tied(peak, [[(i, i) for i in f] for f in faces], np.array(uvs))
    add('cap', 'Cap', 'hat', joined(absolute(crown), peak), 'woven', [.05, .07, .13])


HEAD_SCALE = [(5399, 11998), (791, 881), (962, 5320)]


def own_scale(k, pair): return (*pair, abs(BASE[pair[0]][k] - BASE[pair[1]][k]) * 10)


def tied(points, faces, uvs, scale=None, body=None):
    """Hangs any mesh on the base body: every point on its nearest triangle of the skin."""
    if body is None: body = SKIN_TRIS
    middle = BASE[body].mean(1)
    out = Piece()
    out.scale = scale or [own_scale(k, pair) for k, pair in enumerate(HEAD_SCALE)]
    refs, shares, offset = [], [], []
    for p in points:
        best = None
        for t in body[np.argsort(((middle - p) ** 2).sum(1))[:24]]:
            a, b, c = BASE[t]
            # The nearest place of a triangle.
            m = np.array([b - a, c - a]).T
            uv, *_ = np.linalg.lstsq(m, p - a, rcond=None)
            s = np.array([1 - uv.sum(), *uv])
            if s.min() < 0:
                s = np.maximum(s, 0)
                s /= s.sum()
            d = np.linalg.norm(p - s @ BASE[t])
            if best is None or d < best[0]: best = (d, t, s)
        refs.append(best[1]); shares.append(best[2]); offset.append((p - best[2] @ BASE[best[1]]) * 10)
    out.refs, out.shares, out.offset = np.array(refs), np.array(shares), np.array(offset)
    out.uvs, out.faces = np.array(uvs), faces
    return out


def absolute(piece, scale=None):
    """The same piece with offsets in x, y and z that grow with the body."""
    at = piece.places()
    out = Piece()
    out.scale = scale or [own_scale(k, pair) for k, pair in enumerate(HEAD_SCALE)]
    out.refs, out.shares, out.uvs, out.faces = piece.refs, piece.shares, piece.uvs, piece.faces
    out.offset = (at - (BASE[piece.refs] * piece.shares[:, :, None]).sum(1)) * 10
    return out


# ---------------------------------------------------------------- the pack

def picture_of(folder, name, kind):
    for line in open(next(os.path.join(args.pack, folder, name, f) for f in os.listdir(os.path.join(args.pack, folder, name)) if f.endswith('.mhmat')), encoding='utf-8', errors='replace'):
        word = line.split()
        if len(word) > 1 and word[0] == kind: return os.path.join(args.pack, folder, name, word[1])


def short_socks(piece):
    """Socks end inside the shoe, or they come out at the heel."""
    at = piece.places()
    shoe = set(sum((part for part in piece.parts() if at[[p for i in part for p, _ in piece.faces[i]], 1].max() < ANKLE[1] + .08), []))
    return piece.keep([i for i, f in enumerate(piece.faces) if i in shoe or max(at[p][1] for p, _ in f) > ANKLE[1] + .005])


def pack_item(source, id, name, place, suits='', part=None, rough=.85, cut=False, two=True, cover=True, size=SIZE, plain_only=False, flat=False, tint=None, far=.10):
    if not wanted(id): return
    folder, file = source.split('/')
    piece = read_pack(folder, file)
    if part is not None:
        parts = piece.parts()
        piece = piece.keep(sorted(i for n in part for i in parts[n]))
    if place == 'shoes': piece = short_socks(piece)
    out = os.path.join(args.out, id)
    os.makedirs(out, exist_ok=True)
    look = dress_up(piece, out, picture_of(folder, file, 'diffuseTexture'), picture_of(folder, file, 'normalmapTexture'), cut, size, plain_only, flat)
    if tint: look['tint'] = tint
    write_item(piece, id, name, place, suits, rough, cut, two, cover, far, look)


def pack_pieces():
    def hair(source, id, name, suits=''): pack_item('hair/' + source, id, name, 'hair', suits, rough=.55, cut=True, cover=False, plain_only=True)
    hair('short01', 'hair_curls', 'Short curls', 'male')
    hair('short02', 'hair_messy', 'Short and messy', 'male')
    hair('short03', 'hair_side', 'Side parting', '')
    hair('short04', 'hair_swept', 'Combed forward', 'male')
    hair('afro01', 'hair_afro', 'Afro')
    hair('bob01', 'hair_bob', 'Bob with fringe', 'female')
    hair('bob02', 'hair_sleek', 'Smooth bob', 'female')
    hair('ponytail01', 'hair_ponytail', 'Ponytail', 'female')
    hair('braid01', 'hair_braid', 'Long braid', 'female')
    hair('long01', 'hair_long', 'Long and straight', 'female')
    def brows(source, id, name): pack_item('eyebrows/eyebrow' + source, id, name, 'brows', cut=True, cover=False, plain_only=True, flat=True, size=512, tint=[.03, .02, .015])
    brows('001', 'brows_soft', 'Soft brows')
    brows('002', 'brows_arched', 'Arched brows')
    brows('005', 'brows_straight', 'Straight brows')
    brows('006', 'brows_thin', 'Thin brows')
    brows('009', 'brows_bushy', 'Bushy brows')
    brows('012', 'brows_full', 'Full brows')
    def lashes(source, id, name): pack_item('eyelashes/eyelashes' + source, id, name, 'lashes', cut=True, cover=False, plain_only=True, flat=True, size=512, tint=[.01, .008, .007])
    lashes('01', 'lashes', 'Natural lashes')
    lashes('04', 'lashes_full', 'Full lashes')
    eyes()
    pack_item('teeth/teeth_base', 'teeth', 'Teeth', 'teeth', rough=.25, cover=False, size=512)
    pack_item('tongue/tongue01', 'tongue', 'Tongue', 'tongue', rough=.35, cover=False, size=512)
    pack_item('clothes/fedora01', 'hat_fedora', 'Checked hat', 'hat', cover=False)
    pack_item('clothes/fedora_cocked', 'hat_tilted', 'Checked hat, tilted', 'hat', cover=False)
    # shoes05 and shoes06 are photographs of shoes with the signs of two brands. They stay out, trainers() uses the shape.
    pack_item('clothes/shoes04', 'shoes_black', 'Black leather shoes', 'shoes', rough=.5)
    pack_item('clothes/shoes01', 'shoes_brown', 'Brown leather shoes', 'shoes', rough=.5)
    pack_item('clothes/shoes03', 'shoes_smart', 'Smart shoes', 'shoes', rough=.35)
    pack_item('clothes/shoes02', 'shoes_worn', 'Worn leather trainers', 'shoes', rough=.6)
    trainers()
    boots()
    # The shirts of the suits female 1 and 2 and male 2, 4 and 6 show the sign of MakeHuman: only their trousers are used.
    pack_item('clothes/female_elegantsuit01', 'striped_blouse', 'Striped blouse', 'top', 'female', part=[0])
    pack_item('clothes/male_casualsuit03', 'striped_shirt', 'Striped shirt', 'top', 'male', part=[0])
    pack_item('clothes/female_sportsuit01', 'sports_top', 'Short sports shirt', 'top', 'female', part=[0])
    pack_item('clothes/male_casualsuit05', 'field_jacket', 'Field jacket', 'top', 'male', part=[0, 2, 3])
    pack_item('clothes/male_elegantsuit01', 'suit_jacket', 'Suit jacket with tie', 'top', 'male', part=[0], rough=.75)
    pack_item('clothes/male_elegantsuit01', 'suit_trousers', 'Suit trousers', 'trousers', 'male', part=[1], rough=.75)
    pack_item('clothes/male_casualsuit03', 'blue_jeans', 'Blue jeans', 'trousers', 'male', part=[1])
    pack_item('clothes/female_casualsuit01', 'slim_jeans', 'Slim jeans', 'trousers', 'female', part=[1])
    pack_item('clothes/female_casualsuit02', 'jean_shorts', 'Jeans shorts', 'trousers', 'female', part=[0, 2])
    pack_item('clothes/female_sportsuit01', 'leggings', 'Sports leggings', 'trousers', 'female', part=[1])
    pack_item('clothes/female_elegantsuit01', 'narrow_skirt', 'Narrow skirt', 'trousers', 'female', part=[1], far=.16)
    pack_item('clothes/male_casualsuit01', 'shirt_and_jeans', 'Blue shirt and dark jeans', 'outfit', 'male')
    pack_item('clothes/male_worksuit01', 'dungarees', 'Dungarees', 'outfit')


def trainers():
    """The shape of a trainer with canvas and rubber painted by its height over the ground."""
    if not wanted('shoes_canvas'): return
    piece = short_socks(read_pack('clothes', 'shoes02'))
    parts = piece.parts()
    sock = {p for part in parts[2:] for i in part for p, _ in piece.faces[i]}
    at = piece.places()
    ground = at[:, 1].min()
    kind = np.stack([at[:, 1] - ground, [float(i in sock) for i in range(len(at))], at[:, 2]], 1)
    folder = os.path.join(args.out, 'shoes_canvas')
    os.makedirs(folder, exist_ok=True)
    k = spread(piece.uvs, piece.faces, kind, SIZE)
    known = ~np.isnan(k[:, :, 0])
    k = filled(np.nan_to_num(k), known)
    n = SIZE
    y, x = np.mgrid[0:n, 0:n]
    thread = .5 + .5 * np.sin(x * math.pi / 3) * np.sin(y * math.pi / 3)
    rubber = ramp(.026 - k[:, :, 0], -.0008, .0008) * (1 - k[:, :, 1])
    toe = ramp(k[:, :, 2] - (kind[:, 2].max() - .035), -.0008, .0008) * ramp(.045 - k[:, :, 0], -.0008, .0008) * (1 - k[:, :, 1])
    rubber = np.maximum(rubber, toe)
    line = np.exp(-((k[:, :, 0] - .021) / .0014) ** 2) * rubber
    sock = np.clip(k[:, :, 1], 0, 1) > .5
    canvas = np.array([.035, .055, .12]) * (.75 + .5 * thread)[:, :, None]
    rgb = canvas * (1 - rubber)[:, :, None] + (np.array([.70, .67, .60]) * (1 - .6 * line)[:, :, None]) * rubber[:, :, None]
    rgb = np.where(sock[:, :, None], (.42 + .12 * np.sin(x * math.pi / 5))[:, :, None] * np.ones(3), rgb)
    even = np.where(sock, .85, np.where(rubber > .5, .95 - .3 * line, .42 * (.75 + .5 * thread)))
    write_picture(folder + '/colour.jpg', srgb(rgb))
    write_picture(folder + '/plain.jpg', srgb(even)[:, :, None], 82)
    write_item(piece, 'shoes_canvas', 'Canvas trainers', 'shoes', '', .8, look={'colour': 'colour.jpg', 'plain': 'plain.jpg', 'tint': [.05, .07, .14], 'bright': .5})


def boots():
    """The leather shoe and a shaft around the lower leg, coloured from a smooth place of the same picture."""
    if not wanted('boots'): return
    shoe = read_pack('clothes', 'shoes01')
    parts = shoe.parts()
    shoe = shoe.keep(sorted(parts[0] + parts[1]))
    c = Cloth(group_faces('helper-tights'))
    c.cut(ANKLE[1] + .20 - c.at()[:, 1])
    c.cut(c.at()[:, 1] - ANKLE[1] + .012)
    p = c.at()
    height = .007 + .009 * ramp(p[:, 1], ANKLE[1] + .05, ANKLE[1] + .2) + .006 * ramp(p[:, 1], ANKLE[1] + .02, ANKLE[1] - .02)
    side = lambda at, flat: (around(ANKLE * (1 if at[:, 0].mean() > 0 else mirror), np.array([0, 1., 0]), .06)(at, flat))
    shaft = c.piece(height, side, tile=1, smooth=3)
    # The side of the toe cap, without seams.
    low, high = shaft.uvs.min(0), shaft.uvs.max(0)
    shaft.uvs = np.array([.17, .34]) + (shaft.uvs - low) / (high - low) * np.array([.12, .05])
    boot = joined(shoe, absolute(shaft, shoe.scale))
    folder = os.path.join(args.out, 'boots')
    os.makedirs(folder, exist_ok=True)
    look = dress_up(boot, folder, picture_of('clothes', 'shoes01', 'diffuseTexture'), picture_of('clothes', 'shoes01', 'normalmapTexture'), False, SIZE, False)
    write_item(boot, 'boots', 'Leather boots', 'shoes', '', .5, look=look)


def eyes():
    if not wanted('eyes'): return
    piece = read_pack('eyes', 'high-poly')
    parts = piece.parts()
    balls = [p for p in parts if np.ptp([piece.uvs[t] for i in p for _, t in piece.faces[i]], 0).max() > .3]
    piece = piece.keep(sorted(i for p in balls for i in p))
    a = read_picture(os.path.join(args.pack, 'eyes', 'materials', 'grey_eye.png'))
    h, w = a.shape[:2]
    rgb = linear(a[:, :, :3])
    grey = rgb @ np.array([.2126, .7152, .0722])
    y, x = np.mgrid[0:h, 0:w]
    ball, disc = [], []
    disc_uvs = []
    for p in piece.parts():
        used = sorted({t for i in p for _, t in piece.faces[i]})
        c = piece.uvs[used].mean(0) * [w, h]
        for _ in range(3):
            dark = (np.hypot(x - c[0], y - c[1]) < .16 * w) & (grey < .33)
            c = np.array([x[dark].mean(), y[dark].mean()])
        r = math.sqrt(dark.sum() / math.pi)
        for i in p:
            far = [np.hypot(*(piece.uvs[t] * [w, h] - c)) / r for _, t in piece.faces[i]]
            if max(far) > .97: ball.append(i)
            if min(far) < 1.05:
                disc.append(i)
                disc_uvs.append([(piece.uvs[t] * [w, h] - c) / r / 2.4 + .5 for _, t in piece.faces[i]])
        first = (c, r)
    iris = piece.keep(sorted(disc))
    order = np.argsort(disc)
    iris.uvs, faces = [], []
    for f, n in zip(iris.faces, order):
        faces.append([(q, len(iris.uvs) + k) for k, (q, _) in enumerate(f)])
        iris.uvs += list(disc_uvs[n])
    iris.faces, iris.uvs = faces, np.array(iris.uvs)
    iris.offset[:, 2] += .003  # a third of a millimetre before the ball
    c, r = first
    n = 512
    v, u = (np.mgrid[0:n, 0:n] + .5) / n * 2.4 - 1.2
    sx, sy = np.clip(c[0] + u * r, 0, w - 2), np.clip(c[1] + v * r, 0, h - 2)
    i, j = sx.astype(int), sy.astype(int)
    fx, fy = (sx - i), (sy - j)
    g = (grey[j, i] * (1 - fx) + grey[j, i + 1] * fx) * (1 - fy) + (grey[j + 1, i] * (1 - fx) + grey[j + 1, i + 1] * fx) * fy
    far = np.hypot(u, v)
    ring = (far > .45) & (far < .9)
    top = float(np.quantile(g[ring], .9))
    even = np.clip(g / top, 0, 1) * (1 - ramp(far, .93, 1.02) * .6)
    folder = os.path.join(args.out, 'iris')
    os.makedirs(folder, exist_ok=True)
    write_picture(folder + '/plain.png', np.dstack([srgb(even), np.clip((1.0 - far) * r * .5 + .5, 0, 1)]))
    write_item(iris, 'iris', 'Iris', 'iris', '', .15, cut=True, two=False, cover=False,
               look={'plain': 'plain.png', 'tint': [.10, .055, .03], 'bright': round(float(even[ring].mean()), 4)})
    ball = piece.keep(sorted(ball))
    folder = os.path.join(args.out, 'eyes')
    os.makedirs(folder, exist_ok=True)
    write_picture(folder + '/colour.jpg', resized(a[:, :, :3], 512, 512), 90)
    write_item(ball, 'eyes', 'Eyes', 'eyes', '', .2, cover=False, two=False, look={'colour': 'colour.jpg', 'tint': [1, 1, 1], 'bright': 1})


def figure(path):
    """Head, hands and feet of the base body and the smooth shape between them, in metres, to model on."""
    ends = np.zeros(len(BASE))
    for bone, rows in WEIGHTS.items():
        if bone in ('head', 'neck_01') or bone.startswith(('hand', 'thumb', 'index', 'middle', 'ring', 'pinky', 'foot', 'ball')):
            for p, x in rows: ends[p] += x
    faces = [f for f in group_faces('body') if min(ends[p] for p in f) > .45] + group_faces('helper-tights')
    with open(path, 'w', newline='\n') as out:
        out.write('# Base body of MakeHuman, CC0. Metres. Keep it where it is.\no figure\n')
        for p in BASE: out.write('v %.5f %.5f %.5f\n' % tuple(p))
        for f in faces: out.write('f ' + ' '.join(str(p + 1) for p in f) + '\n')


def own_glb(path):
    """A piece somebody modelled on the figure: all meshes of the file, the pictures of its first material."""
    raw = open(path, 'rb').read()
    if raw[:4] != b'glTF': raise SystemExit(path + ' is not a GLB file.')
    size = struct.unpack_from('<I', raw, 12)[0]
    doc, data = json.loads(raw[20:20 + size]), raw[28 + size:]
    if 'KHR_draco_mesh_compression' in doc.get('extensionsRequired', []): raise SystemExit('Export it from Blender without compression.')

    def values(number):
        a = doc['accessors'][number]
        v = doc['bufferViews'][a['bufferView']]
        kind = {5121: '<u1', 5123: '<u2', 5125: '<u4', 5126: '<f4'}[a['componentType']]
        width = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        start, step = v.get('byteOffset', 0) + a.get('byteOffset', 0), v.get('byteStride', 0) or np.dtype(kind).itemsize * width
        rows = np.frombuffer(data, np.uint8)[start:start + step * (a['count'] - 1) + np.dtype(kind).itemsize * width]
        return np.stack([np.frombuffer(rows[i * step:i * step + np.dtype(kind).itemsize * width].tobytes(), kind) for i in range(a['count'])])

    def turn(n):
        if 'matrix' in n: return np.array(n['matrix'], float).reshape(4, 4).T
        x, y, z, w = n.get('rotation', [0, 0, 0, 1])
        m = np.eye(4)
        m[:3, :3] = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                              [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                              [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) * n.get('scale', [1, 1, 1])
        m[:3, 3] = n.get('translation', [0, 0, 0])
        return m

    points, uvs, faces, materials = [], [], [], []
    def walk(number, up):
        n = doc['nodes'][number]
        m = up @ turn(n)
        if 'mesh' in n:
            for part in doc['meshes'][n['mesh']]['primitives']:
                at = values(part['attributes']['POSITION'])
                first = len(points)
                points.extend((m[:3, :3] @ at.T).T + m[:3, 3])
                uvs.extend(values(part['attributes']['TEXCOORD_0']) if 'TEXCOORD_0' in part['attributes'] else np.zeros((len(at), 2)))
                index = values(part['indices']).ravel() if 'indices' in part else np.arange(len(at))
                faces.extend((index.astype(int).reshape(-1, 3) + first).tolist())
                if 'material' in part: materials.append(doc['materials'][part['material']])
        for c in n.get('children', []): walk(c, m)
    for n in doc['scenes'][doc.get('scene', 0)]['nodes']: walk(n, np.eye(4))
    if not faces: raise SystemExit('There is no mesh in ' + path)
    points = np.array(points)
    # One point for each place: seams of the picture must not open, and the light runs over them.
    _, first, same = np.unique(points.round(5), axis=0, return_index=True, return_inverse=True)
    same = same.ravel()
    piece = tied(points[first], [[(int(same[i]), i) for i in f] for f in faces], np.array(uvs, float))
    far = np.linalg.norm(piece.offset, axis=1).max() / 10
    if far > .5: raise SystemExit('A point is %.1f m away from the body. Model on the figure of --figure and apply all transforms.' % far)
    folder = os.path.join(args.out, args.id)
    os.makedirs(folder, exist_ok=True)
    surface = materials[0].get('pbrMetallicRoughness', {}) if materials else {}

    def unpack(entry, name):
        if not entry: return None
        v = doc['bufferViews'][doc['images'][doc['textures'][entry['index']]['source']]['bufferView']]
        start = v.get('byteOffset', 0)
        picture = data[start:start + v['byteLength']]
        path = os.path.join(folder, name + ('.png' if picture[:4] == b'\x89PNG' else '.jpg'))
        open(path, 'wb').write(picture)
        return path
    colour, normal = unpack(surface.get('baseColorTexture'), 'taken_colour'), unpack(materials[0].get('normalTexture') if materials else None, 'taken_normal')
    if colour:
        look = dress_up(piece, folder, colour, normal, args.cut_out, SIZE, False)
        for f in (colour, normal):
            if f: os.remove(f)
    else:
        look = {'plain': 'cloth/woven.jpg', 'normal': 'cloth/woven_normal.jpg', 'bright': .85, 'tint': surface.get('baseColorFactor', [.5, .5, .5, 1])[:3]}
    write_item(piece, args.id, args.name or args.id, args.place, args.suits, args.rough, args.cut_out,
               cover=args.place in ('top', 'trousers', 'outfit', 'shoes', 'gloves'), look=look)


if args.figure:
    figure(args.figure)
    raise SystemExit
if not args.out: raise SystemExit('Where to? --out assets/people/wear')
os.makedirs(args.out, exist_ok=True)
if args.glb:
    if not args.id: raise SystemExit('Give it a short name without spaces: --id scarf')
    own_glb(args.glb)
else:
    if args.pack: pack_pieces()
    own_pieces()
listed = os.path.join(args.out, 'wear.json')
old = json.load(open(listed))['items'] if os.path.exists(listed) else []
if not args.only and not args.glb: old = []
new = {i['id']: i for i in ITEMS}
items = [new.pop(i['id'], i) for i in old] + list(new.values())
json.dump({'items': items}, open(listed, 'w', newline='\n'), indent=1)
