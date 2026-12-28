# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns free animation clips into moves for Carver. Runs inside Blender. The engine fits a move to every body that has the bone
names of the game_engine rig, so each move is made once.

  blender -b -t 4 --factory-startup --python-exit-code 1 -P moves.py -- TAKES OUT BODY.glb STAND.fbx [MOVE ...]

TAKES      folder with the downloaded clips: FBX from Microsoft Rocketbox (bones "Bip01 ...") or GLB with the names of the game_engine rig
OUT        folder for the moves, normally assets/moves
BODY.glb   the person whose skeleton the moves are written for
STAND.fbx  any Rocketbox person: the clips of that library do not say how a person stands upright, a person's file does

moves.json beside this script lists what is made. Each move is one of:
  "take"   a clip below TAKES, followed by those of "then". "from" and "to" cut a part out of it (seconds). "best": N looks for the part of about N seconds
           whose end fits its beginning best (for loops out of long takes). "reverse" plays it backwards, "rate" faster or slower.
  "base"   the first moment of an earlier move, held for "seconds"
  "make"   a move written by this script: "strafe" or "crawl" (own work, no source)
"loop" closes the circle: what the last moment differs from the first is spread over the whole move. A walk that travels begins
when the left foot is farthest ahead. "travel": "follow" takes the way and the heading of the hips out of a move that happens
once, anything else keeps every motion of the hips. "join": the move begins where that other move ended.
"air" keeps the hips at standing height, because the game itself moves the body up and down. "float" keeps the source's heights.
"near": "hips" counts the places of hands and feet from where the hips are (for someone who sits).
"edit" changes every moment, "keys" changes the moments given by their time "t" (0 to 1 of the length):
  "turn" {bone: [forward, left, right side down]} degrees about the body's axes, the bone and everything on it
  "hips" [left, up, forward] metres
  "hand_l" "hand_r" "foot_l" "foot_r" [left, up from the ground, forward] where the wrist or the ankle goes; the joint between
  bends toward "elbow_l" ... "knee_r"
  "point" {hand or foot: direction} where the fingers or the toes point
"hit": "hand_r" marks the moment that limb is farthest out. Every landing of a foot is marked "step".

The files have the way taken out: the game moves the person. How fast the move travelled is in library.json, which this script
writes beside the moves, in metres per second. A mark there says when something happens, as a part of the move from 0 to 1.
Only bones that move are stored, with no more keys than are needed.
"""
import json
import math
import os
import pickle
import struct
import sys
import time

import bpy
from mathutils import Matrix, Quaternion, Vector

begin = time.time()
args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
if len(args) < 4:
    sys.exit(__doc__)
takes, folder, person, stand = args[:4]
recipe = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'moves.json')
wanted = json.load(open(recipe, encoding='utf8'))
unknown = [n for n in args[4:] if n not in wanted]
if unknown:
    sys.exit('REFUSED: moves.json has no move called ' + ', '.join(unknown))
if args[4:]:
    # A move made from another one needs that one too.
    need = list(args[4:])
    for n in need:
        need += [x for x in (wanted[n].get('base', 'idle' if 'make' in wanted[n] else None), wanted[n].get('join')) if x and x not in need]
    wanted = {n: m for n, m in wanted.items() if n in need}
os.makedirs(folder, exist_ok=True)
FPS = 30

# --- names ---------------------------------------------------------------------------------------------------------------
BIP = {'pelvis': 'Pelvis', 'spine_01': 'Spine', 'spine_02': 'Spine1', 'spine_03': 'Spine2', 'neck_01': 'Neck', 'head': 'Head'}
AIM = {}
for side, letter in (('l', 'L'), ('r', 'R')):
    for ours, theirs in (('clavicle', 'Clavicle'), ('upperarm', 'UpperArm'), ('lowerarm', 'Forearm'), ('hand', 'Hand'),
                         ('thigh', 'Thigh'), ('calf', 'Calf'), ('foot', 'Foot'), ('ball', 'Toe0')):
        BIP[f'{ours}_{side}'] = f'{letter} {theirs}'
    for number, finger in enumerate(('thumb', 'index', 'middle', 'ring', 'pinky')):
        for part, tail in (('01', ''), ('02', '1'), ('03', '2')):
            BIP[f'{finger}_{part}_{side}'] = f'{letter} Finger{number}{tail}'
        AIM[f'{finger}_01_{side}'] = f'{finger}_02_{side}'
        AIM[f'{finger}_02_{side}'] = f'{finger}_03_{side}'
    for a, b in (('upperarm', 'lowerarm'), ('lowerarm', 'hand'), ('hand', 'middle_01'), ('thigh', 'calf'), ('calf', 'foot')):
        AIM[f'{a}_{side}'] = f'{b}_{side}'

# --- the person, read from the file itself (Y up) ------------------------------------------------------------------------
data = open(person, 'rb').read()
size = struct.unpack_from('<I', data, 12)[0]
doc = json.loads(data[20:20 + size])
nodes = doc['nodes']
name_of = [n.get('name', '') for n in nodes]
index = {n: i for i, n in enumerate(name_of)}
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}


def local(i):
    n = nodes[i]
    x, y, z, w = n.get('rotation', (0, 0, 0, 1))
    return Matrix.LocRotScale(Vector(n.get('translation', (0, 0, 0))), Quaternion((w, x, y, z)), Vector(n.get('scale', (1, 1, 1))))


def world(i):
    return world(parent[i]) @ local(i) if i in parent else local(i)


OURS = [n for n in BIP if n in index]
rest = {n: world(index[n]) for n in OURS}
place = {n: m.translation.copy() for n, m in rest.items()}
turn = {n: m.to_quaternion() for n, m in rest.items()}
root = world(parent[index['pelvis']])
root_parent = world(parent[parent[index['pelvis']]]) if parent[index['pelvis']] in parent else Matrix.Identity(4)
ground = min(doc['accessors'][p['attributes']['POSITION']]['min'][1] for m in doc['meshes'] for p in m['primitives'])
length = lambda at, side: (at['thigh_' + side] - at['calf_' + side]).length + (at['calf_' + side] - at['foot_' + side]).length
leg = (length(place, 'l') + length(place, 'r')) / 2
ankle = (place['foot_l'].y + place['foot_r'].y) / 2 - ground
hips = (place['thigh_l'] + place['thigh_r']) / 2 - place['pelvis']
order = sorted(OURS, key=lambda n: len([1 for _ in iter(lambda c=[index[n]]: c.__setitem__(0, parent.get(c[0])) or c[0], None)]))
print('PERSON %s bones matched %d, leg %.3f m, ankle %.3f m above the sole' % (os.path.basename(person), len(OURS), leg, ankle))

flip = lambda v: Vector((v.x, v.z, -v.y))                       # Blender (Z up) to glTF (Y up)
flipq = lambda q: Quaternion((q.w, q.x, q.z, -q.y))


# --- reading a source ----------------------------------------------------------------------------------------------------
def upright(path):
    """Turn and place of every bone of a Rocketbox person in the stance it was built in (arms out, legs straight)."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.wm.fbx_import(filepath=path)
    rig = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
    known = {b.name.lower(): b for b in rig.data.bones}
    whole = {n: rig.matrix_world @ known[('bip01 ' + BIP[n]).lower()].matrix_local for n in OURS}
    at = {n: m.translation for n, m in whole.items()}
    left, up = (at['thigh_l'] - at['thigh_r']).normalized(), (at['head'] - at['pelvis']).normalized()
    if left.x < 0.99 or up.z < 0.97:
        sys.exit('REFUSED: %s does not stand upright facing the front, left %s up %s' % (path, tuple(left), tuple(up)))
    return {n: m.to_quaternion() for n, m in whole.items()}, {n: m.translation.copy() for n, m in whole.items()}


