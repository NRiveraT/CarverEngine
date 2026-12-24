# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds one character from a recipe: a clothed and rigged GLB. Runs inside Blender; make.py starts it for you.

  set BLENDER_USER_RESOURCES=<the profile folder that setup.py prepared>
  blender -b -t 4 -P character.py -- recipe.json out.glb

README.md lists the recipe fields. Writes out.glb, and out.json with joints, vertices, triangles, materials, textures and seconds.
Exits 1 with one line of text when the recipe cannot be built.
"""
import time;T0=time.time()
import bpy,sys,os,json,struct,importlib,tempfile,shutil,traceback,re
import numpy as np
TIMES={};_last=[T0]
def lap(name): n=time.time();TIMES[name]=round(n-_last[0],2);_last[0]=n
class Refuse(Exception): pass
def service(module,key):
    for m in list(sys.modules):
        if m.endswith('mpfb.services.'+module): return getattr(importlib.import_module(m),key)
    raise Refuse('MPFB is not enabled in this Blender profile. Set BLENDER_USER_RESOURCES to the profile that has it.')

# ------------------------------------------------------------------ recipe
COVERS_BODY=('suit',)                       # a full outfit in the system pack has "suit" in its name
NEEDED=('name','gender','age','height','skin','hair','clothes')
DEFAULTS=dict(build={},ethnicity={'caucasian':1},eyes='brown',eyebrows='eyebrow001',eyelashes='eyelashes01',hair_color=[1,1,1],rig='game_engine',texture_size=2048)
PARTS=dict(build=('muscle','weight','proportions'),ethnicity=('asian','caucasian','african'))
def number(name,v,low,high):
    if isinstance(v,bool) or not isinstance(v,(int,float)) or not low<=v<=high: raise Refuse(f'{name} must be a number from {low} to {high}')
def load(path):
    """Reads a recipe and checks every field, so a mistake ends as one line before anything is built."""
    try: r=json.load(open(path,encoding='utf8'))
    except ValueError as e: raise Refuse(f'Recipe is not valid JSON: {e}')
    if not isinstance(r,dict): raise Refuse('Recipe must be one JSON object')
    for k in NEEDED:
        if k not in r: raise Refuse(f'Recipe has no "{k}"')
    for k in r:
        if k not in NEEDED and k not in DEFAULTS: raise Refuse(f'Recipe has an unknown field "{k}"')
    r={**DEFAULTS,**r}
    for k in ('name','skin','hair','eyes','eyebrows','eyelashes','rig'):
        if not isinstance(r[k],str): raise Refuse(f'{k} must be text')
    if r['gender'] not in ('male','female') and (type(r['gender']) not in (int,float) or not 0<=r['gender']<=1): raise Refuse('gender must be "male", "female" or a number from 0 to 1')
    number('age',r['age'],18,90);number('height in metres',r['height'],1.45,2.1)
    number('texture_size',r['texture_size'],64,2048)          # Carver refuses anything above 2048
    c=r['clothes']
    if not isinstance(c,list) or not all(isinstance(n,str) for n in c): raise Refuse('clothes must be a list of names')
    if not any(any(x in n for x in COVERS_BODY) for n in c) or not any('shoes' in n for n in c): raise Refuse('clothes must include a full outfit and shoes')
    for k,parts in PARTS.items():
        if not isinstance(r[k],dict): raise Refuse(f'{k} must be an object')
        for p,v in r[k].items():
            if p not in parts: raise Refuse(f'{k} has an unknown field "{p}"')
            number(f'{k} {p}',v,0,1)
    if not any(r['ethnicity'].values()): raise Refuse('ethnicity needs at least one share above 0')
    if not isinstance(r['hair_color'],list) or len(r['hair_color'])!=3: raise Refuse('hair_color must be three numbers')
    for v in r['hair_color']: number('hair_color',v,0,1)
    return r
def macros(r):
    g=r['gender'];g={'male':1.0,'female':0.0}.get(g,g)
    # 25 is the youngest pure adult shape. 18 to 25 use it too, so no child shape is ever mixed in.
    age=.5+max(0.,min(float(r['age']),90.)-25.)/65.*.5
    e=r['ethnicity'];s=sum(e.values())
    return dict(gender=float(g),age=age,muscle=float(r['build'].get('muscle',.5)),weight=float(r['build'].get('weight',.5)),proportions=float(r['build'].get('proportions',.6)),
        height=.5,cupsize=.5,firmness=.5,race={k:e.get(k,0)/s for k in ('asian','caucasian','african')})

# ------------------------------------------------------------------ body
def coords(ob):
    """Current shape with all shape keys mixed, in object space."""
    k=ob.data.shape_keys;n=len(ob.data.vertices);a=np.empty(n*3,np.float32)
    if not k: ob.data.vertices.foreach_get('co',a);return a.reshape(-1,3)
    base=np.empty(n*3,np.float32);k.key_blocks[0].data.foreach_get('co',base);out=base.copy()
    for b in k.key_blocks[1:]:
        if b.value and not b.mute: b.data.foreach_get('co',a);out+=(a-base)*b.value
    return out.reshape(-1,3)
def members(ob,name):
    g=ob.vertex_groups[name].index;return np.array([any(e.group==g for e in v.groups) for v in ob.data.vertices])
def fit_height(body,want):
    """The height slider is not in metres, so search for the value that gives the asked height."""
    P=service('targetservice','TargetService');H=None
    for m in list(sys.modules):
        if m.endswith('mpfb.entities.objectproperties'): H=importlib.import_module(m).HumanObjectProperties
    inside=members(body,'body');tried=[]
    def tall(v):
        H.set_value('height',float(v),entity_reference=body);P.reapply_macro_details(body);z=coords(body)[inside][:,2];h=float(z.max()-z.min());tried.append((round(float(v),3),round(h,4)));return h
    lo,hi=0.,1.;a,b=tall(lo),tall(hi)
    if want<=a: v=lo;h=tall(v)
    elif want>=b: v=hi;h=b
    else:
        for _ in range(7):
            v=(lo+hi)/2;h=tall(v)
            if abs(h-want)<.004: break
            if h<want: lo=v
            else: hi=v
    return v,h,tried

# ------------------------------------------------------------------ materials
def mhmat(path):
    d={}
    for l in open(path,encoding='utf8',errors='replace'):
        w=l.split()
        if len(w)>1 and not l.startswith('#') and w[0] not in d: d[w[0]]=' '.join(w[1:])
    return d
class Maps:
    """Resizes and repacks source images: jpg for opaque colour, png where alpha or exact values matter."""
    def __init__(s,folder): s.folder=folder;s.done={}
    def read(s,path):
        import OpenImageIO as oi
        b=oi.ImageBuf(path);a=b.get_pixels(oi.FLOAT)
        if a is None or not a.size: raise Refuse(f'Cannot read image {path}: {b.geterror()}')
        return a
    def size(s,a,n):
        import OpenImageIO as oi
        h,w=a.shape[:2]
        if max(h,w)<=n: return a
        r=oi.ImageBufAlgo.resize(oi.ImageBuf(np.ascontiguousarray(a)),filtername='box',roi=oi.ROI(0,w*n//max(h,w),0,h*n//max(h,w),0,1,0,a.shape[2]));return r.get_pixels(oi.FLOAT)
    def write(s,name,a):
        import OpenImageIO as oi
        p=os.path.join(s.folder,name);spec=oi.ImageSpec(a.shape[1],a.shape[0],a.shape[2],'uint8')
        if p.endswith('.jpg'): spec.attribute('CompressionQuality',90)
        o=oi.ImageOutput.create(p)
        if not o.open(p,spec) or not o.write_image(np.ascontiguousarray(np.clip(a,0,1).astype(np.float32))): raise Refuse(oi.geterror())
        o.close();im=bpy.data.images.load(p);im.name=name;return im
def rgb(a): return np.repeat(a[...,:1],3,-1) if a.shape[2]<3 else a[...,:3]
def gltf_occlusion():
    """The node group Blender's exporter reads occlusion from."""
    n='glTF Material Output'
    if n in bpy.data.node_groups: return bpy.data.node_groups[n]
    g=bpy.data.node_groups.new(n,'ShaderNodeTree');g.interface.new_socket('Occlusion',in_out='INPUT',socket_type='NodeSocketFloat');return g
