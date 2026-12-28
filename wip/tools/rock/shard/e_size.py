p='AdaptiveTerrain.h'; t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
def r(a,b):
    global t
    a=a.replace('\n',nl); b=b.replace('\n',nl)
    assert t.count(a)==1,(t.count(a),a); t=t.replace(a,b)
r("""      if (std::min({size.x,size.y,size.z})>most*v || !domain.Overlaps(e.bounds.Inflated(v)) || land(e.id)) continue;
""","""      static const bool rooms=std::getenv("CL_ROOMS")!=nullptr, thin=std::getenv("CL_THIN")!=nullptr;
      if (std::min({size.x,size.y,size.z})>most*v || !domain.Overlaps(e.bounds.Inflated(v))) continue;
      if (land(e.id) && !(thin && sdf.Land()->Find(e.id)->settings.kind==TerrainKind::Landmass)) continue;
      if (!rooms && (!e.key || (e.id&kExteriorIdBit))) continue;
""")
open(p,'w',encoding='utf-8',newline='').write(t)
