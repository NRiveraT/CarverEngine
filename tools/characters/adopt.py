# SPDX-License-Identifier: GPL-3.0-or-later
"""Gives a finished person the bone names, parents and axes of the game_engine rig, so that every move of Carver plays on it.
Runs inside Blender. Made for the free avatars of Microsoft Rocketbox (bones "Bip01 ...", MIT licence).

  blender -b -t 4 --factory-startup --python-exit-code 1 -P adopt.py -- RIG.glb PERSON.fbx TEXTURES OUT.glb [SIZE]

RIG.glb    any person with the game_engine rig, for example assets/people/builder/builder.glb
TEXTURES   folder with the pictures of the person (*_color.tga, *_normal.tga)
SIZE       largest side of a picture, 1024 when left out. Hair with holes gets half of it.

The bones of the face stay under the head with the prefix face_. Then write a person file beside OUT, see docs/guide/characters.md.
"""
import json
import os
import sys
import tempfile
import time

import bpy
import numpy as np
from mathutils import Matrix, Quaternion

start = time.time()
args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
if len(args) not in (4, 5):
    sys.exit(__doc__)
reference, person, textures, out = args[:4]
size = int(args[4]) if len(args) > 4 else 1024
out = os.path.abspath(out)
os.makedirs(os.path.dirname(out), exist_ok=True)

MAP = {'pelvis': 'Pelvis', 'spine_01': 'Spine', 'spine_02': 'Spine1', 'spine_03': 'Spine2', 'neck_01': 'Neck', 'head': 'Head'}
for ue, bip in (('l', 'L'), ('r', 'R')):
    MAP.update({f'clavicle_{ue}': f'{bip} Clavicle', f'upperarm_{ue}': f'{bip} UpperArm', f'lowerarm_{ue}': f'{bip} Forearm',
                f'hand_{ue}': f'{bip} Hand', f'thigh_{ue}': f'{bip} Thigh', f'calf_{ue}': f'{bip} Calf',
                f'foot_{ue}': f'{bip} Foot', f'ball_{ue}': f'{bip} Toe0'})
    for number, finger in enumerate(('thumb', 'index', 'middle', 'ring', 'pinky')):
        for part, tail in (('01', ''), ('02', '1'), ('03', '2')):
            MAP[f'{finger}_{part}_{ue}'] = f'{bip} Finger{number}{tail}'
MAP = {k: 'Bip01 ' + v for k, v in MAP.items()}
NEXT = {'upperarm': 'lowerarm', 'lowerarm': 'hand', 'hand': 'middle_01', 'thigh': 'calf', 'calf': 'foot'}
for finger in ('thumb', 'index', 'middle', 'ring', 'pinky'):
    NEXT[finger + '_01'] = finger + '_02'
    NEXT[finger + '_02'] = finger + '_03'

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=reference, disable_bone_shape=True)
ref = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
rest = {b.name: (ref.matrix_world @ b.matrix_local).copy() for b in ref.data.bones if not b.name.startswith('face_')}
order = [(b.name, b.parent.name if b.parent else None) for b in ref.data.bones if not b.name.startswith('face_')]
for obj in list(bpy.data.objects):
    bpy.data.objects.remove(obj)
for mat in list(bpy.data.materials):
    bpy.data.materials.remove(mat)

bpy.ops.wm.fbx_import(filepath=person)
old = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
old.animation_data_clear()
for pb in old.pose.bones:
    pb.matrix_basis = Matrix.Identity(4)
bpy.context.view_layer.update()
mesh = max((o for o in bpy.data.objects if o.type == 'MESH'), key=lambda o: len(o.data.vertices))
place = {b.name: (old.matrix_world @ b.matrix_local).copy() for b in old.data.bones}
missing = [v for v in MAP.values() if v not in place]
if missing:
    sys.exit('REFUSED: this skeleton lacks ' + ', '.join(missing))
face = [n for n in place if n not in MAP.values()]

data = bpy.data.armatures.new('Skeleton')
rig = bpy.data.objects.new('Skeleton', data)
bpy.context.scene.collection.objects.link(rig)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode='EDIT')
turn = {}
for name, parent in order:
    if name in MAP:
        head = place[MAP[name]].translation
        base, side = (name[:-2], name[-2:]) if name[-2:] in ('_l', '_r') else (name, '')
        if base in NEXT:
            child = NEXT[base] + side
            before = (rest[child].translation - rest[name].translation).normalized()
            now = (place[MAP[child]].translation - head).normalized()
            turn[name] = before.rotation_difference(now)
        elif base[-3:] == '_03':
            turn[name] = turn[parent]
        else:
            turn[name] = Quaternion()
    else:
        head = rest[name].translation
        turn[name] = Quaternion()
    axes = turn[name].to_matrix() @ rest[name].to_3x3().normalized()
    bone = data.edit_bones.new(name)
    bone.head, bone.tail = (0, 0, 0), (0, 0.05, 0)
    bone.matrix = Matrix.Translation(head) @ axes.to_4x4()
    if parent:
        bone.parent = data.edit_bones[parent]
