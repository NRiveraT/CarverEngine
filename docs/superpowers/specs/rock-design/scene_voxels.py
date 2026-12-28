# The test picture: a plain wall and the same wall with relief from the scan, same ground, same light, same cameras.
import bpy, sys, os, json, math, time
import numpy as np
from mathutils import Vector
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); import base
o = dict(wall='s1', out='r1', shots=['wide'], modes=['relief'], w=960, h=440, spp=48, sat=.40, val=1.75, grass=1.0, sun=(.80, .50, -.62), sunp=6.4, sky=.10, exp=.55, gv=2.3, bump=1.0, file='solid', align=1, tag='')
o.update(json.loads(sys.argv[sys.argv.index('--') + 1])); O = type('O', (), o); A = os.path.join(here, '..', 'ph', 'assets'); t0 = time.time()
def say(*a): print('SCENE', f'{time.time() - t0:5.1f}s', *a, flush=True)
os.makedirs(os.path.join(here, O.out), exist_ok=True); bpy.ops.wm.read_factory_settings(use_empty=True); sc = bpy.context.scene; rng = np.random.default_rng(4)
n1 = base.noise1
def n2(x, y, wave, seed):                            # smooth noise over the ground
    v = np.random.default_rng(seed).normal(size=(256, 256)); p, q = x / wave + 100, y / wave + 100; i, j = np.floor(p).astype(int), np.floor(q).astype(int); f, g = p - i, q - j; f = f * f * (3 - 2 * f); g = g * g * (3 - 2 * g); a = lambda b, c: v[(i + b) % 256, (j + c) % 256]
    return (a(0, 0) * (1 - f) + a(1, 0) * f) * (1 - g) + (a(0, 1) * (1 - f) + a(1, 1) * f) * g
def grid(name, P, uv=None, smooth=True):
    H, W = P.shape[:2]; me = bpy.data.meshes.new(name); me.vertices.add(H * W); me.vertices.foreach_set('co', P.astype(np.float32).ravel()); i = np.arange(H * W, dtype=np.int32).reshape(H, W); q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
    me.loops.add(q.size); me.loops.foreach_set('vertex_index', q.ravel()); me.polygons.add(len(q)); me.polygons.foreach_set('loop_start', np.arange(0, q.size, 4, dtype=np.int32)); me.polygons.foreach_set('loop_total', np.full(len(q), 4, np.int32))
    if uv is not None: l = me.uv_layers.new(name='uv'); l.data.foreach_set('uv', uv.reshape(-1, 2)[q.ravel()].astype(np.float32).ravel())
    me.polygons.foreach_set('use_smooth', np.full(len(q), smooth)); me.update(); ob = bpy.data.objects.new(name, me); sc.collection.objects.link(ob); return ob

# ---- node helper
class N:
    def __init__(s, mat): mat.use_nodes = True; s.t = mat.node_tree; s.t.nodes.clear()
    def __call__(s, kind, _out=0, _set=None, **inp):
        n = s.t.nodes.new(kind)
        for k, v in (_set or {}).items(): setattr(n, k, v)
        for k, v in inp.items():
            k = {'A_': 6, 'B_': 7}.get(k, k); k = int(k[1:]) if isinstance(k, str) and k[0] == '_' and k[1:].isdigit() else (k.replace('_', ' ') if isinstance(k, str) else k); i = n.inputs[k]
            if isinstance(v, bpy.types.NodeSocket): s.t.links.new(v, i)
            else: i.default_value = v
        return n.outputs[_out]
def img(path, space): i = bpy.data.images.load(os.path.abspath(path)); i.colorspace_settings.name = space; return i
def ramp(n, v, a, b): return n('ShaderNodeMapRange', Value=v, From_Min=a, From_Max=b, _set=dict(interpolation_type='SMOOTHSTEP'))
def mixc(n, f, a, b, mode='MIX'): return n('ShaderNodeMix', _out=2, _set=dict(data_type='RGBA', blend_type=mode, clamp_factor=True), _0=f, _6=a, _7=b)
def math_(n, op, a, b=0.0): return n('ShaderNodeMath', _set=dict(operation=op), _0=a, _1=b)
def vec_out(n, op, out, **k): return n('ShaderNodeVectorMath', _out=out, _set=dict(operation=op), **k)
tile = img(f'{A}/rock_face_03/textures/rock_face_03_diff_4k.jpg', 'sRGB')
def tiled(n, size, blend=.25):
    p = n('ShaderNodeNewGeometry'); s = n('ShaderNodeVectorMath', _set=dict(operation='SCALE'), _0=p, _3=1 / size); return n('ShaderNodeTexImage', _set=dict(image=tile, projection='BOX', projection_blend=blend), Vector=s)
