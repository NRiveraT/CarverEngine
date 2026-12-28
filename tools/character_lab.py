"""Writes levels/CharacterLab.scene.json: one place to try out everything persons can do, station after station along a road.
Run from the project folder: python tools/character_lab.py [PLAYER] [--shown N]
PLAYER is a file of assets/people, N how many moves of the library are shown by people at once (all if left out).
The signs are drawn by tools/character_lab_signs.py and have to be drawn again only when a text here changes."""
import json
import math
import os
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
ROW = 10  # people in one row of the show field

SIGNS = [
    (1, 'Walk and turn', ['W A S D walk, Shift run, Alt sprint, mouse looks', 'Lines every metre, rings to walk around']),
    (2, 'Stairs and slopes', ['Slopes of 15, 30, 45 and 60 degrees, stairs behind', 'Single steps of 20, 40, 60 and 100 cm']),
    (3, 'Jumps', ['Gaps of 1 to 4 m, the longest with Shift or Alt held', '5 m only with more jump or speed: try F2']),
    (4, 'Crouch', ['Ctrl or C', 'Beams at 1.45 m, a tunnel of 1.35 m']),
    (5, 'Push', ['Walk against the boxes and the ball', 'Light 8 kg, heavy 60 kg, ball 5 kg']),
    (6, 'Sit and lean', ['Chairs, a bench, a low wall, a house wall']),
    (7, 'All moves', ['Each of these people plays one move of the library', 'Its name is on the board at the feet']),
    (8, 'Street', ['People who walk, look and wave']),
    (9, 'Crowd', ['Many people at once']),
    (10, 'Stage', ['Ready people side by side']),
    (11, 'Water', ['0.3 m, 1 m and 2.5 m deep. Space up, Ctrl or C down', 'Steps lead out, or swim against the edge']),
]


def moves():
    """Name of every move in the library, in the order of the window People."""
    with open(os.path.join(root, 'assets', 'moves', 'library.json'), encoding='utf8') as f:
        return [m['name'] for m in json.load(f)['moves']]


BOARDS = {'moves_%d' % i: names for i, names in enumerate([moves()[n:n + ROW] for n in range(0, len(moves()), ROW)])}
for _names in BOARDS.values():
    _names += [''] * (ROW - len(_names))


def person_id(file):
    """The number a level knows a person by (PersonId in src/game/Person.cpp): FNV-1a, 64 bit."""
    value = 14695981039346656037
    for byte in ('person/' + file).encode():
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return str(value)


