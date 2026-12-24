"""Measures how well a clip fits a character. Plays it the way Carver does: the clip's values replace those of the bone with the same name.

  python -I fit.py character.glb clip.glb

Needs numpy, which the Python inside Blender has:
  "C:/Program Files/Blender Foundation/Blender 5.2/5.2/python/bin/python.exe" -I fit.py character.glb clip.glb
"""
import sys,json,struct
try: import numpy as np
except ImportError: sys.exit('This script needs numpy. The Python inside Blender has it: "C:/Program Files/Blender Foundation/Blender 5.2/5.2/python/bin/python.exe" -I')
CT={5121:('u1',1),5123:('<u2',2),5125:('<u4',4),5126:('<f4',4)};NC=dict(SCALAR=1,VEC2=2,VEC3=3,VEC4=4,MAT4=16)
def glb(f):
    b=open(f,'rb').read();n=struct.unpack_from('<I',b,12)[0];return json.loads(b[20:20+n]),b[28+n:]
def read(j,bn,i):
    a=j['accessors'][i];v=j['bufferViews'][a['bufferView']];t,s=CT[a['componentType']];c=NC[a['type']];o=v.get('byteOffset',0)+a.get('byteOffset',0);st=v.get('byteStride') or s*c
    r=np.stack([np.frombuffer(bn,t,a['count'],o+k*s) if st==s else np.ndarray((a['count'],),t,bn,o+k*s,(st,)) for k in range(c)],1);return r/np.iinfo(t).max if a.get('normalized') else r
def quat(q):
    x,y,z,w=np.asarray(q,float)/np.linalg.norm(q);return np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
def trs(t,r,s): m=np.eye(4);m[:3,:3]=quat(r)*np.asarray(s);m[:3,3]=t;return m
class Body:
    def __init__(s,f):
        s.j,s.b=glb(f);N=s.j['nodes'];s.names=[n.get('name') for n in N];s.par=[-1]*len(N)
        for i,n in enumerate(N):
            for c in n.get('children',[]): s.par[c]=i
        s.rest=[(n.get('translation',[0,0,0]),n.get('rotation',[0,0,0,1]),n.get('scale',[1,1,1])) for n in N];sk=s.j['skins'][0];s.jo=sk['joints'];s.ib=read(s.j,s.b,sk['inverseBindMatrices']).reshape(-1,4,4).transpose(0,2,1).astype(float);s.pr=[]
        for m in s.j['meshes']:
            for p in m['primitives']:
                a=p['attributes'];s.pr.append((s.j['materials'][p['material']]['name'],read(s.j,s.b,a['POSITION']).astype(float),read(s.j,s.b,a['JOINTS_0']).astype(int),read(s.j,s.b,a['WEIGHTS_0']).astype(float)))
    def world(s,over):
        W=[None]*len(s.names)
        def go(i):
            if W[i] is None: t,r,sc=s.rest[i];o=over.get(i,{});m=trs(o.get('translation',t),o.get('rotation',r),o.get('scale',sc));W[i]=m if s.par[i]<0 else go(s.par[i])@m
            return W[i]
        for i in range(len(W)): go(i)
        return W
    def skin(s,W,mat):
        M=np.stack([W[j]@s.ib[k] for k,j in enumerate(s.jo)]);out=[]
        for n,p,J,w in s.pr:
            if n==mat or mat is None: h=np.c_[p,np.ones(len(p))];out.append(np.einsum('vk,vkab,vb->va',w/w.sum(1,keepdims=True),M[J],h)[:,:3])
        return np.concatenate(out)
class Clip:
    def __init__(s,f,k=0):
        s.j,s.b=glb(f);a=s.j['animations'][k];s.tr=[(s.j['nodes'][c['target']['node']]['name'],c['target']['path'],read(s.j,s.b,a['samplers'][c['sampler']]['input'])[:,0],read(s.j,s.b,a['samplers'][c['sampler']]['output'])) for c in a['channels']];s.len=max(t[-1] for _,_,t,_ in s.tr)
    def at(s,body,t):
        o={}
        for n,p,T,V in s.tr:
            if n not in body.names: continue
            i=min(np.searchsorted(T,t),len(T)-1);k=max(i-1,0);u=0 if i==k else np.clip((t-T[k])/(T[i]-T[k]),0,1);a,b=V[k].astype(float),V[i].astype(float)
            if p=='rotation' and a@b<0: b=-b
            v=a*(1-u)+b*u;o.setdefault(body.names.index(n),{})[p]=v/np.linalg.norm(v) if p=='rotation' else v
        return o
if __name__=='__main__':
    if len(sys.argv)!=3: sys.exit(__doc__)
    b=Body(sys.argv[1]);c=Clip(sys.argv[2]);shoe=next(n for n,*_ in b.pr if 'shoes' in n);N=b.names.index;low=[];feet=[];stat=[];hands=[]
    R=b.world({});rb=lambda W,x,y:np.linalg.norm(W[N(x)][:3,3]-W[N(y)][:3,3])
    for t in np.linspace(0,c.len,40,endpoint=False):
        W=b.world(c.at(b,t));v=b.skin(W,shoe);low.append(v[:,1].min());L,Rr=v[v[:,0]>0],v[v[:,0]<=0]
        feet.append((W[N('ball_l')][:3,3],W[N('ball_r')][:3,3]));stat.append([rb(W,*p) for p in(('thigh_l','calf_l'),('calf_l','foot_l'),('upperarm_l','lowerarm_l'),('clavicle_l','upperarm_l'),('neck_01','head'))])
        hands.append(min(abs(W[N('hand_l')][0,3]-W[N('thigh_l')][0,3]),abs(W[N('hand_r')][0,3]-W[N('thigh_r')][0,3])))
    rest=[rb(R,*p) for p in(('thigh_l','calf_l'),('calf_l','foot_l'),('upperarm_l','lowerarm_l'),('clavicle_l','upperarm_l'),('neck_01','head'))];low=np.array(low);f=np.array(feet)
    print(sys.argv[1].split('/')[-1],'+',sys.argv[2].split('/')[-1],f'{c.len:.2f}s');print('  sole height over the cycle, cm: lowest %.1f  highest-low %.1f  mean %.1f'%(low.min()*100,low.max()*100,low.mean()*100))
    print('  bone length in clip / own length: thigh %.3f shin %.3f upper arm %.3f collar %.3f neck %.3f'%tuple(np.mean(stat,0)/rest));print('  hands beside thighs, closest cm %.1f'%(min(hands)*100));print('  stride (ball of foot front to back) m %.2f'%(np.ptp(f[:,0,2])))