def moss(n, col, normal, amount=1.0):                # green where the rock faces up
    z = n('ShaderNodeSeparateXYZ', _out=2, _0=normal); p = n('ShaderNodeNewGeometry'); k = n('ShaderNodeTexNoise', Vector=p, Scale=.9, Detail=5.0); k2 = n('ShaderNodeTexNoise', Vector=p, Scale=16.0, Detail=8.0, Roughness=.7)
    f = math_(n, 'MULTIPLY', ramp(n, math_(n, 'ADD', z, math_(n, 'MULTIPLY', math_(n, 'SUBTRACT', k, .5), .9)), .62, .92), amount); g = mixc(n, k2, (.030, .036, .011, 1), (.105, .098, .034, 1)); return mixc(n, f, col, g)
def finish(n, col, normal, rough=.88): b = n('ShaderNodeBsdfPrincipled', Base_Color=col, Roughness=rough, Normal=normal, _set={}); b.node.inputs['Specular IOR Level'].default_value = .3; n('ShaderNodeOutputMaterial', Surface=b) if False else n.t.links.new(b, n.t.nodes.new('ShaderNodeOutputMaterial').inputs['Surface'])
def tone(n, c, k=1.0): h = n('ShaderNodeHueSaturation', Saturation=O.sat, Value=O.val * k, Fac=1.0, Color=c); return mixc(n, 1.0, h, (.97, .985, 1.0, 1), 'MULTIPLY')
def rock_mat(kind):
    m = bpy.data.materials.new(kind); n = N(m); big = n('ShaderNodeTexNoise', Vector=n('ShaderNodeNewGeometry'), Scale=.16, Detail=4.0); a, b = tiled(n, 3.4), tiled(n, 9.0); tl = mixc(n, .5, a, b, 'MIX'); lum = n('ShaderNodeRGBToBW', Color=tl)
    if kind != 'plain':
        F = n('ShaderNodeAttribute', _out=1, _set=dict(attribute_name='flat')); fn = n('ShaderNodeAttribute', _out=1, _set=dict(attribute_name='fnormal')); xyz = n('ShaderNodeSeparateXYZ', _0=F).node.outputs; ab = n('ShaderNodeSeparateXYZ', _0=vec_out(n, 'ABSOLUTE', 0, _0=fn)).node.outputs
        P4 = [math_(n, 'POWER', ab[i], 5.0) for i in range(3)]; tot = math_(n, 'ADD', math_(n, 'ADD', P4[0], P4[1]), P4[2]); wx, wy = math_(n, 'DIVIDE', P4[0], tot), math_(n, 'DIVIDE', P4[1], tot)
        def place(a_, oa, b_, ob_): return n('ShaderNodeCombineXYZ', _0=math_(n, 'DIVIDE', math_(n, 'ADD', a_, oa + base.WW / 2 + TJ['shift'][0]), TW), _1=math_(n, 'DIVIDE', math_(n, 'ADD', b_, ob_ + TJ['shift'][1]), TH))
        if not O.align: g_ = n('ShaderNodeSeparateXYZ', _0=n('ShaderNodeNewGeometry')).node.outputs; xyz = [g_[0], g_[2], g_[1]]; ab = n('ShaderNodeSeparateXYZ', _0=vec_out(n, 'ABSOLUTE', 0, _0=n('ShaderNodeNewGeometry', _out=1))).node.outputs; ab = [ab[0], ab[2], ab[1]]; P4 = [math_(n, 'POWER', ab[i], 5.0) for i in range(3)]; tot = math_(n, 'ADD', math_(n, 'ADD', P4[0], P4[1]), P4[2]); wx, wy = math_(n, 'DIVIDE', P4[0], tot), math_(n, 'DIVIDE', P4[1], tot)
        where = [place(xyz[0], 0, xyz[1], 0), place(xyz[2], 17, xyz[1], 0), place(xyz[0], 0, xyz[2], 9)]
        def tri(im): q = [n('ShaderNodeTexImage', _set=dict(image=im, interpolation='Cubic', extension='REPEAT'), Vector=v) for v in where]; return mixc(n, wy, mixc(n, wx, q[0], q[1]), q[2])
        c = tri(img(f"{here}/{TJ['tile']}/color.png", 'sRGB')); hgt = math_(n, 'SUBTRACT', math_(n, 'MULTIPLY', n('ShaderNodeSeparateColor', Color=tri(img(f"{here}/{TJ['tile']}/fine.png", 'Non-Color'))), .28 * TJ['size'] / 2), .18 * TJ['size'] / 2); dt = n('ShaderNodeRGBToBW', Color=tiled(n, 2.2, .3)); dd = n('ShaderNodeRGBToBW', Color=tiled(n, .8, .3)); nv = None
        if kind == 'light': im = img(f'{here}/{O.wall}/normal.exr', 'Non-Color'); gn = n('ShaderNodeNewGeometry', _out=1); nm = n('ShaderNodeNormalMap', _set=dict(space='OBJECT'), Color=n('ShaderNodeTexImage', _set=dict(image=im, extension='EXTEND'), Vector=where[0])); nv = n('ShaderNodeMix', _out=1, _set=dict(data_type='VECTOR'), _0=ramp(n, ab[2], .35, .7), _4=gn, _5=nm); nv = vec_out(n, 'NORMALIZE', 0, _0=nv)
        nv = n('ShaderNodeBump', Strength=1.0, Distance=O.bump, Height=hgt, **({'Normal': nv} if nv else {})); nv = n('ShaderNodeBump', Strength=.75, Distance=.10, Height=dt, Normal=nv); nv = n('ShaderNodeBump', Strength=.45, Distance=.035, Height=dd, Normal=nv)
        cav = ramp(n, hgt, -.085, -.01); col = tone(n, c); dv = math_(n, 'ADD', math_(n, 'MULTIPLY', dt, 2.3), .42); col = mixc(n, .8, col, n('ShaderNodeCombineColor', Red=dv, Green=dv, Blue=dv), 'MULTIPLY'); col = mixc(n, 1.0, col, n('ShaderNodeCombineColor', Red=cav, Green=cav, Blue=cav), 'MULTIPLY') if False else mixc(n, cav, mixc(n, 1.0, col, (.45, .45, .47, 1), 'MULTIPLY'), col)
    else:
        col = tone(n, tl, 1.15); gn = n('ShaderNodeNewGeometry', _out=1); nv = n('ShaderNodeBump', Strength=.8, Distance=.16, Height=lum, Normal=gn)
    col = mixc(n, .35, col, mixc(n, 1.0, col, n('ShaderNodeCombineColor', Red=ramp(n, big, .25, .7), Green=ramp(n, big, .25, .7), Blue=ramp(n, big, .22, .68)), 'MULTIPLY')); finish(n, moss(n, col, nv), nv); return m
