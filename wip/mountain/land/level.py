# level.py name land|- height voxel [style] : writes levels/<name> into the mountain copy. "-" uses today's generated mountain on the same outline.
import json,sys,copy,shutil,struct
W="C:/carver-scratch/wt/"; L=W+"mountain/levels/"
name,land,height,voxel=sys.argv[1],sys.argv[2],float(sys.argv[3]),float(sys.argv[4]); style=sys.argv[5] if len(sys.argv)>5 else "alpine"
size=512.
if land!="-":
    with open(land,"rb") as f: h=struct.unpack("<4I4f",f.read(32))
    size=(h[2]-1)*h[4]; shutil.copyfile(land,L+name+".land")
s=json.load(open(L+"Meadow.scene.json")); c=json.load(open(L+"Meadow.carver.json"))
mats={m["name"]:m for m in s["materials"]["entries"]}
def mat(base,name,**k):
    m=copy.deepcopy(mats[base]); m["name"]=name
    for a,b in k.items(): m[a]={"rgb":b} if a in("baseColor","floorTint","dampTint") else b
    return m
col={"alpine":([.25,.255,.26],[.33,.315,.29],[.105,.125,.045]),"hills":([.23,.22,.19],[.27,.23,.17],[.12,.145,.05]),"canyon":([.40,.205,.115],[.44,.27,.17],[.30,.22,.11])}[style]
s["materials"]={"entries":[mat("Meadow / Cliff","Rock",baseColor=col[0],floorTint=[1,1,1],tilesPerMeter=.2,normalStrength=.8,geology="Strata"),
  mat("Meadow / Path","Scree",baseColor=col[1],tilesPerMeter=1.4,normalStrength=.9),mat("Meadow / Soil","Turf",baseColor=col[2],macroVariation=0)],"rock":"Rock","terrainContrast":.6}
if style=="alpine":
  s["materials"]["entries"].append(mat("Meadow / Soil","Snow",baseColor=[.80,.85,.92],macroVariation=.03,roughness=.7)); s["materials"]["snow"]={"elevation":72.,"enabled":True,"material":"Snow","slope":56.,"slopeFade":18.,"transition":30.}
s["materials"]["entries"].append(mat("Meadow / Bark","Ground",baseColor=[.075,.098,.032] if "plants" in sys.argv else [a*.95 for a in col[2]]))
s["models"]=[]; s["scatter"]=[]; s["organization"]=[]; s["playerStart"]=[1450,2,1450]
box=copy.deepcopy(json.load(open(L+"Meadow.scene.json"))["objects"][0]); box.update(id=1,name="Plain",shape="Box",model="",material="Ground",collides=True,castShadows=False); box["transform"]={"position":[0,-.53,0],"rotationDeg":[0,0,0],"scale":[3000,1,3000]}
s["objects"]=[box]
if "overcast" in sys.argv: s["render"]["sun"].update(sunIntensity=.7); s["render"]["clouds"]["coverage"]=.95; s["render"]["ambient"]=1.7; s["render"]["exposure"]=1.25
r=s["render"]; r["sun"]["azimuthDeg"]=60.; r["sun"]["elevationDeg"]=24.; r["fogDensity"]=.00035; r["fogStart"]=100.; r["plants"]={**r["plants"],"enabled":"plants" in sys.argv,"ground":["Turf"]}; r["exposure"]=.8; r["clouds"].update(base=330.,thickness=70.)
c["params"].update(voxelSize=voxel,simplifyRegularize="Off",simplifyError=next((float(a[6:]) for a in sys.argv if a.startswith("error=")),.7)); sh=c["shapes"][0]; sh["name"]="Mountain"; a=size/2
sh["pathPoints"]=[[-a,0,-a],[a,0,-a],[a,0,a],[-a,0,a]]; t=sh["terrain"]; t.update(noise=0,depth=6,material="")
t["relief"]={"azimuth":0.,"enabled":True,"erosion":.7,"fracture":.8,"height":height,"ridge":.65,"scale":60.,"seed":17,"strata":3.}
if land!="-": t["relief"].update(land="levels/"+name+".land",turf="Turf",scree="Scree")
c["shapes"]=[sh]
json.dump(s,open(L+name+".scene.json","w")); json.dump(c,open(L+name+".carver.json","w"))
