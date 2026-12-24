# SPDX-License-Identifier: GPL-3.0-or-later
"""Moves a clip onto a character with the game_engine rig, also when the clip was made for another rest pose. Runs inside Blender.
The clip's skeleton must use the same bone names; capitals do not matter.

  blender -b -t 4 -P clip.py -- character.glb source_clip.glb NAME out_full.glb out_light.glb

Use out_light.glb: it holds rotations plus the movement of the pelvis. out_full.glb is Blender's plain export. It also holds the
length of every bone, which stretches other bodies to the proportions of this one.
"""
import bpy,sys,os,json,struct,math,numpy as np
sys.dont_write_bytecode=True                # keeps __pycache__ out of the project
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from mathutils import Matrix,Vector,Quaternion
import stage
def stop(text): print(text);sys.exit(1)
args=sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else []
if len(args)!=5: stop(__doc__)
char,src,name,full,light=args
T,_=stage.load(char)
old=set(bpy.data.objects);bpy.ops.import_scene.gltf(filepath=src);S=next(o for o in bpy.data.objects if o not in old and o.type=='ARMATURE')
sc=bpy.context.scene;act=S.animation_data.action if S.animation_data else None;f0,f1=(int(round(x)) for x in act.frame_range);sc.render.fps=30 if sc.render.fps not in(24,30,60) else sc.render.fps
sb={b.name.lower():b.name for b in S.data.bones}
if 'pelvis' not in T.data.bones or 'pelvis' not in sb: stop('REFUSED: The character and the clip must both use the bone names of the game_engine rig')
pairs=[(b.name,sb.get(b.name.lower())) for b in T.data.bones];miss=[a for a,b in pairs if not b];print('CLIP',act.name,'frames',f0,f1,'fps',sc.render.fps,'bones without a match',miss)
R=lambda m:m.to_quaternion().normalized()
SW,TW=S.matrix_world,T.matrix_world
main=dict(upperarm='lowerarm',lowerarm='hand',hand='middle_01',thigh='calf',calf='foot')
for f in('thumb','index','middle','ring','pinky'): main[f+'_01']=f+'_02';main[f+'_02']=f+'_03'
def rest(o,n): return (o.matrix_world@o.data.bones[n].matrix_local)
def heading(o,n,map_=lambda x:x):
    base,side=n.rsplit('_',1) if n[-2:] in('_l','_r') else (n,'')
    c=main.get(base)
    if not c: return None
    return (rest(o,map_(c+'_'+side)).translation-rest(o,map_(n)).translation).normalized()
align={}
for a,b in pairs:
    if not b: continue
    t=heading(T,a);s=heading(S,a,lambda x:sb[x.lower()]);align[a]=t.rotation_difference(s) if t else Quaternion()
ang={a:round(math.degrees(q.angle),1) for a,q in align.items() if q.angle>math.radians(3)};print('REST DIFFERENCE degrees',ang)
hip=lambda o,n:rest(o,n).translation
tp,spv=hip(T,'pelvis'),hip(S,sb['pelvis']);ratio=tp.z/spv.z;print('hip height',round(tp.z,3),'source',round(spv.z,3))
T.animation_data_clear();new=bpy.data.actions.new(name);T.animation_data_create().action=new
for b in T.pose.bones: b.rotation_mode='QUATERNION'
order=[b for b in T.data.bones];last={}
for f in range(f0,f1+1):
    sc.frame_set(f)
    posed={}
    for b in order:
        s=sb.get(b.name.lower())
        if s: d=R(SW@S.pose.bones[s].matrix)@R(rest(S,s)).inverted();q=d@align[b.name]@R(rest(T,b.name))
        else: q=R(rest(T,b.name))
        posed[b.name]=q
    for b in order:
        pb=T.pose.bones[b.name];parent=b.parent
        local=b.matrix_local if not parent else parent.matrix_local.inverted()@b.matrix_local
        want=R(TW).inverted()@posed[b.name];base=(R(TW).inverted()@posed[parent.name]) if parent else Quaternion()
        q=(R(local).inverted()@base.inverted()@want).normalized()
        if b.name in last and last[b.name].dot(q)<0: q.negate()
        last[b.name]=q.copy();pb.rotation_quaternion=q;pb.keyframe_insert('rotation_quaternion',frame=f-f0)
        if b.name=='pelvis':
            mv=((SW@S.pose.bones[sb['pelvis']].matrix).translation-spv)*ratio;pb.location=(R(TW@b.matrix_local).inverted()@mv)/TW.to_scale().x;pb.keyframe_insert('location',frame=f-f0)
sc.frame_start=0;sc.frame_end=f1-f0
for o in list(bpy.data.objects):
    if o is not T: bpy.data.objects.remove(o)
for a in list(bpy.data.actions):
    if a is not new: bpy.data.actions.remove(a)
bpy.ops.object.select_all(action='DESELECT');T.select_set(True);bpy.context.view_layer.objects.active=T
bpy.ops.export_scene.gltf(filepath=full,export_format='GLB',use_selection=True,export_animations=True,export_animation_mode='ACTIVE_ACTIONS',export_force_sampling=True,export_optimize_animation_size=False,export_morph=False,export_materials='NONE')
b=open(full,'rb').read();n=struct.unpack_from('<I',b,12)[0];j=json.loads(b[20:20+n]);bin_=b[28+n:]
print('NODES',len(j['nodes']),'ANIM',[(a['name'],len(a['channels'])) for a in j['animations']],'skins',len(j.get('skins',[])))
for a in j['animations']:
    a['name']=name;keep=[c for c in a['channels'] if c['target']['path']=='rotation' and j['nodes'][c['target']['node']]['name']!='Armature' or c['target']['path']=='translation' and j['nodes'][c['target']['node']]['name']=='pelvis'];used=sorted({c['sampler'] for c in keep});idx={s:i for i,s in enumerate(used)}
    a['samplers']=[a['samplers'][s] for s in used];a['channels']=[dict(c,sampler=idx[c['sampler']]) for c in keep]
# Rebuild the binary with only the accessors still in use.
acc=sorted({x for a in j['animations'] for s in a['samplers'] for x in(s['input'],s['output'])});out=bytearray();nv=[];na=[];m={}
for i in acc:
    A=j['accessors'][i];v=j['bufferViews'][A['bufferView']];d=bin_[v.get('byteOffset',0):][:v['byteLength']];nv.append(dict(buffer=0,byteOffset=len(out),byteLength=len(d)));out+=d+b'\0'*(-len(d)%4);m[i]=len(na);na.append(dict(A,bufferView=len(nv)-1))
for a in j['animations']:
    for s in a['samplers']: s['input']=m[s['input']];s['output']=m[s['output']]
j['accessors']=na;j['bufferViews']=nv;j['buffers']=[dict(byteLength=len(out))];j.pop('skins',None);j.pop('meshes',None)
for x in j['nodes']: x.pop('mesh',None);x.pop('skin',None)
t=json.dumps(j,separators=(',',':')).encode();t+=b' '*(-len(t)%4);open(light,'wb').write(struct.pack('<4sII',b'glTF',2,28+len(t)+len(out))+struct.pack('<I4s',len(t),b'JSON')+t+struct.pack('<I4s',len(out),b'BIN\0')+out)
print('LIGHT channels',len(j['animations'][0]['channels']),os.path.getsize(full),os.path.getsize(light))
