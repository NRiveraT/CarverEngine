# SPDX-License-Identifier: GPL-3.0-or-later
"""Contact sheets of the moves in assets/moves, to see at a glance which ones look broken. Runs inside Blender.

  blender -b --factory-startup -P move_sheet.py -- MOVES BODY.glb OUT [GROUP or MOVE ...]

MOVES is the folder with library.json and the moves, BODY.glb the person who performs them, OUT the folder for the pictures:
one PNG for every group, a move in each row, eight moments from left to right, seen from the side. Orange is the left arm and
leg, blue the right. The person is skinned here from the two files, so the picture shows what the files say.
"""
import json
import math
import os
import struct
import sys

import bpy
import numpy as np
from mathutils import Matrix, Quaternion, Vector

args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
if len(args) < 3:
    sys.exit(__doc__)
folder, person, out = args[:3]
os.makedirs(out, exist_ok=True)


def glb(path):
    data = open(path, 'rb').read()
    size = struct.unpack_from('<I', data, 12)[0]
    return json.loads(data[20:20 + size]), data[28 + size:]


def values(doc, blob, index):
    a = doc['accessors'][index]
    view = doc['bufferViews'][a['bufferView']]
    width = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
    kind = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}[a['componentType']]
    step = view.get('byteStride', width * np.dtype(kind).itemsize)
    start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
    raw = np.frombuffer(blob, np.uint8, (a['count'] - 1) * step + width * np.dtype(kind).itemsize, start)
    rows = np.lib.stride_tricks.sliding_window_view(raw, width * np.dtype(kind).itemsize)[::step]
    out_ = np.frombuffer(rows.tobytes(), kind).reshape(a['count'], width)
    if a.get('normalized'):
        out_ = out_ / float(np.iinfo(kind).max)
    return out_