def ground_mat():
    m = bpy.data.materials.new('ground'); n = N(m); p = n('ShaderNodeNewGeometry'); d = img(f'{A}/aerial_grass_rock/textures/aerial_grass_rock_diff_4k.jpg', 'sRGB'); T = []
    for size, rot in ((15.0, .3), (37.0, 1.9)): v = n('ShaderNodeMapping', Vector=p, Scale=(1 / size,) * 3, Rotation=(0, 0, rot)); T.append(n('ShaderNodeTexImage', _set=dict(image=d), Vector=v))
    k = n('ShaderNodeTexNoise', Vector=p, Scale=.11, Detail=5.0); k2 = n('ShaderNodeTexNoise', Vector=p, Scale=.5, Detail=6.0); c = mixc(n, ramp(n, k, .4, .6), *T); c = mixc(n, ramp(n, k2, .42, .66), c, mixc(n, 1.0, c, (.86, .92, .55, 1), 'MULTIPLY')); c = n('ShaderNodeHueSaturation', Saturation=.70, Value=.92, Fac=1.0, Color=c)
    finish(n, c, n('ShaderNodeBump', Strength=.6, Distance=.10, Height=n('ShaderNodeRGBToBW', Color=c)), .95); return m

# ---- walls
GR = np.load(f'{here}/{O.wall}/ground.npz'); hh, ww = 780, 2340; W = {}
def coarse_grid(k): s = (2 * np.arange(0, ww, k) + .5) / 120 * base.S - base.WW / 2; u = (2 * np.arange(0, hh, k) + .5) / 120 * base.S; return np.meshgrid(s, u)
SS, UU = coarse_grid(3); P0 = base.point(SS, UU); Nn = base.frame(SS, UU)[2]
SM = {}; rockm = None
TJ = json.load(open(f'{here}/{O.wall}/tile.json')); TW, TH = 20.8 * TJ['size'], 10.4 * TJ['size']
for md in O.modes:
    if md == 'plain': continue
    file = md
    Z = np.load(f'{here}/{O.wall}/{file}.npz'); Pw, Qw = Z['P'], Z['Q']; SM[md] = (Pw, Qw); me = bpy.data.meshes.new(md); me.vertices.add(len(Pw)); me.vertices.foreach_set('co', Pw.ravel()); me.loops.add(Qw.size); me.loops.foreach_set('vertex_index', Qw.ravel()); me.polygons.add(len(Qw)); me.polygons.foreach_set('loop_start', np.arange(0, Qw.size, Qw.shape[1], dtype=np.int32)); me.polygons.foreach_set('loop_total', np.full(len(Qw), Qw.shape[1], np.int32)); me.polygons.foreach_set('use_smooth', np.full(len(Qw), True))
    for key, v in (('flat', Z['F']), ('fnormal', Z['N'])): a = me.attributes.new(key, 'FLOAT_VECTOR', 'POINT' if v.ndim == 2 else 'CORNER'); a.data.foreach_set('vector', v.ravel())
    me.update(calc_edges=True); W[md] = bpy.data.objects.new(md, me); sc.collection.objects.link(W[md]); me.normals_split_custom_set(Z['L'].reshape(-1, 3)); rockm = rockm or rock_mat('tile'); me.materials.append(rockm); say(md, (Qw.shape[1] - 2) * len(Qw), 'triangles')
