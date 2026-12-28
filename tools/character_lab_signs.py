"""Draws the signs and name boards of the level CharacterLab into assets/textures/lab. Needs Blender, no other program:
blender -b --factory-startup --python tools/character_lab_signs.py
The texts are in tools/character_lab.py."""
import os
import sys

import bpy

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
from character_lab import BOARDS, SIGNS  # noqa: E402

out = os.path.join(here, '..', 'assets', 'textures', 'lab')
os.makedirs(out, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.display.shading.light = 'FLAT'
scene.display.shading.color_type = 'OBJECT'
scene.display.shading.background_type = 'WORLD'
scene.display.render_aa = '16'
scene.view_settings.view_transform = 'Standard'
scene.render.image_settings.file_format = 'PNG'
scene.render.image_settings.color_mode = 'RGB'
scene.render.film_transparent = False
scene.render.dither_intensity = 0  # small files
world = bpy.data.worlds.new('Board')
scene.world = world
camera = bpy.data.objects.new('Camera', bpy.data.cameras.new('Camera'))
camera.data.type = 'ORTHO'
camera.location, camera.rotation_euler = (0, 0, -5), (3.14159265, 0, 0)  # from below: Carver puts the first row of a picture at the bottom of a face
scene.collection.objects.link(camera)
scene.camera = camera


def text(words, at, size, colour, align='CENTER', wide=0.0):
    data = bpy.data.curves.new('Text', 'FONT')
    data.body, data.size, data.align_x, data.align_y = words, size, align, 'CENTER'
    thing = bpy.data.objects.new('Text', data)
    thing.location, thing.color = (at[0], at[1], 0), (*colour, 1)
    scene.collection.objects.link(thing)
    bpy.context.view_layer.update()
    if wide and thing.dimensions.x > wide:  # a long line gets smaller letters
        data.size *= wide / thing.dimensions.x
    return thing


def draw(name, size, back, things):
    world.color = back
    scene.render.resolution_x, scene.render.resolution_y, scene.render.resolution_percentage = size[0], size[1], 100
    camera.data.ortho_scale = max(size) / min(size) if size[0] >= size[1] else 1.0
    scene.render.filepath = os.path.join(out, name + '.png')
    bpy.ops.render.render(write_still=True)
    for t in things:
        bpy.data.objects.remove(t)


WHITE, SOFT, BLUE = (1, 1, 1), (0.55, 0.65, 0.75), (0.018, 0.045, 0.085)
for number, title, lines in SIGNS:  # 2 units wide, 1 high
    things = [text(str(number), (-0.72, 0.17), 0.52, (0.95, 0.52, 0.12), wide=0.42), text(title, (-0.42, 0.2), 0.25, WHITE, 'LEFT', 1.36)]
    for i, line in enumerate(lines):
        things.append(text(line, (-0.92, -0.14 - 0.14 * i), 0.105, SOFT, 'LEFT', 1.86))
    draw('sign_%d' % number, (1024, 512), BLUE, things)
for name, words in BOARDS.items():  # ten names in a row, 2048 x 64
    step = 32.0 / len(words)
    draw(name, (2048, 64), BLUE, [text(w, (-16 + step * (i + 0.5), 0), 0.62, WHITE, wide=step * 0.92) for i, w in enumerate(words)])
print('signs in', os.path.normpath(out))
