"""Writes the test meadow: levels/Meadow.scene.json, levels/Meadow.carver.json and the models of its
trees, bushes and boulders in assets/imported. Run from the project folder: python tools/meadow_level.py
Everything is computed from the numbers below, so the same call always writes the same level."""
import json,math,os,random,struct,sys

ROOT=os.path.abspath(os.path.join(os.path.dirname(__file__),'..'))

# ---- Meshes ---------------------------------------------------------------------------------------
def add(a,b): return (a[0]+b[0],a[1]+b[1],a[2]+b[2])
def sub(a,b): return (a[0]-b[0],a[1]-b[1],a[2]-b[2])
def mul(a,s): return (a[0]*s,a[1]*s,a[2]*s)
def dot(a,b): return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]
def cross(a,b): return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])
def unit(a):
    l=math.sqrt(dot(a,a))
    return mul(a,1/l) if l>1e-9 else (0,1,0)
def half(v): return struct.unpack('<H',struct.pack('<e',v))[0]

class Mesh:
    """Triangles in groups, one group per material."""
    def __init__(self): self.v=[]; self.n=[]; self.groups={}
    def vertex(self,p,n):
        self.v.append(p); self.n.append(n)
        return len(self.v)-1
    def tri(self,mat,a,b,c): self.groups.setdefault(mat,[]).extend((a,b,c))
    def tube(self,mat,points,radii,sides):
        rings=[]
        for i,p in enumerate(points):
            t=unit(sub(points[min(i+1,len(points)-1)],points[max(i-1,0)]))
            u=unit(cross(t,(.31,.17,.93) if abs(t[1])>.5 else (0,1,0))); w=cross(t,u)
            ring=[]
            for k in range(sides):
                a=2*math.pi*k/sides
                d=add(mul(u,math.cos(a)),mul(w,math.sin(a)))
                ring.append(self.vertex(add(p,mul(d,radii[i])),d))
            rings.append(ring)
        for r0,r1 in zip(rings,rings[1:]):
            for k in range(sides):
                a,b,c,d=r0[k],r0[(k+1)%sides],r1[(k+1)%sides],r1[k]
                for t in ((a,b,c),(a,c,d)):
                    face=cross(sub(self.v[t[1]],self.v[t[0]]),sub(self.v[t[2]],self.v[t[0]]))
                    self.tri(mat,*(t if dot(face,self.n[t[0]])>0 else (t[0],t[2],t[1])))
    def leaf(self,mat,at,along,side,length,width,normal):
        # A kite, bent a little, seen from both sides. Both take the light of the crown around them.
        up=unit(cross(side,along))
        mid=add(at,add(mul(along,length*.45),mul(up,-length*.06)))
        p=[at,add(mid,mul(side,width*.5)),add(mid,mul(side,-width*.5)),add(at,mul(along,length))]
        q=[self.vertex(x,normal) for x in p]
        for a,b,c in ((0,1,2),(1,3,2)):
            self.tri(mat,q[a],q[b],q[c]); self.tri(mat,q[a],q[c],q[b])
    def write(self,folder):
        order=list(self.groups)
        index=[i for m in order for i in self.groups[m]]
        out=bytearray(struct.pack('<3I',0x314d5643,len(self.v),len(index)))
        for p,n in zip(self.v,self.n): out+=struct.pack('<6fI',*p,*unit(n),0)
        out+=struct.pack('<%dI'%len(index),*index)
        h=1469598103934665603
        for b in out: h=((h^b)*1099511628211)&0xffffffffffffffff
        os.makedirs(folder,exist_ok=True)
        open(os.path.join(folder,'%d.cmesh'%h),'wb').write(out)
        slots=[]
        for m in order:
            pts=[self.v[i] for i in self.groups[m]]
            slots.append((m,len(self.groups[m]),[min(p[k] for p in pts) for k in range(3)],[max(p[k] for p in pts) for k in range(3)]))
        return str(h),slots,len(index)//3

