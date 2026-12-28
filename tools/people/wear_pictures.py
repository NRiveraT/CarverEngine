"""Pictures of the pieces in assets/people/wear, for the lists in the editor.

  blender -b --factory-startup --python wear_pictures.py -- --data <mpfb data> --wear assets/people/wear [--only id,id]
  blender ... -- --data ... --wear ... --show check.png --put id,id,id     several pieces on one figure, from four sides
"""
import argparse, json, math, os, struct, sys
import bpy
import numpy as np
from mathutils import Vector

parser = argparse.ArgumentParser()
parser.add_argument('--data', required=True)
parser.add_argument('--wear', required=True)
parser.add_argument('--only', default='')
parser.add_argument('--show')
parser.add_argument('--put', default='')
parser.add_argument('--near', default='')
args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:])
args.wear = os.path.abspath(args.wear)

base, faces, group = [], {}, ''
for line in open(os.path.join(args.data, '3dobjs', 'base.obj')):
    word = line.split()
    if word[0] == 'v': base.append([float(x) * .1 for x in word[1:4]])
    elif word[0] == 'g': group = word[1]
    elif word[0] == 'f': faces.setdefault(group, []).append([int(c.split('/')[0]) - 1 for c in word[1:]])
base = np.array(base)
items = {i['id']: i for i in json.load(open(os.path.join(args.wear, 'wear.json')))['items']}


def turned(p): return [(x, -z, y) for x, y, z in p]  # Blender's axes


def read(id):
    raw = open(os.path.join(args.wear, id, 'wear.bin'), 'rb').read()
    _, points, corners, tris, covered, flags = struct.unpack_from('<6I', raw)
    at = 24
    scale = [struct.unpack_from('<IIf', raw, at + 12 * k) for k in range(3)]
    at += 36
    def take(kind, *shape):
        nonlocal at
        a = np.frombuffer(raw, kind, int(np.prod(shape)), at).reshape(shape)
        at += a.nbytes
        return a
    refs, shares, offset = take('<u2', points, 3), take('<f4', points, 3), take('<f4', points, 3)
    corner, uv, index = take('<u2', corners), take('<f4', corners, 2), take('<u2', tris, 3)
    p = (base[refs] * shares[:, :, None]).sum(1)
    if flags & 1:
        t = corner[index]
        flat = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])
        n = np.zeros_like(p)
        for k in range(3): np.add.at(n, t[:, k], flat)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        p = p + n[offset[:, 1].astype(int)] * offset[:, :1]
    else:
        p = p + offset * [abs(base[a][k] - base[b][k]) / s if s else 1 for k, (a, b, s) in enumerate(scale)]
    return p, corner, uv, index


def material(item):
    m = bpy.data.materials.new(item['id'])
    m.use_nodes = True
    m.use_backface_culling = not item['twoSided']
    nodes, links = m.node_tree.nodes, m.node_tree.links
    shader = next(n for n in nodes if n.type == 'BSDF_PRINCIPLED')
    shader.inputs['Roughness'].default_value = item['rough']
    def picture(name, data):
        n = nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(os.path.join(args.wear, name if '/' in name else item['id'] + '/' + name))
        if data: n.image.colorspace_settings.name = 'Non-Color'
        return n
    colour = item.get('colour')
    n = picture(colour or item['plain'], False)
    mix = nodes.new('ShaderNodeMix')
    mix.data_type, mix.blend_type = 'RGBA', 'MULTIPLY'
    mix.inputs['Factor'].default_value = 1
    links.new(n.outputs['Color'], mix.inputs['A'])
    k = [1, 1, 1] if colour else [min(1, c / item['bright']) for c in item['tint']]
    mix.inputs['B'].default_value = (*k, 1)
    links.new(mix.outputs['Result'], shader.inputs['Base Color'])
    if item['cutOut']:
        links.new(n.outputs['Alpha'], shader.inputs['Alpha'])
        m.surface_render_method = 'DITHERED'
    if item.get('normal'):
        n = picture(item['normal'], True)
        bump = nodes.new('ShaderNodeNormalMap')
        links.new(n.outputs['Color'], bump.inputs['Color'])
        links.new(bump.outputs['Normal'], shader.inputs['Normal'])
    return m


def add(name, points, index, uv, m):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(turned(points), [], [list(map(int, t)) for t in index])
    for poly in mesh.polygons: poly.use_smooth = True
    if uv is not None:
        layer = mesh.uv_layers.new()
        for loop in mesh.loops: layer.data[loop.index].uv = (uv[loop.vertex_index][0], 1 - uv[loop.vertex_index][1])
    mesh.validate()
    o = bpy.data.objects.new(name, mesh)
    o.data.materials.append(m)
    bpy.context.collection.objects.link(o)
    return o


def put(id):
    p, corner, uv, index = read(id)
    mesh = add(id, p[corner], index, uv, material(items[id]))
    # Corners at a seam share their normal.
    flat, t = np.zeros_like(p), corner[index]
    f = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])
    for k in range(3): np.add.at(flat, t[:, k], f)
    flat /= np.maximum(np.linalg.norm(flat, axis=1, keepdims=True), 1e-12)
    mesh.data.normals_split_custom_set_from_vertices(turned(flat[corner]))
    return mesh, p


