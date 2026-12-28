# Lay a scan's relief onto the rough wall and move its blocks as erosion says. All lengths here in metres of scan.
import numpy as np, sys, os, time, json, heapq
import OpenImageIO as oiio
from numpy.lib.stride_tricks import sliding_window_view as win
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import base
o = dict(src='q', out='s1', seed=1, B=4.0, ov=1.2, wT=1.5, wR=6.0, wC=0.0, D=1.15, Lc=6.0, keep=.35, off=.10, tilt=.05, thr=.45, neck=.75, tall=1.0, fs=6.0, look=1)
o.update(json.loads(sys.argv[1]) if len(sys.argv) > 1 else {}); O = type('O', (), o); os.makedirs(O.out, exist_ok=True); rng = np.random.default_rng(O.seed); t0 = time.time()
def say(*a): print(f'{time.time() - t0:5.1f}s', *a, flush=True)
LR, HR = 20, 120; WM, HM = base.WW / base.S, base.UT / base.S; Wt, Ht = int(WM * LR), int(HM * LR)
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

# ---- the rough wall
s = (np.arange(Wt) + .5) / LR * base.S - base.WW / 2; u = (np.arange(Ht) + .5) / LR * base.S; SS, UU = np.meshgrid(s, u); T = base.rough(SS, UU) / base.S; gT = grads(gauss(T, 5), LR)

# ---- choose and cut
stepb = B - ov; nx, ny = int(np.ceil((Wt - ov) / stepb)), int(np.ceil((Ht - ov) / stepb)); Wp, Hp = nx * stepb + ov, ny * stepb + ov
lab = -np.ones((Hp, Wp), np.int32); cg = np.zeros((Hp, Wp, 2), np.float32); cc = np.zeros((Hp, Wp, 3), np.float32); gTp = np.pad(gT, ((0, Hp - Ht), (0, Wp - Wt), (0, 0)), mode='edge').astype(np.float32); used = []; low = np.zeros((B, B), bool); low[:ov] = 1; left = low.T
def cut(E):
    E = E.copy()
    for i in range(1, len(E)): p = E[i - 1]; E[i] += np.minimum(p, np.minimum(np.r_[1e9, p[:-1]], np.r_[p[1:], 1e9]))
    j = int(E[-1].argmin()); path = [j]
    for i in range(len(E) - 2, -1, -1): lo = max(j - 1, 0); j = lo + int(E[i, lo:j + 2].argmin()); path.append(j)
    return np.array(path[::-1])
for iy in range(ny):
    for ix in range(nx):
        by, bx = iy * stepb, ix * stepb; tv = np.concatenate([gTp[by + cy, bx + cx, k] for k in (0, 1)]); cost = O.wC * np.maximum(clp - np.quantile(clp, .25), 0) + O.wT * 2 * (G2 - 2 * (G @ tv) / len(tv) + (tv ** 2).mean())
        for (uy, ux, my, mx) in used: cost = cost + O.wR * np.exp(-(np.hypot(by - uy, bx - ux) / LR / 13) ** 2) * np.exp(-((np.hypot(mid[:, 0] - my, mid[:, 1] - mx)) / 1.7) ** 2)
        M = (left if ix else 0 * left) | (low if iy else 0 * low); top = np.argsort(cost)[:1400]
        if M.any():
            ys, xs = np.nonzero(M); q = rng.permutation(len(ys))[:700]; ys, xs = ys[q], xs[q]; Q = P[top]; e = 0
            for k in (0, 1): e = e + .5 * ((gather(Q, 'g', ys, xs, k) - cg[by + ys, bx + xs, k][None]) ** 2).mean(1)
            for k in (0, 1, 2): e = e + 14 * ((gather(Q, 'c', ys, xs, k) - cc[by + ys, bx + xs, k][None]) ** 2).mean(1)
            top = top[np.argsort(cost[top] + e)]
        k = int(top[0]); e, y, x = P[k]; pg, pc = Ex[e]['g'][y:y + B, x:x + B], Ex[e]['c'][y:y + B, x:x + B]; keep = np.ones((B, B), bool)
        if M.any():
            err = .5 * ((pg - cg[by:by + B, bx:bx + B]) ** 2).sum(-1) + 14 * ((pc - cc[by:by + B, bx:bx + B]) ** 2).sum(-1) + .02
            if ix: keep &= np.arange(B)[None] >= cut(err[:, :ov])[:, None]
            if iy: keep &= np.arange(B)[:, None] >= cut(err[:ov].T)[None]
            keep |= lab[by:by + B, bx:bx + B] < 0
        lab[by:by + B, bx:bx + B][keep] = len(used); cg[by:by + B, bx:bx + B][keep] = pg[keep]; cc[by:by + B, bx:bx + B][keep] = pc[keep]; used.append((by, bx, *mid[k])); used[-1] = used[-1] + ()
        if iy == ix == 0: ch = []
        ch.append((e, y, x, by, bx))
