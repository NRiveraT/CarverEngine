"""Writes levels/People.scene.json, the level persons are tried out in: a free floor, stairs up to a deck with a gap to jump over, a wall
and a tunnel for the camera, a ramp. Run from the project folder: python tools/people_level.py [PLAYER]
CarverEngine --person NAME puts a person into it."""
import json
import os
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
objects, number = [], [0]


def box(name, at, size, colour, turn=(0, 0, 0)):
    number[0] += 1
    objects.append({'id': number[0], 'name': name, 'brushType': 'Standalone', 'collides': True,
                    'transform': {'position': list(at), 'rotationDeg': list(turn), 'scale': list(size)}, 'albedo': {'rgb': list(colour)}})


FLOOR, STONE, CLAY, BLUE, PLASTER = (0.33, 0.33, 0.31), (0.46, 0.45, 0.42), (0.55, 0.3, 0.2), (0.16, 0.27, 0.38), (0.62, 0.58, 0.5)
box('Floor', (0, -0.5, -8), (60, 1, 50), FLOOR)
# A line for every metre of the way straight ahead, and the way itself.
for i in range(36):
    strong = i % 5 == 0
    box('Metre %d' % i, (0, 0.002, 6 - i), (3 if strong else 2, 0.004, 0.05 if strong else 0.02), (0.75, 0.72, 0.66) if strong else (0.5, 0.49, 0.46))

# Stairs, a deck and a gap of 2.6 m: too wide for a walking jump, easy for a running one.
for i in range(6):
    box('Step %d' % (i + 1), (9, 0.09 * (i + 1), 2.15 - 0.3 * i), (3, 0.18 * (i + 1), 0.3), STONE)
box('Deck before the gap', (9, 0.54, -3.675), (3, 1.08, 8.35), CLAY)
box('Deck after the gap', (9, 0.54, -14.45), (3, 1.08, 8.0), CLAY)
box('Ramp down', (9, 0.327, -20.6), (3, 0.2, 4.6), STONE, (-14.0, 0, 0))

# A house wall and a tunnel, for the camera.
box('Wall', (-6, 1.6, 6), (5, 3.2, 0.3), PLASTER)
box('Tunnel left', (-11.2, 1.3, -8), (0.3, 2.6, 10), BLUE)
box('Tunnel right', (-8.8, 1.3, -8), (0.3, 2.6, 10), BLUE)
box('Tunnel roof', (-10, 2.7, -8), (2.7, 0.2, 10), BLUE)

# To crouch below, to slide down, and to jump off: 1.45 m, 52 degrees, 3.4 m.
for i in range(3):
    z = -2 - 2.2 * i
    box('Beam %d' % (i + 1), (4.5, 1.6, z), (2.4, 0.3, 0.5), CLAY)
    box('Beam post %da' % (i + 1), (3.2, 0.875, z), (0.2, 1.75, 0.5), CLAY)
    box('Beam post %db' % (i + 1), (5.8, 0.875, z), (0.2, 1.75, 0.5), CLAY)
box('Steep ground', (17, 1.6, -4), (5, 0.4, 6), STONE, (52.0, 0, 0))
for i in range(19):
    box('Tower step %d' % (i + 1), (14, 0.09 * (i + 1), 6 - 0.3 * i), (2, 0.18 * (i + 1), 0.3), STONE)
box('Tower', (14, 1.71, -1.05), (2, 3.42, 3), STONE)
for i in range(4):
    box('Crate %d' % (i + 1), (-4.5, 0.25 + 0.5 * (i % 2), -3 - 1.2 * (i // 2)), (0.5, 0.5, 0.5), PLASTER)

# Something to measure persons with: a bar for every half metre up to 2 m.
for i in range(4):
    box('Height %.1f m' % (0.5 * (i + 1)), (-2.6, 0.25 + 0.5 * i, 3), (0.12, 0.5, 0.12), (0.75, 0.72, 0.66) if i % 2 else (0.7, 0.16, 0.1))

path = os.path.join(root, 'levels', 'People.scene.json')
player = sys.argv[1] if len(sys.argv) > 1 else 'builder'
folders = {'Metre': 'Lines on the ground', 'Height': 'Measuring bar', 'Step': 'Stairs and gap', 'Deck': 'Stairs and gap', 'Ramp': 'Stairs and gap', 'Tunnel': 'Wall and tunnel', 'Wall': 'Wall and tunnel',
           'Beam': 'Low beams', 'Steep': 'Steep ground and tower', 'Tower': 'Steep ground and tower', 'Crate': 'Crates'}
links = [{'key': {'kind': 'Object', 'id': o['id']}, 'parent': {'kind': 'None', 'id': 0}, 'group': 0, 'folder': folders[o['name'].split()[0]]}
         for o in objects if o['name'].split()[0] in folders]
scene = {'objects': objects, 'organization': links, 'actors': [], 'lights': [], 'playerStart': [0, 0.05, 6], 'playerActor': player, 'nextId': 1000,
         'render': {'sun': {'azimuthDeg': 145.0, 'elevationDeg': 42.0, 'sunColor': {'rgb': [1.0, 0.93, 0.82]}, 'sunIntensity': 2.4,
                            'skyTop': {'rgb': [0.2, 0.36, 0.62]}, 'skyHorizon': {'rgb': [0.62, 0.72, 0.82]}, 'ground': {'rgb': [0.2, 0.19, 0.17]}},
                    'ambient': 0.8, 'exposure': 0.62, 'lightingMode': 'Approximate', 'autoBakeProbes': False, 'autoReflections': False,
                    'hybridLighting': False, 'skyAmbientFloor': 0.4, 'sunShadows': True, 'volumetricFog': False, 'fogDensity': 0.0}}
with open(path, 'w', encoding='utf8', newline='\n') as f:
    json.dump(scene, f, indent=1)
with open(path.replace('.scene.json', '.carver.json'), 'w', encoding='utf8', newline='\n') as f:
    json.dump({'version': 4, 'background': 'Empty', 'nextId': 1, 'shapes': [], 'chambers': [], 'passages': []}, f, indent=1)
print(path)
