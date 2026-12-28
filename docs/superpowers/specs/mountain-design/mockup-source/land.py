"""The solved land of the test program and its lines, in engine coordinates (x right, y up, z towards the viewer)."""
import struct, array, math
class Land:
    def __init__(s, file):
        f = open(file, 'rb'); h = struct.unpack('<4I4f', f.read(32)); s.n, s.dx = h[2], h[4]; s.a = array.array('f'); s.a.fromfile(f, s.n * s.n); s.half = (s.n - 1) * s.dx / 2
    def y(s, x, z):
        u = min(max((x + s.half) / s.dx, 0), s.n - 1.001); v = min(max((z + s.half) / s.dx, 0), s.n - 1.001); i, j = int(u), int(v); u -= i; v -= j; a, n = s.a, s.n
        return (a[j*n+i] * (1-u) + a[j*n+i+1] * u) * (1-v) + (a[j*n+n+i] * (1-u) + a[j*n+n+i+1] * u) * v
    def seen(s, eye, p):
        d = [p[k] - eye[k] for k in range(3)]; L = math.sqrt(sum(q*q for q in d)); m = int(L / 1.2)
        for k in range(1, m - 3):
            t = k / m; x, y, z = (eye[i] + d[i] * t for i in range(3))
            if abs(x) < s.half and abs(z) < s.half and s.y(x, z) > y + .4: return False
        return True
    def hit(s, eye, ray, far=700):
        t = 5
        while t < far:
            x, y, z = (eye[i] + ray[i] * t for i in range(3))
            if abs(x) < s.half and abs(z) < s.half and s.y(x, z) > y: return x, s.y(x, z), z
            t += .5
def curve(p, k=10):
    r = []; n = len(p)
    for i in range(n - 1):
        a, b, c, d = p[max(0, i-1)], p[i], p[i+1], p[min(n-1, i+2)]
        for q in range(k):
            t = q / k; r.append(tuple(.5*(2*b[e] + (c[e]-a[e])*t + (2*a[e]-5*b[e]+4*c[e]-d[e])*t*t + (3*b[e]-a[e]-3*c[e]+d[e])*t**3) for e in (0, 1)))
    return r + [tuple(p[-1][:2])]
def scene(file):
    out = []
    for l in open(file):
        w = l.split('#')[0].split()
        if not w: continue
        v = [float(q) for q in w[1:]]; k = 1 if w[0] == 'road' else 0
        if w[0] in ('crest', 'river', 'road', 'flat'): out.append((w[0], v[:k], [(v[i]-256, v[i+1]-256, v[i+2]) for i in range(k, len(v)-2, 3)], v))
        else: out.append((w[0], v, [], v))
    return out
