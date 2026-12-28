# The rough wall: plan curve, leaning face, rounded lip, plateau. World metres, x along the wall, y into the rock, z up.
import numpy as np
S = 2.0                      # the scan is enlarged two times
WW, UB, HW, LEAN, RR = 78.0, 3.0, 16.0, np.radians(7), 1.3
UT = 26.0                    # length of the profile, from 3 m under the ground to a few metres onto the plateau
def smooth(x): x = np.clip(x, 0, 1); return x * x * (3 - 2 * x)
def noise1(x, wave, seed):
    v = np.random.default_rng(seed).normal(size=4096); q = x / wave + 1000; i = np.floor(q).astype(int); f = q - i; a, b, c, d = (v[(i + k) % 4096] for k in range(4))
    return ((1 - f) ** 3 * a + (3 * f ** 3 - 6 * f ** 2 + 4) * b + (-3 * f ** 3 + 3 * f ** 2 + 3 * f + 1) * c + f ** 3 * d) / 6 * 1.6
_x = np.linspace(-100, 100, 40001); _y = 2.6 * np.sin(_x / 12.5 + .9) + 1.0 * np.sin(_x / 5.7 + 2.2)
_s = np.concatenate([[0], np.cumsum(np.hypot(np.diff(_x), np.diff(_y)))]); _s -= np.interp(0, _x, _s)
def plan(s): return np.interp(s, _s, _x), np.interp(s, _s, _y)
def height(s): return HW + 1.0 * noise1(s, 13, 5)
def lip(s): return UB + height(s) / np.cos(LEAN)
def lipw(s, u): return smooth((u - lip(s) + 1.3) / 2.0)          # 0 on the wall, 1 on the edge and behind it
def big(s, u):                                                  # buttresses and gullies, metres out of the wall
    T = 1.0 * noise1(s, 9, 21) + .4 * noise1(s, 4.2, 22) + .9 * u / UT
    for s0, w, d in ((-31, 1.8, 2.0), (-15.5, 1.7, 2.2), (5.5, 2.1, 2.6), (23.5, 1.6, 2.0)): T = T - d * np.exp(-((s - s0 - .10 * (u - 8) - .5 * noise1(u, 5, int(60 + s0))) / w) ** 2) * smooth((u - 1.5) / 9)
    return T
def point(s, u, shift=1.0):
    """s: metres along the wall, u: metres up the profile (0 = under the ground). Same shapes. The edge steps back above the gullies."""
    h = height(s); L = UB + h / np.cos(LEAN); a0 = np.pi / 2 - LEAN; La = RR * a0
    t1 = np.minimum(u, L); r = t1 * np.sin(LEAN); z = t1 * np.cos(LEAN) - UB * np.cos(LEAN)
    k = np.clip((u - L) / La, 0, 1) * a0; r = r + RR * (np.sin(a0) - np.sin(a0 - k)); z = z + RR * (np.cos(a0 - k) - np.cos(a0))
    r = r + np.maximum(u - L - La, 0) - shift * lipw(s, u) * whole(s, L - .9); x, y = plan(s); e = .02; x1, y1 = plan(s + e); x0, y0 = plan(s - e); tx, ty = (x1 - x0), (y1 - y0); n = np.hypot(tx, ty)
    return np.stack([x - ty / n * r, y + tx / n * r, z], -1)
def frame(s, u):
    e = .02; a = point(s + e, u, 0) - point(s - e, u, 0); b = point(s, u + e, 0) - point(s, u - e, 0); a /= np.linalg.norm(a, axis=-1, keepdims=True); b /= np.linalg.norm(b, axis=-1, keepdims=True)
    n = np.cross(a, b); n /= np.linalg.norm(n, axis=-1, keepdims=True); return a, b, n          # n points out of the rock
LEDGES = ((4.6, .80, .50, 1), (8.9, 1.05, .65, 2), (12.7, .75, .45, 3))                         # height, step back, undercut, seed
def ledge(s, e): return e[0] + .03 * s + .6 * noise1(s, 9, 40 + e[3]) + .16 * noise1(s, 1.3, 50 + e[3]) + .06 * noise1(s, .4, 55 + e[3]) + UB
def whole(s, u):
    T = big(s, u)
    for e in LEDGES: T = T - e[1] * smooth((u - ledge(s, e)) / .3 + .5) + e[1] * u / UT
    return T
def rough(s, u):
    """What erosion leaves, moved block by block: buttresses, gullies, a step back at every ledge."""
    return whole(s, u) * (1 - lipw(s, u))
def under(s, u):
    """The soft layer under every ledge, washed out. Metres into the wall."""
    T = 0 * s
    for e in LEDGES: q = u - ledge(s, e); T = T + e[2] * smooth((q + 1.0) / .5) * smooth((.02 - q) / .12) * np.clip(.65 + .6 * noise1(s, 3.5, 70 + e[3]), .1, 1.4)
    return T * (1 - lipw(s, u))
def cuts(s, u): return np.min([np.abs(u - ledge(s, e)) for e in LEDGES], axis=0) < .16