scene = bpy.context.scene
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
scene.render.engine = 'BLENDER_EEVEE_NEXT'
scene.eevee.taa_render_samples = 24
scene.view_settings.view_transform = 'Standard'
scene.render.film_transparent = False
world = bpy.data.worlds.new('w')
scene.world = world
world.use_nodes = True
world.node_tree.nodes['Background'].inputs[0].default_value = (.13, .14, .16, 1)
world.node_tree.nodes['Background'].inputs[1].default_value = 1.6
for turn, power in (((.9, .2, .5), 3.2), ((1.1, 0, -1.1), 1.2), ((-1.0, 0, 2.6), 1.5)):
    l = bpy.data.lights.new('sun', 'SUN')
    l.energy, l.angle = power, .2
    o = bpy.data.objects.new('sun', l)
    o.rotation_euler = turn
    scene.collection.objects.link(o)
camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
camera.data.type = 'ORTHO'
scene.collection.objects.link(camera)
scene.camera = camera

# A dressmaker's figure: the smooth helper shape with head, hands and feet.
grey = bpy.data.materials.new('figure')
grey.use_nodes = True
next(n for n in grey.node_tree.nodes if n.type == 'BSDF_PRINCIPLED').inputs['Base Color'].default_value = (.30, .29, .28, 1)
weights = json.load(open(os.path.join(args.data, 'rigs', 'standard', 'weights.game_engine.json')))['weights']
ends = np.zeros(len(base))
for bone, rows in weights.items():
    if bone in ('head', 'neck_01') or bone.startswith(('hand', 'thumb', 'index', 'middle', 'ring', 'pinky', 'foot', 'ball')):
        for p, s in rows: ends[p] += s
figure = [f for f in faces['body'] if min(ends[p] for p in f) > .45] + faces['helper-tights']
stuffed, flat = base.copy(), np.zeros_like(base)
for f in faces['helper-tights']: flat[f] += np.cross(base[f[2]] - base[f[0]], base[f[-1]] - base[f[1]])
stuffed -= flat / np.maximum(np.linalg.norm(flat, axis=1, keepdims=True), 1e-12) * .016  # thinner than any cloth
if args.show: figure = [f for f in figure if max(ends[p] for p in f) < .5 or base[f[0]][1] > -.6]  # shoes have no feet inside
body = add('figure', stuffed, figure, None, grey)


def shoot(path, low, high, yaw, width, height, pitch=8, margin=1.12):
    centre = (np.array(low) + high) / 2
    size = (np.array(high) - low)
    a, b = math.radians(yaw), math.radians(pitch)
    way = Vector((math.sin(a) * math.cos(b), -math.cos(a) * math.cos(b), math.sin(b)))
    c = Vector(turned([centre])[0])
    camera.location = c + way * 5
    camera.rotation_euler = way.to_track_quat('Z', 'Y').to_euler()
    across = abs(math.cos(a)) * size[0] + abs(math.sin(a)) * size[2]
    camera.data.ortho_scale = max(size[1] * 1.03 * max(1, width / height), across * max(1, height / width)) * margin
    scene.render.resolution_x, scene.render.resolution_y = width, height
    scene.render.image_settings.file_format = 'JPEG' if path.endswith('.jpg') else 'PNG'
    scene.render.image_settings.quality = 88
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


FACE = np.array([[-.10, .60, .02], [.10, .86, .16]])
HEAD = np.array([[-.13, .53, -.12], [.13, .87, .16]])
if args.show:
    for id in args.put.split(','): put(id)
    low, high = (FACE if args.near == 'face' else HEAD if args.near == 'head' else np.array([[-.55, -.85, -.12], [.55, .86, .2]]))
    if args.near == 'top': low, high = np.array([[-.55, -.15, -.12], [.55, .86, .2]])
    if args.near == 'feet': low, high = np.array([[-.3, -.85, -.12], [.3, -.45, .25]])
    names = []
    for n, yaw in enumerate((0, 35, 90, 180)):
        names.append(args.show[:-4] + '_%d.png' % n)
        shoot(names[-1], low, high, yaw, 480, 720 if not args.near else 480)
    parts = []
    for n in names:
        i = bpy.data.images.load(n)
        a = np.empty(i.size[0] * i.size[1] * 4, np.float32)
        i.pixels.foreach_get(a)
        parts.append(a.reshape(i.size[1], i.size[0], 4))
        os.remove(n)
    a = np.concatenate(parts, 1)
    i = bpy.data.images.new('all', a.shape[1], a.shape[0])
    i.pixels.foreach_set(a.ravel())
    i.filepath_raw, i.file_format = args.show, 'PNG'
    i.save()
else:
    for id, item in items.items():
        if args.only and id not in args.only.split(','): continue
        if item['place'] == 'iris': continue
        mesh, p = put(id)
        extra = []
        if item['place'] == 'eyes': extra = [put('iris')[0]]
        body.hide_render = item['place'] in ('shoes', 'teeth', 'tongue', 'eyes')
        low, high = p.min(0), p.max(0)
        yaw = {'hair': 35, 'hat': 35, 'shoes': 50, 'teeth': 20, 'tongue': 30, 'eyes': 0, 'brows': 0, 'lashes': 0}.get(item['place'], 20)
        if item['place'] in ('brows', 'lashes'): low, high = np.array([-.07, .70, .1]), np.array([.07, .79, .15])
        if item['place'] in ('hair', 'hat'): low, high = np.minimum(low, HEAD[0]), np.maximum(high, HEAD[1])
        if item['place'] in ('shoes', 'gloves'):
            half = p[:, 0] > 0
            low = p[half].min(0); high = p[half].max(0)
        shoot(os.path.abspath(os.path.join(args.wear, id, 'picture.jpg')), low, high, yaw, 256, 256, 25 if item['place'] == 'shoes' else 8)
        for o in [mesh] + extra: bpy.data.objects.remove(o)
        item['picture'] = id + '/picture.jpg'
    json.dump({'items': list(items.values())}, open(os.path.join(args.wear, 'wear.json'), 'w', newline='\n'), indent=1)
