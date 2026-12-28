# Find the blocks of a relief: cracks first, then split where the rock between two cracks is a narrow neck
# (watershed of the distance to the nearest crack, joined when the neck is wide compared with the block).
import numpy as np
def gauss(x, sig):
    r = int(3 * sig + .5)
    if r < 1: return x
    k = np.exp(-.5 * (np.arange(-r, r + 1) / sig) ** 2); k = (k / k.sum()).astype(np.float32); x = x.astype(np.float32)
    for ax in (0, 1):
        p = np.pad(x, [(r, r) if i == ax else (0, 0) for i in range(x.ndim)], mode='edge'); x = sum(w * p[(slice(None),) * ax + (slice(i, i + x.shape[ax]),)] for i, w in enumerate(k))
    return x
def crackness(h, res):
    v = 0
    for s, w in ((.05, 1.0), (.12, .8)): v = np.maximum(v, w * np.maximum(gauss(h, s * res) - h, 0) / s)
    g = np.linalg.norm(np.stack([np.diff(h, axis=1, append=h[:, -1:]), np.diff(h, axis=0, append=h[-1:])], -1) * res, axis=-1)
    return gauss(np.maximum(v, .16 * np.clip(g - .8, 0, 5)), 1.0)
def distance(mask, R):                                   # exact distance to the mask, up to R pixels
    H, W = mask.shape; i = np.arange(W); a = np.where(mask, i[None], -10 ** 6); a = np.maximum.accumulate(a, 1); b = np.where(mask, i[None], 10 ** 6); b = np.minimum.accumulate(b[:, ::-1], 1)[:, ::-1]
    d = np.minimum(np.minimum(i[None] - a, b - i[None]), R).astype(np.float32) ** 2; o = np.full((H, W), float(R * R), np.float32); p = np.pad(d, ((R, R), (0, 0)), constant_values=R * R)
    for k in range(-R, R + 1): o = np.minimum(o, p[R + k:R + k + H] + k * k)
    return np.sqrt(o)
def split(h, res, thr=.55, neck=.7, least=.16, R=None, extra=None):
    c = crackness(h, res); c = c if extra is None else np.where(extra, np.maximum(c, thr + 1), c); D = gauss(distance(c > thr, R or int(2.6 * res)), 2.2); H, W = D.shape; f = D.ravel(); order = np.argsort(-f, kind='stable').tolist(); f = f.tolist(); L = [-1] * (H * W); par, top = [], []
    def find(i):
        while par[i] != i: par[i] = par[par[i]]; i = par[i]
        return i
    last = (H - 1) * W; small = least * res
    for p in order:
        x = p % W; n = []
        if x and L[p - 1] >= 0: n.append(find(L[p - 1]))
        if x < W - 1 and L[p + 1] >= 0: n.append(find(L[p + 1]))
        if p >= W and L[p - W] >= 0: n.append(find(L[p - W]))
        if p < last and L[p + W] >= 0: n.append(find(L[p + W]))
        if not n: L[p] = len(par); par.append(len(par)); top.append(f[p]); continue
        b = n[0]
        for q in n[1:]:
            if top[q] > top[b]: b = q
        L[p] = b; v = f[p]
        for q in n:
            if q != b and (v > neck * top[q] or top[q] < small): par[q] = b
    r = np.array([find(i) for i in range(len(par))])[np.array(L)]; _, r = np.unique(r, return_inverse=True); return r.reshape(H, W), c, D
if __name__ == '__main__':
    import sys, os, time, OpenImageIO as oiio
    src, out, thr, neck = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4]); t = time.time(); hd = np.load(src)['hd']; h = gauss(hd, .8)[::2, ::2]; res = 30; b, c, D = split(h, res, thr, neck); n = np.bincount(b.ravel()); s = np.sqrt(np.sort(n)) / res
    print('blocks', len(n), 'over half a metre', (s > .5).sum(), 'largest', s[-6:].round(1), 'cracks', (c > thr).mean().round(3), 'seconds', round(time.time() - t, 1))
    r = np.random.default_rng(3).random((len(n), 3)) * .6 + .3; q = r[b]; q[c > thr] *= .25; g = np.stack([np.diff(h, axis=1, append=h[:, -1:]), np.diff(h, axis=0, append=h[-1:])], -1) * res; l = np.clip((-g[..., 0] * -.62 - g[..., 1] * .5 + .6) / np.sqrt(1 + (g ** 2).sum(-1)) / 1.0, 0, 1) * .9 + .1
    o = np.concatenate([q, np.repeat(l[..., None], 3, 2)], 0)[::-1]; o = (np.clip(o, 0, 1) * 255).astype(np.uint8); m = oiio.ImageBuf(oiio.ImageSpec(o.shape[1], o.shape[0], 3, oiio.UINT8)); m.set_pixels(oiio.ROI(), np.ascontiguousarray(o)); m.write(out)
