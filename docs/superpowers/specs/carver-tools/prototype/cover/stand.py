# stand.py level x,y,z,yaw,pitch : adds a small step under the camera so the player does not fall out of the picture
import json,sys
S='C:/carver-scratch'
p=S+'/cover/root/levels/'+sys.argv[1]+'.scene.json'; d=json.load(open(p,encoding='utf8'))
x,y,z=[float(v) for v in sys.argv[2].split(',')[:3]]
d['objects']=[o for o in d['objects'] if o['name']!='Stand']
o=json.loads(json.dumps(d['objects'][0])); o.update(id=d['nextId'],name='Stand',brushType='Standalone',shape='Box',material='',model='',modelId='',collides=True,castShadows=False,bevels=[],cutBevels=[])
o['transform']={'position':[x,y-1.62-.1,z],'rotationDeg':[0,0,0],'scale':[.5,.1,.5]}; d['nextId']+=1; d['objects'].append(o)
json.dump(d,open(p,'w',encoding='utf8'))