Tp = base.rough(SS, UU) - base.under(SS, UU)
if 'plain' in O.modes: W['plain'] = grid('plain', P0 + Nn * Tp[..., None]); W['plain'].data.materials.append(rock_mat('plain'))
say('walls')
# ---- ground above and below
s = np.linspace(-62, 62, 760); SG, DG = GR['S'].astype(float), GR['D'].astype(float)
import blocks as bk
def at(A_, S_, U_, k_):                                  # value of a wall map at metres along and up
    y = np.clip((U_ / base.S * 120 - .5) / 2 / k_, 0, A_.shape[0] - 1.001); x = np.clip(((S_ + base.WW / 2) / base.S * 120 - .5) / 2 / k_, 0, A_.shape[1] - 1.001); i, j = y.astype(int), x.astype(int); f, g = y - i, x - j
    return (A_[i, j] * (1 - f) + A_[i + 1, j] * f) * (1 - g) + (A_[i, j + 1] * (1 - f) + A_[i + 1, j + 1] * f) * g
def above():
    P = GR['P'].astype(float).copy(); x, y = P[..., 0], P[..., 1]; r = np.maximum(DG, 0); edge = np.maximum(1.0 + .75 * n2(x, y, 2.6, 61) + .35 * n2(x, y, .9, 62), .75); P[..., 2] += base.smooth((DG - 1) / 7) * (.55 * n2(x, y, 11, 2) + .3 * n2(x, y, 4.5, 3)) + .03 * r + .09 * n2(x, y, 1.7, 1) + .06 * n2(x, y, .6, 5) + .10 + .50 * base.smooth((DG - 1.2) / 3) - .7 * base.smooth((edge - DG) / .8); return P