stance = upright(stand)


def read(path):
    """Every moment of a clip: the world matrices of our bones, and the stance its skeleton was built in."""
    cache = os.environ.get('CARVER_TAKES_CACHE')
    key = cache and os.path.join(cache, '%s-%d-%s.pickle' % (os.path.basename(path), os.path.getsize(path), '-'.join(OURS[:1])))
    if key and os.path.isfile(key):
        raw = pickle.load(open(key, 'rb'))
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        scene = bpy.context.scene
        scene.render.fps = FPS
        if path.lower().endswith('.fbx'):
            bpy.ops.wm.fbx_import(filepath=path)
        else:
            bpy.ops.import_scene.gltf(filepath=path, disable_bone_shape=True)
        rig = next((o for o in bpy.data.objects if o.type == 'ARMATURE'), None)
        if not rig or not rig.animation_data:
            sys.exit('REFUSED: %s holds no skeleton with a clip' % path)
        for obj in [o for o in bpy.data.objects if o.type == 'MESH']:
            bpy.data.objects.remove(obj)
        known = {b.name.lower(): b.name for b in rig.data.bones}
        biped = 'bip01 pelvis' in known
        bones = {n: known.get(('bip01 ' + BIP[n]).lower() if biped else n) for n in OURS}
        lost = [n for n, b in bones.items() if not b]
        if lost:
            sys.exit('REFUSED: %s lacks %s' % (path, lost[:6]))
        first, last = (int(round(x)) for x in rig.animation_data.action.frame_range)
        whole = {n: rig.matrix_world @ rig.data.bones[b].matrix_local for n, b in bones.items()}
        frames = []
        for f in range(first, last + 1):
            scene.frame_set(f)
            now = rig.matrix_world.copy()
            frames.append({n: now @ rig.pose.bones[b].matrix for n, b in bones.items()})
        pack = lambda ms: {n: tuple(x for row in m for x in row) for n, m in ms.items()}
        raw = dict(biped=biped, rest=pack(whole), frames=[pack(f) for f in frames])
        if key:
            os.makedirs(cache, exist_ok=True)
            pickle.dump(raw, open(key, 'wb'))
    unpack = lambda ms: {n: Matrix((v[0:4], v[4:8], v[8:12], v[12:16])) for n, v in ms.items()}
    whole = unpack(raw['rest'])
    own = {n: m.translation.copy() for n, m in whole.items()}
    biped = raw['biped']
    return dict(biped=biped, frames=[unpack(f) for f in raw['frames']], leg=(length(own, 'l') + length(own, 'r')) / 2,
                turn=stance[0] if biped else {n: m.to_quaternion() for n, m in whole.items()},
                place=stance[1] if biped else own)


