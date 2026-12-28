# SPDX-License-Identifier: GPL-3.0-or-later
"""Turns a model of a person into a GLB that Carver reads. Carver starts it when an FBX or a .blend is dropped on the window People.
Runs inside Blender:

  blender -b --factory-startup --disable-autoexec --python-exit-code 1 -P to_glb.py -- IN OUT.glb [move]

IN     .fbx .blend .gltf .obj .dae
Kept:  the skeleton that moves the most points, the meshes on it, their pictures, shape keys and moves. A file without a
       skeleton gives all its meshes. Cameras, lamps and the handles of a rig stay behind.
move   only the skeleton and its animation, for the tool Moves. Such a file needs no mesh.
"""
import os
import sys

import bpy

args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
only_move = args[2:] == ['move']
if len(args) != 2 and not only_move:
    sys.exit(__doc__)
source, out = args[:2]
kind = os.path.splitext(source)[1].lower()
if kind == '.blend':
    bpy.ops.wm.open_mainfile(filepath=source, load_ui=False, use_scripts=False)
else:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if kind == '.fbx':
        # The newer importer came with Blender 4.5.
        if 'fbx_import' in dir(bpy.ops.wm):
            bpy.ops.wm.fbx_import(filepath=source)
        else:
            bpy.ops.import_scene.fbx(filepath=source)
    elif kind in ('.gltf', '.glb', '.vrm'):
        bpy.ops.import_scene.gltf(filepath=source)
    elif kind == '.obj':
        bpy.ops.wm.obj_import(filepath=source)
    elif kind == '.dae' and 'collada_import' in dir(bpy.ops.wm):
        bpy.ops.wm.collada_import(filepath=source)
    else:
        sys.exit('CANNOT READ ' + kind)

if bpy.context.mode != 'OBJECT':
    bpy.ops.object.mode_set(mode='OBJECT')
layer = bpy.context.view_layer
if only_move:
    rigs = [o for o in layer.objects if o.type == 'ARMATURE']
    if not rigs:
        sys.exit('CANNOT find a skeleton in the file')
    rig = max(rigs, key=lambda o: (bool(o.animation_data and o.animation_data.action), len(o.data.bones)))
    for o in layer.objects:
        o.select_set(o == rig)
    rig.hide_set(False)
    rig.select_set(True)
    layer.objects.active = rig
    bpy.ops.export_scene.gltf(filepath=out, export_format='GLB', use_selection=True, export_animations=True, export_cameras=False,
                              export_lights=False)
    print('CONVERTED', len(rig.data.bones), 'bones')
    sys.exit(0)
meshes = [o for o in layer.objects if o.type == 'MESH' and len(o.data.polygons) and not o.hide_render and not o.name.startswith('WGT')]


def skeleton_of(obj):
    for mod in obj.modifiers:
        if mod.type == 'ARMATURE' and mod.object:
            return mod.object
    up = obj.parent
    while up:
        if up.type == 'ARMATURE':
            return up
        up = up.parent
    return None


points = {}
for o in meshes:
    rig = skeleton_of(o)
    if rig:
        points[rig] = points.get(rig, 0) + len(o.data.vertices)
rig = max(points, key=points.get) if points else None
if rig:
    meshes = [o for o in meshes if skeleton_of(o) == rig]
if not meshes:
    sys.exit('NO MESH')
for o in layer.objects:
    o.select_set(False)
for o in meshes + ([rig] if rig else []):
    o.hide_set(False)
    o.hide_viewport = False
    o.select_set(True)
layer.objects.active = rig or meshes[0]
# Shape keys cannot be kept when other modifiers are applied.
keys = any(o.data.shape_keys for o in meshes)
bpy.ops.export_scene.gltf(filepath=out, export_format='GLB', use_selection=True, export_apply=not keys, export_def_bones=bool(rig),
                          export_skins=True, export_morph=True, export_morph_normal=False, export_animations=bool(rig),
                          export_cameras=False, export_lights=False, export_image_format='AUTO')
print('CONVERTED', len(meshes), 'meshes', len(rig.data.bones) if rig else 0, 'bones')