say('patches laid', len(ch))

# ---- the same patches at 120 px per metre
F = HR // LR; W, H = Wt * F, Ht * F; best = np.zeros((H, W), np.float32); wsum = np.full((H, W), 1e-4, np.float32); hg = np.zeros((H, W, 2), np.float32); hf = np.zeros((H, W, 2), np.float32); hc = np.zeros((H, W, 3), np.float32); BF = B * F
yy, xx = np.mgrid[:BF, :BF].astype(np.float32); ly, lx = (yy + .5) / F - .5, (xx + .5) / F - .5
say('rubble in the chosen patches', np.mean([clp[(P[:, 0] == e) & (P[:, 1] == y) & (P[:, 2] == x)][0] for e, y, x, _, _ in ch]).round(3), 'in all', clp.mean().round(3))
for i, (e, y, x, by, bx) in enumerate(ch):
    h_, w_ = min(BF, H - by * F), min(BF, W - bx * F)
    if h_ <= 0 or w_ <= 0: continue
    k = gauss((lab[by:by + B, bx:bx + B] == i).astype(np.float32), .8); k = bil(np.pad(k, 1, mode='edge'), ly + 1, lx + 1)[:h_, :w_]
    sy, sx = src_xy(V[e], ((xx + .5) / F + x - CW / 2) / LR, ((yy + .5) / F + y - CH / 2) / LR); sy, sx = sy[:h_, :w_] - .5, sx[:h_, :w_] - .5
    mir, r, sc = V[e]; hh = bil(h2, sy, sx) * sc; g = grads(hh, HR); f = bil(fine, sy, sx); fx, fy = f[..., 0] * mir, f[..., 1]; f = np.stack([np.cos(r) * fx - np.sin(r) * fy, (np.sin(r) * fx + np.cos(r) * fy) / O.tall], -1)
    col = bil(c2, sy, sx); w = bil(wide, sy / 6, sx / 6); col = col * ((lev / np.maximum(w, .02)) ** .65)[..., None]
    R = np.s_[by * F:by * F + h_, bx * F:bx * F + w_]; q = k > best[R]; best[R] = np.where(q, k, best[R]); hg[R][q] = g[q]; hf[R][q] = f[q]; w = np.clip(k * 2 - .5, 0, 1); hc[R] += col * w[..., None]; wsum[R] += w
hc /= wsum[..., None]; say('fine patches')
def solve(g, res, Lc):                              # height whose slopes fit g best, without waves longer than Lc (screened Poisson, by FFT)
    H, W = g.shape[:2]; gx, gy = g[..., 0] / res, g[..., 1] / res; gx = gx.copy(); gy = gy.copy(); gx[:, -1] = 0; gy[-1] = 0; r = (gx + gy).astype(np.float64); r[:, 1:] -= gx[:, :-1]; r[1:] -= gy[:-1]
    m2 = np.concatenate([r, r[::-1]], 0); m2 = np.concatenate([m2, m2[:, ::-1]], 1); q = np.fft.rfft2(m2); ky = 2 - 2 * np.cos(2 * np.pi * np.fft.fftfreq(2 * H)); kx = 2 - 2 * np.cos(2 * np.pi * np.fft.rfftfreq(2 * W)); return np.fft.irfft2(-q / (ky[:, None] + kx[None] + (2 * np.pi / (Lc * res)) ** 2), s=m2.shape)[:H, :W].astype(np.float32)
hd = solve(np.clip(hg, -120, 120), HR, O.Lc) * O.D; say('relief solved, range', hd.min().round(2), hd.max().round(2), 'spread', hd.std().round(3))

