import sys
def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('Turns.h',[
("  static TurnStats Run(const CaveSdf& sdf, MeshData& mesh, std::vector<unsigned char>& locks, float v,\n                       const std::vector<unsigned char>& drawn, const Pieces& pieces)\n",
 "  static float Env(const char* name, float other) { const char* s=std::getenv(name); return s ? float(std::atof(s)) : other; }\n"
 "  static TurnStats Run(const CaveSdf& sdf, MeshData& mesh, std::vector<unsigned char>& locks, float v,\n                       const std::vector<unsigned char>& drawn, const std::vector<float>& cell, const Pieces& pieces)\n"),
("        if (Stage()>0) turns.Ground(x);\n        if (Stage()>1) turns.Aside(x);",
 """        static const float slack=Env("CL_CELL",-1);
        if (slack>=0) {
          const auto lo=glm::floor(x.position/cell[i])*cell[i];
          turns.cell_=Aabb{lo,lo+glm::vec3(cell[i])}.Inflated(slack*cell[i]);
        }
        if (Stage()>0) turns.Ground(x);
        if (Stage()>1) turns.Aside(x);"""),
("        if (glm::dot(g,g)>1e-4f) { x.position=s.p; x.normal=-glm::normalize(g); return; }",
 "        if (glm::dot(g,g)>1e-4f && cell_.Contains(s.p)) { x.position=s.p; x.normal=-glm::normalize(g); return; }"),
("    if (Settle(s,.75f*v_)) { x.position=s.p; x.normal=s.n; }",
 "    s={x.position,x.normal};\n    if (Settle(s,.75f*v_) && cell_.Contains(s.p)) { x.position=s.p; x.normal=s.n; }"),
("      if (!Settle(s,2*reach)) return;\n      x.position=s.p; x.normal=s.n;",
 "      if (!Settle(s,2*reach) || !cell_.Contains(s.p)) return;\n      x.position=s.p; x.normal=s.n;"),
("  Aabb room_;\n","  Aabb room_;\n  Aabb cell_{glm::vec3(-1e9f),glm::vec3(1e9f)}; // of the grid point that moves\n"),
("    if (!knots.empty() && !Sound(f,a,b,knots))",
 """    static const float most=Env("CL_LONG",0);
    if (most>0 && !knots.empty()) {
      float all=0;
      auto last=a.p;
      for (const auto& k:knots) { all+=glm::distance(last,k.p); last=k.p; }
      if (all+glm::distance(last,b.p)>most*length) { ++stats_.lost; path.trouble=true; knots.clear(); }
    }
    if (!knots.empty() && !Sound(f,a,b,knots))"""),
])
edit('CaveMesh.cpp',[
("  auto makeVertex = [&](glm::vec3 cellMin,","  std::vector<float> cellSide;\n  auto makeVertex = [&](glm::vec3 cellMin,"),
("    if (params.simplify && detail.hasSculptMask)\n      sculptLocks.push_back(","    cellSide.push_back(step);\n    if (params.simplify && detail.hasSculptMask)\n      sculptLocks.push_back("),
("Turns::Run(sdf,mesh,sculptLocks,v,drawn,pieces)","Turns::Run(sdf,mesh,sculptLocks,v,drawn,cellSide,pieces)"),
])
edit('shard.cpp',[
("    const int H=h*views,row=","    size_t red=0; for (const auto& c:out) red+=c.x>.85f && c.y<.15f; std::printf(\"%zu of %zu picture points show the back of a triangle\\n\",red,out.size());\n    const int H=h*views,row="),
])