def alike(clip, i, j):
    """How much two moments of a clip differ: turns of the bones and places of hips and feet, seen from the hips."""
    a, b = clip['frames'][i], clip['frames'][j]
    seen = lambda f: (f['pelvis'].to_quaternion(), f['pelvis'].translation)
    (qa, pa), (qb, pb) = seen(a), seen(b)
    spin = lambda q: Quaternion((0, 0, 1), math.atan2((q @ Vector((1, 0, 0))).y, (q @ Vector((1, 0, 0))).x))
    sa, sb = spin(qa).inverted(), spin(qb).inverted()
    total = 0.0
    for n in ('spine_01', 'spine_03', 'head', 'upperarm_l', 'upperarm_r', 'lowerarm_l', 'lowerarm_r', 'thigh_l', 'thigh_r', 'calf_l', 'calf_r'):
        d = (sa @ a[n].to_quaternion()).rotation_difference(sb @ b[n].to_quaternion())
        total += min(d.angle, 2 * math.pi - d.angle) ** 2
    for n in ('foot_l', 'foot_r', 'hand_l', 'hand_r'):
        total += ((sa @ (a[n].translation - pa)) - (sb @ (b[n].translation - pb))).length_squared * 8
    return total + (pa.z - pb.z) ** 2 * 20


def cut(clip, wish):
    frames = clip['frames']
    first = int(round(wish.get('from', 0) * FPS))
    last = len(frames) - 1
    if 'to' in wish:
        last = min(last, int(round(wish['to'] * FPS)))
    if 'best' in wish and last - first > wish['best'] * FPS * 1.3:
        want = wish['best'] * FPS
        short, long = int(want * 0.75), int(want * 1.25)
        best = None
        # How far hands and feet travel up to each moment: "lively" prefers parts where the hands do something, "calm" ones
        # where the feet stay.
        gone = {'hand': [0.0], 'foot': [0.0]}
        for a, b in zip(frames, frames[1:]):
            for limb, sums in gone.items():
                sums.append(sums[-1] + sum(((b[limb + s].translation - b['pelvis'].translation) -
                                            (a[limb + s].translation - a['pelvis'].translation)).length for s in ('_l', '_r')))
        for i in range(first, last - short, 5):
            for j in range(i + short, min(i + long, last - 1), 3):
                d = alike(clip, i, j) + alike(clip, i + 1, j + 1)
                d += wish.get('calm', 0) * (gone['foot'][j] - gone['foot'][i]) - wish.get('lively', 0) * (gone['hand'][j] - gone['hand'][i])
                if best is None or d < best[0]:
                    best = (d, i, j)
        first, last = best[1], best[2]
        print('     cut %.2f to %.2f s' % (first / FPS, last / FPS))
    out = frames[first:last + 1]
    if wish.get('reverse'):
        out = out[::-1]
    rate = wish.get('rate', 1)
    if rate != 1:
        out = [out[min(len(out) - 1, int(round(i * rate)))] for i in range(int((len(out) - 1) / rate) + 1)]
    return dict(clip, frames=out)


# The ankle of the capture skeleton above its floor: the usual lowest value over standing and walking.
usual = None


def usual_ankle():
    global usual
    if usual is None:
        lows = []
        for name in ('m_idle_neutral_01.max.fbx', 'm_walk_neutral_02.max.fbx', 'm_run_neutral.max.fbx'):
            c = read(os.path.join(takes, name))
            lows.append(min(min(f['foot_l'].translation.z, f['foot_r'].translation.z) for f in c['frames']))
        usual = sorted(lows)[1]
    return usual


# --- writing ---------------------------------------------------------------------------------------------------------------
def thin(values, gap, limit):
    """The keys that are needed: between two kept ones, straight interpolation stays within limit of every dropped one."""
    kept, at = [0], 0
    while at < len(values) - 1:
        to = at + 1
        while to + 1 < len(values) and all(gap(values[i], values[at], values[to + 1], (i - at) / (to + 1 - at)) < limit
                                           for i in range(at + 1, to + 1)):
            to += 1
        kept.append(to)
        at = to
    return kept


def turn_gap(value, a, b, t):
    d = value.rotation_difference(a.slerp(b, t)).angle
    return min(d, 2 * math.pi - d)