doc, blob = glb(person)
nodes = doc['nodes']
names = [n.get('name', '') for n in nodes]
parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
skin = doc['skins'][0]
joints = skin['joints']
inverse = values(doc, blob, skin['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
parts = []
for node in nodes:
    if 'mesh' not in node or 'skin' not in node:
        continue
    for prim in doc['meshes'][node['mesh']]['primitives']:
        a = prim['attributes']
        parts.append((values(doc, blob, a['POSITION']).astype(float), values(doc, blob, a['JOINTS_0']).astype(int),
                      values(doc, blob, a['WEIGHTS_0']).astype(float), values(doc, blob, prim['indices']).reshape(-1, 3).astype(int)))
points = np.concatenate([p[0] for p in parts])
which = np.concatenate([p[1] for p in parts])
weight = np.concatenate([p[2] for p in parts])
weight /= weight.sum(1, keepdims=True)
offsets = np.cumsum([0] + [len(p[0]) for p in parts])
faces = np.concatenate([p[3] + o for p, o in zip(parts, offsets)])

limb = ('upperarm', 'lowerarm', 'hand', 'thigh', 'calf', 'foot', 'ball', 'thumb', 'index', 'middle', 'ring', 'pinky')
tint = np.full((len(joints), 4), (0.62, 0.62, 0.62, 1.0))
for k, j in enumerate(joints):
    if names[j].startswith(limb):
        if names[j].endswith('_l'):
            tint[k] = (0.95, 0.45, 0.08, 1)
        if names[j].endswith('_r'):
            tint[k] = (0.10, 0.35, 0.90, 1)
colours = tint[which[np.arange(len(points)), weight.argmax(1)]]


def local(i, pose):
    n = nodes[i]
    x, y, z, w = pose.get((i, 'rotation'), n.get('rotation', (0, 0, 0, 1)))
    return Matrix.LocRotScale(Vector(pose.get((i, 'translation'), n.get('translation', (0, 0, 0)))), Quaternion((w, x, y, z)),
                              Vector(n.get('scale', (1, 1, 1))))


def skinned(pose):
    cache = {}

    def world(i):
        if i not in cache:
            cache[i] = world(parent[i]) @ local(i, pose) if i in parent else local(i, pose)
        return cache[i]

    palette = np.array([np.array(world(j)) @ inverse[k] for k, j in enumerate(joints)])
    four = np.concatenate([points, np.ones((len(points), 1))], 1)
    result = np.zeros((len(points), 3))
    for k in range(4):
        result += weight[:, k:k + 1] * np.einsum('nij,nj->ni', palette[which[:, k]], four)[:, :3]
    return result


def reader(path):
    move, data = glb(path)
    there = {n.get('name', ''): i for i, n in enumerate(nodes)}
    anim = move['animations'][0]
    tracks = []
    for c in anim['channels']:
        s = anim['samplers'][c['sampler']]
        bone = there[move['nodes'][c['target']['node']].get('name', '')]
        tracks.append((bone, c['target']['path'], values(move, data, s['input'])[:, 0], values(move, data, s['output'])))

    def at(t):
        pose = {}
        for bone, path_name, times, keys in tracks:
            i = int(np.clip(np.searchsorted(times, t, 'right') - 1, 0, len(times) - 1))
            j = min(i + 1, len(times) - 1)
            f = 0.0 if j == i else float(np.clip((t - times[i]) / (times[j] - times[i]), 0, 1))
            if path_name == 'rotation':
                a, b = keys[i], keys[j]
                q = Quaternion((a[3], a[0], a[1], a[2])).slerp(Quaternion((b[3], b[0], b[1], b[2])), f)
                pose[bone, path_name] = (q.x, q.y, q.z, q.w)
            else:
                pose[bone, path_name] = tuple(keys[i] * (1 - f) + keys[j] * f)
        return pose

    return at


library = json.load(open(os.path.join(folder, 'library.json'), encoding='utf8'))['moves']
asked = args[3:]
library = [m for m in library if not asked or m['name'] in asked or m['group'] in asked]
groups = {}
for m in library:
    groups.setdefault(m['group'], []).append(m)
ROWS, WIDE, HIGH, LABEL = 8, 1.7, 2.1, 2.4
pages = [(g if len(ms) <= ROWS else '%s_%d' % (g, k // ROWS + 1), ms[k:k + ROWS]) for g, ms in groups.items() for k in range(0, len(ms), ROWS)]


def mesh_object(name, at, triangles, colour):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(at.tolist(), [], triangles.tolist())
    attribute = mesh.color_attributes.new('Col', 'FLOAT_COLOR', 'POINT')
    attribute.data.foreach_set('color', colour.ravel())
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


for page, moves in pages:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    for row, m in enumerate(moves):
        at = reader(os.path.join(folder, m['name'] + '.glb'))
        floor = -row * HIGH
        # Seen from the side, facing right and a little toward the eye. Sideways moves are seen from the front.
        yaw = math.radians(95 if m['name'].startswith('strafe') else 155)
        c, s = math.cos(yaw), math.sin(yaw)
        for k in range(8):
            t = m['seconds'] * k / (8 if m['loop'] else 7)
            v = skinned(at(t))
            x, z = v[:, 0] * c + v[:, 2] * s, -v[:, 0] * s + v[:, 2] * c
            place = np.stack([x, -z + k * WIDE, v[:, 1] + floor], 1)
            mesh_object('%s%d' % (m['name'], k), place, faces, colours)
        line = np.array([(0, -0.8, floor - 0.02), (0, 7 * WIDE + 0.8, floor - 0.02), (0, 7 * WIDE + 0.8, floor), (0, -0.8, floor)])
        mesh_object('floor%d' % row, line, np.array([(0, 1, 2), (0, 2, 3)]), np.full((4, 4), (0.1, 0.1, 0.1, 1.0)))
        hits = ' '.join('%s %.2f' % (x['name'], x['at'] * m['seconds']) for x in m['marks'] if x['name'] == 'hit')
        label = '%s\n%.2f s%s%s\n%s' % (m['name'], m['seconds'], ' loop' if m['loop'] else '',
                                         '  %.2f m/s' % m['speed'] if m['speed'] else '', hits)
        font = bpy.data.curves.new(m['name'], 'FONT')
        font.body, font.size = label, 0.26
        text = bpy.data.objects.new(m['name'], font)
        text.location = (0, -0.8 - LABEL, floor + 1.2)
        text.rotation_euler = (math.radians(90), 0, math.radians(90))
        scene.collection.objects.link(text)
    wide = 7 * WIDE + 1.6 + LABEL
    tall = len(moves) * HIGH + 0.1
    camera = bpy.data.cameras.new('eye')
    camera.type, camera.ortho_scale = 'ORTHO', max(wide, tall)
    eye = bpy.data.objects.new('eye', camera)
    eye.location = (40, -0.8 - LABEL + wide / 2, HIGH - tall / 2)
    eye.rotation_euler = (math.radians(90), 0, math.radians(90))
    scene.collection.objects.link(eye)
    scene.camera = eye
    scene.render.engine = 'BLENDER_WORKBENCH'
    scene.display.shading.light = 'STUDIO'
    scene.display.shading.color_type = 'VERTEX'
    scene.world = bpy.data.worlds.new('w')
    scene.world.color = (0.8, 0.8, 0.8)
    scene.view_settings.view_transform = 'Standard'
    scene.render.resolution_x, scene.render.resolution_y = int(wide * 100), int(tall * 100)
    scene.render.filepath = os.path.join(os.path.abspath(out), page + '.png')
    bpy.ops.render.render(write_still=True)
    print('SHEET', scene.render.filepath)
