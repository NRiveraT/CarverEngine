# Even mesh for the finished wall. The wall is unrolled flat (along, up, out), meshed with voxels, its steep sides are
# cleaned and get the relief of the same rock, then everything is bent back onto the wall.
import bpy, sys, os, time
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); import base
av = sys.argv[sys.argv.index('--') + 1:]; wall, vox, amp, half = av[0], float(av[1]), float(av[2]), float(av[3]); name = av[4] if len(av) > 4 else 'solid'; raw = name == 'voxel'; t0 = time.time()
def say(*a): print('SOLID', f'{time.time() - t0:5.1f}s', *a, flush=True)
D = np.load(f'{here}/{wall}/wall.npz'); Hm, Sd = D['H'] * base.S, D['side'] * base.S; hh, ww = Hm.shape; s = (2 * np.arange(ww) + .5) / 120 * base.S - base.WW / 2; u = (2 * np.arange(hh) + .5) / 120 * base.S
c = np.abs(s) < half; X, Y = np.meshgrid(s[c], u); Z = Hm[:, c]; H, W = Z.shape; bot = -9.0
V = np.concatenate([np.stack([X, Y, Z], -1).reshape(-1, 3), np.stack([X, Y, np.full_like(Z, bot)], -1).reshape(-1, 3)]).astype(np.float32); i = np.arange(H * W).reshape(H, W); q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4); n = H * W
def skirt(e): return np.stack([e[1:], e[:-1], e[:-1] + n, e[1:] + n], -1)
Q = np.concatenate([q, q[:, ::-1] + n, skirt(i[0]), skirt(i[-1][::-1]), skirt(i[:, 0][::-1]), skirt(i[:, -1])]).astype(np.int32)
def mesh(V, Q):
    me = bpy.data.meshes.new('m'); me.vertices.add(len(V)); me.vertices.foreach_set('co', V.ravel()); me.loops.add(Q.size); me.loops.foreach_set('vertex_index', Q.ravel()); me.polygons.add(len(Q)); me.polygons.foreach_set('loop_start', np.arange(0, Q.size, 4, dtype=np.int32)); me.polygons.foreach_set('loop_total', np.full(len(Q), 4, np.int32)); me.update(calc_edges=True); return me
bpy.ops.wm.read_factory_settings(use_empty=True); ob = bpy.data.objects.new('m', mesh(V, Q)); bpy.context.scene.collection.objects.link(ob); m = ob.modifiers.new('r', 'REMESH'); m.mode = 'VOXEL'; m.voxel_size = vox; m.adaptivity = 0; say('closed', len(V))
e = ob.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh(); V = np.empty(len(e.vertices) * 3, np.float32); e.vertices.foreach_get('co', V); V = V.reshape(-1, 3); Q = np.empty(len(e.loops), np.int32); e.loops.foreach_get('vertex_index', Q); assert len(Q) == 4 * len(e.polygons); Q = Q.reshape(-1, 4); say('even mesh', len(V), 'points')
ok = (V[:, 2] > bot + 1) & (np.abs(V[:, 0]) < s[c].max() - .2) & (V[:, 1] > u[0] + .2) & (V[:, 1] < u[-1] - .2); Q = Q[ok[Q].all(1)]; use = np.unique(Q); new = np.full(len(V), -1, np.int64); new[use] = np.arange(len(use)); V = V[use].astype(np.float64); Q = new[Q]
def normals(V):
    f = np.cross(V[Q[:, 2]] - V[Q[:, 0]], V[Q[:, 3]] - V[Q[:, 1]]); o = np.stack([np.bincount(Q.ravel(), f[:, k].repeat(4), len(V)) for k in range(3)], -1); return o / np.maximum(np.linalg.norm(o, axis=-1, keepdims=True), 1e-12)