d = np.concatenate([np.linspace(-3.5, 10, 130), np.linspace(10.3, 70, 160)]); SG2, DG2 = np.meshgrid(s, d); P = base.point(SG2, np.full_like(SG2, base.UB)); nrm = base.frame(SG2, np.full_like(SG2, base.UB))[2]; nrm[..., 2] = 0; nrm /= np.linalg.norm(nrm, axis=-1, keepdims=True); P = P + nrm * DG2[..., None]; r = np.maximum(DG2, 0)
P[..., 2] = -.6 + 2.5 * np.exp(-np.maximum(DG2, 0) / 3.6) * (.75 + .5 * n2(P[..., 0], P[..., 1], 6, 7)) + .22 * n2(P[..., 0], P[..., 1], 2.2, 8) + .6 * n2(P[..., 0], P[..., 1], 10, 9) * base.smooth(r / 8) - .03 * r; foot = grid('foot', P); FP = P; gm = ground_mat(); foot.data.materials.append(gm); Own = {m: [W[m]] for m in O.modes}; TP = {}
for m in O.modes: TP[m] = above(); x = grid('top_' + m, TP[m]); x.data.materials.append(gm); Own[m].append(x)
# ---- stones and grass
def load(name, pick=None):
    before = set(bpy.data.objects); bpy.ops.import_scene.gltf(filepath=f'{A}/{name}/{name}.gltf'); new = [x for x in bpy.data.objects if x not in before and x.type == 'MESH' and (pick is None or any(p in x.name for p in pick))]; c = bpy.data.collections.new(name)
    for x in new:
        x.location = (0, 0, 0)
        for k in list(x.users_collection): k.objects.unlink(x)
        c.objects.link(x)
    for x in [x for x in bpy.data.objects if x not in before and x not in new]: bpy.data.objects.remove(x)
    return c, new
def scatter(name, coll, pos, rot, scl):
    me = bpy.data.meshes.new(name); me.vertices.add(len(pos)); me.vertices.foreach_set('co', pos.astype(np.float32).ravel()); a = me.attributes.new('rot', 'FLOAT_VECTOR', 'POINT'); a.data.foreach_set('vector', rot.astype(np.float32).ravel()); a = me.attributes.new('scl', 'FLOAT', 'POINT'); a.data.foreach_set('value', scl.astype(np.float32)); a = me.attributes.new('pick', 'INT', 'POINT'); a.data.foreach_set('value', rng.integers(0, 1000, len(pos)).astype(np.int32)); me.update()
    ob = bpy.data.objects.new(name, me); sc.collection.objects.link(ob); g = bpy.data.node_groups.new(name, 'GeometryNodeTree'); g.interface.new_socket('Geometry', in_out='INPUT', socket_type='NodeSocketGeometry'); g.interface.new_socket('Geometry', in_out='OUTPUT', socket_type='NodeSocketGeometry'); n = g.nodes; l = g.links; i, q, p, c = n.new('NodeGroupInput'), n.new('NodeGroupOutput'), n.new('GeometryNodeInstanceOnPoints'), n.new('GeometryNodeCollectionInfo')
    c.inputs['Collection'].default_value = coll; c.inputs['Separate Children'].default_value = True; c.inputs['Reset Children'].default_value = True; p.inputs['Pick Instance'].default_value = True
    for key, kind, sock in (('rot', 'FLOAT_VECTOR', 'Rotation'), ('scl', 'FLOAT', 'Scale'), ('pick', 'INT', 'Instance Index')): a = n.new('GeometryNodeInputNamedAttribute'); a.data_type = kind; a.inputs['Name'].default_value = key; l.new([x for x in a.outputs if x.enabled and x.name == 'Attribute'][0], p.inputs[sock])
    l.new(i.outputs[0], p.inputs['Points']); l.new(c.outputs[0], p.inputs['Instance']); l.new(p.outputs[0], q.inputs[0]); ob.modifiers.new('gn', 'NODES').node_group = g; return ob
def on(P, i, j):                                     # a point inside a cell of a ground grid
    a, b = rng.random(len(i))[:, None], rng.random(len(i))[:, None]; return (P[i, j] * (1 - a) + P[i + 1, j] * a) * (1 - b) + (P[i, j + 1] * (1 - a) + P[i + 1, j + 1] * a) * b