def surface(maps,name,mat_file,size,rough=.8,cut=None,tint=(1,1,1),spec=.5):
    """cut: None for opaque, else the alpha cutoff."""
    d=mhmat(mat_file);folder=os.path.dirname(mat_file);find=lambda k:os.path.join(folder,os.path.basename(d[k])) if k in d and os.path.exists(os.path.join(folder,os.path.basename(d[k]))) else None
    m=bpy.data.materials.new(name);m.use_nodes=True;nt=m.node_tree;nt.nodes.clear()
    out=nt.nodes.new('ShaderNodeOutputMaterial');b=nt.nodes.new('ShaderNodeBsdfPrincipled');nt.links.new(b.outputs[0],out.inputs[0]);b.inputs['Roughness'].default_value=rough;b.inputs['Metallic'].default_value=0
    m.use_backface_culling=cut is None
    def tex(im,data):
        t=nt.nodes.new('ShaderNodeTexImage');t.image=im
        if data: im.colorspace_settings.name='Non-Color'
        return t
    c=find('diffuseTexture');
    if not c: raise Refuse(f'{name} has no colour map')
    a=maps.size(maps.read(c),size);col=rgb(a)*np.asarray(tint,np.float32)
    if cut is not None and a.shape[2] in (2,4):
        t=tex(maps.write(name+'_color.png',np.concatenate([col,a[...,-1:]],-1)),False)
        # "greater than cutoff" is the pattern the exporter turns into alphaMode MASK
        k=nt.nodes.new('ShaderNodeMath');k.operation='GREATER_THAN';k.inputs[1].default_value=cut;nt.links.new(t.outputs['Alpha'],k.inputs[0]);nt.links.new(k.outputs[0],b.inputs['Alpha'])
    else: t=tex(maps.write(name+'_color.jpg',col),False)
    nt.links.new(t.outputs['Color'],b.inputs['Base Color'])
    n=find('normalmapTexture')
    if n:
        x=nt.nodes.new('ShaderNodeNormalMap');x.inputs['Strength'].default_value=float(d.get('normalmapIntensity',1));nt.links.new(tex(maps.write(name+'_normal.png',rgb(maps.size(maps.read(n),size))),True).outputs['Color'],x.inputs['Color']);nt.links.new(x.outputs[0],b.inputs['Normal'])
    o=find('aomapTexture')
    if o:
        g=maps.size(maps.read(o),size//2)[...,:1];t=tex(maps.write(name+'_orm.jpg',np.concatenate([g,np.full_like(g,rough),np.zeros_like(g)],-1)),True)
        s=nt.nodes.new('ShaderNodeSeparateColor');nt.links.new(t.outputs['Color'],s.inputs[0]);nt.links.new(s.outputs['Green'],b.inputs['Roughness']);nt.links.new(s.outputs['Blue'],b.inputs['Metallic'])
        q=nt.nodes.new('ShaderNodeGroup');q.node_tree=gltf_occlusion();nt.links.new(s.outputs['Red'],q.inputs['Occlusion'])
    return m
def wear(ob,m): ob.data.materials.clear();ob.data.materials.append(m)

# ------------------------------------------------------------------ build
def activate(ob):
    bpy.ops.object.select_all(action='DESELECT');ob.select_set(True);bpy.context.view_layer.objects.active=ob
def build(r,out,tmp):
    HS=service('humanservice','HumanService');AS=service('assetservice','AssetService');TS=service('targetservice','TargetService')
    for o in list(bpy.data.objects): bpy.data.objects.remove(o)
    maps=Maps(tmp);notes=[];S=int(r['texture_size'])
    # Look up every name first, so a wrong one is refused before the slow steps.
    def unknown(kind,name,known): raise Refuse(f'No {kind} called {name}. There are: {", ".join(sorted(set(known))) or "none, so run setup.py again"}')
    rigs=[f[4:-5] for f in os.listdir(service('locationservice','LocationService').get_mpfb_data('rigs/standard')) if f.startswith('rig.')]
    if r['rig'] not in rigs: unknown('rig',r['rig'],rigs)
    def asset(kind,name):
        p=AS.find_asset_absolute_path(name,asset_subdir=kind);stem,end=os.path.splitext(name)
        if not p: unknown(kind,stem,[os.path.splitext(os.path.basename(f))[0] for f in (AS.list_mhmat_assets if end=='.mhmat' else AS.list_mhclo_assets)(kind)])
        return p
    parts=[('eyes','high-poly.mhclo','Eyes',dict(rough=.12,cut=.5,mat=asset('eyes',r['eyes']+'.mhmat'),size=512)),
           ('eyebrows',r['eyebrows']+'.mhclo','Eyebrows',dict(rough=.8,cut=.35,size=512,tint=r['hair_color'])),('eyelashes',r['eyelashes']+'.mhclo','Eyelashes',dict(rough=.8,cut=.35,size=512)),
           ('teeth','teeth_base.mhclo','Teeth',dict(rough=.35,size=512)),('tongue','tongue01.mhclo','Tongue',dict(rough=.4,size=256))]
    if r['hair']: parts.append(('hair',r['hair']+'.mhclo','Hair',dict(rough=.75,cut=.45,size=min(S,2048),tint=r['hair_color'])))
    for c in r['clothes']: parts.append(('clothes',c+'.mhclo','Clothes',dict(rough=.45 if 'shoes' in c else .85,size=S if 'shoes' not in c else S//2,cut=None)))
    files=[asset(kind,f) for kind,f,_,_ in parts];skin=asset('skins',r['skin']+'.mhmat')
    body=HS.create_human(macro_detail_dict=macros(r),feet_on_ground=False);lap('body')
    slider,tall,tried=fit_height(body,float(r['height']))
    if abs(tall-float(r['height']))>.02: notes.append(f'Height slider ends at {tall:.2f} m for this build; asked for {r["height"]} m')
    TS.bake_targets(body)
    if body.data.shape_keys: raise Refuse('Shape keys remained after baking')
    z=coords(body)[members(body,'body')][:,2].min();body.location.z=-z;activate(body);bpy.ops.object.transform_apply(location=True,rotation=True,scale=True);lap('height and bake')
    rig=HS.add_builtin_rig(body,r['rig']);lap('rig')
    made=[]
    for (kind,f,label,k),p in zip(parts,files):
        ob=HS.add_mhclo_asset(p,body,asset_type=label,subdiv_levels=0,material_type='NONE');src=k.pop('mat',None)
        if not src:
            line=next((l for l in open(p,encoding='utf8',errors='replace') if l.startswith('material ')),None)
            if not line: raise Refuse(f'{f} names no material')
            src=os.path.join(os.path.dirname(p),line.split(maxsplit=1)[1].strip())
        wear(ob,surface(maps,label if label!='Clothes' else os.path.basename(p)[:-6],src,**k));made.append(ob)
    # Shoes come with long socks that poke through trouser legs. Cut them 3 cm above the hem, where the leg hides them.
    outfit=[o for o in made if any(c in o.name for c in COVERS_BODY)];cut=0
    if outfit:
        hem=min(float(coords(o)[:,2].min()) for o in outfit)
        for ob in [o for o in made if 'shoes' in o.name]:
            import bmesh
            bm=bmesh.new();bm.from_mesh(ob.data);gone=[v for v in bm.verts if v.co.z>hem+.03];cut+=len(gone)
            if len(gone)<len(bm.verts): bmesh.ops.delete(bm,geom=gone,context='VERTS');bm.to_mesh(ob.data)
            bm.free()
    if cut: notes.append(f'Cut {cut} sock vertices hidden inside the trouser legs')
    lap('clothes, hair and face parts')
    wear(body,surface(maps,'Skin',skin,S,rough=.55));lap('skin')

    # Bake the masks: helper geometry, and the skin hidden under each garment.
    before=int(members(body,'body').sum());activate(body)
    for m in list(body.modifiers):
        if m.type=='MASK': bpy.ops.object.modifier_apply(modifier=m.name)
        elif m.type!='ARMATURE': body.modifiers.remove(m)
    after=len(body.data.vertices)
    bones={b.name for b in rig.data.bones}
    for ob in [body]+made:
        for m in list(ob.modifiers):
            if m.type!='ARMATURE': notes.append(f'{ob.name}: dropped modifier {m.type}');ob.modifiers.remove(m)
        for g in list(ob.vertex_groups):
            if g.name not in bones: ob.vertex_groups.remove(g)
        while len(ob.data.uv_layers)>1: ob.data.uv_layers.remove(ob.data.uv_layers[-1])
        ob.data.uv_layers[0].name='UVMap'
        free=sum(1 for v in ob.data.vertices if sum(e.weight for e in v.groups)<1e-6)
        if free: raise Refuse(f'{ob.name}: {free} vertices have no bone')
    # Soles reach below the bare feet, so lift everything until the lowest point stands on the ground.
    low=min(float(np.min(coords(o)[:,2])) for o in [body]+made);rig.location.z-=low;bpy.ops.object.select_all(action='DESELECT')
    for o in [rig,body]+made: o.select_set(True)
    bpy.context.view_layer.objects.active=rig;bpy.ops.object.transform_apply(location=True,rotation=False,scale=False)
    over=max(len([e for e in v.groups if e.weight>1e-4]) for ob in [body]+made for v in ob.data.vertices)
    activate(body)
    for ob in made: ob.select_set(True)
    bpy.ops.object.join();body.name=body.data.name=r['name']
    bpy.ops.object.vertex_group_limit_total(group_select_mode='ALL',limit=4);bpy.ops.object.vertex_group_normalize_all(group_select_mode='ALL',lock_active=False)
    rig.name=rig.data.name='Armature';lap('mask, join and weights')
    activate(rig);body.select_set(True)
    bpy.ops.export_scene.gltf(filepath=out,export_format='GLB',use_selection=True,export_yup=True,export_apply=False,export_morph=False,export_skins=True,export_influence_nb=4,export_all_influences=False,
        export_animations=False,export_tangents=False,export_image_format='AUTO',export_materials='EXPORT',export_rest_position_armature=True,export_cameras=False,export_lights=False,export_extras=False)
    lap('export')
    return dict(notes=notes,sole_lift=round(-low,4),height_slider=round(slider,3),height_metres=round(tall,3),skin_vertices_kept=[after,before],most_influences_before_limit=over)

def inspect(path):
    b=open(path,'rb').read();n=struct.unpack_from('<I',b,12)[0];j=json.loads(b[20:20+n]);at=28+n;A=j['accessors'];V=j['bufferViews'];o={}
    prims=[p for m in j['meshes'] for p in m['primitives']]
    o['joints']=[len(s['joints']) for s in j.get('skins',[])];o['nodes']=len(j['nodes']);o['meshes']=len(j['meshes']);o['morph_targets']=sum(len(p.get('targets',[])) for p in prims)
    o['vertices']=sum(A[p['attributes']['POSITION']]['count'] for p in prims);o['triangles']=sum(A[p['indices']]['count'] for p in prims)//3
    o['influence_sets']=max(len([a for a in p['attributes'] if a.startswith('JOINTS_')]) for p in prims)
    o['materials']=[dict(name=j['materials'][p['material']]['name'],triangles=A[p['indices']]['count']//3,alpha=j['materials'][p['material']].get('alphaMode','OPAQUE')) for p in prims]
    o['textures']=[]
    for im in j.get('images',[]):
        v=V[im['bufferView']];d=b[at+v.get('byteOffset',0):][:v['byteLength']]
        if d[:4]==b'\x89PNG': w,h=struct.unpack('>2I',d[16:24])
        else:
            i=2
            while d[i+1] not in (0xC0,0xC1,0xC2): i+=2+struct.unpack('>H',d[i+2:i+4])[0]
            h,w=struct.unpack('>2H',d[i+5:i+9])
        o['textures'].append(dict(name=im.get('name'),type=im['mimeType'].split('/')[1],width=w,height=h,kilobytes=round(len(d)/1024)))
    o['required_extensions']=j.get('extensionsRequired',[]);o['used_extensions']=j.get('extensionsUsed',[]);o['megabytes']=round(len(b)/2**20,2)
    return o

def main():
    a=sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else []
    if len(a)!=2: raise Refuse('Usage: blender -b -t 4 -P character.py -- recipe.json out.glb')
    recipe,out=os.path.abspath(a[0]),os.path.abspath(a[1]);details=os.path.splitext(out)[0]+'.json'
    if os.path.normcase(details)==os.path.normcase(recipe): raise Refuse('The details file would overwrite the recipe. Choose another name or folder for the model')
    r=load(recipe);TIMES['blender start']=None;_last[0]=time.time();tmp=tempfile.mkdtemp(prefix='character_')
    try: info=build(r,out,tmp)
    finally: shutil.rmtree(tmp,ignore_errors=True)
    s=dict(name=r['name'],recipe=r,glb=out);s.update(inspect(out));s.update(info);TIMES.pop('blender start');s['seconds']=dict(TIMES,script_total=round(time.time()-T0,2))
    json.dump(s,open(details,'w'),indent=1);print('CHARACTER',json.dumps({k:v for k,v in s.items() if k not in('recipe','textures','materials')}))
try: main()
except Refuse as e: print('REFUSED:',e);sys.exit(1)
except Exception: traceback.print_exc();sys.exit(1)
