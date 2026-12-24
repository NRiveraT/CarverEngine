import json,math
S='C:/carver-scratch/'
def rot(yaw,p):
    a=math.radians(yaw); c,s=math.cos(a),math.sin(a)
    return (c*p[0]+s*p[2],p[1],-s*p[0]+c*p[2])
def world(shape):
    # landmasses here only turn around Y
    r=shape['rotationDeg']; assert abs(r[0])<1e-3 and abs(r[2])<1e-3,r
    return [tuple(a+b for a,b in zip(shape['pos'],rot(r[1],p))) for p in shape['pathPoints']]
class Cam:
    def __init__(s,x,y,z,yaw,pitch,w,h,fov=75):
        s.e=(x,y,z); a,b=math.radians(yaw),math.radians(pitch)
        s.f=(-math.sin(a)*math.cos(b),math.sin(b),-math.cos(a)*math.cos(b))
        s.r=(math.cos(a),0,-math.sin(a))
        f,r=s.f,s.r
        s.u=(r[1]*f[2]-r[2]*f[1],r[2]*f[0]-r[0]*f[2],r[0]*f[1]-r[1]*f[0])
        s.w,s.h=w,h; s.k=h/2/math.tan(math.radians(fov)/2)
    def px(s,p):
        d=[p[i]-s.e[i] for i in range(3)]
        z=sum(d[i]*s.f[i] for i in range(3))
        if z<.05: return None
        x=sum(d[i]*s.r[i] for i in range(3)); y=sum(d[i]*s.u[i] for i in range(3))
        return (s.w/2+s.k*x/z,s.h/2-s.k*y/z,z)
if __name__=='__main__':
    c=json.load(open(S+'uilv/BobOmbBattlefield.carver.json'))
    for i in (1,2,3,4,15,26,27):
        q=next(x for x in c['shapes'] if x['id']==i)
        print(i,q['name'],'top',round(q['pos'][1],2),[ (round(p[0],1),round(p[2],1)) for p in world(q)])
    for i in (28,29):
        q=next(x for x in c['shapes'] if x['id']==i)
        print(i,q['name'],[tuple(round(v,1) for v in p) for p in world(q)])