E = np.concatenate([Q[:, [0, 1]], Q[:, [1, 2]], Q[:, [2, 3]], Q[:, [3, 0]]]); deg = np.bincount(E.ravel(), minlength=len(V)).astype(float)
def around(A): return np.stack([(np.bincount(E[:, 0], A[E[:, 1], k], len(V)) + np.bincount(E[:, 1], A[E[:, 0], k], len(V))) / deg for k in range(A.shape[1])], -1)
nf = normals(V); ns = nf
for _ in range(6): ns = around(ns)
ns /= np.linalg.norm(ns, axis=-1, keepdims=True); w = base.smooth((.80 - np.abs(ns[:, 2])) / .30)
for _ in range(3): w = np.maximum(w, .5 * w + .5 * around(w[:, None])[:, 0])
K, sig, front, lap = (int(av[5]), float(av[6]), float(av[7]), int(av[8])) if len(av) > 8 else (30, .45, .35, 3)
if not raw:                                          # flat faces, sharp edges: smooth the face directions but not across edges, then move the points to fit
    for _ in range(lap): V += (.5 * w)[:, None] * (around(V) - V)
    def face(V): f = np.cross(V[Q[:, 2]] - V[Q[:, 0]], V[Q[:, 3]] - V[Q[:, 1]]); l = np.maximum(np.linalg.norm(f, axis=-1), 1e-12); return f / l[:, None], l / 2
    key = np.sort(np.concatenate([Q[:, [0, 1]], Q[:, [1, 2]], Q[:, [2, 3]], Q[:, [3, 0]]]), 1); key = key[:, 0].astype(np.int64) * len(V) + key[:, 1]; own = np.tile(np.arange(len(Q)), 4); r = np.argsort(key, kind='stable'); same = key[r][1:] == key[r][:-1]; fa, fb = own[r][1:][same], own[r][:-1][same]
    n0, ar = face(V); g = n0.copy(); ar /= ar.mean(); wf = w[Q].mean(1)
    for _ in range(K):
        e = np.exp(-((g[fa] - g[fb]) ** 2).sum(1) / (2 * sig * sig)); acc = [ar * g[:, k] + np.bincount(fa, e * ar[fb] * g[fb, k], len(Q)) + np.bincount(fb, e * ar[fa] * g[fa, k], len(Q)) for k in range(3)]; g = np.stack(acc, -1); g /= np.maximum(np.linalg.norm(g, axis=-1, keepdims=True), 1e-12)
    m = np.maximum(wf, front)[:, None]; g = n0 * (1 - m) + g * m; g /= np.linalg.norm(g, axis=-1, keepdims=True); cnt = np.bincount(Q.ravel(), minlength=len(V)); say('face directions')
    for _ in range(14):
        c = V[Q].mean(1); t_ = [((c - V[Q[:, k]]) * g).sum(1) for k in range(4)]; V += np.stack([sum(np.bincount(Q[:, k], t_[k] * g[:, j], len(V)) for k in range(4)) for j in range(3)], -1) / cnt[:, None]
nf = normals(V)
def at(A, S_, U_):
    y = (U_ / base.S * 120 - .5) / 2 % (hh - 1.001); x = ((S_ + base.WW / 2) / base.S * 120 - .5) / 2 % (ww - 1.001); i, j = y.astype(int), x.astype(int); f, g = y - i, x - j; return (A[i, j] * (1 - f) + A[i + 1, j] * f) * (1 - g) + (A[i, j + 1] * (1 - f) + A[i + 1, j + 1] * f) * g
k = np.abs(nf) ** 4; k /= k.sum(1, keepdims=True); d = k[:, 0] * at(Sd, V[:, 2] + 17, V[:, 1]) + k[:, 1] * at(Sd, V[:, 0], V[:, 2] + 9); V += nf * (np.clip(d, -.5, .35) * (0 if raw else amp) * w)[:, None]; nf = normals(V); say('sides', (w > .5).mean().round(3))
cs, cu = np.linspace(-base.WW / 2, base.WW / 2, 1561), np.linspace(0, base.UT, 521); CS, CU = np.meshgrid(cs, cu); B0, N0 = base.point(CS, CU), base.frame(CS, CU)[2]
def coarse(A):
    x = np.clip((V[:, 0] - cs[0]) / (cs[1] - cs[0]), 0, len(cs) - 1.001); y = np.clip(V[:, 1] / cu[1], 0, len(cu) - 1.001); i, j = y.astype(int), x.astype(int); f, g = (y - i)[:, None], (x - j)[:, None]; return (A[i, j] * (1 - f) + A[i + 1, j] * f) * (1 - g) + (A[i, j + 1] * (1 - f) + A[i + 1, j + 1] * f) * g
n = coarse(N0); n /= np.linalg.norm(n, axis=-1, keepdims=True); P = coarse(B0) + n * V[:, 2:]
np.savez(f'{here}/{wall}/{name}.npz', P=P.astype(np.float32), F=V.astype(np.float32), N=nf.astype(np.float32), Q=Q.astype(np.int32)); say('saved', len(P), 'points', 2 * len(Q), 'triangles')
