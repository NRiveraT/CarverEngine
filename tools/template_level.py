"""Writes levels/Template.scene.json and levels/Template.carver.json, the test yard that File > New level... begins with, and its two
pictures in assets/textures/yard. Run from the project folder: python tools/template_level.py
Everything in it is made of the ordinary things of the editor: blocks, cuts, a water, a piece of land, a tunnel. So whoever changes and
saves the level Template in the editor changes what new levels begin with. This script then no longer has the newest version."""
import json
import math
import os
import struct
import zlib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
PICTURES = os.path.join(ROOT, 'assets', 'textures', 'yard')


# ---- Pictures -------------------------------------------------------------------------------------------------------------------------
def png(name, side, rows):
    """rows: one bytes object of 3 * side per line."""
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    os.makedirs(PICTURES, exist_ok=True)
    with open(os.path.join(PICTURES, name), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', side, side, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(b''.join(b'\0' + r for r in rows), 9)) + chunk(b'IEND', b''))


def grid(side=512):
    """2 x 2 fields with a line around each. The materials say how large a field is and give it a colour."""
    field, line = side // 2, 5.0  # the line in pixels, half of it on each side of the border
    light, dark, mark = 255, 240, 176

    def on_line(i):
        d = min(i % field + 0.5, field - i % field - 0.5)
        return max(0.0, min(1.0, line / 2 - d + 0.5))
    lines = [on_line(i) for i in range(side)]
    rows = []
    for y in range(side):
        row = bytearray()
        for x in range(side):
            a = 1 - (1 - lines[x]) * (1 - lines[y])
            v = light if (x // field + y // field) % 2 == 0 else dark
            row += bytes([round(v + (mark - v) * a)]) * 3
        rows.append(bytes(row))
    png('grid.png', side, rows)


def arc(cx, cy, rx, ry, start, end, steps=20):
    """Points of an arc, degrees against the clock, 0 is to the right."""
    return [(cx + rx * math.cos(math.radians(start + (end - start) * i / steps)), cy + ry * math.sin(math.radians(start + (end - start) * i / steps)))
            for i in range(steps + 1)]


# Every letter as lines in a field 1 high: width, lines. Drawn by this script so that no font is needed.
LETTERS = {
    '0': (0.58, [arc(0.29, 0.7, 0.24, 0.24, 0, 180) + arc(0.29, 0.3, 0.24, 0.24, 180, 360) + [(0.53, 0.7)]]),
    '1': (0.36, [[(0.03, 0.74), (0.23, 0.94), (0.23, 0.06)]]),
    '2': (0.58, [arc(0.29, 0.69, 0.24, 0.25, 165, -35) + [(0.05, 0.06), (0.54, 0.06)]]),
    '3': (0.58, [arc(0.28, 0.72, 0.22, 0.22, 150, -90) + arc(0.28, 0.28, 0.25, 0.22, 90, -150)]),
    '4': (0.62, [[(0.4, 0.06), (0.4, 0.94), (0.04, 0.28), (0.58, 0.28)]]),
    'c': (0.5, [arc(0.27, 0.3, 0.22, 0.24, 48, 312)]),
    'm': (0.84, [[(0.07, 0.06), (0.07, 0.54)], arc(0.245, 0.36, 0.175, 0.18, 180, 0) + [(0.42, 0.06)], arc(0.595, 0.36, 0.175, 0.18, 180, 0) + [(0.77, 0.06)]]),
    '\u00b0': (0.34, [arc(0.17, 0.8, 0.13, 0.13, 0, 360)]),
    ' ': (0.3, []),
}
SIGNS = [('20', 'cm'), ('30', 'cm'), ('40', 'cm'), ('1', 'm'), ('2', 'm'), ('20\u00b0', ''), ('30\u00b0', '')]


def signs(cell=256, across=4):
    """One picture with all signs of the yard, `across` x `across` of them."""
    side = cell * across
    back, ink = (30, 38, 46), (244, 241, 234)
    cover = [bytearray(side) for _ in range(side)]

    def write(words, left, base, size, thick):
        """base: the line the letters stand on. size: height of a digit, in pixels, y downwards."""
        for letter in words:
            width, lines = LETTERS[letter]
            for points in lines:
                for (ax, ay), (bx, by) in zip(points, points[1:]):
                    ax, bx, ay, by = left + ax * size, left + bx * size, base - ay * size, base - by * size
                    dx, dy = bx - ax, by - ay
                    length = dx * dx + dy * dy or 1e-9
                    for y in range(int(min(ay, by) - thick - 1), int(max(ay, by) + thick + 2)):
                        for x in range(int(min(ax, bx) - thick - 1), int(max(ax, bx) + thick + 2)):
                            t = max(0.0, min(1.0, ((x + 0.5 - ax) * dx + (y + 0.5 - ay) * dy) / length))
                            d = math.hypot(x + 0.5 - ax - t * dx, y + 0.5 - ay - t * dy)
                            v = round(255 * max(0.0, min(1.0, thick + 0.5 - d)))
                            if v > cover[y][x]:
                                cover[y][x] = v
            left += width * size + thick * 1.1

    def wide(words, size, thick):
        return sum(LETTERS[a][0] * size + thick * 1.1 for a in words)

    for i, (number, unit) in enumerate(SIGNS):  # the unit stands below its number
        x, y = (i % across) * cell, (i // across) * cell
        for words, size, thick, base in ((number, 0.46, 0.036, 0.62 if unit else 0.73), (unit, 0.26, 0.022, 0.88)):
            write(words, x + cell / 2 - wide(words, size * cell, thick * cell) / 2, y + base * cell, size * cell, thick * cell)
    rows = []
    for line in cover:
        row = bytearray()
        for a in line:
            row += bytes(round(b + (i - b) * a / 255) for b, i in zip(back, ink))
        rows.append(bytes(row))
    png('signs.png', side, rows)


# ---- The level ------------------------------------------------------------------------------------------------------------------------
objects, folders, actors, materials, shapes = [], [], [], [], []
number, order, station = [0], [0], ['']


def new_id():
    number[0] += 1
    return number[0]


def new_order():
    """The place in the one order of rock and blocks: a cut takes away from what was there before it."""
    order[0] += 1
    return order[0]


def material(name, colour, picture='', tiles=1.0, **more):
    materials.append({'name': name, 'assetId': 'yard-' + name.lower().replace(' ', '-'), 'baseColor': {'rgb': list(colour)}, 'baseMap': picture, 'tilesPerMeter': tiles,
                      'roughness': 0.85, 'macroVariation': 0.0, **more})
    return name


def block(name, at, size, look, turn=(0, 0, 0), **more):
    """What the tool Block builds. at: the middle, size: whole metres along x, y and z."""
    thing = {'id': new_id(), 'name': name, 'brushType': 'Additive', 'shape': 'Box', 'collides': True, 'material': look, 'albedo': {'rgb': [0.6, 0.6, 0.6]},
             'order': new_order(), 'cut': {'scope': 'Buildings', 'target': 0, 'inherit': True, 'material': ''},
             'transform': {'position': [round(v, 4) for v in at], 'rotationDeg': list(turn), 'scale': [round(v, 4) for v in size]}, **more}
    objects.append(thing)
    if station[0]:
        folders.append((thing['id'], station[0]))
    return thing


def standing(name, x, z, wide, deep, top, look, below=0.0, **more):
    return block(name, (x, (top + below) / 2, z), (wide, top - below, deep), look, **more)


def ramp(name, x, z, wide, high, degrees, look):
    """Goes down from z towards -z. Returns where it ends."""
    run = high / math.tan(math.radians(degrees))
    block(name, (x, high / 2, z - run / 2), (run, high, wide), look, (0, -90, 0),
          profile={'kind': 'Wedge', 'points': [[-0.5, -0.5], [0.5, -0.5], [0.5, 0.5]]})
    return z - run


def sign(words, x, z, height=0.0):
    """Lies on the ground, to be read by who walks towards -z."""
    index = [''.join(s) for s in SIGNS].index(words.replace(' ', ''))
    name = 'Sign ' + words
    if not any(m['name'] == name for m in materials):
        material(name, (1, 1, 1), 'yard/signs.png', 0.25, projection='Primitive', offsetU=(index % 4) / 4, offsetV=(index // 4) / 4)
    block(name, (x, height + 0.004, z), (0.9, 0.008, 0.9), name, brushType='Standalone', collides=False)


def actor(asset, x, y, z, turn=0):
    actors.append({'id': new_id(), 'name': '%s %d' % (asset.replace('Lab ', '').capitalize(), sum(a['asset'] == asset for a in actors) + 1), 'asset': asset, 'mobility': 'Movable',
                   'transform': {'position': [x, y, z], 'rotationDeg': [0, turn, 0], 'scale': [1, 1, 1]}})
    folders.append((actors[-1]['id'], station[0], 'Actor'))


def level():
    floor = material('Grid floor', (0.30, 0.31, 0.32), 'yard/grid.png', 0.5)
    pale = material('Grid blocks', (0.58, 0.56, 0.52), 'yard/grid.png', 0.5)
    warm = material('Grid ramps', (0.70, 0.27, 0.07), 'yard/grid.png', 0.5)
    tiles = material('Pool tiles', (0.42, 0.62, 0.64), 'yard/grid.png', 2.0, roughness=0.35)
    concrete = material('Concrete', (0.44, 0.43, 0.41))
    rock = material('Yard rock', (0.66, 0.76, 0.84), 'locker/cliff_side_diff_1k.jpg', 0.12, normalMap='locker/cliff_side_nor_dx_1k.jpg', ormMap='locker/cliff_side_ormh_1k.png',
                    ormHeight=True, projection='Triplanar', normalStrength=1.1, occlusionStrength=0.83, reliefCm=6.0, rotationDeg=3.5, macroVariation=0.2, roughness=0.9)

    station[0] = 'Ground'
    block('Floor', (0, -1.5, 0), (40, 3, 40), floor)

    # Three stairs side by side to one deck of 1.2 m, a gap, a second deck, two ramps down.
    station[0] = 'Steps, gap and ramps'
    high, left, front = 1.2, -9.5, 2.5  # the middle of the decks and where the first one begins
    for x, rise, going in ((left - 3.05, 0.2, 0.4), (left, 0.3, 0.5), (left + 3.05, 0.4, 0.6)):
        count = round(high / rise) - 1
        for i in range(count):
            standing('Step %d cm, %d' % (round(rise * 100), i + 1), x, front + going * (count - i - 0.5), 2.6, going, rise * (i + 1), pale)
        sign('%d cm' % round(rise * 100), x, front + going * count + 0.75)
    standing('Deck before the gap', left, front - 1.5, 8.7, 3, high, pale)
    sign('2 m', left, front - 2.35, high)
    standing('Deck after the gap', left, front - 6.25, 8.7, 2.5, high, pale)
    for x, degrees in ((left - 2.275, 20), (left + 2.275, 30)):
        ramp('Ramp of %d degrees' % degrees, x, front - 7.5, 4.15, high, degrees, warm)
        sign('%d\u00b0' % degrees, x, front - 6.8, high)

    station[0] = 'Things to push'
    for i in range(3):
        actor('Lab light box', 4.6 + 0.56 * i, 0.251, 5.2)
    for i in range(2):
        actor('Lab light box', 4.88 + 0.56 * i, 0.752, 5.2)
    actor('Lab light box', 5.16, 1.253, 5.2)
    actor('Lab heavy box', 7.6, 0.401, 4.9, 12)
    actor('Lab ball', 9.0, 0.31, 5.6)

    station[0] = 'Wall'
    standing('Wall of 1 m', 8, 0.5, 5, 0.3, 1.0, pale)
    sign('1 m', 8, 1.35)

    # A cut in the floor and steps that lead out of it.
    station[0] = 'Pool'
    x, z = 15, -5.5
    block('Pool cut', (x, -1.0, z), (7, 2.0, 7), tiles, brushType='Subtractive', cut={'scope': 'Buildings', 'target': 0, 'inherit': False, 'material': ''})
    for i in range(6):
        upper = -0.3 * (i + 1)
        standing('Pool step %d' % (i + 1), x, z + 3.5 - 0.4 * (i + 0.5), 7, 0.4, upper, tiles, -2.0)
    actor('Lab light box', x + 1.8, 0.1, z - 1.6, 25)

    # Rock with a tunnel. One cut goes through the rock and through the two portals.
    station[0] = 'Rock'
    x, z, top = 3, -12, 4.8
    outline = [(-6.2, 2.4), (-6.9, -0.8), (-4.6, -3.4), (-0.6, -3.9), (3.4, -3.5), (5.9, -1.6), (6.3, 1.4), (4.4, 3.3), (1.0, 3.0), (-2.8, 3.4)]
    shapes.append({'id': 1, 'name': 'Rock', 'mode': 'Fill', 'floorCut': False, 'blend': 0.12, 'exact': True, 'pos': [x, top, z], 'closedPath': True, 'order': new_order(),
                   'pathPoints': [[a, 0, b] for a, b in outline], 'primitives': [],
                   'terrain': {'kind': 'Landmass', 'depth': top + 0.8, 'skirt': 0.7, 'noise': 0, 'set': {'pattern': 'Ledges', 'depth': 1.0, 'size': 2.4, 'tilt': 6}}})
    for name, side in (('Portal in front', 3.4), ('Portal behind', -3.6)):
        standing(name, x, z + side, 4.4, 1.0, 3.6, concrete)
    shapes.append({'id': 2, 'name': 'Tunnel', 'mode': 'Carve', 'floorCut': False, 'blend': 0, 'exact': True, 'pos': [x, 0, z], 'order': new_order(),
                   'cut': {'scope': 'Everything', 'target': 0, 'inherit': True, 'material': ''},
                   'primitives': [{'kind': 'Box', 'op': 'Union', 'smooth': 0, 'pos': [0, 0.8, 0], 'size': [1.3, 0.8, 6]},
                                  {'kind': 'Cylinder', 'op': 'Union', 'smooth': 0, 'pos': [0, 1.6, 0], 'rotationDeg': [90, 0, 0], 'size': [1.3, 6, 1.3]}]})
    return rock


def write(rock):
    render = {'sun': {'azimuthDeg': -38.0, 'elevationDeg': 40.0, 'sunColor': {'rgb': [1.0, 0.93, 0.82]}, 'sunIntensity': 2.4,
                      'skyTop': {'rgb': [0.15, 0.32, 0.62]}, 'skyHorizon': {'rgb': [0.64, 0.75, 0.87]}, 'ground': {'rgb': [0.42, 0.46, 0.50]}},
              'ambient': 0.8, 'exposure': 0.62, 'lightingMode': 'Approximate', 'autoBakeProbes': False, 'autoReflections': False, 'hybridLighting': False,
              'skyAmbientFloor': 0.4, 'sunShadows': True, 'volumetricFog': False, 'fogDensity': 0.0,
              'water': {'windDeg': 20, 'bodies': [{'id': 1, 'name': 'Pool', 'enabled': True, 'position': [15, -0.15, -5.5], 'turnDeg': 0, 'size': [7, 7], 'waveHeight': 0.012,
                                                   'waveLength': 0, 'choppiness': 1, 'clarity': 9, 'color': {'rgb': [0.012, 0.08, 0.085]}, 'foam': 1}]}}
    links = [{'key': {'kind': (f + ('Object',))[2], 'id': f[0]}, 'parent': {'kind': 'None', 'id': 0}, 'group': 0, 'folder': f[1]} for f in folders]
    scene = {'objects': objects, 'organization': links, 'actors': actors, 'lights': [], 'playerStart': [0, 0.02, 11], 'playerActor': 'carver', 'nextId': number[0] + 1,
             'materials': {'entries': materials, 'rock': rock}, 'render': render}
    layout = {'version': 4, 'background': 'Empty', 'orderedShapes': True, 'nextId': len(shapes) + 1, 'shapes': shapes, 'chambers': [], 'passages': []}
    for ending, data in (('scene', scene), ('carver', layout)):
        path = os.path.join(ROOT, 'levels', 'Template.%s.json' % ending)
        with open(path, 'w', encoding='utf8', newline='\n') as f:
            json.dump(data, f, indent=1)
            f.write('\n')
        print(os.path.normpath(path))


if __name__ == '__main__':
    grid()
    signs()
    write(level())