def pick(P, dens, count):
    e1, e2 = P[1:, :-1] - P[:-1, :-1], P[:-1, 1:] - P[:-1, :-1]; w = np.linalg.norm(np.cross(e1, e2), axis=-1) * dens[:-1, :-1]; w = w.ravel() / w.sum(); k = rng.choice(len(w), count, p=w); return np.unravel_index(k, (P.shape[0] - 1, P.shape[1] - 1))
cs, st = load('namaqualand_boulder_02'); c4, s4 = load('namaqualand_boulder_04'); c5, s5 = load('namaqualand_boulder_05')
for x in s4 + s5: cs.objects.link(x)
for x in st + s4 + s5:                               # the same pale tone as the wall
    big_ = max(x.dimensions); x.data.transform(x.matrix_world.to_3x3().to_4x4() @ __import__('mathutils').Matrix.Scale(1 / big_, 4)); x.matrix_world.identity()
    for m in x.data.materials:
        t = m.node_tree; b = [q for q in t.nodes if q.type == 'BSDF_PRINCIPLED'][0]; i = b.inputs['Base Color']; f = i.links[0].from_socket; h = t.nodes.new('ShaderNodeHueSaturation'); h.inputs['Saturation'].default_value = O.sat; h.inputs['Value'].default_value = O.val * .82; t.links.new(f, h.inputs['Color']); t.links.new(h.outputs[0], i)
vis = (np.abs(FP[..., 0]) < 36) & (DG2 > -.3) & (DG2 < 12); patch = np.clip(1.2 + 1.6 * n2(FP[..., 0], FP[..., 1], 5, 31), .05, 3); i, j = pick(FP, vis * np.exp(-np.maximum(DG2, 0) / 2.0) * patch, 2600); size = np.clip(rng.lognormal(-1.05, .62, len(i)), .12, 2.4); p = on(FP, i, j); p[:, 2] += size * .08; scatter('stones', cs, p, rng.random((len(i), 3)) * 6.28, size)
cg, sg = load('grass_medium_01', ['large', 'mid', 'tall'])
for m in {m.name: m for x in sg for m in x.data.materials}.values():   # late summer grass, a little light shines through
    q = m.node_tree; b = [z for z in q.nodes if z.type == 'BSDF_PRINCIPLED'][0]; i = b.inputs['Base Color']; f = i.links[0].from_socket; h = q.nodes.new('ShaderNodeHueSaturation'); h.inputs['Hue'].default_value = .47; h.inputs['Saturation'].default_value = .85; h.inputs['Value'].default_value = O.gv; q.links.new(f, h.inputs['Color']); q.links.new(h.outputs[0], i); b.inputs['Specular IOR Level'].default_value = .2
for md in O.modes:
    GP = TP[md]; k = (np.abs(GP[..., 0]) < 44) & (DG < 26) & (DG > .5); rs = rng; rng = np.random.default_rng(12); nt = int(70000 * O.grass); i, j = pick(GP, k * np.clip(.7 + .9 * n2(GP[..., 0], GP[..., 1], 3.2, 41), .02, 3) * np.exp(-DG / 14), nt); p = on(GP, i, j)
    Own[md].append(scatter('grass_top_' + md, cg, p - [0, 0, .02], np.stack([rng.normal(0, .12, nt), rng.normal(0, .12, nt), rng.random(nt) * 6.28], -1), np.clip(rng.normal(1.8, .45, nt), .9, 3.0))); rng = rs
