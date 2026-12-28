# Drawn straight edges with the standard method: one point per voxel, moved onto the edge. Measures how far the mesh stays from the true edges.
import bpy, sys, os, numpy as np, math
from mathutils import Vector
from mathutils.bvhtree import BVHTree
here = os.path.dirname(os.path.abspath(__file__))
def poly(o, p):                                      # signed distance to a drawn outline, positive inside
    d = np.full(len(p), 1e9); s = np.ones(len(p)); n = len(o); j = n - 1
    for i in range(n):
        e = o[j] - o[i]; w = p - o[i]; b = w - e * np.clip((w @ e) / (e @ e), 0, 1)[:, None]; d = np.minimum(d, (b ** 2).sum(-1)); c = np.stack([p[:, 1] >= o[i][1], p[:, 1] < o[j][1], e[0] * w[:, 1] > e[1] * w[:, 0]]); s = np.where(c.all(0) | (~c).all(0), -s, s); j = i
    return -s * np.sqrt(d)
def turned(o, deg): a = np.radians(deg); return np.array(o, float) @ np.array([[np.cos(a), np.sin(a)], [-np.sin(a), np.cos(a)]])
base_ = turned([(-14, -9), (3, -11), (13, -6), (12, 2), (5, 3), (4, 9), (-6, 10), (-13, 4)], 17); step = turned([(-10, -5), (1, -7), (7, -4), (3, 0), (-1, 6), (-9, 3)], 17); wall = turned([(6.4, -4.6), (11.0, -4.0), (10.9, -3.3), (6.3, -3.9)], 17); cut = turned([(-7, -14), (-3.5, -14), (-3.5, -6.4), (-7, -6.4)], 17)
H0, H1, H2 = 5.37, 5.37 + float(os.environ.get('STEP', '1.13')), 7.6
def f(P):
    q, z = P[:, :2], P[:, 2]; a = np.minimum(np.minimum(H0 - z, poly(base_, q) + .12 * (H0 - z)), z + 3); b = np.minimum(np.minimum(H1 - z, poly(step, q)), z + 3); c = np.minimum(np.minimum(H2 - z, poly(wall, q)), z + 3); r = np.maximum(np.maximum(a, b), c); return np.minimum(r, -np.minimum(np.minimum(poly(cut, q), z - 1.21), 4.02 - z))
