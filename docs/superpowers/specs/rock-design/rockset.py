# One rock set that repeats without a seam, made from a scan: height, colour, fine height, and for every point the block it belongs to.
# Lengths in units; one unit is two metres in the level.
import numpy as np, sys, os, time, json, heapq
import OpenImageIO as oiio
from numpy.lib.stride_tricks import sliding_window_view as win
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import base
o = dict(src='q', out='s1', seed=1, B=4.0, ov=1.2, wT=1.5, wR=6.0, wC=0.0, D=1.15, Lc=6.0, keep=.35, off=.10, tilt=.05, thr=.45, neck=.75, tall=1.0, fs=22.0, soft=.09, look=1, line=5.0)
o.update(json.loads(sys.argv[1]) if len(sys.argv) > 1 else {}); O = type('O', (), o); os.makedirs(O.out, exist_ok=True); rng = np.random.default_rng(O.seed); t0 = time.time()
def say(*a): print(f'{time.time() - t0:5.1f}s', *a, flush=True)
LR, F = 20, 10; HR = LR * F; NX, NY, ST = 8, 4, 52; Wt, Ht = NX * ST, NY * ST          # 416 x 208 cells = 20.8 x 10.4 units = 41.6 x 20.8 m
def png(name, a):
    a = (np.clip(a, 0, 1) * 255 + .5).astype(np.uint8)[::-1]; a = np.repeat(a[..., None], 3, 2) if a.ndim == 2 else a
    b = oiio.ImageBuf(oiio.ImageSpec(a.shape[1], a.shape[0], 3, oiio.UINT8)); b.set_pixels(oiio.ROI(), np.ascontiguousarray(a)); b.write(os.path.join(O.out, name))
def exr(name, a):
    a = np.ascontiguousarray(a[::-1].astype(np.float16)); b = oiio.ImageBuf(oiio.ImageSpec(a.shape[1], a.shape[0], a.shape[2], oiio.HALF)); b.set_pixels(oiio.ROI(), a); b.write(os.path.join(O.out, name), oiio.HALF)
def gauss(x, sig):
    r = int(3 * sig + .5)
    if r < 1: return x
    k = np.exp(-.5 * (np.arange(-r, r + 1) / sig) ** 2); k = (k / k.sum()).astype(np.float32); x = x.astype(np.float32)
    for ax in (0, 1):
        p = np.pad(x, [(r, r) if i == ax else (0, 0) for i in range(x.ndim)], mode='edge'); x = sum(w * p[(slice(None),) * ax + (slice(i, i + x.shape[ax]),)] for i, w in enumerate(k))
    return x
def bil(a, y, x):
    y = np.clip(y, 0, a.shape[0] - 1.001); x = np.clip(x, 0, a.shape[1] - 1.001); i = y.astype(np.int32); j = x.astype(np.int32); f = (y - i).astype(np.float32); g = (x - j).astype(np.float32)
    if a.ndim == 3: f, g = f[..., None], g[..., None]
    return (a[i, j] * (1 - f) + a[i + 1, j] * f) * (1 - g) + (a[i, j + 1] * (1 - f) + a[i + 1, j + 1] * f) * g
def grads(x, res): return np.stack([np.diff(x, axis=1, append=x[:, -1:]), np.diff(x, axis=0, append=x[-1:])], -1) * res