k = (np.abs(FP[..., 0]) < 40) & (DG2 < 26) & (DG2 > 1.6); nf = int(38000 * O.grass); i, j = pick(FP, k * np.clip(.5 + 1.0 * n2(FP[..., 0], FP[..., 1], 3.4, 43), .01, 3) * base.smooth((DG2 - 1.5) / 4), nf); p = on(FP, i, j); scatter('grass_foot', cg, p - [0, 0, .02], np.stack([rng.normal(0, .12, nf), rng.normal(0, .12, nf), rng.random(nf) * 6.28], -1), np.clip(rng.normal(1.9, .45, nf), .9, 3.2))
# grass on the ledges of the relief wall
for md, (Pw, Qw) in SM.items():
    e = np.cross(Pw[Qw[:, 2]] - Pw[Qw[:, 0]], Pw[Qw[:, 3]] - Pw[Qw[:, 1]]) if Qw.shape[1] == 4 else np.cross(Pw[Qw[:, 1]] - Pw[Qw[:, 0]], Pw[Qw[:, 2]] - Pw[Qw[:, 0]]); a = np.linalg.norm(e, axis=-1); mid = Pw[Qw].mean(1); w = a * base.smooth((e[:, 2] / np.maximum(a, 1e-9) - .66) / .2) * (mid[:, 2] > 1.2) * (mid[:, 2] < 14.2) * np.clip(.35 + 1.3 * n2(mid[:, 0], mid[:, 2] * 1.7, 2.4, 51), .02, 3); nl = int(9000 * O.grass); p = mid[np.random.default_rng(77).choice(len(w), nl, p=w / w.sum())]; Own[md].append(scatter('grass_ledge_' + md, cg, p - [0, 0, .03], np.stack([rng.normal(0, .2, nl), rng.normal(0, .2, nl), rng.random(nl) * 6.28], -1), np.clip(rng.normal(1.4, .4, nl), .7, 2.4)))
for c in (cs, cg):                                   # only their copies are drawn
    pass
say('dressing')
# ---- light, cameras, drawing
v = Vector(O.sun).normalized(); L = bpy.data.lights.new('sun', 'SUN'); L.energy = O.sunp; L.angle = math.radians(.6); L.color = (1, .955, .89); lo = bpy.data.objects.new('sun', L); lo.rotation_euler = v.to_track_quat('-Z', 'Y').to_euler(); sc.collection.objects.link(lo)
w = bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True; bg = w.node_tree.nodes['Background']; sk = w.node_tree.nodes.new('ShaderNodeTexSky'); sk.sky_type = 'NISHITA'; sk.sun_disc = False; sk.sun_elevation = math.asin(-v.z); sk.sun_rotation = math.atan2(-v.x, -v.y); w.node_tree.links.new(sk.outputs[0], bg.inputs[0]); bg.inputs[1].default_value = O.sky
def camera(name, eye, at, lens): c = bpy.data.cameras.new(name); c.lens = lens; c.clip_end = 400; x = bpy.data.objects.new(name, c); x.location = eye; x.rotation_euler = (Vector(at) - Vector(eye)).to_track_quat('-Z', 'Y').to_euler(); sc.collection.objects.link(x); return x
C = dict(wide=camera('wide', (-17, -42, 27), (-4.4, 2, 8.2), 33), eye=camera('eye', (-9, -17, 1.6), (3.5, 2, 8.0), 24), close=camera('close', (-9.5, -13.5, 8.0), (-3.0, 2, 8.6), 38), near=camera('near', (2.0, -19, 13.5), (9.5, 2, 8.6), 34))
sc.render.engine = 'CYCLES'; pr = bpy.context.preferences.addons['cycles'].preferences; pr.compute_device_type = 'OPTIX'; pr.get_devices()
for x in pr.devices: x.use = x.type == 'OPTIX'
sc.cycles.device = 'GPU'; sc.cycles.samples = O.spp; sc.cycles.use_adaptive_sampling = True; sc.cycles.adaptive_threshold = .03; sc.cycles.use_denoising = True; sc.cycles.denoiser = 'OPENIMAGEDENOISE'; sc.cycles.max_bounces = 5; sc.cycles.transparent_max_bounces = 8; sc.render.use_persistent_data = True
sc.view_settings.view_transform = 'AgX'; sc.view_settings.look = 'AgX - Medium High Contrast'; sc.view_settings.exposure = O.exp; sc.render.resolution_x = O.w; sc.render.resolution_y = O.h; sc.render.image_settings.file_format = 'PNG'
for shot in O.shots:
    for mode in O.modes:
        for k_, xs in Own.items():
            for x in xs: x.hide_render = k_ != mode
        sc.camera = C[shot]; sc.render.filepath = os.path.join(here, O.out, f'{shot}_{mode}{O.tag}.png'); bpy.ops.render.render(write_still=True); say('drawn', shot, mode)