def dc(v, k, lo=(-18, -17, -1.03), hi=(18, 17, 9), cutw=.06):
    lo = np.array(lo); X = [np.arange(lo[i], hi[i], v) for i in range(3)]; shp = tuple(map(len, X)); G = np.stack(np.meshgrid(*X, indexing='ij'), -1).reshape(-1, 3); F = np.concatenate([f(G[i:i + 400000]) for i in range(0, len(G), 400000)]).reshape(shp); ins = F > 0; I, J, ax_ = [], [], []
    for ax in range(3): a = [slice(None)] * 3; b = [slice(None)] * 3; a[ax] = slice(0, -1); b[ax] = slice(1, None); i = np.stack(np.nonzero(ins[tuple(a)] != ins[tuple(b)]), -1); j = i.copy(); j[:, ax] += 1; I.append(i); J.append(j); ax_ += [ax] * len(i)
    I, J, ax_ = np.concatenate(I), np.concatenate(J), np.array(ax_); fa = ins[tuple(I.T)]; A, B = lo + v * I, lo + v * J; va, vb = F[tuple(I.T)], F[tuple(J.T)]; l, h = np.zeros(len(I)), np.ones(len(I))
    if k:
        for _ in range(12): m = (l + h) / 2; g = f(A + (B - A) * m[:, None]) > 0; l = np.where(g == fa, m, l); h = np.where(g == fa, h, m)
        t = (l + h) / 2
    else: t = va / (va - vb)
    P = A + (B - A) * t[:, None]; e = .01; n = -np.stack([f(P + d * e) - f(P - d * e) for d in np.eye(3)], -1); n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9); D = np.array(shp) - 1; ring = {0: [(0, 0, 0), (0, -1, 0), (0, -1, -1), (0, 0, -1)], 1: [(0, 0, 0), (0, 0, -1), (-1, 0, -1), (-1, 0, 0)], 2: [(0, 0, 0), (-1, 0, 0), (-1, -1, 0), (0, -1, 0)]}; C = np.empty((len(I), 4), np.int64)
    for ax in range(3):
        w = ax_ == ax
        for i, d in enumerate(ring[ax]): c = I[w] + np.array(d); C[w, i] = np.where(((c >= 0) & (c < D)).all(1), c[:, 0] * D[1] * D[2] + c[:, 1] * D[2] + c[:, 2], -1)
    ok = (C >= 0).all(1); C, P, n, fa = C[ok], P[ok], n[ok], fa[ok]; cell, inv = np.unique(C, return_inverse=True); inv = inv.reshape(-1, 4); nc = len(cell); cnt = np.bincount(inv.ravel(), minlength=nc); add = lambda q: np.stack([np.bincount(inv.ravel(), np.repeat(q[:, i], 4), nc) for i in range(q.shape[1])], -1); M = add(P) / cnt[:, None]; Q = add((n[:, :, None] * n[:, None, :]).reshape(-1, 9)).reshape(-1, 3, 3); b = add(n * (n * P).sum(-1, keepdims=True)) - np.einsum('nij,nj->ni', Q, M); lam, vec = np.linalg.eigh(Q); keep = lam > cutw * lam[:, -1:]; y = np.where(keep, np.einsum('nji,nj->ni', vec, b) / np.maximum(lam, 1e-9), 0); c0 = np.stack([cell // (D[1] * D[2]), cell // D[2] % D[1], cell % D[2]], -1) * v + lo; fit = np.clip(M + np.einsum('nij,nj->ni', vec, y), c0, c0 + v); V = fit if k else M; rank = keep.sum(1)
    F_ = np.where(fa[:, None], inv, inv[:, ::-1]); a = np.minimum(rank[F_[:, 0]], rank[F_[:, 2]]); b = np.minimum(rank[F_[:, 1]], rank[F_[:, 3]]); d0 = np.linalg.norm(V[F_[:, 0]] - V[F_[:, 2]], axis=-1); d1 = np.linalg.norm(V[F_[:, 1]] - V[F_[:, 3]], axis=-1); first = np.where(a != b, a > b, d0 <= d1) if k else d0 <= d1
    T = np.where(first[:, None], np.stack([F_[:, 0], F_[:, 1], F_[:, 2], F_[:, 0], F_[:, 2], F_[:, 3]], -1), np.stack([F_[:, 1], F_[:, 2], F_[:, 3], F_[:, 1], F_[:, 3], F_[:, 0]], -1)).reshape(-1, 3); face = np.repeat(np.arange(len(F_)), 2); fn = n[face]; order = np.argsort(inv.ravel(), kind='stable'); own = np.repeat(np.arange(len(F_)), 4)[order]; st = np.r_[0, np.cumsum(cnt)]; pad = np.full((nc, cnt.max()), -1); pad[np.repeat(np.arange(nc), cnt), np.arange(len(own)) - np.repeat(st[:-1], cnt)] = own; L = np.empty((len(T), 3, 3))
    for c in range(3): p = pad[T[:, c]]; nn = n[p] * (p >= 0)[..., None]; w = (nn * fn[:, None]).sum(-1) > (math.cos(math.radians(30)) if k else -2); L[:, c] = (nn * w[..., None]).sum(1)
    return V, T, L / np.maximum(np.linalg.norm(L, axis=-1, keepdims=True), 1e-9)
def rim(o, z, out=0.0):                              # points every 5 cm on a drawn upper edge
    r = []
    for i in range(len(o)): a, b = o[i], o[(i + 1) % len(o)]; n = int(np.linalg.norm(b - a) / .05); r.append(np.c_[a + (b - a) * (np.arange(n) / n)[:, None], np.full(n, z)])
    return np.concatenate(r)
edges = {'big land': rim(base_, H0), 'step on it': rim(step, H1), 'thin wall 0.7 m': rim(wall, H2)}
def free(P): return np.abs(f(P)) < .012               # only where the edge really lies in the open
bpy.ops.wm.read_factory_settings(use_empty=True); sc = bpy.context.scene; res = []
for i, (v, k) in enumerate(((.5, 0), (.5, 1)) if 'pair' in sys.argv else ((.5, 0), (.5, 1), (.25, 0), (.25, 1))):
    V, T, L = dc(v, k); tree = BVHTree.FromPolygons(V.tolist(), T.tolist()); s = []
    for nm, E in edges.items(): E = E[free(E)]; d = np.array([tree.find_nearest(Vector(p))[3] for p in E]) * 100; s.append(f'{nm}: {np.median(d):.1f} / {np.quantile(d, .95):.1f} / {d.max():.1f}')
    print('EDGE', f'{v} m', 'onto the edge' if k else 'averaged     ', len(T), 'triangles | cm off (middle / 95 % / worst)', ' | '.join(s), flush=True)
    me = bpy.data.meshes.new('m'); me.vertices.add(len(V)); me.vertices.foreach_set('co', V.astype(np.float32).ravel()); me.loops.add(T.size); me.loops.foreach_set('vertex_index', T.astype(np.int32).ravel()); me.polygons.add(len(T)); me.polygons.foreach_set('loop_start', np.arange(0, T.size, 3, dtype=np.int32)); me.polygons.foreach_set('loop_total', np.full(len(T), 3, np.int32)); me.polygons.foreach_set('use_smooth', np.full(len(T), True)); me.update(calc_edges=True); me.normals_split_custom_set(L.reshape(-1, 3)); ob = bpy.data.objects.new('m', me); ob.location = ((i % 2) * 34, -(i // 2) * 31, 0); sc.collection.objects.link(ob); m = bpy.data.materials.new('g'); m.use_nodes = True; m.node_tree.nodes['Principled BSDF'].inputs['Base Color'].default_value = (.42, .41, .40, 1); me.materials.append(m)
L = bpy.data.lights.new('s', 'SUN'); L.energy = 4; L.angle = .02; lo = bpy.data.objects.new('s', L); lo.rotation_euler = Vector((.75, .35, -.7)).to_track_quat('-Z', 'Y').to_euler(); sc.collection.objects.link(lo); w = bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True; w.node_tree.nodes['Background'].inputs[0].default_value = (.5, .6, .75, 1); w.node_tree.nodes['Background'].inputs[1].default_value = .45
c = bpy.data.cameras.new('c'); c.type = 'ORTHO'; c.ortho_scale = 65 if 'pair' in sys.argv else 68; x = bpy.data.objects.new('c', c); at = Vector((17.6, 0, 1.0)) if 'pair' in sys.argv else Vector((17, -15.5, 2)); x.location = at + (Vector((0, -40, 34)) if 'pair' in sys.argv else Vector((-14, -40, 46))); x.rotation_euler = (at - x.location).to_track_quat('-Z', 'Y').to_euler(); sc.collection.objects.link(x); sc.camera = x; sc.render.engine = 'CYCLES'; p = bpy.context.preferences.addons['cycles'].preferences; p.compute_device_type = 'OPTIX'; p.get_devices()
for d in p.devices: d.use = d.type == 'OPTIX'
sc.cycles.device = 'GPU'; sc.cycles.samples = 32; sc.cycles.use_denoising = False; sc.render.resolution_x, sc.render.resolution_y = (1920, 760) if 'pair' in sys.argv else (1900, 1300); sc.render.filepath = f'{here}/{sys.argv[-1]}'; bpy.ops.render.render(write_still=True)
