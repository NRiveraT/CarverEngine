# Scratch levels for the mockup: a room against a cliff, built from the engine's own solids.
import json,copy,math,sys,os
sys.path.insert(0,os.path.dirname(__file__))
from geo import S,rot
B=S+'uilv/'; OUT=S+'mock/lv/'; os.makedirs(OUT,exist_ok=True)
base=json.load(open(B+'BobOmbBattlefield.scene.json')); land=json.load(open(B+'BobOmbBattlefield.carver.json'))
YAW=11.0; FLOOR=-.55
X=rot(YAW,(1,0,0)); Z=rot(YAW,(0,0,1))
W,D,H,T=9.0,6.0,3.4,.3; BACK=.15
P=(22.0,FLOOR,20.55)                          # on the cliff face
def at(x,y,z):                                # room space: x along the cliff, z out of it, y above the floor
    return tuple(P[i]+X[i]*x+Z[i]*z+(y if i==1 else 0) for i in range(3))
def block(i,name,pos,size,op='Additive',mat='asset://bob34-white',**k):
    o=copy.deepcopy(base['objects'][0])
    o.update(id=i,name=name,brushType=op,material=mat,**k)
    o['transform']={'position':list(pos),'rotationDeg':[0,YAW,0],'scale':list(size)}
    return o
def profile(o,wall,shell):
    o['profile']={'kind':'Extrude','points':[[-.5,-.5],[.5,-.5],[.5,.5],[-.5,.5]],'path':[],'inset':0,'wall':wall,'shell':shell,'sweepWidth':.2,'segments':32,'degrees':360,'clip':False,'mirrored':False,'clipAngle':0,'clipHeight':.25}
    return o
def cut(i,name,pos,size,kind='Box',rounding=0.0):
    q=copy.deepcopy(next(x for x in land['shapes'] if x['id']==33))
    q.update(id=i,name=name,pos=list(pos),rotationDeg=[0,YAW,0],alignToNormal=False,blend=0.25)
    q['primitives'][0].update(kind=kind,size=list(size),rounding=rounding)
    return q
def level(name,cam,room=0,door=0,tunnel=0,open_top=True,lamp=True):
    s=copy.deepcopy(base); c=copy.deepcopy(land); o=s['objects']; n=900
    if room:
        zc=D/2+BACK
        o.append(profile(block(n,'Room',at(0,H/2,zc),(W,H,D)),T,False)); n+=1
        o.append(block(n,'Room floor',at(0,.06,zc),(W-.1,.12,D-.1),mat='asset://bob34-stone')); n+=1
    if door:
        o.append(block(n,'Door',at(door,1.05+.12,D+BACK-.15),(1.2,2.1,1.0),'Subtractive')); n+=1
    if tunnel:
        o.append(block(n,'Opening',at(tunnel,1.15+.12,BACK+.15),(1.7,2.3,1.2),'Subtractive')); n+=1
        c['shapes'].append(cut(700,'Tunnel',at(tunnel,1.15+.12,-3.0),(.85,1.15,3.6),rounding=.10))
        c['shapes'].append(cut(701,'Cave',at(tunnel-.4,1.85,-9.0),(3.4,1.75,3.0),rounding=1.1)); c['nextId']=702
        if lamp:
            L={"castShadows":False,"color":{"rgb":[1.0,.62,.28]},"emitterRadius":.19,"enabled":True,"fogScattering":1.0,"heightFieldShadows":False,"id":990,"intensity":60.0,"lightsFog":False,"name":"Lamp","position":list(at(tunnel+1.2,2.3,-8.2)),"range":16.0,"rotationDeg":[-90.0,0.0,0.0],"spotAngleDeg":35.0,"spotSoftness":.3,"type":"Point"}
            s['lights'].append(L)
            M=copy.deepcopy(L); M.update(id=991,name="Room lamp",position=list(at(1.5,2.6,2.6)),intensity=7.0,castShadows=False,range=9.0); s['lights'].append(M)
            N=copy.deepcopy(L); N.update(id=992,name='Tunnel lamp',position=list(at(tunnel+.2,2.0,-2.6)),intensity=9.0,range=7.0); s['lights'].append(N)
    if cam:                                    # something to stand on, never in view
        e=cam[:3]
        p=block(980,'stand',(e[0],e[1]-1.5175-.11,e[2]),(.7,.2,.7),'Standalone'); p['castShadows']=False; o.append(p)
    s['nextId']=1000
    json.dump(s,open(OUT+name+'.scene.json','w')); json.dump(c,open(OUT+name+'.carver.json','w'))
if __name__=='__main__':
    cam=tuple(float(v) for v in sys.argv[1].split(','))
    level('m0',cam); level('m1',cam,room=1); level('m2',cam,room=1,door=-1.6)
    level('m3',cam,room=1,door=-1.6,tunnel=1.2); level('big',cam,room=1,door=-1.6,tunnel=1.2); level('ui',None,room=1,door=-1.6,tunnel=1.2)
    level('in',None,room=1,door=-1.6,tunnel=1.2)
