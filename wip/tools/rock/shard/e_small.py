import sys
p='AdaptiveTerrain.h'; t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
def r(a,b):
    global t
    a=a.replace('\n',nl); b=b.replace('\n',nl)
    assert t.count(a)==1,(t.count(a),a); t=t.replace(a,b)
r("  bool active=false, terrainActive=false, hasSculptMask=false, quarterActive=false;\n",
"""  bool active=false, terrainActive=false, hasSculptMask=false, quarterActive=false;
  std::bitset<sculptSide*sculptSide*sculptSide> small{}; bool hasSmall=false;
  bool Small(glm::ivec3 cell) const {
    if (!hasSmall) return false;
    const auto b=(cell+glm::ivec3(sculptStep-1))/sculptStep;
    return small[SculptIndex(b.x,b.y,b.z)];
  }
""")
r("|| Edited(cell);","|| Edited(cell) || Small(cell);")
r("    if (!sdf->HasSculpt()) return;\n","""    AddSmall(*sdf,key,v);
    if (!sdf->HasSculpt()) return;
""")
r("  void AddTerrain(const TerrainField* field,ChunkKey key,float v)\n","""  void AddSmall(const CaveSdf& sdf,ChunkKey key,float v)
  {
    static const float most=std::getenv("CL_SMALL") ? float(std::atof(std::getenv("CL_SMALL"))) : 0.f; // voxels
    if (!(most>0)) return;
    const float stride=v*sculptStep;
    const auto start=glm::ivec3(key.x,key.y,key.z)*(kChunkCells/sculptStep)-glm::ivec3(1);
    const Aabb domain{glm::vec3(start)*stride,glm::vec3(start+glm::ivec3(sculptSide))*stride};
    const auto land=[&](uint32_t id) { if (sdf.Land()) for (const auto& f:sdf.Land()->Forms()) if (f.id==id) return true; return false; };
    for (const auto& e:sdf.Elements()) {
      const auto size=e.bounds.max-e.bounds.min;
      if (std::max({size.x,size.y,size.z})>most*v || !domain.Overlaps(e.bounds.Inflated(v)) || land(e.id)) continue;
      const auto box=e.bounds.Inflated(v);
      const auto lo=glm::max(glm::ivec3(0),glm::ivec3(glm::floor(box.min/stride))-start);
      const auto hi=glm::min(glm::ivec3(sculptSide-1),glm::ivec3(glm::floor(box.max/stride))-start);
      for (int z=lo.z;z<=hi.z;++z) for (int y=lo.y;y<=hi.y;++y) for (int x=lo.x;x<=hi.x;++x) {
        small.set(SculptIndex(x,y,z));
        hasSmall=true;
        if (x<sculptSide-1 && y<sculptSide-1 && z<sculptSide-1) active=true;
      }
    }
  }

  void AddTerrain(const TerrainField* field,ChunkKey key,float v)
""")
if '#include <cstdlib>' not in t: r("#include <cmath>\n","#include <cmath>\n#include <cstdlib>\n")
open(p,'w',encoding='utf-8',newline='').write(t)