def write(player, shown):
    objects, folders, actors, materials = [], [], [], []
    number = [0]
    station = ['']

    def add(thing):
        number[0] += 1
        thing['id'] = number[0]
        return thing

    def box(name, at, size, colour, turn=(0, 0, 0), **more):
        thing = add({'name': name, 'brushType': 'Standalone', 'collides': True, 'albedo': {'rgb': list(colour)},
                     'transform': {'position': [round(v, 4) for v in at], 'rotationDeg': list(turn), 'scale': [round(v, 4) for v in size]}})
        thing.update(more)
        objects.append(thing)
        if station[0]:
            folders.append((thing['id'], station[0]))
        return thing

    def block(name, x, z, wide, deep, high, colour, below=0.0):
        """A box that stands on the ground: middle x and z, height of its top."""
        return box(name, (x, (high + below) / 2, z), (wide, high - below, deep), colour)

    def picture(name, file):
        """A material that shows one picture on every side of a box."""
        materials.append({'name': name, 'assetId': 'lab-' + os.path.splitext(os.path.basename(file))[0], 'baseColor': {'rgb': [1, 1, 1]}, 'baseMap': file,
                          'projection': 'Primitive', 'tilesPerMeter': 1.0, 'roughness': 0.8, 'macroVariation': 0.0})
        return name

    def sign(n, x, z, turn):
        """2.4 m wide at eye height, on two posts, seen by who comes along the road."""
        name = picture('Lab / sign %d' % n, 'lab/sign_%d.png' % n)
        a = math.radians(turn)
        box('Sign %d' % n, (x, 1.75, z), (2.4, 1.2, 0.06), (1, 1, 1), (0, turn, 0), material=name)
        for side in (-1, 1):
            box('Post', (x + side * 1.05 * math.cos(a), 0.6, z - side * 1.05 * math.sin(a)), (0.08, 1.2, 0.08), POST, (0, turn, 0))

    def stairs(name, x, z, wide, steps, colour, way=-1, rise=0.18, going=0.3):
        """Up along z; way says in which direction. Returns the z of the last edge."""
        for i in range(steps):
            block('%s step %d' % (name, i + 1), x, z + way * going * (i + 0.5), wide, going, rise * (i + 1), colour)
        return z + way * going * steps

    FLOOR, ROAD, STONE, CLAY = (0.36, 0.37, 0.36), (0.25, 0.26, 0.27), (0.5, 0.49, 0.46), (0.55, 0.3, 0.2)
    BLUE, PLASTER, WOOD, POST, LINE = (0.16, 0.27, 0.38), (0.66, 0.62, 0.54), (0.38, 0.25, 0.14), (0.12, 0.13, 0.14), (0.78, 0.75, 0.68)

    # The ground, with a hole for the pool: x -29 to -11, z 12 to 26.
    station[0] = 'Ground'
    box('Ground ahead', (0, -0.5, -74), (76, 1, 172), FLOOR)
    box('Ground right of the pool', (13.5, -0.5, 20), (49, 1, 16), FLOOR)
    box('Ground left of the pool', (-33.5, -0.5, 20), (9, 1, 16), FLOOR)
    box('Ground behind the pool', (-20, -0.5, 27), (18, 1, 2), FLOOR)
    box('Road', (0, 0.003, -72), (5, 0.006, 160), ROAD)
    for i in range(161):
        if i % 5 == 0:
            box('Metre %d' % i, (0, 0.008, 8 - i), (5, 0.006, 0.08), LINE)
        else:
            box('Metre %d' % i, (0, 0.008, 8 - i), (1.2, 0.006, 0.03), LINE)

    station[0] = '01 Walk and turn'
    sign(1, -4.6, 0, 25)
    for radius in (1.5, 3.0):
        count = int(radius * 12)
        for i in range(count):
            a = 2 * math.pi * i / count
            box('Ring %.1f m, %d' % (radius, i + 1), (-11 + radius * math.cos(a), 0.004, -4 + radius * math.sin(a)), (0.05, 0.008, 0.3), LINE, (0, round(-math.degrees(a), 2), 0))
    for i in range(4):
        block('Height %.1f m' % (0.5 * (i + 1)), -6.2, 1.5, 0.14, 0.14, 0.5 * (i + 1), LINE if i % 2 else (0.7, 0.16, 0.1), 0.5 * i)

    station[0] = '02 Stairs and slopes'
    sign(2, 4.6, -4, -25)
    high = 1.98
    block('Deck', 13, -21, 14, 4, high, CLAY)
    for i, slope in enumerate((15, 30, 45, 60)):
        a = math.radians(slope)
        length, x, thick = high / math.sin(a), 7.5 + 3.5 * i, 0.3
        # The upper side ends exactly at the edge of the deck.
        middle = (high / 2 - thick / 2 * math.cos(a), -19 + high / math.tan(a) / 2 - thick / 2 * math.sin(a))
        box('Slope %d degrees' % slope, (x, middle[0], middle[1]), (3, thick, length), STONE, (slope, 0, 0))
    stairs('Stairs', 9, -23 - 11 * 0.3, 4, 11, STONE, way=1)
    stairs('Steep stairs', 16, -23 - 9 * 0.22, 4, 9, STONE, way=1, rise=0.22, going=0.22)
    for i, step in enumerate((0.2, 0.4, 0.6, 1.0)):
        block('Step of %d cm' % round(step * 100), 23, -5 - 3 * i, 3, 2, step, CLAY)

    station[0] = '03 Jumps'
    sign(3, -4.6, -16, 25)
    z = stairs('Start', -9, -18, 3, 6, STONE)
    for i, gap in enumerate((1, 2, 3, 4, 5, 0)):
        block('Platform %d' % (i + 1), -9, z - 2.5, 3, 5, 1.08, CLAY)
        z -= 5 + gap
    x = -15
    for tower in (2.0, 3.4, 5.0):
        steps = round(tower / 0.2)
        end = stairs('Tower %.1f m' % tower, x, -20, 2, steps, STONE, rise=tower / steps, going=0.28)
        block('Tower %.1f m' % tower, x, end - 1.5, 2, 3, tower, CLAY)
        x -= 4

    station[0] = '04 Crouch'
    sign(4, 4.6, -32, -25)
    for i in range(3):
        z = -35 - 2.4 * i
        box('Beam %d' % (i + 1), (9, 1.6, z), (3, 0.3, 0.4), CLAY)
        for side in (-1, 1):
            block('Beam post', 9 + side * 1.6, z, 0.2, 0.4, 1.75, CLAY)
    box('Low tunnel roof', (14.5, 1.45, -38), (2.2, 0.2, 8), BLUE)
    for side in (-1, 1):
        block('Low tunnel wall', 14.5 + side * 1.0, -38, 0.2, 8, 1.35, BLUE)
    box('High tunnel roof', (20, 2.7, -38), (2.7, 0.2, 10), BLUE)
    for side in (-1, 1):
        block('High tunnel wall', 20 + side * 1.2, -38, 0.3, 10, 2.6, BLUE)

    station[0] = '05 Push'
    sign(5, 4.6, -48, -25)

    def actor(asset, x, y, z, turn=0):
        thing = add({'name': '%s %d' % (asset, sum(a['asset'] == asset for a in actors) + 1), 'asset': asset, 'mobility': 'Movable',
                     'transform': {'position': [x, y, z], 'rotationDeg': [0, turn, 0], 'scale': [1, 1, 1]}})
        actors.append(thing)

    for i in range(6):
        actor('Lab light box', 8 + 1.0 * (i % 3), 0.26 + 0.52 * (i // 3), -53, 0)
    for i in range(3):
        actor('Lab heavy box', 13 + 1.6 * i, 0.41, -53)
    actor('Lab ball', 19, 0.31, -53)
    actor('Lab ball', 20, 0.31, -52)
    block('Table', 24, -53, 2, 0.8, 0.8, WOOD, 0.74)
    for side in (-1, 1):
        for front in (-1, 1):
            block('Table leg', 24 + side * 0.92, -53 + front * 0.32, 0.08, 0.08, 0.74, WOOD)
    for i in range(3):
        actor('Lab cup', 23.4 + 0.5 * i, 0.9, -53)

    station[0] = '06 Sit and lean'
    sign(6, -4.6, -56, 25)

    def chair(name, x, z, wide=0.46):
        block(name + ' seat', x, z, wide, 0.46, 0.46, WOOD, 0.41)
        box(name + ' back', (x, 0.72, z - 0.21), (wide, 0.5, 0.04), WOOD)
        for side in (-1, 1):
            for front in (-1, 1):
                block(name + ' leg', x + side * (wide / 2 - 0.03), z + front * 0.2, 0.05, 0.05, 0.41, WOOD)

    for i in range(3):
        chair('Chair %d' % (i + 1), -8 - 1.4 * i, -60)
    chair('Bench', -14, -60, 1.8)
    block('Low wall', -18.5, -60, 4, 0.4, 0.5, STONE)
    block('House wall', -14, -64, 14, 0.3, 3.2, PLASTER)

    station[0] = '07 All moves'
    sign(7, 4.6, -64, -25)
    names = moves()
    cast = ['builder', 'medic', 'farmer', 'teacher']
    for i, name in enumerate(names):
        row, place = divmod(i, ROW)
        x, z = 8 + 2.2 * place, -69 - 3.4 * row
        block('Pad ' + name, x, z, 1.7, 1.7, 0.05, STONE)
        if place == 0:
            board = picture('Lab / names %d' % row, 'lab/moves_%d.png' % row)
            wide = 2.2 * ROW
            box('Names %d' % (row + 1), (8 + 2.2 * (ROW - 1) / 2, 0.36, z + 1.25), (wide, wide * 64 / 2048, 0.04), (1, 1, 1), (-35, 0, 0), collides=False,
                material=board)
        if i < shown:
            who = cast[i % len(cast)]
            box('Move ' + name, (x, 0.05, z), (1, 1, 1), (1, 1, 1), collides=False, model=who.capitalize(), modelId=person_id(who), mobility='Movable',
                autoClip=False, playback={'clip': name, 'loop': True, 'speed': 1.0})

    station[0] = '08 Street'
    sign(8, -4.6, -72, 25)
    for i in range(4):
        block('House %d' % (i + 1), -22, -79 - 9 * i, 8, 8, 5 + 1.2 * (i % 3), (PLASTER, CLAY, BLUE, STONE)[i])
        block('Door %d' % (i + 1), -17.98, -79 - 9 * i, 0.06, 1.0, 2.1, WOOD)
    box('Pavement', (-16, 0.06, -92.5), (4, 0.12, 37), STONE)

    station[0] = '09 Crowd'
    sign(9, 4.6, -104, -25)
    box('Crowd square', (19, 0.004, -119), (24, 0.008, 24), STONE)

    station[0] = '10 Stage'
    sign(10, -4.6, -130, 25)
    for i in range(3):
        block('Stage step %d' % (i + 1), 0, -142 - 0.4 * i - 4, 22 - 0.8 * i, 8, 0.18 * (i + 1), CLAY)
    block('Stage wall', 0, -151.2, 22, 0.3, 4, BLUE)

    station[0] = '11 Water'
    sign(11, -8.5, 13.2, 60)
    TILE = (0.45, 0.58, 0.6)
    box('Pool wall right', (-10.9, -1.5, 19), (0.2, 3, 14.4), TILE)
    box('Pool wall left', (-29.1, -1.5, 19), (0.2, 3, 14.4), TILE)
    box('Pool wall near', (-20, -1.5, 11.9), (18.4, 3, 0.2), TILE)
    box('Pool wall far', (-20, -1.5, 26.1), (18.4, 3, 0.2), TILE)
    for name, x, wide, floor in (('Shallow', -13, 4, -0.4), ('Middle', -17.5, 5, -1.1), ('Deep', -24.5, 9, -2.6)):
        box(name + ' end', (x, floor - 0.25, 19), (wide, 0.5, 14), TILE)
    box('Slope between shallow and middle', (-15.6, -0.86, 19), (1.8, 0.2, 14), TILE, (0, 0, 22))
    box('Pool step at the shallow end', (-11.25, -0.3, 19), (0.5, 0.2, 14), TILE)
    for i in range(12):  # out of the deep water again
        upper = -0.2 * (i + 1)
        box('Pool step %d' % (i + 1), (-24.5, (upper - 2.6) / 2, 12.15 + 0.3 * i), (3, 2.6 + upper, 0.3), TILE)
    for i in range(3):
        actor('Lab light box', -27.5 + 1.1 * i, 0.3, 24.5, 20 * i)
    actor('Lab heavy box', -23.5, 0.5, 24)
    actor('Lab wet box', -21.8, 0.3, 24.5)
    actor('Lab stone box', -21.8, 0.3, 22.8)
    actor('Lab ball', -27.5, 0.4, 22.8)
    actor('Lab raft', -25, 0.2, 21.5, 15)
    # Opens while somebody is in the water.
    for side in (-1, 1):
        block('Water gate post', -13 + side * 1.35, 27.6, 0.3, 0.4, 2.4, CLAY)
    actor('Lab water gate', -13, 1.1, 27.6)

    def part(name, shape, size, colour, mass, **more):
        return {'type': 'MeshPart', 'componentId': 771000000 + sum(map(ord, name)), 'name': name, 'shape': shape, 'offset': [0, 0, 0], 'scale': size, 'albedo': {'rgb': colour},
                'mobility': 'Movable', 'collisionBox': True, 'simulatePhysics': True, 'massKg': mass, **more}

    things = {
        'Lab light box': part('Box', 'Box', [0.5, 0.5, 0.5], [0.72, 0.5, 0.26], 8, friction=0.5),
        'Lab heavy box': part('Box', 'Box', [0.8, 0.8, 0.8], [0.32, 0.36, 0.42], 60, friction=0.6),
        'Lab ball': part('Ball', 'Sphere', [0.6, 0.6, 0.6], [0.75, 0.2, 0.12], 5, roundCollision=True, restitution=0.5, angularDamping=0.3),
        'Lab wet box': part('Box', 'Box', [0.5, 0.5, 0.5], [0.35, 0.22, 0.12], 110, friction=0.5),
        'Lab stone box': part('Box', 'Box', [0.5, 0.5, 0.5], [0.5, 0.5, 0.48], 300, friction=0.7),
        'Lab raft': part('Raft', 'Box', [2.2, 0.35, 2.2], [0.62, 0.42, 0.2], 420, friction=0.8),
        'Lab water gate': {**part('Gate', 'Box', [2.4, 2.2, 0.14], [0.2, 0.42, 0.55], 1), 'simulatePhysics': False},
        'Lab cup': part('Cup', 'Cylinder', [0.09, 0.12, 0.09], [0.85, 0.85, 0.8], 0.4, friction=0.7),
    }
    def node(op, x, y, **more):
        return {'op': op, 'definitionNode': 0, 'x': x, 'y': y, **more}

    def wire(a, b, pin):
        return {'from': a, 'to': b, 'pin': pin, 'signal': 0, 'fields': 511}

    boards = {'Lab water gate': {'behaviors': [{
        'name': 'Open while the player is in water',
        'nodes': [node('EnterWater', 20, 30, binding='Player'), node('LeaveWater', 20, 190, binding='Player'), node('Tween', 270, 30, value=1.2, easing=1),
                  node('Interpolate', 500, 220, end={'position': [0, 2.3, 0], 'rotationDeg': [0, 0, 0], 'scale': [1, 1, 1]}), node('ApplyPose', 740, 30)],
        'wires': [wire(0, 2, 0), wire(1, 2, 1), wire(2, 4, 2), wire(2, 3, 0), wire(3, 4, 0)]}]}}
    for name, only in things.items():
        path = os.path.join(root, 'assets', name.lower().replace(' ', '_') + '.actor.json')
        with open(path, 'w', encoding='utf8', newline='\n') as f:
            asset = {'version': 1, 'name': name, 'kind': 'Object', 'category': 'Character lab', 'components': [only]}
            if name in boards:
                asset['logic'] = boards[name]
            json.dump(asset, f, indent=1)

    models = [{'assetId': person_id(who), 'name': who.capitalize(), 'revision': '0', 'scale': 1.0, 'slots': [], 'source': 'assets/people/%s/%s.glb' % (who, who)}
              for who in cast] if shown else []
    links = [{'key': {'kind': 'Object', 'id': i}, 'parent': {'kind': 'None', 'id': 0}, 'group': 0, 'folder': folder} for i, folder in folders]
    pool = {'id': 1, 'name': 'Pool', 'enabled': True, 'position': [-20, -0.1, 19], 'turnDeg': 0, 'size': [18, 14], 'waveHeight': 0.012, 'waveLength': 0, 'choppiness': 1,
            'clarity': 9, 'color': {'rgb': [0.012, 0.08, 0.085]}, 'foam': 1}
    scene = {'objects': objects, 'organization': links, 'actors': actors, 'lights': [], 'models': models, 'materials': {'entries': materials},
             'playerStart': [0, 0.05, 6], 'playerActor': player, 'nextId': 2000,
             'render': {'sun': {'azimuthDeg': 145.0, 'elevationDeg': 42.0, 'sunColor': {'rgb': [1.0, 0.93, 0.82]}, 'sunIntensity': 2.4,
                                'skyTop': {'rgb': [0.2, 0.36, 0.62]}, 'skyHorizon': {'rgb': [0.62, 0.72, 0.82]}, 'ground': {'rgb': [0.2, 0.19, 0.17]}},
                        'ambient': 0.8, 'exposure': 0.62, 'lightingMode': 'Approximate', 'autoBakeProbes': False, 'autoReflections': False,
                        'hybridLighting': False, 'skyAmbientFloor': 0.4, 'sunShadows': True, 'volumetricFog': False, 'fogDensity': 0.0,
                        'water': {'windDeg': 20, 'bodies': [pool]}}}
    path = os.path.join(root, 'levels', 'CharacterLab.scene.json')
    with open(path, 'w', encoding='utf8', newline='\n') as f:
        json.dump(scene, f, indent=1)
    with open(path.replace('.scene.json', '.carver.json'), 'w', encoding='utf8', newline='\n') as f:
        json.dump({'version': 4, 'background': 'Empty', 'nextId': 1, 'shapes': [], 'chambers': [], 'passages': []}, f, indent=1)
    print(os.path.normpath(path), len(objects), 'objects,', len(actors), 'things to push,', min(shown, len(names)), 'moves shown')


if __name__ == '__main__':
    words = sys.argv[1:]
    count = int(words[words.index('--shown') + 1]) if '--shown' in words else len(moves())
    named = [w for i, w in enumerate(words) if not w.startswith('--') and (i == 0 or words[i - 1] != '--shown')]
    write(named[0] if named else 'builder', count)