def write(path, name, turns, places):
    """turns {node: [quaternion]} and places {node: [vector]}, one value for every frame. What rests is left out."""
    blob, views, access, samplers, channels, clocks = bytearray(), [], [], [], [], {}

    def add(values, kind, span=None):
        raw = struct.pack('<%df' % len(values), *values)
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(raw)})
        blob.extend(raw)
        width = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4}[kind]
        item = {'bufferView': len(views) - 1, 'componentType': 5126, 'count': len(values) // width, 'type': kind}
        if span:
            item['min'], item['max'] = [span[0]], [span[1]]
        access.append(item)
        return len(access) - 1

    def channel(node, path_name, values, gap, limit, rest_value):
        if all(gap(v, rest_value, rest_value, 0) < limit for v in values):
            return
        if all(gap(v, values[0], values[0], 0) < limit for v in values):
            keys, values = [0, len(values) - 1], [values[0]] * len(values)
        else:
            keys = thin(values, gap, limit)
        keys = tuple(keys)
        if keys not in clocks:
            clocks[keys] = add([k / FPS for k in keys], 'SCALAR', (keys[0] / FPS, keys[-1] / FPS))
        if path_name == 'rotation':
            out = add([x for k in keys for x in (values[k].x, values[k].y, values[k].z, values[k].w)], 'VEC4')
        else:
            out = add([x for k in keys for x in values[k]], 'VEC3')
        samplers.append({'input': clocks[keys], 'output': out, 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': path_name}})

    for bone, values in places.items():
        channel(bone, 'translation', values, lambda v, a, b, t: (v - a.lerp(b, t)).length, 0.0015, Vector(nodes[bone].get('translation', (0, 0, 0))))
    for bone, values in turns.items():
        x, y, z, w = nodes[bone].get('rotation', (0, 0, 0, 1))
        channel(bone, 'rotation', values, turn_gap, math.radians(0.3), Quaternion((w, x, y, z)))
    bare = [{k: v for k, v in n.items() if k not in ('mesh', 'skin', 'camera', 'extensions', 'extras')} for n in nodes]
    out = {'asset': {'version': '2.0', 'generator': 'Carver moves.py'}, 'scene': doc.get('scene', 0), 'scenes': doc['scenes'], 'nodes': bare,
           'animations': [{'name': name, 'samplers': samplers, 'channels': channels}], 'accessors': access, 'bufferViews': views,
           'buffers': [{'byteLength': len(blob)}]}
    text = json.dumps(out, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    with open(path, 'wb') as file:
        file.write(struct.pack('<4sII', b'glTF', 2, 28 + len(text) + len(blob)) + struct.pack('<I4s', len(text), b'JSON') + text)
        file.write(struct.pack('<I4s', len(blob), b'BIN\0') + blob)
    return 28 + len(text) + len(blob)


# --- the body as joints ----------------------------------------------------------------------------------------------------
X, UP, Z = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))
stand_height = place['pelvis'].y
up_of = {n: name_of[parent[index[n]]] for n in OURS}
offset = {n: turn[up_of[n]].inverted() @ (place[n] - place[up_of[n]]) for n in OURS if up_of[n] in turn}
under = {n: [n] for n in OURS}
for n in reversed(order):
    if up_of[n] in under:
        under[up_of[n]] += under[n]

# How high a joint lies when its part of the body rests on the ground.
thick = {'pelvis': 0.12, 'spine_01': 0.11, 'spine_02': 0.11, 'spine_03': 0.12, 'neck_01': 0.06, 'head': 0.09}
for side in 'lr':
    thick.update({'upperarm_' + side: 0.06, 'lowerarm_' + side: 0.04, 'hand_' + side: 0.03, 'calf_' + side: 0.06, 'thigh_' + side: 0.10,
                  'foot_' + side: place['foot_' + side].y - ground, 'ball_' + side: place['ball_' + side].y - ground})


def joints(full, pelvis):
    at = {'pelvis': pelvis}
    for n in order:
        if n in offset:
            at[n] = at[up_of[n]] + full[up_of[n]] @ offset[n]
    return at


def yaw_of(q):
    """The part of a turn that goes around the vertical axis. Read from the left side, which stays level when one bends or lies."""
    left = q @ X
    return math.atan2(-left.z, left.x)


def unwind(values):
    out = [values[0]]
    for v in values[1:]:
        out.append(out[-1] + (v - out[-1] + math.pi) % (2 * math.pi) - math.pi)
    return out


def smooth(values, reach):
    """A bell curve over the neighbours, the ends held."""
    weights = [math.exp(-2.0 * (k / reach) ** 2) for k in range(-reach, reach + 1)]
    last = len(values) - 1
    return [sum((w * values[min(max(i + k - reach, 0), last)] for k, w in enumerate(weights)), values[0] * 0) / sum(weights)
            for i in range(last + 1)]


def bend(full, a, b, c, target, pole):
    """Two bones, from the joint a over b to c: turned so that c is at the target and b points toward the pole."""
    pos = joints(full, Vector())
    upper, lower = pos[b] - pos[a], pos[c] - pos[b]
    line = target - pos[a]
    reach = max(min(line.length, (upper.length + lower.length) * 0.9995), abs(upper.length - lower.length) * 1.001)
    if line.length < 1e-4:
        return
    line.normalize()
    way = pole if pole is not None else upper
    side = way - line * way.dot(line)
    if side.length < 1e-4:
        return
    side.normalize()
    cosine = max(-1.0, min(1.0, (upper.length ** 2 + reach ** 2 - lower.length ** 2) / (2 * upper.length * reach)))
    knee = line * (upper.length * cosine) + side * (upper.length * math.sqrt(1 - cosine * cosine))
    first = upper.rotation_difference(knee)
    for d in under[a]:
        full[d] = first @ full[d]
    second = (first @ lower).rotation_difference(line * reach - knee)
    for d in under[b]:
        full[d] = second @ full[d]


def euler(v):
    """[forward, left, right side down] in degrees about the body's axes."""
    return Quaternion(UP, math.radians(v[1])) @ Quaternion(X, math.radians(v[0])) @ Quaternion(Z, math.radians(v[2]))


ENDS = ('hand_l', 'hand_r', 'foot_l', 'foot_r')


def change(full, pelvis, turns, hips, targets, poles, points):
    """One moment changed. targets, poles and points are {name: (vector, how much)}. The feet stay where they were."""
    full = dict(full)
    was = joints(full, pelvis)
    fingers = [n for n in order if n.startswith(('thumb', 'index', 'middle', 'ring', 'pinky'))]
    for n in order:
        if n in turns and n not in ENDS and n not in fingers:
            q = euler(turns[n])
            for d in under[n]:
                full[d] = q @ full[d]
    pelvis = pelvis + hips
    for s in 'lr':
        foot, knee = 'foot_' + s, 'knee_' + s
        goal = was[foot]
        if foot in targets:
            goal = goal.lerp(targets[foot][0], targets[foot][1])
        if (goal - joints(full, pelvis)[foot]).length > 1e-4:
            keep = {d: full[d] for d in under[foot]}
            pole = None
            if knee in poles:
                pos = joints(full, pelvis)
                pole = (pos['calf_' + s] - pos['thigh_' + s]).normalized().lerp(poles[knee][0].normalized(), poles[knee][1])
            bend(full, 'thigh_' + s, 'calf_' + s, foot, goal - pelvis, pole)
            full.update(keep)
    for s in 'lr':
        hand, elbow = 'hand_' + s, 'elbow_' + s
        if hand in targets and targets[hand][1] > 1e-3:
            goal = joints(full, pelvis)[hand].lerp(targets[hand][0], targets[hand][1])
            sign = 1 if s == 'l' else -1
            pole = Vector((0.5 * sign, -0.3, -1))
            if elbow in poles:
                pole = pole.lerp(poles[elbow][0], poles[elbow][1])
            bend(full, 'upperarm_' + s, 'lowerarm_' + s, hand, goal - pelvis, pole)
    for n in ENDS:
        if n in points and points[n][1] > 1e-3:
            child = {'hand': 'middle_01_', 'foot': 'ball_'}[n[:4]] + n[-1]
            pos = joints(full, pelvis)
            q = Quaternion().slerp((pos[child] - pos[n]).rotation_difference(points[n][0]), points[n][1])
            for d in under[n]:
                full[d] = q @ full[d]
        if n in turns:
            q = euler(turns[n])
            for d in under[n]:
                full[d] = q @ full[d]
    for n in fingers:
        if n in turns:
            q = euler(turns[n])
            for d in under[n]:
                full[d] = q @ full[d]
    return full, pelvis


def at_key(keys, u, linear):
    """What the keys say at u (0 to 1)."""
    k = 0
    while k + 2 < len(keys) and keys[k + 1]['t'] <= u:
        k += 1
    a, b = keys[k], keys[min(k + 1, len(keys) - 1)]
    f = 0.0 if b['t'] <= a['t'] else max(0.0, min(1.0, (u - a['t']) / (b['t'] - a['t'])))
    if not linear:
        f = f * f * (3 - 2 * f)
    mix = lambda x, y: Vector(x).lerp(Vector(y), f)
    turns = {n: mix(a.get('turn', {}).get(n, (0, 0, 0)), b.get('turn', {}).get(n, (0, 0, 0)))
             for n in set(a.get('turn', {})) | set(b.get('turn', {}))}
    hips = mix(a.get('hips', (0, 0, 0)), b.get('hips', (0, 0, 0)))
    weighed = lambda x, y: {
        n: ((Vector(x[n]) * (1 - f) if n in x else Vector()) + (Vector(y[n]) * f if n in y else Vector()), (1 - f if n in x else 0) + (f if n in y else 0))
        for n in set(x) | set(y)}
    split = lambda found: {n: (v / w if w > 1e-6 else v, w) for n, (v, w) in found.items()}
    pick = lambda key, start: {n: v for n, v in key.items() if n.startswith(start)}
    targets = split(weighed({**pick(a, 'hand_'), **pick(a, 'foot_')}, {**pick(b, 'hand_'), **pick(b, 'foot_')}))
    targets = {n: (v + Vector((0, ground, 0)), w) for n, (v, w) in targets.items()}
    poles = split(weighed({**pick(a, 'elbow_'), **pick(a, 'knee_')}, {**pick(b, 'elbow_'), **pick(b, 'knee_')}))
    points = split(weighed(a.get('point', {}), b.get('point', {})))
    return turns, hips, targets, poles, points


# --- moves of our own -------------------------------------------------------------------------------------------------------
def cycle(phase, duty, reach, lift):
    """A foot on the ground for `duty` of the step, going back under the body, then swinging forward: (where, how high)."""
    p = phase % 1.0
    if p < duty:
        return reach * (0.5 - p / duty), 0.0
    q = (p - duty) / (1 - duty)
    return reach * (-0.5 + q * q * (3 - 2 * q)), lift * math.sin(math.pi * q)


def make_strafe(wish, pos):
    seconds, speed, duty = wish['seconds'], wish['speed'], 0.6
    way = 1 if wish['side'] == 'left' else -1
    ankle_height = thick['foot_l']
    keys = []
    for i in range(21):
        u = i / 20
        key = {'t': u, 'hips': [0.02 * way * math.sin(2 * math.pi * u), -0.05 + 0.015 * math.cos(4 * math.pi * u), 0],
               'turn': {'spine_01': [4, 0, -3 * way], 'head': [-2, 0, 2 * way], 'upperarm_l': [0, 0, 9], 'upperarm_r': [0, 0, -9],
                        'lowerarm_l': [-18, 0, 0], 'lowerarm_r': [-18, 0, 0]}}
        for s, half, sign in (('l', 0.0, 1), ('r', 0.5, -1)):
            along, height = cycle(u + half, duty, speed * seconds * duty, 0.09)
            key['foot_' + s] = [0.22 * sign + along * way, ankle_height + height, 0.02]
            key['knee_' + s] = [0.12 * sign, 0, 1]
        keys.append(key)
    return keys


def make_crawl(wish, pos):
    seconds, speed, duty = wish['seconds'], wish['speed'], 0.7
    reach = speed * seconds * duty
    keys = []
    for i in range(29):
        u = i / 28
        key = {'t': u, 'hips': [0.015 * math.sin(2 * math.pi * u), 0.50 + ground - pos['pelvis'].y, -0.22 - pos['pelvis'].z],
               'turn': {'pelvis': [78, 0, 0], 'spine_02': [4, 4 * math.sin(2 * math.pi * u), 0], 'neck_01': [-30, 0, 0], 'head': [-38, 0, 0]},
               'point': {}}
        for s, sign, hand_half, knee_half in (('l', 1, 0.0, 0.5), ('r', -1, 0.5, 0.0)):
            along, height = cycle(u + hand_half, duty, reach, 0.08)
            key['hand_' + s] = [0.19 * sign, 0.06 + height, 0.28 + along]
            key['elbow_' + s] = [0.5 * sign, 0, -1]
            key['point']['hand_' + s] = [0, -0.12, 1]
            along, height = cycle(u + knee_half, duty, reach, 0.06)
            key['foot_' + s] = [0.12 * sign, 0.09 + height, -0.64 + along]
            key['knee_' + s] = [0, -1, 0.35]
            key['point']['foot_' + s] = [0, -0.25, -1]
        keys.append(key)
    return keys


# --- the moves --------------------------------------------------------------------------------------------------------------
GAITS = ('Walk', 'Run', 'Crouch')
results = {}


def from_take(name, wish):
    """The moments of a clip on our body, as turns of the whole body's space, with its way taken out."""
    clip = read(os.path.join(takes, wish['take']))
    there = {n: flip(v) for n, v in clip['place'].items()}
    ratio = leg / clip['leg']
    own = usual_ankle() if clip['biped'] else (there['foot_l'].y + there['foot_r'].y) / 2
    lift = ankle - ratio * own
    align = {n: (place[AIM[n]] - place[n]).rotation_difference(there[AIM[n]] - there[n]) if n in AIM else Quaternion() for n in OURS}
    back = {n: q.inverted() for n, q in clip['turn'].items()}
    for more in wish.get('then', []):
        clip = dict(clip, frames=clip['frames'] + read(os.path.join(takes, more))['frames'][1:])
    print('     take %.2f s' % ((len(clip['frames']) - 1) / FPS))
    clip = cut(clip, wish)
    # Every bone as a turn of the whole body's space, and the places of hips and ankles, sized for this body.
    turned, middle, ankles = [], [], []
    for frame in clip['frames']:
        turned.append({n: flipq(frame[n].to_quaternion() @ back[n]) for n in OURS})
        middle.append(flip((frame['thigh_l'].translation + frame['thigh_r'].translation) / 2) * ratio + Vector((0, lift, 0)))
        ankles.append({s: flip(frame['foot_' + s].translation) * ratio + Vector((0, lift, 0)) for s in 'lr'})
    count = len(turned)

    flat = lambda v: Vector((v.x, 0, v.z))
    spun = lambda t, q: {n: q @ x for n, x in t.items()}
    speed, gap = 0.0, None
    if wish.get('loop') and count > 1:
        gone = flat(middle[-1] - middle[0])
        travels = gone.length > 0.3
        facing = unwind([yaw_of(t['pelvis']) for t in turned])
        facing = sum(facing) / count
        ahead = math.atan2(gone.x, gone.z) if travels else facing
        # A walk points where it goes. One that goes backwards or sideways points where the body looks.
        if travels and abs((ahead - facing + math.pi) % (2 * math.pi) - math.pi) > math.radians(50):
            ahead = facing
        straight = Quaternion(UP, -ahead)
        turned = [spun(t, straight) for t in turned]
        middle = [straight @ m for m in middle]
        ankles = [{s: straight @ a for s, a in x.items()} for x in ankles]
        step = flat(middle[-1] - middle[0]) if travels else Vector((0, 0, 0))
        speed = step.length * FPS / (count - 1)
        # Take the way out, then spread over the loop what is left between the last moment and the first.
        share = [i / (count - 1) for i in range(count)]
        middle = [m - step * s for m, s in zip(middle, share)]
        ankles = [{k: a - step * s for k, a in x.items()} for x, s in zip(ankles, share)]
        rest_way = middle[0] - middle[-1]
        off = {n: turned[-1][n].inverted() @ turned[0][n] for n in OURS}
        off = {n: -q if q.w < 0 else q for n, q in off.items()}
        rest_foot = {s: ankles[0][s] - ankles[-1][s] for s in 'lr'}
        gap = (max(math.degrees(q.angle) for q in off.values()), rest_way.length * 100)
        middle = [m + rest_way * (s - 0.5) for m, s in zip(middle, share)]
        ankles = [{k: a + rest_foot[k] * (s - 0.5) for k, a in x.items()} for x, s in zip(ankles, share)]
        half = {n: Quaternion().slerp(q, 0.5).inverted() for n, q in off.items()}
        turned = [{n: q @ half[n] @ Quaternion().slerp(off[n], s) for n, q in t.items()} for t, s in zip(turned, share)]
        centre = flat(sum(middle[:-1], Vector((0, 0, 0))) / (count - 1))
        middle = [m - centre for m in middle]
        ankles = [{k: a - centre for k, a in x.items()} for x in ankles]
    elif wish.get('travel') == 'follow' and count > 1:
        yaws = unwind([yaw_of(t['pelvis']) for t in turned])
        heading = smooth(yaws, 8)
        path = smooth([flat(m) for m in middle], 8)
        speed = sum((b - a).length for a, b in zip(path, path[1:])) * FPS / (count - 1)
        turned = [{n: Quaternion(UP, -h) @ q for n, q in t.items()} for t, h in zip(turned, heading)]
        back_h = [Quaternion(UP, -h) for h in heading]
        middle = [q @ (m - p) for q, m, p in zip(back_h, middle, path)]
        ankles = [{k: q @ (a - p) for k, a in x.items()} for q, x, p in zip(back_h, ankles, path)]
    else:
        at = -1 if wish.get('face') == 'end' else 0
        straight = Quaternion(UP, -yaw_of(turned[at]['pelvis']))
        start = flat(middle[at])
        turned = [spun(t, straight) for t in turned]
        middle = [straight @ (m - start) for m in middle]
        ankles = [{k: straight @ (a - start) for k, a in x.items()} for x in ankles]
    if wish.get('air'):
        rise = [stand_height + wish.get('height', 0) - (m - turned[i]['pelvis'] @ hips).y for i, m in enumerate(middle)]
        middle = [m + Vector((0, r, 0)) for m, r in zip(middle, rise)]
        ankles = [{k: a + Vector((0, r, 0)) for k, a in x.items()} for x, r in zip(ankles, rise)]

    frames = []
    for at in range(count):
        full = {n: turned[at][n] @ align[n] @ turn[n] for n in OURS}
        spin = turned[at]['pelvis']
        pelvis = middle[at] - spin @ hips
        for side in 'lr':
            a, b, c = ('thigh_' + side, 'calf_' + side, 'foot_' + side)
            keep = {d: full[d] for d in under[c]}
            bend(full, a, b, c, ankles[at][side] - pelvis, None)
            full.update(keep)
        frames.append((full, pelvis))
    if gap:
        print('     closes: the last moment differed by up to %.1f degrees and %.1f cm' % gap)
    return frames, speed


def planted_speed(frames):
    """A walk captured on the spot: the lowest foot is pulled back as fast as the body would travel."""
    feet = [{s: joints(f, p)['ball_' + s] for s in 'lr'} for f, p in frames]
    flat = lambda v: Vector((v.x, 0, v.z))
    total, n = Vector(), 0
    for a, b in zip(feet, feet[1:]):
        s = 'l' if a['l'].y + b['l'].y < a['r'].y + b['r'].y else 'r'
        if a[s].y - ground - thick['ball_' + s] < 0.05:
            total += flat(b[s] - a[s])
            n += 1
    return total.length * FPS / n if n else 0.0


def landings(frames, loop):
    """The moments a foot comes down."""
    times, high, last = [], {'l': False, 'r': False}, {}
    count = len(frames) - 1 if loop else len(frames)
    for pass_ in range(2 if loop else 1):
        for i in range(count):
            at = joints(*frames[i])
            for s in 'lr':
                height = min(at['ball_' + s].y - thick['ball_' + s], at['foot_' + s].y - thick['foot_' + s]) - ground
                if height > 0.035:
                    high[s] = True
                elif height < 0.02 and high[s]:
                    high[s] = False
                    # A foot that wobbles on the ground has not made another step.
                    if (pass_ or not loop) and i - last.get(s, -FPS) > FPS * 0.3:
                        last[s] = i
                        times.append(i / FPS)
    return sorted(times)


def sources(wish):
    take = wish.get('take', '')
    if 'make' in wish or ('base' in wish):
        return 'Carver', 'own work'
    if take.endswith('.fbx'):
        return 'Rocketbox ' + take.replace('.max.fbx', ''), 'MIT'
    if take.startswith('ual/'):
        return 'Quaternius ' + os.path.splitext(take[4:])[0], 'CC0'
    return 'Mesh2Motion ' + os.path.splitext(os.path.basename(take))[0], 'CC0'


library_file = os.path.join(folder, 'library.json')
entries = {}
if args[4:] and os.path.isfile(library_file):
    entries = {m['name']: m for m in json.load(open(library_file, encoding='utf8'))['moves']}
done = 0
for name, wish in wanted.items():
    loop = bool(wish.get('loop'))
    print('MOVE %s' % name)
    if 'base' in wish or 'make' in wish:
        full, pelvis = results[wish.get('base', 'idle')][0]
        frames, speed = [(full, pelvis)], 0.0
    else:
        frames, speed = from_take(name, wish)
    if 'seconds' in wish:
        frames = [frames[0]] * (int(round(wish['seconds'] * FPS)) + 1)
    keys, linear = wish.get('keys'), wish.get('ease') == 'linear'
    if 'make' in wish:
        keys, linear = {'strafe': make_strafe, 'crawl': make_crawl}[wish['make']](wish, joints(*frames[0])), True
        speed = wish['speed']
    if keys:
        if wish.get('near') == 'hips':
            seat = frames[0][1]
            keys = [{n: ([v[0] + seat.x, v[1], v[2] + seat.z] if n.startswith(('hand_', 'foot_')) else v) for n, v in k.items()} for k in keys]
        if loop and keys[-1]['t'] < 1:
            keys = keys + [dict(keys[0], t=1.0)]
        frames = [change(f, p, *at_key(keys, i / (len(frames) - 1), linear)) for i, (f, p) in enumerate(frames)]
    if 'edit' in wish:
        fixed = [dict(wish['edit'], t=0.0), dict(wish['edit'], t=1.0)]
        frames = [change(f, p, *at_key(fixed, 0, True)) for f, p in frames]
    if wish.get('gait') and loop:
        begin_at = max(range(len(frames) - 1), key=lambda i: joints(*frames[i])['foot_l'].z - joints(*frames[i])['foot_r'].z)
        frames = [frames[(begin_at + i) % (len(frames) - 1)] for i in range(len(frames))]
    if not wish.get('air') and not wish.get('float'):
        # Stand on the ground: the lowest part of the whole move touches it.
        low = min(min(v.y - thick[n] for n, v in joints(f, p).items() if n in thick) for f, p in frames) - ground
        frames = [(f, p - Vector((0, low, 0))) for f, p in frames]
    if 'join' in wish:
        where = results[wish['join']][-1][1] - frames[0][1]
        frames = [(f, p + Vector((where.x, 0, where.z))) for f, p in frames]
    results[name] = frames
    if 'speed' in wish:
        speed = wish['speed']
    elif speed < 0.15 and wish['group'] in GAITS and wish.get('gait'):
        speed = planted_speed(frames)

    turns, before = {index[n]: [] for n in OURS}, {}
    moves = []
    for full, pelvis in frames:
        for n in order:
            up = up_of[n]
            q = ((full[up] if up in full else root.to_quaternion()).inverted() @ full[n]).normalized()
            if n in before and before[n].dot(q) < 0:
                q.negate()
            before[n] = q
            turns[index[n]].append(q)
        moves.append(root.inverted() @ pelvis)
    size = write(os.path.join(folder, name + '.glb'), name, turns, {index['pelvis']: moves})

    seconds = (len(frames) - 1) / FPS
    marks = []
    if not wish.get('air') and not wish.get('float'):
        marks = [{'name': 'step', 'at': round(t, 3)} for t in landings(frames, loop)] if wish.get('steps', True) else []
    marks += wish.get('marks', [])
    if 'hit' in wish:
        limb = wish['hit']
        far = max(range(len(frames)), key=lambda i: joints(*frames[i])[limb].z - frames[i][1].z)
        marks.append({'name': 'hit', 'at': round(far / FPS, 3)})
    source, licence = sources(wish)
    # library.json counts a mark as a part of the move.
    marks = [{'name': m['name'], 'at': round(m['at'] / seconds, 3)} for m in marks]
    entry = {'name': name, 'group': wish['group'], 'loop': loop, 'speed': round(speed, 2), 'seconds': round(seconds, 3),
             'marks': sorted(marks, key=lambda m: m['at']), 'source': source, 'licence': licence}
    entries[name] = entry
    done += 1
    print('     %.2f s, %.2f m/s, %d KB, marks %s' % (seconds, speed, size // 1024,
                                                      ' '.join('%s@%.2f' % (m['name'], m['at'] * seconds) for m in marks)))

listed = [entries[n] for n in json.load(open(recipe, encoding='utf8')) if n in entries]
with open(library_file, 'w', encoding='utf8', newline='\n') as file:
    file.write('{"moves":[\n' + ',\n'.join(json.dumps(m, separators=(',', ':')) for m in listed) + '\n]}\n')
print('DONE %d moves in %.1f s' % (done, time.time() - begin))
