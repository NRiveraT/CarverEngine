# The same wall with few triangles: simplify the unrolled mesh, and keep the lost detail as a normal picture (as games do).
import bpy, sys, os, time
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); import base
av = sys.argv[sys.argv.index('--') + 1:]; wall, target, half = av[0], int(av[1]), float(av[2]); t0 = time.time()
def say(*a): print('LIGHT', f'{time.time() - t0:5.1f}s', *a, flush=True)
Z = np.load(f'{here}/{wall}/solid.npz'); V, Q = Z['F'], Z['Q']; ok = np.abs(V[:, 0]) < half; Q = Q[ok[Q].all(1)]; use = np.unique(Q); new = np.full(len(V), -1, np.int64); new[use] = np.arange(len(use)); V = V[use]; Q = new[Q].astype(np.int32)
bpy.ops.wm.read_factory_settings(use_empty=True); me = bpy.data.meshes.new('m'); me.vertices.add(len(V)); me.vertices.foreach_set('co', V.ravel()); me.loops.add(Q.size); me.loops.foreach_set('vertex_index', Q.ravel()); me.polygons.add(len(Q)); me.polygons.foreach_set('loop_start', np.arange(0, Q.size, 4, dtype=np.int32)); me.polygons.foreach_set('loop_total', np.full(len(Q), 4, np.int32)); me.update(calc_edges=True)
ob = bpy.data.objects.new('m', me); bpy.context.scene.collection.objects.link(ob); m = ob.modifiers.new('d', 'DECIMATE'); m.ratio = target / (2 * len(Q)); say('from', 2 * len(Q), 'triangles')
e = ob.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh(); e.calc_loop_triangles(); V = np.empty(len(e.vertices) * 3, np.float32); e.vertices.foreach_get('co', V); V = V.reshape(-1, 3).astype(np.float64); T = np.empty(len(e.loop_triangles) * 3, np.int32); e.loop_triangles.foreach_get('vertices', T); T = T.reshape(-1, 3); say('to', len(T), 'triangles')
f = np.cross(V[T[:, 1]] - V[T[:, 0]], V[T[:, 2]] - V[T[:, 0]]); n = np.stack([np.bincount(T.ravel(), f[:, k].repeat(3), len(V)) for k in range(3)], -1); n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-12)
cs, cu = np.linspace(-base.WW / 2, base.WW / 2, 1561), np.linspace(0, base.UT, 521); CS, CU = np.meshgrid(cs, cu); B0, N0 = base.point(CS, CU), base.frame(CS, CU)[2]
def coarse(A):
    x = np.clip((V[:, 0] - cs[0]) / (cs[1] - cs[0]), 0, len(cs) - 1.001); y = np.clip(V[:, 1] / cu[1], 0, len(cu) - 1.001); i, j = y.astype(int), x.astype(int); f, g = (y - i)[:, None], (x - j)[:, None]; return (A[i, j] * (1 - f) + A[i + 1, j] * f) * (1 - g) + (A[i, j + 1] * (1 - f) + A[i + 1, j + 1] * f) * g
q = coarse(N0); q /= np.linalg.norm(q, axis=-1, keepdims=True); np.savez(f'{here}/{wall}/light.npz', P=(coarse(B0) + q * V[:, 2:]).astype(np.float32), F=V.astype(np.float32), N=n.astype(np.float32), Q=T.astype(np.int32)); say('saved')
