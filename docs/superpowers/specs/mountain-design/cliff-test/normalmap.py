import numpy as np, sys, os
import OpenImageIO as oiio
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here); import base, blocks
d = sys.argv[1]; H = blocks.gauss(np.load(f'{here}/{d}/wall.npz')['H'], .8); h, w = H.shape; g = np.stack([np.gradient(H, axis=1), np.gradient(H, axis=0)], -1) * 60
S, U = np.meshgrid((2 * np.arange(w) + .5) / 120 * base.S - base.WW / 2, (2 * np.arange(h) + .5) / 120 * base.S); a, b, n = base.frame(S, U); N = n - a * g[..., :1] - b * g[..., 1:]; N /= np.linalg.norm(N, axis=-1, keepdims=True)
o = np.ascontiguousarray((N * .5 + .5)[::-1].astype(np.float16)); m = oiio.ImageBuf(oiio.ImageSpec(w, h, 3, oiio.HALF)); m.set_pixels(oiio.ROI(), o); m.write(f'{here}/{d}/normal.exr', oiio.HALF); print('normal picture', o.shape)
