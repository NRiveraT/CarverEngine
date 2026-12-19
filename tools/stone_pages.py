"""Rebuild the three optional seamless Slate example maps using the standard library."""
import math
from pathlib import Path
import random
import struct
import zlib

SIZE = 512
ROOT = Path(__file__).resolve().parents[1] / 'assets' / 'textures'
rng = random.Random(73013)


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


def save(name, rows):
    ihdr = struct.pack('>IIBBBBB', SIZE, SIZE, 8, 2, 0, 0, 0)
    pixels = zlib.compress(b''.join(b'\0' + row for row in rows))
    data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) + chunk(b'IDAT', pixels) + chunk(b'IEND', b'')
    path = ROOT / ('slate_' + name + '.png')
    if not path.exists() or path.read_bytes() == data:
        path.write_bytes(data)
    else:
        raise FileExistsError(path)


def noise(n):
    table = [[rng.uniform(-1, 1) for _ in range(n)] for _ in range(n)]
    def sample(u, v):
        x, y = (u % 1) * n, (v % 1) * n
        i, j = int(x), int(y)
        a, b = x-i, y-j
        a, b = a*a*(3-2*a), b*b*(3-2*b)
        top, bottom = table[j], table[(j+1) % n]
        k = (i+1) % n
        return (1-b)*((1-a)*top[i]+a*top[k])+b*((1-a)*bottom[i]+a*bottom[k])
    return sample


bands = [noise(2**i) for i in range(2, 9)]
def height(x, y):
    u, v = x/SIZE, y/SIZE
    v += .036*bands[0](u, v) + .018*bands[1](u, v)
    return sum(field(u, v*2) * .61**octave for octave, field in enumerate(bands))


def rgb(*values):
    return bytes(max(0, min(255, round(i))) for i in values)


if __name__ == '__main__':
    ROOT.mkdir(exist_ok=True, parents=True)
    tiles = [[height(x, y) for x in range(SIZE)] for y in range(SIZE)]
    maps = {name: [] for name in ['base', 'normal', 'orm']}
    for y, row in enumerate(tiles):
        for rows in maps.values():
            rows.append(bytearray())
        for x, h in enumerate(row):
            dx = (row[x-1]-row[(x+1)%SIZE])*1.25
            dy = (tiles[y-1][x]-tiles[(y+1)%SIZE][x])*1.25
            scale = 127/math.sqrt(1+dx*dx+dy*dy)
            value = 125+34*h+13*abs(math.sin(8*h))
            maps['base'][-1].extend(rgb(value*.94, value*.98, value))
            maps['normal'][-1].extend(rgb(128+dx*scale,128+dy*scale,128+scale))
            maps['orm'][-1].extend(rgb(251+min(0, 40*h),192-27*h,0))
    for name, rows in maps.items():
        save(name, rows)
