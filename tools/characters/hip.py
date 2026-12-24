"""Fits a clip to a character of another size. Scales the pelvis movement to the character's own hip height, then moves it up or down
until the lowest sole of the whole clip just touches the ground.

  python -I hip.py character.glb character_the_clip_was_made_on.glb clip_light.glb out.glb

Needs numpy, which the Python inside Blender has:
  "C:/Program Files/Blender Foundation/Blender 5.2/5.2/python/bin/python.exe" -I hip.py ...
"""
import sys,json,struct,os
sys.dont_write_bytecode=True                # keeps __pycache__ out of the project
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
import fit
np=fit.np
if len(sys.argv)!=5: sys.exit(__doc__)
me,made,clip,out=sys.argv[1:5];hip=lambda f:(lambda b:b.world({})[b.names.index('pelvis')][1,3])(fit.Body(f));k=hip(me)/hip(made)
b=bytearray(open(clip,'rb').read());n=struct.unpack_from('<I',b,12)[0];j=json.loads(bytes(b[20:20+n]))
for a in j['animations']:
    for c in a['channels']:
        if c['target']['path']=='translation':
            A=j['accessors'][a['samplers'][c['sampler']]['output']];v=j['bufferViews'][A['bufferView']];o=28+n+v.get('byteOffset',0);x=np.frombuffer(bytes(b[o:o+12*A['count']]),'<f4')*np.float32(k);b[o:o+12*A['count']]=x.astype('<f4').tobytes()
open(out,'wb').write(b)
body=fit.Body(me);cl=fit.Clip(out);shoe=next(n for n,*_ in body.pr if 'shoes' in n);low=min(body.skin(body.world(cl.at(body,t)),shoe)[:,1].min() for t in np.linspace(0,cl.len,40,endpoint=False))
for a in j['animations']:
    for c in a['channels']:
        if c['target']['path']=='translation':
            A=j['accessors'][a['samplers'][c['sampler']]['output']];v=j['bufferViews'][A['bufferView']];o=28+n+v.get('byteOffset',0);x=np.frombuffer(bytes(b[o:o+12*A['count']]),'<f4').reshape(-1,3).copy()
            up=np.linalg.inv(body.world({})[body.par[body.names.index('pelvis')]][:3,:3])@np.array([0,-low,0]);x+=up.astype('<f4');b[o:o+12*A['count']]=x.astype('<f4').tobytes()
open(out,'wb').write(b);print('ground shift cm',round(float(-low)*100,1),end='  ');print('hip scale',round(float(k),4),out.split('/')[-1])
