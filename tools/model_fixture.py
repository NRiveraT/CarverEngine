"""Generate a two-slot static signal lamp in both glTF containers."""
import base64
import json
import struct
from pathlib import Path
root = Path(__file__).resolve().parents[1] / "assets" / "models"
root.mkdir(exist_ok=True, parents=True)
binary = bytearray()
doc = {"asset":{"version":"2.0"}, "scene":0, "scenes":[{"nodes":[0]}],
       "nodes":[{"children":[1,2]}, {"mesh":0,"translation":[0,.5,0]},
                {"mesh":1,"translation":[0,1.125,0],"scale":[-.75,.25,.75]}],
       "meshes":[], "accessors":[], "bufferViews":[], "materials":[]}


def stream(values,kind,fmt):
    start=len(binary)
    for v in values:
        binary.extend(struct.pack("<"+fmt,*v))
    idx=len(doc["accessors"])
    doc["bufferViews"].append({"buffer":0,"byteOffset":start,"byteLength":len(binary)-start})
    acc={"bufferView":idx,"componentType":5123 if fmt=="H" else 5126,"count":len(values),"type":kind}
    if idx==0:
        acc.update(min=[-.5]*3,max=[.5]*3)
    doc["accessors"].append(acc)
    return idx


verts, norms, uv, indices = [], [], [], []
for axis in range(3):
    for sign in [-1,1]:
        base=len(verts)
        for x,y in [(0,0),(1,0),(1,1),(0,1)]:
            p=[0]*3
            p[axis]=sign*.5
            p[(axis+1)%3]=(x-.5)*sign
            p[(axis+2)%3]=y-.5
            verts.append(p)
            norms.append([sign if i==axis else 0 for i in range(3)])
            uv.append([x,y])
        indices.extend([(base+k,) for k in (0,1,2,0,2,3)])
attrs={"POSITION":stream(verts,"VEC3","3f"),"NORMAL":stream(norms,"VEC3","3f"),"TEXCOORD_0":stream(uv,"VEC2","2f")}
idx=stream(indices,"SCALAR","H")
image=(root.parent/"textures"/"slate_base.png").read_bytes()
doc["images"]=[{"bufferView":4,"mimeType":"image/png"}]
doc["textures"]=[{"source":0}]
doc["bufferViews"].append({"buffer":0,"byteOffset":len(binary),"byteLength":len(image)})
binary.extend(image)
for i,color in enumerate([[.4,.5,.7,1],[1,.5,.1,1]]):
    pbr={"baseColorFactor":color,"metallicFactor":0,"roughnessFactor":.74}
    if not i:
        pbr["baseColorTexture"]={"index":0}
    doc["materials"].append({"name":["Housing","Lens"][i],"pbrMetallicRoughness":pbr})
    doc["meshes"].append({"primitives":[{"material":i,"attributes":attrs,"indices":idx}]})
doc["buffers"]=[{"byteLength":len(binary)}]
def chunk(label,b,pad):
    b+=pad*((-len(b))%4)
    return struct.pack("<I4s",len(b),label)+b
body=chunk(b"JSON",json.dumps(doc).encode(),b" ")+chunk(b"BIN\0",binary,b"\0")
def write(name,data):
    file=root/name
    if file.exists() and file.read_bytes()!=data:
        raise FileExistsError(file)
    file.write_bytes(data)
write("Signal.glb",struct.pack("<4sII",b"glTF",2,len(body)+12)+body)
write("Signal.bin",binary)
doc["buffers"][0]["uri"]="Signal.bin"
write("Signal.gltf",json.dumps(doc,indent=2).encode())