# ---- blocks: found along the scan's own cracks, then every block moves as one piece to where the rough wall is
import blocks as bk
K = 4; RB = HR // K; hb = bk.gauss(hd, 1.6)[::K, ::K]; sb = (np.arange(hb.shape[1]) + .5) / RB * base.S - base.WW / 2; ub = (np.arange(hb.shape[0]) + .5) / RB * base.S; SB, UB_ = np.meshgrid(sb, ub); bl, crack, dist = bk.split(hb, RB, O.thr, O.neck, extra=base.cuts(SB, UB_) & (base.lipw(SB, UB_) < .5)); size = np.bincount(bl.ravel()); nb = len(size); hh_, ww_ = bl.shape
say('blocks', nb, 'largest', (np.sqrt(np.sort(size)[-5:]) / RB).round(1))
bf = np.zeros((H, W), np.int32); bb = np.zeros((H, W), np.float32); idx = np.argsort(bl.ravel(), kind='stable'); ends = np.cumsum(size)
for i in range(nb):                                  # smooth outlines at the fine size
    p = idx[ends[i] - size[i]:ends[i]]; y0, y1, x0, x1 = p.min() // ww_, p.max() // ww_, (p % ww_).min(), (p % ww_).max(); y0, x0, y1, x1 = max(y0 - 3, 0), max(x0 - 3, 0), min(y1 + 4, hh_), min(x1 + 4, ww_)
    m = gauss((bl[y0:y1, x0:x1] == i).astype(np.float32), 1.7); yy_, xx_ = np.mgrid[:(y1 - y0) * K, :(x1 - x0) * K].astype(np.float32); m = bil(np.pad(m, 1, mode='edge'), (yy_ + .5) / K + .5, (xx_ + .5) / K + .5); R = np.s_[y0 * K:y1 * K, x0 * K:x1 * K]; q = m > bb[R]; bf[R][q] = i; bb[R][q] = m[q]
size = np.bincount(bf[::K, ::K].ravel(), minlength=nb).astype(float); size[size == 0] = 1
lipu = base.UB + base.height(SB) / np.cos(base.LEAN)
flat = base.smooth((UB_ - lipu - 1.2) / 2.4); Tb = base.rough(SB, UB_) / base.S; b0 = bf[::K, ::K]
lin = lambda z: np.bincount(b0.ravel(), z.ravel(), nb) / size
mT, mx, my = lin(Tb), lin(SB) / base.S, lin(UB_) / base.S; r2 = np.random.default_rng(O.seed + 9); big = np.clip(np.sqrt(size) / RB / 1.2, 0, 1)
do = np.clip(r2.normal(size=nb), -1.6, 1.6) * O.off * big; tx = np.clip(r2.normal(size=nb), -1.6, 1.6) * O.tilt * big; ty = np.clip(r2.normal(size=nb), -1.6, 1.6) * O.tilt * .6 * big
soft = gauss(Tb, .9 * RB); up = lambda z: bil(z.astype(np.float32), (np.arange(H, dtype=np.float32)[:, None] + .5) / K - .5 + np.zeros((1, W), np.float32), (np.arange(W, dtype=np.float32)[None] + .5) / K - .5 + np.zeros((H, 1), np.float32))
sf, sx_, sy_, fl2 = up(soft), up(SB / base.S), up(UB_ / base.S), up(flat); ms = lin(soft)
move = mT[bf] + O.keep * (sf - ms[bf]) + (do[bf] + tx[bf] * (sx_ - mx[bf]) + ty[bf] * (sy_ - my[bf])) * (1 - fl2)
Hf = (hd * (1 - .7 * fl2) + move - up(base.under(SB, UB_)) / base.S).astype(np.float32); say('blocks moved, range', Hf.min().round(2), Hf.max().round(2))

# ---- save: mesh heights at 60 per metre, colour, final normal with steepness
su = np.meshgrid((np.arange(W) + .5) / HR * base.S - base.WW / 2, (np.arange(H) + .5) / HR * base.S)
np.savez(os.path.join(O.out, 'wall.npz'), H=Hf[::2, ::2].astype(np.float32), hd=hd[::2, ::2].astype(np.float32), side=(gauss(hd, 1.5) - gauss(hd[::4, ::4], .4 * 30).repeat(4, 0).repeat(4, 1)[:H, :W])[::2, ::2], blocks=bf[::2, ::2], lab=lab[:Ht, :Wt])
fh = hd - gauss(hd, O.fs) + solve(hf, HR, .5) * O.D; fh = np.clip(fh, -.09, .05); exr('fine.exr', np.repeat((fh * base.S)[..., None], 3, 2))
exr('color.exr', hc); say('saved, fine relief cm', (100 * base.S * fh.std()).round(1))
if O.look:
    q = 3; z = Hf[::q, ::q]; g = grads(z, HR / q); nn = np.stack([-g[..., 0], -g[..., 1], np.ones_like(z)], -1); nn /= np.linalg.norm(nn, axis=-1, keepdims=True); Ld = np.array([-.62, .5, .6]); Ld /= np.linalg.norm(Ld); l = np.clip((nn * Ld).sum(-1), 0, 1) * 1.5 + .22
    r3 = np.random.default_rng(3).random((nb, 3)) * .6 + .3; png('look.png', np.concatenate([np.repeat(l[..., None] * .5, 3, 2), l[..., None] * np.clip(hc[::q, ::q], 0, 1) ** (1 / 2.2) * 1.2, r3[bf[::q, ::q]]], 0))
say('done')