# ---- the scan
def half(x): x = x[:x.shape[0] // 2 * 2, :x.shape[1] // 2 * 2].astype(np.float32); return (x[::2, ::2] + x[1::2, ::2] + x[::2, 1::2] + x[1::2, 1::2]) / 4
a = np.load(f'{O.src}/a.npy'); h = np.nan_to_num(np.load(f'{O.src}/h.npy'), nan=0); c = np.load(f'{O.src}/c.npy')[..., :3]; n = np.load(f'{O.src}/n.npy')
A2 = half(a) > .99; h2 = half(h); c2 = half(c); n2 = half(n); del a, h, c, n                 # 120 px per metre
g2 = grads(h2, 120); nz = np.maximum(n2[..., 2], .15); gn = -n2[..., :2] / nz[..., None]; steep = np.maximum(np.abs(g2).max(-1), np.abs(gn).max(-1)); fine = np.where((steep < 2.2)[..., None] & A2[..., None], gn - gauss(g2, 1.5), 0); fine = np.clip(fine, -.8, .8).astype(np.float32); del n2, gn, nz, g2
Hs, Ws = h2.shape; hl, cl, al = (gauss(x.astype(np.float32), 2.2) for x in (h2, c2, A2)); m = np.maximum(al, 1e-3); hl /= m; cl /= m[..., None]
wide = gauss(np.where(A2, c2.mean(-1), 0)[::6, ::6], 16) / np.maximum(gauss(A2[::6, ::6].astype(np.float32), 16), 1e-3); lev = float(c2[A2].mean())
import blocks as bk; ck = bk.crackness(gauss(h2, 1.5)[::4, ::4], 30); clut = gauss(((ck > .45) & (gauss(A2[::4, ::4].astype(np.float32), 1) > .9)).astype(np.float32), 12)
say('scan', h2.shape, 'usable', A2.mean().round(3))

# ---- variants of the example: mirrored, slightly turned, slightly scaled
V = []
for mir in (1, -1):
    for rot in (-8, 0, 8):
        for sc in (.85, 1.1): V.append((mir, np.radians(rot), sc))
def src_xy(v, X, Y):                                # wall metres (relative to the middle of the example) -> scan pixels at 120/m
    mir, r, sc = v; x = (np.cos(r) * X + np.sin(r) * Y) / sc * mir; y = (-np.sin(r) * X + np.cos(r) * Y) / sc / O.tall; return y * 120 + Hs / 2, x * 120 + Ws / 2
CH, CW = int((Hs / 120 * O.tall + 1.5) * LR), int((Ws / 120 + 1.5) * LR); Y, X = np.mgrid[:CH, :CW]; Y = (Y - CH / 2) / LR; X = (X - CW / 2) / LR
Ex, B, ov = [], int(O.B * LR), int(O.ov * LR); P = []
for i, v in enumerate(V):
    y, x = src_xy(v, X, Y); inside = (y > 2) & (y < Hs - 3) & (x > 2) & (x < Ws - 3); hv = bil(hl, y, x) * v[2]; ok = inside & (bil(al, y, x) > .98); col = bil(cl, y, x) ** (1 / 2.2)
    hs = gauss(np.where(ok, hv, 0), 6) / np.maximum(gauss(ok.astype(np.float32), 6), 1e-3); g = np.clip(grads(hv, LR), -4, 4); gs = grads(hs, LR); Ex.append(dict(g=g.astype(np.float32), gs=gs.astype(np.float32), c=col.astype(np.float32)))
    I = np.pad(np.cumsum(np.cumsum(ok.astype(np.int64), 0), 1), ((1, 0), (1, 0))); st = 5; ys, xs = np.arange(0, CH - B, st), np.arange(0, CW - B, st); f = (I[ys + B][:, xs + B] - I[ys][:, xs + B] - I[ys + B][:, xs] + I[ys][:, xs]) / B ** 2
    a_, b_ = np.nonzero(f > .995); P.append(np.stack([np.full(len(a_), i), ys[a_], xs[b_]], 1))
P = np.concatenate(P); cy, cx = np.mgrid[2:B:5, 2:B:5]; cy, cx = cy.ravel(), cx.ravel()
clp = np.zeros(len(P))
for e in range(len(V)):          # share of rubble in every patch
    y, x = src_xy(V[e], X[::4, ::4], Y[::4, ::4]); m_ = np.pad(np.cumsum(np.cumsum(bil(clut, y / 4, x / 4).astype(np.float64), 0), 1), ((1, 0), (1, 0))); q = P[:, 0] == e; a_, b_, b4 = P[q, 1] // 4, P[q, 2] // 4, B // 4; clp[q] = (m_[a_ + b4, b_ + b4] - m_[a_, b_ + b4] - m_[a_ + b4, b_] + m_[a_, b_]) / b4 ** 2
mid = np.array([src_xy(V[e], (x + B / 2 - CW / 2) / LR, (y + B / 2 - CH / 2) / LR) for e, y, x in P]) / 120        # where on the scan each patch sits
def gather(Q, key, ys, xs, ch):
    r = np.empty((len(Q), len(ys)), np.float32)
    for e in np.unique(Q[:, 0]):
        q = np.nonzero(Q[:, 0] == e)[0]; r[q] = Ex[e][key][..., ch][Q[q, 1][:, None] + ys[None], Q[q, 2][:, None] + xs[None]]
    return r
G = np.concatenate([gather(P, 'gs', cy, cx, k) for k in (0, 1)], 1); G2 = (G ** 2).mean(1); say('patches to choose from', len(P))


def near_(d, n): d = np.abs(d) % n; return np.minimum(d, n - d)
lab = -np.ones((Ht, Wt), np.int32); cg = np.zeros((Ht, Wt, 2), np.float32); cc = np.zeros((Ht, Wt, 3), np.float32); used, ch = [], []; ov = B - ST; co = np.arange(B)
def cut(E):
    E = E.copy()
    for i in range(1, len(E)): p = E[i - 1]; E[i] += np.minimum(p, np.minimum(np.r_[1e9, p[:-1]], np.r_[p[1:], 1e9]))
    j = int(E[-1].argmin()); path = [j]
    for i in range(len(E) - 2, -1, -1): lo = max(j - 1, 0); j = lo + int(E[i, lo:j + 2].argmin()); path.append(j)
    return np.array(path[::-1])
base_cost = O.wC * np.maximum(clp - np.quantile(clp, .25), 0)
for iy in range(NY):
    for ix in range(NX):
        by, bx = iy * ST, ix * ST; W_ = np.ix_((by + co) % Ht, (bx + co) % Wt); M = lab[W_] >= 0; cost = base_cost.copy()
        for (uy, ux, my, mx) in used: cost += O.wR * np.exp(-(np.hypot(near_(by - uy, Ht), near_(bx - ux, Wt)) / LR / 11) ** 2) * np.exp(-((np.hypot(mid[:, 0] - my, mid[:, 1] - mx)) / 1.7) ** 2)
        gw, cw = cg[W_], cc[W_]; top = np.argsort(cost + .02 * rng.random(len(cost)))[:2600]
        if M.any():
            ys, xs = np.nonzero(M); q = rng.permutation(len(ys))[:900]; ys, xs = ys[q], xs[q]; Q = P[top]; e = 0
            for k in (0, 1): e = e + .5 * ((gather(Q, 'g', ys, xs, k) - gw[ys, xs, k][None]) ** 2).mean(1)
            for k in (0, 1, 2): e = e + 14 * ((gather(Q, 'c', ys, xs, k) - cw[ys, xs, k][None]) ** 2).mean(1)
            top = top[np.argsort(cost[top] + e)]
        k = int(top[0]); e, y, x = P[k]; pg, pc = Ex[e]['g'][y:y + B, x:x + B], Ex[e]['c'][y:y + B, x:x + B]; keep = np.ones((B, B), bool); err = .5 * ((pg - gw) ** 2).sum(-1) + 14 * ((pc - cw) ** 2).sum(-1) + .02; err = np.where(M, err, 0)
        if ix: keep &= co[None] >= cut(err[:, :ov])[:, None]
        if iy: keep &= co[:, None] >= cut(err[:ov].T)[None]
        if ix == NX - 1: keep &= co[None] < B - ov + cut(err[:, B - ov:])[:, None]
        if iy == NY - 1: keep &= co[:, None] < B - ov + cut(err[B - ov:].T)[None]
        keep |= ~M; yy, xx = np.nonzero(keep); Y_, X_ = (by + yy) % Ht, (bx + xx) % Wt; lab[Y_, X_] = len(ch); cg[Y_, X_] = pg[yy, xx]; cc[Y_, X_] = pc[yy, xx]; used.append((by, bx, *mid[k])); ch.append((e, y, x, by, bx))
say('patches', len(ch), 'left visible', len(np.unique(lab)))

# ---- fine maps
W, H = Wt * F, Ht * F; BF = B * F; best = np.zeros((H, W), np.float32); ws = np.full((H, W), 1e-4, np.float32); hg = np.zeros((H, W, 2), np.float32); hf = np.zeros((H, W, 2), np.float32); hc = np.zeros((H, W, 3), np.float32); yy, xx = np.mgrid[:BF, :BF].astype(np.float32); ly, lx = (yy + .5) / F - .5, (xx + .5) / F - .5
for i, (e, y, x, by, bx) in enumerate(ch):
    m = gauss((lab[np.ix_((by - 1 + np.arange(B + 2)) % Ht, (bx - 1 + np.arange(B + 2)) % Wt)] == i).astype(np.float32), .8); k = bil(m, ly + 1, lx + 1)
    sy, sx = src_xy(V[e], ((xx + .5) / F + x - CW / 2) / LR, ((yy + .5) / F + y - CH / 2) / LR); sy, sx = sy - .5, sx - .5; mir, r, sc = V[e]; g = grads(bil(h2, sy, sx) * sc, HR); f = bil(fine, sy, sx); fx, fy = f[..., 0] * mir, f[..., 1]; f = np.stack([np.cos(r) * fx - np.sin(r) * fy, (np.sin(r) * fx + np.cos(r) * fy) / O.tall], -1)
    col = bil(c2, sy, sx); w = bil(wide, sy / 6, sx / 6); col = col * ((lev / np.maximum(w, .02)) ** .65)[..., None]; R = np.ix_((by * F + np.arange(BF)) % H, (bx * F + np.arange(BF)) % W); b = best[R]; q = k > b; best[R] = np.where(q, k, b)
    t_ = hg[R]; t_[q] = g[q]; hg[R] = t_; t_ = hf[R]; t_[q] = f[q]; hf[R] = t_; w = np.clip(k * 2 - .5, 0, 1); hc[R] += col * w[..., None]; ws[R] += w
hc /= ws[..., None]; say('fine maps')
def solve(g, res, Lc):                              # screened Poisson, the tile repeats, so a plain Fourier transform fits
    gx, gy = g[..., 0].astype(np.float64) / res, g[..., 1].astype(np.float64) / res; r = gx - np.roll(gx, 1, 1) + gy - np.roll(gy, 1, 0); q = np.fft.rfft2(r); ky = 2 - 2 * np.cos(2 * np.pi * np.fft.fftfreq(g.shape[0])); kx = 2 - 2 * np.cos(2 * np.pi * np.fft.rfftfreq(g.shape[1])); return np.fft.irfft2(-q / (ky[:, None] + kx[None] + (2 * np.pi / (Lc * res)) ** 2), s=r.shape).astype(np.float32)
hd = solve(np.clip(hg, -200, 200), HR, O.Lc) * O.D; hfine = solve(hf, HR, .5) * O.D; say('height', hd.min().round(2), hd.max().round(2), 'spread', hd.std().round(3))

# ---- blocks, on a tile that repeats
def wrap(fn, x, p): return fn(np.pad(x, ((p, p), (p, p)), mode='wrap'))[p:-p, p:-p]
K = 5; RB = HR // K; hb = wrap(lambda z: gauss(z, 2.0), hd, 16)[::K, ::K]; hh, ww = hb.shape; c = wrap(lambda z: bk.crackness(z, RB), hb, 40); D = wrap(lambda z: gauss(bk.distance(z > O.thr, int(2.6 * RB)), 2.2), c, 120); f = D.ravel(); order = np.argsort(-f, kind='stable').tolist(); f = f.tolist(); L = [-1] * (hh * ww); par, topv = [], []
def find(i):
    while par[i] != i: par[i] = par[par[i]]; i = par[i]
    return i
small = .16 * RB; n_ = hh * ww
for p in order:
    x = p % ww; r = p - x; nb = [L[q] for q in (r + (x - 1) % ww, r + (x + 1) % ww, (p - ww) % n_, (p + ww) % n_)]; nb = [find(q) for q in nb if q >= 0]
    if not nb: L[p] = len(par); par.append(len(par)); topv.append(f[p]); continue
    b = max(nb, key=lambda q: topv[q]); L[p] = b; v = f[p]
    for q in nb:
        if q != b and (v > O.neck * topv[q] or topv[q] < small): par[q] = b
bl = np.array([find(i) for i in range(len(par))])[np.array(L)]; _, bl = np.unique(bl, return_inverse=True); bl = bl.reshape(hh, ww); nb = bl.max() + 1; size = np.bincount(bl.ravel(), minlength=nb).astype(float)
ax = lambda q, n: np.angle(np.bincount(bl.ravel(), np.cos(2 * np.pi * q / n).ravel(), nb) + 1j * np.bincount(bl.ravel(), np.sin(2 * np.pi * q / n).ravel(), nb)) / 2 / np.pi * n       # middle of a block, over the border too
gy_, gx_ = np.mgrid[:hh, :ww]; my, mx = ax(gy_, hh), ax(gx_, ww); dy = (my[bl] - gy_ + hh / 2) % hh - hh / 2; dx = (mx[bl] - gx_ + ww / 2) % ww - ww / 2

def blur(x, sig):                                    # Gaussian on a picture that repeats
    k = lambda n: np.exp(-2 * (np.pi * np.fft.fftfreq(n) * sig) ** 2); r = np.exp(-2 * (np.pi * np.fft.rfftfreq(x.shape[1]) * sig) ** 2); return np.fft.irfft2(np.fft.rfft2(x) * k(x.shape[0])[:, None] * r[None], s=x.shape).astype(np.float32)
for sig in (O.line, O.line * .5):                    # smooth outlines: every point goes to the block whose blurred shape is strongest there
    top = np.full(bl.shape, -1, np.float32); w = np.zeros_like(bl)
    for i in range(nb): m = blur((bl == i).astype(np.float32), sig); q = m > top; top[q] = m[q]; w[q] = i
    bl = w
_, bl = np.unique(bl, return_inverse=True); bl = bl.reshape(hh, ww); nb = bl.max() + 1; size = np.bincount(bl.ravel(), minlength=nb).astype(float); my, mx = ax(gy_, hh), ax(gx_, ww); dy = (my[bl] - gy_ + hh / 2) % hh - hh / 2; dx = (mx[bl] - gx_ + ww / 2) % ww - ww / 2
R_ = int(.6 * RB); oy, ox = np.mgrid[-R_:R_ + 1, -R_:R_ + 1]; dist = np.hypot(oy, ox).ravel(); order = np.argsort(dist, kind='stable'); oy, ox = oy.ravel(), ox.ravel(); left = np.ones(bl.shape, bool); rim = np.full(bl.shape, float(R_), np.float32); ny, nx = np.tile(gy_, 1), np.tile(gx_, 1)
for k in order[1:]:                                  # the nearest point of another block
    if dist[k] > R_: break
    q = left & (np.roll(bl, (-oy[k], -ox[k]), (0, 1)) != bl)
    if q.any(): rim[q] = dist[k] - .5; ny[q] = (gy_[q] + oy[k]) % hh; nx[q] = (gx_[q] + ox[k]) % ww; left &= ~q
say('blocks', nb, 'largest', (np.sqrt(np.sort(size)[-5:]) / RB).round(1), 'middle', (np.sqrt(np.median(size)) / RB).round(2))
h2_ = (hd[::2, ::2] + hd[1::2, ::2] + hd[::2, 1::2] + hd[1::2, 1::2]) / 4; H2, W2 = h2_.shape; R2 = HR // 2; iy = np.minimum(((np.arange(H2) + .5) / R2 * RB).astype(int), hh - 1); ix = np.minimum(((np.arange(W2) + .5) / R2 * RB).astype(int), ww - 1); hs2 = np.zeros_like(h2_)
fy, fx = (np.arange(H2) + .5) / R2 * RB - .5, (np.arange(W2) + .5) / R2 * RB - .5; y0, x0 = np.floor(fy).astype(int), np.floor(fx).astype(int); gy, gx = (fy - y0)[:, None].astype(np.float32), (fx - x0)[None].astype(np.float32); top = np.full((H2, W2), -1, np.float32); lb = np.zeros((H2, W2), np.int32)
for i in range(nb):                                  # the same smooth outlines, twice as fine as the voxels will ever ask for
    m = blur((bl == i).astype(np.float32), O.line * .6); g_ = lambda a, b: m[np.ix_((y0 + a) % hh, (x0 + b) % ww)]; v = (g_(0, 0) * (1 - gy) + g_(1, 0) * gy) * (1 - gx) + (g_(0, 1) * (1 - gy) + g_(1, 1) * gy) * gx; q = v > top; top[q] = v[q]; lb[q] = i
for i in range(nb):                                  # the height smoothed inside its own block, never across a crack
    cy_, cx_ = int(my[i] / RB * R2), int(mx[i] / RB * R2); m = np.roll(lb == i, (H2 // 2 - cy_, W2 // 2 - cx_), (0, 1)); z = np.roll(h2_, (H2 // 2 - cy_, W2 // 2 - cx_), (0, 1)); yy_, xx_ = np.nonzero(m); p_ = int(3 * O.soft * R2) + 1; y0, y1, x0, x1 = max(yy_.min() - p_, 0), min(yy_.max() + p_ + 1, H2), max(xx_.min() - p_, 0), min(xx_.max() + p_ + 1, W2)
    m = m[y0:y1, x0:x1]; f_ = m.astype(np.float32); v = gauss(z[y0:y1, x0:x1] * f_, O.soft * R2) / np.maximum(gauss(f_, O.soft * R2), 1e-4); yy_, xx_ = np.nonzero(m); hs2[(yy_ + y0 - H2 // 2 + cy_) % H2, (xx_ + x0 - W2 // 2 + cx_) % W2] = v[yy_, xx_]
jy = np.minimum(((np.arange(hh) + .5) / RB * R2).astype(int), H2 - 1); jx = np.minimum(((np.arange(ww) + .5) / RB * R2).astype(int), W2 - 1); hs = hs2[np.ix_(jy, jx)]
y0_, x0_ = np.floor(fy).astype(int), np.floor(fx).astype(int); g_ = lambda a, b: rim[np.ix_((y0_ + a) % hh, (x0_ + b) % ww)]; rf = ((g_(0, 0) * (1 - gy) + g_(1, 0) * gy) * (1 - gx) + (g_(0, 1) * (1 - gy) + g_(1, 1) * gy) * gx) / RB * base.S; up2 = lambda a: np.repeat(np.repeat(a, 2, 0), 2, 1)
fh = (hd - up2(hs2) + hfine) * base.S; fh = np.where(fh > 0, fh * up2(base.smooth(rf / .18)), fh); fh = np.where(fh < 0, -.15 * np.tanh(-fh / .15), .10 * np.tanh(fh / .10)); fh = np.clip(wrap(lambda z: gauss(z, 1.0), fh, 8), -.18, .10); say('fine height cm', (100 * fh.std()).round(1), 'relief spread', (100 * base.S * hs.std()).round(0))
def save8(name, x, w=4096, h=2048):
    x = np.ascontiguousarray(np.clip(x, 0, 1)[::-1].astype(np.float32)); x = np.repeat(x[..., None], 3, 2) if x.ndim == 2 else x; b = oiio.ImageBuf(oiio.ImageSpec(x.shape[1], x.shape[0], 3, oiio.FLOAT)); b.set_pixels(oiio.ROI(), np.ascontiguousarray(x)); b = oiio.ImageBufAlgo.resize(b, roi=oiio.ROI(0, w, 0, h, 0, 1, 0, 3)); b.set_write_format(oiio.UINT8 if name != 'fine.png' else oiio.UINT16); b.write(os.path.join(O.out, name))
save8('color.png', np.clip(hc, 0, 1) ** (1 / 2.2)); save8('fine.png', (fh + .18) / .28)
np.savez(os.path.join(O.out, 'relief.npz'), h=hs, id=bl.astype(np.int32), dx=dx / RB, dy=dy / RB, rim=rim / RB, ny=ny, nx=nx, res=RB, W=Wt / LR, H=Ht / LR); say('saved')
z = hd[::4, ::4]; z = np.tile(z, (1, 2)); g = grads(z, HR / 4); l = np.clip((-g[..., 0] * -.62 - g[..., 1] * .5 + .6) / np.sqrt(1 + (g ** 2).sum(-1)), 0, 1) * 1.45 + .2; cz = np.tile(np.clip(hc[::4, ::4], 0, 1) ** (1 / 2.2), (1, 2, 1)); r3 = np.random.default_rng(3).random((nb, 3)) * .6 + .3; bz = np.tile(r3[np.repeat(np.repeat(bl, 5, 0), 5, 1)[::4, ::4]], (1, 2, 1)); png('look.png', np.concatenate([np.repeat(l[..., None] * .5, 3, 2), l[..., None] * cz, bz], 0)[::2, ::2])