def crown(mesh,rnd,ends,leaves,size,centre,mats,spread):
    """Leaves around the ends of the twigs. Their light follows the round of the whole crown."""
    per=max(1,leaves//len(ends))
    for e,direction in ends:
        tone=rnd.random()
        # A few large dark leaves inside close the gaps, the small ones around them make the outline.
        for _ in range(4):
            d=unit((rnd.gauss(0,1),rnd.gauss(0,1),rnd.gauss(0,1))); at=add(e,mul(d,spread*.38*rnd.random()))
            side=unit(cross(d,(rnd.gauss(0,1),rnd.gauss(0,1)+.6,rnd.gauss(0,1))))
            mesh.leaf(mats[0],sub(at,mul(d,size*1.3)),d,side,size*2.6,size*2.0,unit(add(sub(at,centre),(0,.3,0))))
        for _ in range(per):
            d=unit((rnd.gauss(0,1),rnd.gauss(0,.8),rnd.gauss(0,1)))
            at=add(e,mul(d,spread*rnd.random()**.5))
            out=unit(sub(at,centre))
            along=unit(add(add(mul(d,.7),mul(out,.5)),(rnd.gauss(0,.35),-.25+rnd.gauss(0,.3),rnd.gauss(0,.35))))
            side=unit(cross(along,(rnd.gauss(0,1),rnd.gauss(0,1)+.6,rnd.gauss(0,1))))
            up=cross(side,along)
            if up[1]<0: up=mul(up,-1)
            normal=unit(add(add(mul(out,1.0),mul(d,.35)),add(mul(up,.35),(0,.2,0))))
            s=size*rnd.uniform(.75,1.25)
            pick=tone*.6+rnd.random()*.4+.25*out[1]
            mesh.leaf(mats[0] if pick<.38 else mats[1] if pick<.8 else mats[2],at,along,side,s,s*.66,normal)

def branch(mesh,rnd,bark,at,direction,length,radius,depth,ends,sides,rise):
    pts=[at]; rad=[radius]; d=direction
    steps=4 if depth else 3
    for i in range(steps):
        d=unit(add(d,(rnd.gauss(0,.16),rise+rnd.gauss(0,.08),rnd.gauss(0,.16))))
        pts.append(add(pts[-1],mul(d,length/steps))); rad.append(radius*(1-.75*(i+1)/steps))
    mesh.tube(bark,pts,rad,sides)
    if depth==0:
        ends.append((pts[-1],d)); ends.append((pts[-2],d))
        return
    n=rnd.randint(3,4)
    for i in range(n):
        k=1+min(steps-1,int((i+.6)/n*steps))
        a=2*math.pi*(i/n+rnd.random()*.25)
        u=unit(cross(d,(.3,.9,.2))); w=cross(d,u)
        out=unit(add(mul(d,.62),add(mul(u,math.cos(a)*.8),mul(w,math.sin(a)*.8))))
        branch(mesh,rnd,bark,pts[k],out,length*rnd.uniform(.52,.7),rad[k]*.6,depth-1,ends,max(3,sides-2),rise)
    ends.append((pts[-1],d))

def tree(seed,height,trunk,width,leaves,size,mats,bark,slim):
    rnd=random.Random(seed); m=Mesh(); ends=[]
    pts=[(0,-.5,0),(0,0,0)]; rad=[trunk*1.7,trunk*1.35]; d=(0,1,0); n=7
    for i in range(n):
        d=unit(add(d,(rnd.gauss(0,.07),.25,rnd.gauss(0,.07))))
        pts.append(add(pts[-1],mul(d,height*.82/n))); rad.append(trunk*(1-.8*(i+1)/n))
    m.tube(bark,pts,rad,8)
    count=13 if slim else 11
    for i in range(count):
        f=(i+rnd.random()*.5)/count
        k=.30+.68*f
        p=k*(len(pts)-2)+1; j=min(int(p),len(pts)-2); at=add(mul(pts[j],1-(p-j)),mul(pts[j+1],p-j))
        a=2.39996*i+rnd.uniform(-.3,.3)
        up=.35+1.1*f if not slim else .7+.9*f
        out=unit((math.cos(a),up,math.sin(a)))
        reach=width*(1.05-.75*f*f if not slim else .95-.5*f)*rnd.uniform(.8,1.1)
        branch(m,rnd,bark,at,out,reach,trunk*.42*(1-.55*f),1,ends,5,.07)
    centre=(0,height*.60,0)
    crown(m,rnd,ends,leaves,size,centre,mats,width*.235 if not slim else width*.29)
    return m

def bush(seed,height,width,leaves,size,mats,bark):
    rnd=random.Random(seed); m=Mesh(); ends=[]
    for i in range(9):
        a=2.39996*i+rnd.uniform(-.3,.3); out=unit((math.cos(a)*.8,1.0+rnd.random()*.5,math.sin(a)*.8))
        branch(m,rnd,bark,(math.cos(a)*.08,-.1,math.sin(a)*.08),out,height*rnd.uniform(.55,.95),.022,1,ends,4,.02)
    crown(m,rnd,ends,leaves,size,(0,height*.35,0),mats,width*.26)
    return m

def boulder(seed,sx,sy,sz,cuts):
    rnd=random.Random(seed); m=Mesh()
    t=(1+5**.5)/2
    v=[unit(p) for p in ((-1,t,0),(1,t,0),(-1,-t,0),(1,-t,0),(0,-1,t),(0,1,t),(0,-1,-t),(0,1,-t),(t,0,-1),(t,0,1),(-t,0,-1),(-t,0,1))]
    f=[(0,11,5),(0,5,1),(0,1,7),(0,7,10),(0,10,11),(1,5,9),(5,11,4),(11,10,2),(10,7,6),(7,1,8),(3,9,4),(3,4,2),(3,2,6),(3,6,8),(3,8,9),(4,9,5),(2,4,11),(6,2,10),(8,6,7),(9,8,1)]
    for _ in range(3):
        mid={}; g=[]
        def m0(a,b):
            k=(min(a,b),max(a,b))
            if k not in mid: v.append(unit(mul(add(v[a],v[b]),.5))); mid[k]=len(v)-1
            return mid[k]
        for a,b,c in f:
            x,y,z=m0(a,b),m0(b,c),m0(c,a); g+=[(a,x,z),(b,y,x),(c,z,y),(x,y,z)]
        f=g
    planes=[(unit((rnd.gauss(0,1),rnd.gauss(.15,.8),rnd.gauss(0,1))),rnd.uniform(.62,.86)) for _ in range(cuts)]
    waves=[(unit((rnd.gauss(0,1),rnd.gauss(0,1),rnd.gauss(0,1))),rnd.uniform(2,7),rnd.random()*6.28,rnd.uniform(.012,.035)) for _ in range(14)]
    pts=[]
    for p in v:
        r=1.0
        for n,d in planes:
            c=dot(p,n)
            if c>1e-3: r=min(r,d/c+.015*rnd.random())
        r+=sum(a*math.sin(dot(p,n)*w+o) for n,w,o,a in waves)
        q=mul(p,r); pts.append((q[0]*sx,q[1]*sy,q[2]*sz))
    normal=[(0,0,0)]*len(pts)
    for a,b,c in f:
        n=cross(sub(pts[b],pts[a]),sub(pts[c],pts[a]))
        for k in (a,b,c): normal[k]=add(normal[k],n)
    for p,n in zip(pts,normal): m.vertex(p,unit(n))
    for a,b,c in f: m.tri('Meadow / Boulder',a,b,c)
    return m

# ---- Level ----------------------------------------------------------------------------------------
def material(name,rgb,rough,**more):
    m={"alphaCutoff":.5,"alphaImported":False,"alphaMask":False,"assetId":"","baseColor":{"rgb":list(rgb)},"baseMap":"",
       "dampFalloff":1.0,"dampHeight":0.0,"dampTint":{"rgb":[1,1,1]},"emission":{"rgb":[0,0,0]},"emissionMap":"","floorSlope":.65,
       "floorTint":{"rgb":[1,1,1]},"geology":"Off","macroVariation":0.0,"metallic":0.0,"name":name,"normalMap":"","normalStrength":1.0,
       "occlusionStrength":1.0,"offsetU":0.0,"offsetV":0.0,"opacity":1.0,"ormMap":"","overrides":[],"parentId":"","projection":"Triplanar",
       "rotationDeg":0.0,"roughness":rough,"shaderId":"builtin/standard","textureOpacity":False,"tilesPerMeter":1.0}
    m.update(more)
    return m

def form(id,name,kind,points,pos,blend,terrain,relief=None,profile=None):
    t={"depth":4.0,"frequency":.12,"grading":"Both","kind":kind,"material":"","noise":0.0,"overrides":[],
       "profile":{"bankDeg":0.0,"left":2.0,"right":2.0,"width":4.0},"reach":4.0,"refine":False,"relative":False,
       "relief":{"azimuth":0.0,"enabled":False,"erosion":.4,"fracture":.65,"height":8.0,"ridge":.65,"scale":6.0,"seed":17,"strata":.8},
       "skirt":0.0,"slopeLimit":0.0,"solidPath":False}
    t.update(terrain)
    if relief: t["relief"].update(relief,enabled=True)
    if profile: t["profile"].update(profile)
    return {"alignToNormal":True,"aroundDeg":90.0,"attach":{"height":0.0,"id":0,"kind":"None","s":0.0},"blend":blend,"closedPath":kind=="Landmass",
            "floorCut":False,"id":id,"layer":{"enabled":True,"locked":False,"strength":1.0,"support":0,"visible":True},"mode":"Fill","name":name,
            "pathPoints":[list(map(float,p)) for p in points],"pathRadius":1.6,"pos":list(map(float,pos)),"primitives":[],"rotationDeg":[0.0,0.0,0.0],"terrain":t}

def oval(sx,sz,n=12,wobble=.06,seed=1):
    r=random.Random(seed); out=[]
    for i in range(n):
        a=2*math.pi*i/n; k=1+r.uniform(-wobble,wobble); c,s=math.cos(a),math.sin(a)
        # Squarer than an ellipse, so relief has room.
        e=1/max(abs(c)**3+abs(s)**3,1e-6)**(1/3)
        out.append((.5*sx*c*e*k,0,.5*sz*s*e*k))
    return out

SOIL,DIRT,ROCK='Meadow / Soil','Meadow / Path','Meadow / Cliff'
shapes=[
 form(1,'Valley floor','Landmass',[(-84,0,-84),(0,0,-88),(84,0,-84),(88,0,0),(84,0,84),(0,0,88),(-84,0,84),(-88,0,0)],(0,0,0),0,
      {"depth":7,"noise":1.05,"frequency":.026}),
 form(2,'West ridge','Landmass',oval(66,150,14,.05,2),(-57,-1.3,-4),0,{"depth":5},
      {"azimuth":84,"height":16,"scale":26,"ridge":.95,"fracture":.62,"erosion":.45,"strata":0,"seed":31}),
 form(3,'East ridge','Landmass',oval(62,138,14,.05,3),(57,-1.3,8),0,{"depth":5},
      {"azimuth":97,"height":12.5,"scale":23,"ridge":.95,"fracture":.55,"erosion":.5,"strata":0,"seed":57}),
 form(4,'North crag','Landmass',oval(112,56,14,.06,4),(10,-1.4,-64),0,{"depth":5},
      {"azimuth":4,"height":31,"scale":14,"ridge":.72,"fracture":.78,"erosion":.35,"strata":1.5,"seed":27}),
 form(5,'South rise','Landmass',oval(124,38,12,.05,5),(-4,-1.3,74),0,{"depth":5},
      {"azimuth":2,"height":8,"scale":22,"ridge":1,"fracture":.4,"erosion":.5,"strata":0,"seed":71}),
 form(6,'Knoll','Landmass',oval(46,40,12,.07,6),(23,-1.2,18),0,{"depth":4},
      {"azimuth":35,"height":6.4,"scale":20,"ridge":1,"fracture":.35,"erosion":.5,"strata":0,"seed":13}),
 # A low crag beside the path: walls of rock, a top and ledges that hold plants.
 form(7,'Path crag','Landmass',[(-6.5,0,-3.4),(-1.8,.35,-4.6),(3.6,.2,-3.8),(6.4,-.5,-.6),(4.2,-.7,2.6),(.4,-.2,3.3),(-3.9,.1,3.7),(-7.2,-.3,.8)],
      (-19,3.4,9),.7,{"depth":5.6,"skirt":1.1,"noise":.45,"frequency":.22}),
 form(8,'Path crag step','Landmass',[(-3.6,0,-2.4),(1.4,.2,-2.9),(4.3,-.2,-.5),(2.6,-.3,2.3),(-1.6,.1,2.7),(-4.2,0,.5)],
      (-12.4,1.7,11.2),.6,{"depth":3.8,"skirt":.9,"noise":.35,"frequency":.25}),
]
def along(points,step):
    """The same curve with a point every step metres. A path takes the height of the ground at its points only."""
    out=[]
    for i in range(len(points)-1):
        p=[points[min(max(k,0),len(points)-1)] for k in range(i-1,i+3)]
        n=max(1,round(math.dist(p[1],p[2])/step))
        for j in range(n):
            t=j/n
            out.append(tuple(round(.5*(2*b+(c-a)*t+(2*a-5*b+4*c-d)*t*t+(3*b-a-3*c+d)*t**3),3) for a,b,c,d in zip(*p)))
    return out+[points[-1]]
path=along([(6,86),(3,78),(-3.5,70),(-5.5,61),(-1,52),(4.0,44),(2.0,34),(-3.0,24),(-6.5,13),(-5.5,1),(1.5,-9),(9.5,-18),(11,-27),(5.5,-35),(1,-42)],2.5)
shapes.append(form(20,'Footpath','SurfacePath',[(x,.02,z) for x,z in path],(0,0,0),0,
      {"depth":1.0,"material":DIRT,"relative":True,"reach":3.0},profile={"width":1.5,"left":.9,"right":.9}))

carver={"background":"Empty","chambers":[],"exterior":{},"nextId":100,"orderedShapes":True,"passages":[],"shapes":shapes,"standaloneBase":False,"version":4,
        "params":{"blend":.45,"domeClearance":.5,"floorFillet":.4,"floorNoise":.1,"mesher":"SurfaceNets","noiseAmp":0.0,"noiseFreq":.12,"noiseOctaves":3,
                  "seed":914,"simplify":True,"simplifyError":.3,"simplifyRegularize":"Full","voxelSize":.5}}
del carver["exterior"]

LEAF=['Meadow / Leaf dark','Meadow / Leaf','Meadow / Leaf light']
BIRCH=['Meadow / Birch dark','Meadow / Birch','Meadow / Birch light']
materials=[
 material(SOIL,(.092,.072,.048),.95,macroVariation=.30),
 material(DIRT,(.185,.142,.094),.95,macroVariation=.34,geology='Scree',tilesPerMeter=3.7,normalStrength=.28,occlusionStrength=.3),
 material(ROCK,(.240,.230,.212),.86,macroVariation=.34,geology='Strata',tilesPerMeter=.13,normalStrength=.6,occlusionStrength=.25,
          floorSlope=.55,floorTint={"rgb":[.62,.74,.40]}),
 material('Meadow / Boulder',(.228,.220,.204),.86,macroVariation=.30,geology='Strata',tilesPerMeter=.45,normalStrength=.4,occlusionStrength=.25,
          floorSlope=.62,floorTint={"rgb":[.70,.82,.46]}),
 material('Meadow / Bark',(.105,.082,.060),.92,projection='Auto'),
 material('Meadow / Birch bark',(.52,.49,.43),.85,projection='Auto'),
 material(LEAF[0],(.048,.104,.025),.72,projection='Auto'),
 material(LEAF[1],(.080,.158,.034),.70,projection='Auto'),
 material(LEAF[2],(.135,.222,.046),.68,projection='Auto'),
 material(BIRCH[0],(.076,.140,.032),.72,projection='Auto'),
 material(BIRCH[1],(.125,.200,.042),.70,projection='Auto'),
 material(BIRCH[2],(.200,.265,.058),.68,projection='Auto'),
]

models={
 'Meadow oak A':tree(11,8.2,.24,3.4,7700,.215,LEAF,'Meadow / Bark',False),
 'Meadow oak B':tree(23,6.6,.19,2.7,5700,.20,LEAF,'Meadow / Bark',False),
 'Meadow birch A':tree(37,9.0,.13,1.8,4300,.165,BIRCH,'Meadow / Birch bark',True),
 'Meadow birch B':tree(41,7.4,.11,1.5,3400,.155,BIRCH,'Meadow / Birch bark',True),
 'Meadow bush A':bush(53,1.6,1.7,1500,.125,LEAF,'Meadow / Bark'),
 'Meadow bush B':bush(59,1.1,1.5,1200,.11,BIRCH,'Meadow / Bark'),
 'Meadow boulder A':boulder(61,1.5,1.05,1.2,9),
 'Meadow boulder B':boulder(67,.85,.62,1.05,8),
 'Meadow boulder C':boulder(73,.42,.30,.36,7),
}
listed=[]; count={}
for name,mesh in models.items():
    revision,slots,count[name]=mesh.write(os.path.join(ROOT,'assets','imported'))
    listed.append({"assetId":"","completeMaps":True,"name":name,"revision":revision,"scale":1.0,"source":"",
                   "slots":[{"key":"slot%d"%i,"material":m,"count":n,"lo":lo,"hi":hi} for i,(m,n,lo,hi) in enumerate(slots)]})

# name, x, z, height above the ground at its foot, turn, size. The heights come from ground.json, which the
# engine writes (--plant-ground), because the land is only known there.
place=[
 ('Meadow oak A',14.5,28,0,20,1.0),('Meadow oak B',25,12,0,140,1.05),('Meadow oak A',-31,34,0,200,1.1),('Meadow oak B',-26,41,0,60,.95),
 ('Meadow oak A',38,-8,0,300,1.15),('Meadow oak B',45,-2,0,15,1.1),('Meadow oak A',-36,-22,0,80,1.0),('Meadow oak B',-41,-15,0,170,1.0),
 ('Meadow birch A',-13,-24,0,10,1.0),('Meadow birch B',-10.4,-26.5,0,120,1.05),('Meadow birch A',-15.6,-28,0,230,.92),('Meadow birch B',-17.5,-23,0,320,.95),
 ('Meadow birch A',22,-33,0,75,1.0),('Meadow birch B',25,-30.6,0,190,1.0),('Meadow birch A',27,52,0,40,1.05),('Meadow birch B',30,49,0,290,1.0),
 ('Meadow bush A',-17,2.4,0,0,1.0),('Meadow bush B',-14.2,3.4,0,90,1.0),('Meadow bush A',10.6,30.8,0,200,.9),('Meadow bush B',18.6,24.4,0,30,1.1),
 ('Meadow bush A',-24.4,14.6,0,70,1.15),('Meadow bush B',-9.6,-21.4,0,10,1.0),('Meadow bush A',17.4,-36,0,120,1.1),('Meadow bush B',-28,36,0,250,1.2),
 ('Meadow bush A',34,-12,0,160,1.2),('Meadow bush B',30,-5,0,300,1.0),('Meadow bush A',-20,52,0,20,1.0),('Meadow bush B',13,60,0,80,.9),
 ('Meadow boulder A',-10.4,57.4,-.25,30,1.0),('Meadow boulder B',-9.0,55.8,-.2,110,1.0),('Meadow boulder C',-8.2,57.2,-.08,10,1.0),
 ('Meadow boulder A',7.6,-15.0,-.3,250,1.3),('Meadow boulder B',9.0,-13.2,-.2,60,1.1),('Meadow boulder C',6.2,-13.4,-.08,200,1.2),
 ('Meadow boulder B',-9.0,16.4,-.2,300,1.2),('Meadow boulder C',-8.2,14.6,-.08,45,1.1),('Meadow boulder A',-3.0,-38,-.3,100,1.5),
 ('Meadow boulder C',7.0,40.2,-.08,0,1.0),('Meadow boulder B',8.4,41.8,-.22,180,.9),('Meadow boulder A',29,30,-.3,15,1.2),('Meadow boulder B',-40,20,-.2,210,1.6),
]
GROUND=os.path.join(ROOT,'levels','Meadow.ground.json')
ground=json.load(open(GROUND)) if os.path.exists(GROUND) else {}
objects=[]
for i,(model,x,z,lift,turn,size) in enumerate(place):
    y=ground.get('%g,%g'%(x,z),0.0)+lift
    objects.append({"albedo":{"rgb":[1,1,1]},"autoClip":True,"bevels":[],"brushType":"Standalone","castShadows":True,"collides":'boulder' in model,"cutBevels":[],
        "faceMaterials":{k:"" for k in ("negativeX","negativeY","negativeZ","positiveX","positiveY","positiveZ")},"id":200+i,"material":"","mobility":"Static",
        "model":model,"modelId":"","name":model.replace('Meadow ','').capitalize()+' %d'%(i+1),"overrides":[],"shape":"Box",
        "transform":{"position":[x,y,z],"rotationDeg":[0.0,float(turn),0.0],"scale":[size,size,size]}})
start=ground.get('0,58',0.0)
scene={"actors":[],"lights":[],"materials":{"entries":materials,"rock":SOIL,"cliff":{"enabled":True,"material":ROCK,"slope":39.0,"slopeFade":9.0,"weathering":.45},
          "terrainContrast":.6},
       "models":listed,"nextId":1000,"objects":objects,"organization":[],"playerStart":[0.0,start+.1,58.0],"rockPaint":[],"scatter":[],
       "render":{
         "sun":{"azimuthDeg":262.0,"elevationDeg":27.0,"sunColor":{"rgb":[1.0,.90,.74]},"sunIntensity":3.4,
                "skyTop":{"rgb":[.20,.35,.60]},"skyHorizon":{"rgb":[.60,.73,.86]},"ground":{"rgb":[.13,.14,.075]}},
         "clouds":{"enabled":True,"base":150.0,"thickness":46.0,"size":170.0,"coverage":.33,"density":.75,"reach":1300.0,"wind":[4.0,2.0],"quality":1,"seed":11},
         "plants":{"cover":{"preset":"Meadow","amount":1.0,"height":1.06,"flowers":1.2,"wild":0.0,"dry":.1,"steepest":57.0,"heights":[-10000.0,10000.0],"seed":7,"rules":1},"windDeg":63.4,"windSpeed":2.9,"gusts":.6},
         "ambient":.95,"exposure":.76,"fovDeg":70.0,"fogColor":{"rgb":[.55,.68,.80]},"fogDensity":.0021,"fogStart":18.0,
         "skyOcclusion":False,"skyAmbientFloor":.41,"hybridLighting":False,"lightingMode":"Approximate","autoBakeProbes":False,"autoReflections":False,
         "sunShadows":True,"sunAngularDiameter":.9,"volumetricFog":False,"grade":{"bloom":True,"contrast":1.06,"radius":1.0,"saturation":1.04,"strength":.04,"threshold":1.2,"warmth":.02}}}
json.dump(scene,open(os.path.join(ROOT,'levels','Meadow.scene.json'),'w'),indent=1)
json.dump(carver,open(os.path.join(ROOT,'levels','Meadow.carver.json'),'w'),indent=1)
print('triangles',count,'in all',sum(count[p[0]] for p in place))
if '--points' in sys.argv: print(';'.join('%g,%g'%(p[1],p[2]) for p in place)+';0,58')
