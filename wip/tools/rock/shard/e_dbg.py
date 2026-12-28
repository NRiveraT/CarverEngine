def edit(p,pairs):
    t=open(p,encoding='utf-8',newline='').read(); nl='\r\n' if '\r\n' in t else '\n'
    for a,b in pairs:
        a=a.replace('\n',nl); b=b.replace('\n',nl)
        assert t.count(a)==1,(p,t.count(a),a); t=t.replace(a,b)
    open(p,'w',encoding='utf-8',newline='').write(t)
edit('shard.cpp',[
("  void Draw(const MeshData& m) {","  std::map<std::array<float,3>,std::pair<int,std::array<float,10>>> seen; std::vector<std::array<float,13>> who; std::vector<int> id;\n  void Draw(const MeshData& m) { id.resize(depth.size(),-1);"),
("      auto nn=(v[0]->normal","      if (back) { if (who.empty() || who.back()[0]!=v[0]->position.x || who.back()[1]!=v[0]->position.y || who.back()[4]!=v[1]->position.y || who.back()[8]!=v[2]->position.z) who.push_back({v[0]->position.x,v[0]->position.y,v[0]->position.z,v[1]->position.x,v[1]->position.y,v[1]->position.z,v[2]->position.x,v[2]->position.y,v[2]->position.z,v[0]->normal.x,v[0]->normal.y,v[0]->normal.z,0}); id[size_t(y)*w+x]=int(who.size())-1; } else id[size_t(y)*w+x]=-1;\n      auto nn=(v[0]->normal"),
("p.Draw(chunk.mesh); ","p.Draw(chunk.mesh); if (std::getenv(\"LIST\")) { std::map<int,int> n; for (int i:p.id) if (i>=0) ++n[i]; for (auto [i,c]:n) if (c>=atoi(std::getenv(\"LIST\"))) { const auto& q=p.who[i]; std::printf(\"  view %d: %d points, %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f, light %.2f %.2f %.2f\\n\",v,c,q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7],q[8],q[9],q[10],q[11]); } } "),
("#include <vector>\n","#include <vector>\n#include <map>\n#include <array>\n"),
])
edit('Turns.h',[
("      Cost(x,y,z,ids);\n      out.insert(out.end(),{ids[0],ids[1],ids[2]});\n    }\n",
"""      Cost(x,y,z,ids);
      out.insert(out.end(),{ids[0],ids[1],ids[2]});
    }
    if (const char* w=std::getenv("CL_WHO")) {
      glm::vec3 q; float r; std::sscanf(w,"%f,%f,%f,%f",&q.x,&q.y,&q.z,&r);
      bool turned=false;
      for (const auto& t:tris) {
        const auto &x=at[t[0]], &y=at[t[1]], &z=at[t[2]];
        if (glm::distance((x.p+y.p+z.p)/3.f,q)>r) continue;
        Cost(x,y,z,ids);
        const auto n=glm::cross(y.p-x.p,z.p-x.p);
        turned|=glm::length(n)>1e-4f && glm::dot(n,mesh_.vertices[ids[0]].normal+mesh_.vertices[ids[1]].normal+mesh_.vertices[ids[2]].normal)<0;
      }
      if (turned) {
        std::printf("patch: fine %d, error %.4f, %d more\\n",int(fine),error,more);
        for (size_t i=0;i<at.size();++i) { std::printf("  %2zu %8.3f %8.3f %8.3f  ",i,at[i].p.x,at[i].p.y,at[i].p.z); for (int k=0;k<at[i].ids;++k) { const auto& n=mesh_.vertices[at[i].id[k]].normal; std::printf(" (%.2f %.2f %.2f)",n.x,n.y,n.z); } std::printf("  field %.4f\\n",sdf_.Eval(at[i].p)); }
        for (int k=0;k<3;++k) std::printf("  side %d: %zu points%s\\n",k,path[k].at.size(),path[k].trouble ? ", trouble" : "");
        for (const auto& t:tris) { const auto &x=at[t[0]], &y=at[t[1]], &z=at[t[2]]; Cost(x,y,z,ids); const auto n=glm::cross(y.p-x.p,z.p-x.p); const float l=glm::length(n); std::printf("  tri %d %d %d area %.5f light %.2f, truth %.2f\\n",t[0],t[1],t[2],l/2,glm::dot(n,mesh_.vertices[ids[0]].normal+mesh_.vertices[ids[1]].normal+mesh_.vertices[ids[2]].normal)/(3*l+1e-9f),[&]{const auto g=-sdf_.Gradient((x.p+y.p+z.p)/3.f,.01f);return glm::dot(g,n)/(glm::length(g)*l+1e-9f);}()); }
      }
    }
"""),
("#include <cstdlib>","#include <cstdlib>\n#include <cstdio>"),
])
