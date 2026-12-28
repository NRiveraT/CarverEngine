# The wall as Carver's voxels would see it: a pure function of the position, meshed on a grid that lies along the world axes.
# rock = the largest of (own block, neighbour block); a block = the smallest of (its front, the way to its crack, its top). No jumps anywhere.
import numpy as np, sys, os, time, json
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); import base
o = dict(tile='u1', out='v1', sizes=[.25], sharp=[0, 1], shift=[7.0, 3.0], size=2.0, off=.26, tilt=.07, keep=.35, relief=1.0, crease=35.0, cut=.06, half=37.0, seed=3, nstep=.04, gap=0.0, gapd=.35, step=.3, jumpcheck=0, ground=1, round=0.0, bias=0.0, tag='')
o.update(json.loads(sys.argv[1]) if len(sys.argv) > 1 else {}); O = type('O', (), o); t0 = time.time(); S = O.size; os.makedirs(f'{here}/{O.out}', exist_ok=True); cl, sl = np.cos(base.LEAN), np.sin(base.LEAN); UB = base.UB
def say(*a): print('WALL', f'{time.time() - t0:5.1f}s', *a, flush=True)

# ---- the rock set laid over the wall: for every texel the height of the own block, of its neighbour, and the way to the crack between them
Z = np.load(f'{here}/{O.tile}/relief.npz'); th, tid, tdx, tdy, trim, tny, tnx = (Z[k] for k in ('h', 'id', 'dx', 'dy', 'rim', 'ny', 'nx')); RB = int(Z['res']); hh, ww = th.shape; pit = S / RB
ns, nu = int(base.WW / pit), int(base.UT / pit); s = (np.arange(ns) + .5) * pit - base.WW / 2; u = (np.arange(nu) + .5) * pit; SS, UU = np.meshgrid(s, u); ti = (np.arange(nu) + int(round(O.shift[1] / pit))) % hh; tj = (np.arange(ns) + int(round(O.shift[0] / pit))) % ww; T = lambda A: A[np.ix_(ti, tj)]
led = sum(-e[1] * base.smooth((UU - base.ledge(SS, e)) / .3 + .5) for e in base.LEDGES); trend = sum(e[1] for e in base.LEDGES) / base.UT
def soft(s, u): return base.big(s, np.minimum(u, 21)) + trend * u
own = soft(SS, UU)
def rnd(i, m, n, k):                                 # the same number every time for the same block
    x = (i.astype(np.int64) * 73856093) ^ ((m.astype(np.int64) + 50) * 19349663) ^ ((n.astype(np.int64) + 50) * 83492791) ^ (k * 2654435761 + O.seed * 97); x = (x ^ (x >> 13)) * 1274126177 & 0x7fffffff; x = (x ^ (x >> 16)) * 1103515245 & 0x7fffffff; return (x ^ (x >> 11)) % 100003 / 50001.5 - 1
def block(h, i, dx, dy):                             # front and top of one block, in metres
    sm, um = SS + S * dx, UU + S * dy; m, n = np.floor((sm + base.WW / 2 + O.shift[0]) / (ww * pit)), np.floor((um + O.shift[1]) / (hh * pit)); d = 1.45 * O.off * rnd(i, m, n, 1) + 1.45 * O.tilt * (rnd(i, m, n, 2) * (SS - sm) + .6 * rnd(i, m, n, 3) * (UU - um))
    return O.relief * S * h + soft(sm, um) + led + O.keep * (own - soft(sm, um)) + d - und, base.height(sm) + O.step * rnd(i, m, n, 4) + .06 * rnd(i, m, n, 5) * (SS - sm)
