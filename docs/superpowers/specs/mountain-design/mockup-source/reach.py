"""reach.py before.land whole.land limited.land out.png : the land from above, with everything that moved after one crest point was dragged 10 m"""
import sys, math, struct, zlib
sys.dont_write_bytecode = True
from land import Land
A, B, C = (Land(p) for p in sys.argv[1:4]); n = A.n; st = 1; gap = 40; W, H = 2*n + gap, n
def tile(o):
    rows = []; moved = [0, 0]
    for j in range(n):
        r = bytearray(); a = A.a
        for i in range(n):
            k = j*n + i; g = a[k + (i < n-1)] - a[k - (i > 0)]; h = a[k + n*(j < n-1)] - a[k - n*(j > 0)]; nx, nz, ny = -g, -h, 2*A.dx; q = math.sqrt(nx*nx + ny*ny + nz*nz); s = max(0, (nx*-.55 + ny*.62 + nz*-.55) / q); v = 40 + 185*s
            d = abs(o.a[k] - a[k]); moved[0] += d > .1; moved[1] += d > 1; c = (v*.92, v*.96, v)
            t = min(1, max(0, (math.log10(d + 1e-9) + 1) / 1.6)); t = .30 + .60*t if d > .1 else 0
            r += bytes(int(c[e]*(1-t) + (240, 150 - 90*t, 40)[e]*t) for e in range(3))
        rows.append(r)
    print([round(100*m/n/n, 1) for m in moved]); return rows
l, r = tile(B), tile(C); raw = b''.join(b'\0' + bytes(p) + b'\x16\x18\x1b'*gap + bytes(q) for p, q in zip(l, r))
ch = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d)); open(sys.argv[4], 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))
