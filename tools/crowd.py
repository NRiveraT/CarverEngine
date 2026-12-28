"""Writes levels/Crowd.scene.json: a square with many people of different kinds who do different moves.

    python tools/crowd.py [number of people, 60 when left out] [name of the level]

For looking at many people at once and for measuring what they cost.
"""
import json
import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from character_lab import person_id, root

MOVES = ['idle', 'talk', 'wave', 'dance', 'point', 'cheer', 'walk', 'punch', 'pick_up', 'sit', 'crouch_idle', 'run', 'idle_shy',
         'talk_excited', 'kneel', 'swim_idle', 'block', 'kick', 'present', 'jump']


def write(count, name):
    with open(os.path.join(root, 'assets', 'moves', 'library.json'), encoding='utf8') as f:
        known = {m['name'] for m in json.load(f)['moves']}
    moves = [m for m in MOVES if m in known]
    people = sorted(f[:-len('.person.json')] for f in os.listdir(os.path.join(root, 'assets', 'people')) if f.endswith('.person.json'))
    chance = random.Random(4)
    objects = []

    def add(name, at, size, colour, turn=0, **more):
        objects.append({'id': len(objects) + 1, 'name': name, 'brushType': 'Standalone', 'collides': True, 'albedo': {'rgb': colour},
                        'transform': {'position': [round(v, 3) for v in at], 'rotationDeg': [0, round(turn, 1), 0], 'scale': size}, **more})

    side = max(2, math.ceil(math.sqrt(count)))
    step, half = 2.4, 2.4 * (side - 1) / 2
    ground = 2 * half + 30
    add('Square', (0, -0.1, 0), [ground, 0.2, ground], [0.46, 0.44, 0.4])
    for i in range(6):
        add('House %d' % (i + 1), (-half - 9, 2.5 + i % 3 * 0.6, -half + i * (2 * half + 6) / 6), [5, 5 + i % 3 * 1.2, 4.6],
            [[0.72, 0.66, 0.56], [0.6, 0.36, 0.26], [0.42, 0.5, 0.56]][i % 3])
    for i in range(count):
        who = people[i % len(people)]
        x, z = i % side * step - half, i // side * step - half
        move = moves[(i * 7 + i // len(people)) % len(moves)]
        add('%s %d' % (who.capitalize(), i // len(people) + 1), (x + chance.uniform(-.5, .5), 0, z + chance.uniform(-.5, .5)), [1, 1, 1], [1, 1, 1],
            chance.uniform(-60, 60), model=who.capitalize(), modelId=person_id(who), mobility='Movable', autoClip=False, collides=False,
            playback={'clip': move, 'loop': True, 'speed': round(chance.uniform(.85, 1.15), 2)})
        objects[-1]['collides'] = False
    models = [{'assetId': person_id(who), 'name': who.capitalize(), 'revision': '0', 'scale': 1.0, 'slots': [],
               'source': 'assets/people/%s/%s.glb' % (who, who)} for who in people[:count]]
    scene = {'objects': objects, 'actors': [], 'lights': [], 'models': models, 'playerStart': [0, 0.05, half + 6], 'playerActor': 'builder', 'nextId': 5000,
             'render': {'sun': {'azimuthDeg': 145.0, 'elevationDeg': 42.0, 'sunColor': {'rgb': [1.0, 0.93, 0.82]}, 'sunIntensity': 2.4,
                                'skyTop': {'rgb': [0.2, 0.36, 0.62]}, 'skyHorizon': {'rgb': [0.62, 0.72, 0.82]}, 'ground': {'rgb': [0.2, 0.19, 0.17]}},
                        'ambient': 0.8, 'exposure': 0.62, 'lightingMode': 'Approximate', 'autoBakeProbes': False, 'autoReflections': False,
                        'hybridLighting': False, 'skyAmbientFloor': 0.4, 'sunShadows': True, 'volumetricFog': False, 'fogDensity': 0.0}}
    path = os.path.join(root, 'levels', name + '.scene.json')
    with open(path, 'w', encoding='utf8', newline='\n') as f:
        json.dump(scene, f, indent=1)
    with open(path.replace('.scene.json', '.carver.json'), 'w', encoding='utf8', newline='\n') as f:
        json.dump({'version': 4, 'background': 'Empty', 'nextId': 1, 'shapes': [], 'chambers': [], 'passages': []}, f, indent=1)
    print(os.path.normpath(path), count, 'people,', len(models), 'kinds,', len(moves), 'moves')


if __name__ == '__main__':
    write(int(sys.argv[1]) if len(sys.argv) > 1 else 60, sys.argv[2] if len(sys.argv) > 2 else 'Crowd')