for name in face:
    bone = data.edit_bones.new('face_' + name.replace('Bip01 ', ''))
    bone.head, bone.tail = (0, 0, 0), (0, 0.02, 0)
    bone.matrix = Matrix.Translation(place[name].translation) @ place[name].to_3x3().normalized().to_4x4()
    bone.parent = data.edit_bones['head']
bpy.ops.object.mode_set(mode='OBJECT')

world = mesh.matrix_world.copy()
mesh.parent = None
mesh.data.transform(world)
mesh.matrix_world = Matrix.Identity(4)
for mod in list(mesh.modifiers):
    mesh.modifiers.remove(mod)
back = {v: k for k, v in MAP.items()}
back.update({n: 'face_' + n.replace('Bip01 ', '') for n in face})
unknown = []
for group in list(mesh.vertex_groups):
    if group.name in back:
        group.name = back[group.name]
    else:
        unknown.append(group.name)
bpy.ops.object.select_all(action='DESELECT')
mesh.select_set(True)
bpy.context.view_layer.objects.active = mesh
most_bones = max(len(v.groups) for v in mesh.data.vertices)
bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL', limit=4)
bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL', lock_active=False)
mesh.parent = rig
mesh.modifiers.new('Skeleton', 'ARMATURE').object = rig
bpy.data.objects.remove(old)

temp = tempfile.mkdtemp()


def picture(name, kind, colour):
    path = os.path.join(textures, f'{name}_{kind}.tga')
    if not os.path.exists(path):
        return None
    image = bpy.data.images.load(path)
    alpha = 'opacity' in name and kind == 'color'
    target = os.path.join(temp, f'{name}_{kind}.' + ('png' if alpha else 'jpg'))
    most = size // 2 if alpha else size
    if max(image.size) > most:
        image.scale(max(1, image.size[0] * most // max(image.size)), max(1, image.size[1] * most // max(image.size)))
    if alpha:
        # What nobody sees gets the colour of the hair: a smaller file, and no pale rims from afar.
        texels = np.empty(len(image.pixels), np.float32)
        image.pixels.foreach_get(texels)
        texels = texels.reshape(-1, 4)
        seen = texels[:, 3] > 0.2
        if seen.any():
            texels[~seen, :3] = texels[seen, :3].mean(axis=0)
        texels[~seen, 3] = 0
        image.pixels.foreach_set(texels.ravel())
        image.update()
    image.file_format = 'PNG' if alpha else 'JPEG'
    image.save(filepath=target, quality=90)
    fresh = bpy.data.images.load(target)
    if not colour:
        fresh.colorspace_settings.name = 'Non-Color'
    return fresh


for slot in mesh.material_slots:
    mat = slot.material
    name = mat.name
    mat.use_nodes = True
    tree = mat.node_tree
    tree.nodes.clear()
    surface = tree.nodes.new('ShaderNodeBsdfPrincipled')
    end = tree.nodes.new('ShaderNodeOutputMaterial')
    tree.links.new(surface.outputs[0], end.inputs[0])
    surface.inputs['Roughness'].default_value = 0.55 if 'head' in name else 0.75
    colour = picture(name, 'color', True)
    if not colour:
        sys.exit(f'REFUSED no picture {name}_color.tga for the material {name} in {textures}')
    node = tree.nodes.new('ShaderNodeTexImage')
    node.image = colour
    tree.links.new(node.outputs['Color'], surface.inputs['Base Color'])
    if 'opacity' in name:
        cut = tree.nodes.new('ShaderNodeMath')
        cut.operation = 'GREATER_THAN'
        cut.inputs[1].default_value = 0.4
        tree.links.new(node.outputs['Alpha'], cut.inputs[0])
        tree.links.new(cut.outputs[0], surface.inputs['Alpha'])
    bumps = picture(name, 'normal', False)
    if bumps:
        node = tree.nodes.new('ShaderNodeTexImage')
        node.image = bumps
        bend = tree.nodes.new('ShaderNodeNormalMap')
        tree.links.new(node.outputs['Color'], bend.inputs['Color'])
        tree.links.new(bend.outputs['Normal'], surface.inputs['Normal'])

bpy.ops.object.select_all(action='DESELECT')
rig.select_set(True)
mesh.select_set(True)
bpy.context.view_layer.objects.active = rig
bpy.ops.export_scene.gltf(filepath=out, export_format='GLB', use_selection=True, export_animations=False, export_morph=False,
                          export_skins=True, export_image_format='AUTO')
mesh.data.calc_loop_triangles()
print('ADOPTED', json.dumps({'bones': len(rig.data.bones), 'face_bones': len(face), 'triangles': len(mesh.data.loop_triangles),
                             'most_influences_before_limit': most_bones, 'groups_without_bone': unknown,
                             'megabytes': round(os.path.getsize(out) / 1e6, 2), 'seconds': round(time.time() - start, 2)}))
