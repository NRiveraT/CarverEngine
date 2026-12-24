# SPDX-License-Identifier: GPL-3.0-or-later
"""Shared helpers for sheet.py and clip.py: load a character, light it, take pictures and bend the game_engine rig. Runs inside Blender."""
import bpy,math,os,numpy as np,OpenImageIO as oi
from mathutils import Matrix,Vector
def load(glb):
    for o in list(bpy.data.objects): bpy.data.objects.remove(o)
    return add(glb)
def add(glb):
    old=set(bpy.data.objects);bpy.ops.import_scene.gltf(filepath=glb);new=[o for o in bpy.data.objects if o not in old]
    rig=next(o for o in new if o.type=='ARMATURE');mesh=[o for o in new if o.type=='MESH' and o.find_armature()]
    for o in new:
        if o.type=='MESH' and o not in mesh: o.hide_render=True      # importer's own bone shapes
    return rig,mesh
def box(meshes):
    bpy.context.view_layer.update();g=bpy.context.evaluated_depsgraph_get();lo,hi=Vector((9,9,9)),Vector((-9,-9,-9))
    for o in meshes:
        e=o.evaluated_get(g);m=e.to_mesh();a=np.empty(len(m.vertices)*3,np.float32);m.vertices.foreach_get('co',a);a=a.reshape(-1,3)@np.array(o.matrix_world)[:3,:3].T+np.array(o.matrix_world)[:3,3];lo=Vector(np.minimum(lo,a.min(0)));hi=Vector(np.maximum(hi,a.max(0)));e.to_mesh_clear()
    return lo,hi
def stage(w,h):
    s=bpy.context.scene;s.render.engine='BLENDER_EEVEE';s.eevee.taa_render_samples=32;s.render.resolution_x,s.render.resolution_y=w,h;s.render.resolution_percentage=100;s.render.image_settings.file_format='PNG';s.view_settings.view_transform='AgX'
    wd=s.world or bpy.data.worlds.new('W');s.world=wd;wd.use_nodes=True;bg=next(n for n in wd.node_tree.nodes if n.type=='BACKGROUND');bg.inputs[0].default_value=(.55,.6,.68,1);bg.inputs[1].default_value=.45
    for n,p,e,z,c in (('key',(-2.2,-3,3.2),260,1.2,(1,.95,.88)),('fill',(3,-2.4,1.8),70,2.5,(.85,.92,1)),('rim',(1.6,3,3),220,1.2,(1,1,1))):
        l=bpy.data.lights.new(n,'AREA');l.energy=e;l.size=z;l.color=c;o=bpy.data.objects.new(n,l);s.collection.objects.link(o);o.location=p;o.rotation_euler=(Vector((0,0,1.1))-Vector(p)).to_track_quat('-Z','Y').to_euler()
    bpy.ops.mesh.primitive_plane_add(size=30);f=bpy.context.object;m=bpy.data.materials.new('floor');m.use_nodes=True;m.node_tree.nodes['Principled BSDF'].inputs[0].default_value=(.18,.18,.19,1);m.node_tree.nodes['Principled BSDF'].inputs['Roughness'].default_value=.9;f.data.materials.append(m)
    c=bpy.data.cameras.new('c');o=bpy.data.objects.new('c',c);s.collection.objects.link(o);s.camera=o;c.clip_start=.02
def shoot(path,eye,look,lens):
    s=bpy.context.scene;o=s.camera;o.location=eye;o.rotation_euler=(Vector(look)-Vector(eye)).to_track_quat('-Z','Y').to_euler();o.data.lens=lens;s.render.filepath=path;bpy.ops.render.render(write_still=True);return path
def turn(rig,name,axis,deg):
    """Rotates a bone and everything below it about a world axis through its own head."""
    b=rig.pose.bones[name];p=b.matrix.translation.copy();b.matrix=Matrix.Translation(p)@Matrix.Rotation(math.radians(deg),4,axis)@Matrix.Translation(-p)@b.matrix;bpy.context.view_layer.update()
def bend(rig):
    """Knee up, one arm forward with a bent elbow, the other arm overhead: hips, knees, elbows and shoulders all bend."""
    for n,a,d in (('spine_02','Z',12),('thigh_l','X',-85),('calf_l','X',95),('thigh_r','X',-8),('calf_r','X',14),('upperarm_l','Y',38),('upperarm_l','X',-75),('lowerarm_l','X',-60),('clavicle_r','Y',18),('upperarm_r','Y',105),('lowerarm_r','Y',25),('neck_01','X',8)): turn(rig,n,a,d)
def join(files,out,cols=None):
    a=[oi.ImageBuf(f).get_pixels(oi.UINT8)[...,:3] for f in files];cols=cols or len(a);rows=[np.concatenate([np.pad(x,((0,6),(0,6),(0,0)),constant_values=20) for x in a[i:i+cols]],1) for i in range(0,len(a),cols)];z=np.concatenate(rows,0)
    o=oi.ImageOutput.create(out);o.open(out,oi.ImageSpec(z.shape[1],z.shape[0],3,'uint8'));o.write_image(np.ascontiguousarray(z));o.close()