und = sum(e[2] * base.smooth((q + 1.0) / .5) * base.smooth((.02 - q) / .12) * np.clip(.65 + .6 * base.noise1(SS, 3.5, 70 + e[3]), .1, 1.4) for e in base.LEDGES for q in (UU - base.ledge(SS, e),))
A0, C0 = block(T(th), T(tid), T(tdx), T(tdy)); ny, nx = T(tny), T(tnx); g = lambda A: A[ny, nx]; wy = (ny - ti[:, None] + hh // 2) % hh - hh // 2; wx = (nx - tj[None] + ww // 2) % ww - ww // 2; A1, C1 = block(g(th), g(tid), g(tdx) + wx / RB, g(tdy) + wy / RB); rim = T(trim) * S; at_crack = np.abs(A0 - A1)[(rim < .06) & (UU > UB) & (UU < 19)]
say('fronts from', A0.min().round(2), 'to', A0.max().round(2), 'm; step at a crack: half of them over', np.median(at_crack).round(2), 'm, one in ten over', np.quantile(at_crack, .9).round(2), 'm')
F0, F1, R0, K0, K1 = (A.ravel().astype(np.float64) for A in (A0, A1, rim, C0, C1))
def rmin(a, b):                                      # Carver's own rounding (Terrain.cpp, Form::Rock): the smaller one, rounded with a radius
    m = np.minimum(a, b); return m if O.round <= 0 else m - np.maximum(O.round - np.abs(a - b), 0) ** 2 / (4 * O.round)
def field(s, u, q, jump=False):                      # positive in the rock; the four nearest texels, blended
    y = np.clip(u / pit - .5, 0, nu - 1.001); x = np.clip((s + base.WW / 2) / pit - .5, 0, ns - 1.001); i, j = y.astype(np.int32), x.astype(np.int32); f, g = y - i, x - j; z = (u - UB) * cl + q * sl; r = 0
    for a, b, w in ((0, 0, (1 - f) * (1 - g)), (1, 0, f * (1 - g)), (0, 1, (1 - f) * g), (1, 1, f * g)):
        k = (i + a) * ns + j + b; h0, h1, d = F0[k], F1[k], R0[k] - O.gap / 2; v = np.maximum(rmin(rmin(h0 - q, d), K0[k] - z), rmin(rmin(h1 - q, -R0[k] - O.gap / 2), K1[k] - z))
        if O.gap: v = np.maximum(v, np.minimum(np.minimum(h0, h1) - O.gapd - q, np.minimum(K0[k], K1[k]) - O.gapd - z))
        r = r + w * v
    return r

# ---- from the world to the wall: position along the outline, way behind it, and the leaning face
dn = np.linspace(-45, 45, 3601); px, py = base.plan(dn)
def along(x, y):                                     # nearest point of the outline
    k = np.empty(len(x), np.int64)
    for a in range(0, len(x), 4000): k[a:a + 4000] = ((x[a:a + 4000, None] - px[None, ::12]) ** 2 + (y[a:a + 4000, None] - py[None, ::12]) ** 2).argmin(1) * 12
    s = dn[k]
    for _ in range(4): e = .05; cx, cy = base.plan(s); ax, ay = base.plan(s + e); bx, by = base.plan(s - e); tx, ty = (ax - bx) / (2 * e), (ay - by) / (2 * e); s = s + (x - cx) * tx + (y - cy) * ty
    cx, cy = base.plan(s); ax, ay = base.plan(s + .05); bx, by = base.plan(s - .05); tx, ty = ax - bx, ay - by; l = np.hypot(tx, ty); return s, ((y - cy) * tx - (x - cx) * ty) / l
def wallco(s, r, z): z = z + UB * cl; return np.stack(np.broadcast_arrays(s, r * sl + z * cl, -r * cl + z * sl), -1)
def frame(s): ax, ay = base.plan(s + .05); bx, by = base.plan(s - .05); t = np.stack([ax - bx, ay - by, 0 * s], -1); t /= np.linalg.norm(t, axis=-1, keepdims=True); m = np.stack([-t[:, 1], t[:, 0], 0 * s], -1); z = np.array([0, 0, 1.0]); return t, sl * m + cl * z, -cl * m + sl * z   # along, up the face, out of the rock
lo, hi = np.array([-38.0, -10.0, -3.0]), np.array([38.0, 13.0, 21.0])
def mesh(v, tag):
    X = [np.arange(lo[k], hi[k] + 1e-6, v) for k in range(3)]; shp = tuple(len(a) for a in X); gx, gy = np.meshgrid(X[0], X[1], indexing='ij'); s, r = along(gx.ravel(), gy.ravel()); s, r = s.reshape(gx.shape), r.reshape(gx.shape)
    f = np.empty(shp, np.float32); slab = max(1, int(3e6 // (shp[1] * shp[2])))
    for i in range(0, shp[0], slab): q = wallco(s[i:i + slab, :, None], r[i:i + slab, :, None], X[2][None, None]); f[i:i + slab] = field(*q.reshape(-1, 3).T).reshape(q.shape[:3])
    inside = f > 0; say(f'{v} m: grid', shp)
    E = []
    for ax in range(3):
        a = [slice(None)] * 3; b = [slice(None)] * 3; a[ax] = slice(0, -1); b[ax] = slice(1, None); I = np.stack(np.nonzero(inside[tuple(a)] != inside[tuple(b)]), -1); J = I.copy(); J[:, ax] += 1; E.append((ax, I, J))
    I = np.concatenate([e[1] for e in E]); J = np.concatenate([e[2] for e in E]); axis = np.concatenate([np.full(len(e[1]), e[0]) for e in E]); q_ = lambda I: wallco(s[I[:, 0], I[:, 1]], r[I[:, 0], I[:, 1]], X[2][I[:, 2]]); qa, qb = q_(I), q_(J); fa = inside[tuple(I.T)]; l, h = np.zeros(len(I)), np.ones(len(I))
    for _ in range(10): m = (l + h) / 2; g = field(*(qa + (qb - qa) * m[:, None]).T) > 0; l = np.where(g == fa, m, l); h = np.where(g == fa, h, m)
    va, vb = f[tuple(I.T)], f[tuple(J.T)]; line = va / (va - vb); m = (l + h) / 2; say('crossings', len(I), 'today\'s straight-line guess is off by: middle', (100 * v * np.median(np.abs(line - m))).round(1), 'cm, one in twenty over', (100 * v * np.quantile(np.abs(line - m), .95)).round(1), 'cm')
    qc = qa + (qb - qa) * m[:, None]; Pc = lo + v * (I + (J - I) * m[:, None]); e = O.nstep; gr = [(field(*(qc + e * d).T) - field(*(qc - e * d).T)) / (2 * e) for d in np.eye(3)]; t, b, c = frame(qc[:, 0]); n = -(t * gr[0][:, None] + b * gr[1][:, None] + c * gr[2][:, None]); n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
    # one point per cell: the middle of the crossings, and the point that fits all their planes (dual contouring, Ju and others 2002)
    dims = np.array(shp) - 1; rings = {0: [(0, 0, 0), (0, -1, 0), (0, -1, -1), (0, 0, -1)], 1: [(0, 0, 0), (0, 0, -1), (-1, 0, -1), (-1, 0, 0)], 2: [(0, 0, 0), (-1, 0, 0), (-1, -1, 0), (0, -1, 0)]}; C = np.empty((len(I), 4), np.int64)
    for ax in range(3):
        w = axis == ax
        for k, d in enumerate(rings[ax]): c = I[w] + np.array(d); C[w, k] = np.where(((c >= 0) & (c < dims)).all(1), c[:, 0] * dims[1] * dims[2] + c[:, 1] * dims[2] + c[:, 2], -1)
    good = (C >= 0).all(1) & (np.abs(Pc[:, 0]) < O.half); C, Pc, n, fa = C[good], Pc[good], n[good], fa[good]; cell, inv = np.unique(C, return_inverse=True); inv = inv.reshape(-1, 4); nc = len(cell); cnt = np.bincount(inv.ravel(), minlength=nc)
    add = lambda val: np.stack([np.bincount(inv.ravel(), np.repeat(val[:, k], 4), nc) for k in range(val.shape[1])], -1); mass = add(Pc) / cnt[:, None]; ap = add(np.stack([n[:, i] * n[:, j] for i, j in ((0, 0), (0, 1), (0, 2), (1, 1), (1, 2), (2, 2))], -1)); A = np.empty((nc, 3, 3)); A[:, 0, 0], A[:, 0, 1], A[:, 0, 2], A[:, 1, 1], A[:, 1, 2], A[:, 2, 2] = ap.T; A[:, 1, 0], A[:, 2, 0], A[:, 2, 1] = A[:, 0, 1], A[:, 0, 2], A[:, 1, 2]
    b = add(n * (n * Pc).sum(-1, keepdims=True)) - np.einsum('nij,nj->ni', A, mass); lam, vec = np.linalg.eigh(A); lam = np.maximum(lam, 0); keep = lam > O.cut * lam[:, -1:]; y = np.einsum('nji,nj->ni', vec, b); y = np.where(keep, y / np.maximum(lam + O.bias, 1e-9), 0); corner = np.stack([cell // (dims[1] * dims[2]), cell // dims[2] % dims[1], cell % dims[2]], -1) * v + lo; fit = np.clip(mass + np.einsum('nij,nj->ni', vec, y), corner, corner + v); rank = np.where(keep[:, 1], np.sqrt(lam[:, 1] / lam[:, 2]), 0) + np.where(keep[:, 0], 1, 0)
    F = np.where(fa[:, None], inv, inv[:, ::-1]); a = np.minimum(rank[F[:, 0]], rank[F[:, 2]]); b = np.minimum(rank[F[:, 1]], rank[F[:, 3]]); face = np.repeat(np.arange(len(F)), 2); st = np.r_[0, np.cumsum(cnt)]; own_ = np.repeat(np.arange(len(F)), 4)[np.argsort(inv.ravel(), kind='stable')]; pad = np.full((nc, cnt.max()), -1); pad[np.repeat(np.arange(nc), cnt), np.arange(len(own_)) - np.repeat(st[:-1], cnt)] = own_; lim = np.cos(np.radians(O.crease))
    lineP = (lo + v * (I + (J - I) * line[:, None]))[good]; mass0 = add(lineP) / cnt[:, None]
    def light0(V):                                   # today's light: the field read half a voxel to each side
        w = lambda P: field(*wallco(*along(P[:, 0], P[:, 1]), P[:, 2]).T); g = -np.stack([w(V + e_) - w(V - e_) for e_ in np.eye(3) * v / 2], -1); return g / np.maximum(np.linalg.norm(g, axis=-1, keepdims=True), 1e-9)
    if O.jumpcheck:                                  # the same solid written as one height with jumps: what today's mesher would make of it
        def jf(q): y = np.clip((q[:, 1] / pit).astype(int), 0, nu - 1); x = np.clip(((q[:, 0] + base.WW / 2) / pit).astype(int), 0, ns - 1); k = y * ns + x; return np.minimum(F0[k] - q[:, 2], K0[k] - ((q[:, 1] - UB) * cl + q[:, 2] * sl))
        ja, jb = jf(qa), jf(qb); ok_ = (ja > 0) != (jb > 0); lj = ja / (ja - jb); err = v * np.abs(lj - m)[ok_]; w = lambda P: jf(wallco(*along(P[:, 0], P[:, 1]), P[:, 2])); pick = np.random.default_rng(1).permutation(len(Pc0 := lo + v * (I + (J - I) * m[:, None])))[:20000]; true = -(frame(qc[:, 0])[0] * gr[0][:, None] + frame(qc[:, 0])[1] * gr[1][:, None] + frame(qc[:, 0])[2] * gr[2][:, None]); true /= np.maximum(np.linalg.norm(true, axis=-1, keepdims=True), 1e-9)
        side = np.abs((true * frame(qc[:, 0])[2]).sum(-1)) < .5; gj = lambda W: (lambda g: g / np.maximum(np.linalg.norm(g, axis=-1, keepdims=True), 1e-9))(-np.stack([W(Pc0[pick] + e_) - W(Pc0[pick] - e_) for e_ in np.eye(3) * v / 2], -1)); wf = lambda P: field(*wallco(*along(P[:, 0], P[:, 1]), P[:, 2]).T); sd = side[pick]; bad = lambda g: (100 * ((g * true[pick]).sum(-1)[sd] < np.cos(np.radians(30))).mean()).round(0)
        e2 = v * np.abs(line - m); say('step faces only, height with jumps: position off by', (100 * np.sqrt((err[side[ok_]] ** 2).mean())).round(1), 'cm (rms), light more than 30 degrees wrong in', bad(gj(w)), '%'); say('step faces only, blocks by min and max: position off by', (100 * np.sqrt((e2[side] ** 2).mean())).round(1), 'cm (rms), light wrong in', bad(gj(wf)), '%')
    for k in O.sharp:
        V = mass + k * (fit - mass) if k else mass0; d0 = np.linalg.norm(V[F[:, 0]] - V[F[:, 2]], axis=-1); d1 = np.linalg.norm(V[F[:, 1]] - V[F[:, 3]], axis=-1); first = np.where(np.abs(a - b) > .1, a > b, d0 <= d1) if k else d0 <= d1       # the diagonal follows an edge
        tri = np.where(first[:, None], np.stack([F[:, 0], F[:, 1], F[:, 2], F[:, 0], F[:, 2], F[:, 3]], -1), np.stack([F[:, 1], F[:, 2], F[:, 3], F[:, 1], F[:, 3], F[:, 0]], -1)).reshape(-1, 3)
        if k:                                        # light: every corner takes the mean of the crossing directions in its cell that belong to the same side of an edge
            ln = np.empty((len(tri), 3, 3), np.float32)
            for c in range(3): p = pad[tri[:, c]]; nn = n[p] * (p >= 0)[..., None]; d = (nn * n[face][:, None]).sum(-1); sp = (nn * (d > lim)[..., None]).sum(1); al = nn.sum(1); sp /= np.maximum(np.linalg.norm(sp, axis=-1, keepdims=True), 1e-9); al /= np.maximum(np.linalg.norm(al, axis=-1, keepdims=True), 1e-9); w_ = np.clip(1 - O.round / v, 0, 1); ln[:, c] = sp * w_ + al * (1 - w_)
        else: ln = light0(V)[tri].astype(np.float32)
        ln /= np.maximum(np.linalg.norm(ln, axis=-1, keepdims=True), 1e-9); sv, rv = along(V[:, 0], V[:, 1]); qv = wallco(sv, rv, V[:, 2]); t, b_, c_ = frame(sv); fl = np.stack([(ln * t[tri]).sum(-1), (ln * b_[tri]).sum(-1), (ln * c_[tri]).sum(-1)], -1)
        ar = np.linalg.norm(np.cross(V[tri[:, 1]] - V[tri[:, 0]], V[tri[:, 2]] - V[tri[:, 0]]), axis=-1) / 2; wallp = (V[tri][..., 2].max(1) > -.6) & (qv[tri][..., 2].min(1) > -3.6); uniq = len(np.unique(np.concatenate([tri[wallp].reshape(-1, 1), (ln[wallp].reshape(-1, 3) * 20).round()], 1), axis=0)); name = f'{tag}{int(round(v * 100))}_{int(round(k * 100))}' + (f'r{int(round(O.round * 100))}' if O.round else '')
        np.savez(f'{here}/{O.out}/{name}.npz', P=V.astype(np.float32), F=qv.astype(np.float32), N=fl.astype(np.float32), Q=tri.astype(np.int32), L=ln); say(name, 'triangles of the wall', wallp.sum(), 'points', len(np.unique(tri[wallp])), 'with split light', uniq, 'area m2', ar[wallp].sum().round(0), 'cells on an edge', (rank > 0).mean().round(2))
for v in O.sizes: mesh(v, O.tag)
if O.ground:                       # the ground on top follows the rock near the edge
    s = np.linspace(-44, 44, 700); d = np.concatenate([np.linspace(.3, 5, 95), np.linspace(5.2, 85, 260)]); SG, DG = np.meshgrid(s, d); look = lambda M, S_, U_: M[np.clip((U_ / pit).astype(int), 0, nu - 1), np.clip(((S_ + base.WW / 2) / pit).astype(int), 0, ns - 1)]
    def sm(a, n, ax): k = np.exp(-.5 * (np.arange(-3 * n, 3 * n + 1) / n) ** 2); k /= k.sum(); return np.apply_along_axis(lambda q: np.convolve(np.pad(q, 3 * n, mode='edge'), k, 'valid'), ax, a)
    top = base.height(s); q = np.zeros(len(s))
    for _ in range(4): uu = (top + UB * cl - q * sl) / cl; q = look(A0, s, uu - .15)
    re = np.minimum(uu * sl - q * cl, 5.5); w_ = 11; re = sm(np.lib.stride_tricks.sliding_window_view(np.pad(re, w_, mode='edge'), 2 * w_ + 1).max(-1), 4, 0); R = re[None] + DG; zz = top[None] + UB * cl; U = R * sl + zz * cl; cap = look(C0, SG, np.minimum(U, base.UT - .1)); cap = sm(sm(cap, 6, 1), 6, 0); x, y = base.plan(SG); ax, ay = base.plan(SG + .05); bx, by = base.plan(SG - .05); tx, ty = ax - bx, ay - by; l = np.hypot(tx, ty)
    np.savez(f'{here}/{O.out}/ground.npz', P=np.stack([x - ty / l * np.minimum(R, 7), y + tx / l * np.minimum(R, 7) + np.maximum(R - 7, 0), cap], -1).astype(np.float32), D=DG.astype(np.float32), S=SG.astype(np.float32))
json.dump(dict(tile=O.tile, shift=O.shift, size=S), open(f'{here}/{O.out}/tile.json', 'w')); say('done')
