// closed.exe level.carver.json|wall : edges of the finished rock without a partner, apart from the intended rim of the outside patch,
// and edges used more than once in one direction. RAW=1 looks before the simplifier. Prints the triangles around the worst ones.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
using namespace cave; using namespace cave::carver;
static Layout Wall() {
  Layout l; Chamber c; c.id=l.NewId();
  WallPath overhang; overhang.id=l.NewId(); overhang.s=0; overhang.profile={{0,0},{1.5f,-1.5f},{3,-.5f},{4,0}};
  WallPath lean; lean.id=l.NewId(); lean.s=.33f; lean.profile={{0,0},{3,1.5f}};
  WallPath bulge; bulge.id=l.NewId(); bulge.s=.66f; bulge.profile={{0,0},{2,-1},{4,0}}; bulge.height=9.5f;
  c.wallPaths={overhang,lean,bulge}; l.chambers.push_back(c); return l;
}
int main(int argc,char** argv) {
  Layout layout; std::string error;
  if (argc<2) return 2;
  if (std::string(argv[1])=="wall") layout=Wall();
  else if (!LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  const bool raw=std::getenv("RAW")!=nullptr;
  CaveMesher mesher; mesher.SetKeepDebug(raw); mesher.Update(layout);
  const float v=layout.params.voxelSize;
  const auto& sdf=*mesher.LastSdf();
  struct Pos { uint32_t x,y,z; auto operator<=>(const Pos&) const=default; };
  const auto pos=[](const glm::vec3& p){return Pos{std::bit_cast<uint32_t>(p.x+0.f),std::bit_cast<uint32_t>(p.y+0.f),std::bit_cast<uint32_t>(p.z+0.f)};};
  struct Use { ChunkKey key; glm::vec3 p[3]; glm::vec3 n[3]; bool forward; };
  std::map<std::pair<Pos,Pos>,std::vector<Use>> edges; size_t tris=0;
  for (const auto& [k,c]:mesher.Chunks()) {
    const auto& m=raw && !c.raw.indices.empty() ? c.raw : c.mesh; tris+=m.indices.size()/3;
    for (size_t t=0;t+2<m.indices.size();t+=3) for (int e=0;e<3;++e) {
      const auto &a=m.vertices[m.indices[t+e]], &b=m.vertices[m.indices[t+(e+1)%3]], &d=m.vertices[m.indices[t+(e+2)%3]];
      const auto A=pos(a.position), B=pos(b.position); if (A==B) continue;
      Use u{k,{a.position,b.position,d.position},{a.normal,b.normal,d.normal},A<B};
      edges[A<B ? std::pair{A,B} : std::pair{B,A}].push_back(u);
    }
  }
  size_t open=0, rim=0, twice=0; double length=0, rimLength=0; int shown=0; const int most=std::getenv("SHOW")?std::atoi(std::getenv("SHOW")):6;
  std::map<std::string,int> where;
  for (const auto& [e,uses]:edges) {
    int f=0,r=0; for (const auto& u:uses) (u.forward?f:r)++;
    if (f==1 && r==1) continue;
    const auto a=uses[0].p[0], b=uses[0].p[1], mid=.5f*(a+b);
    const bool isOpen=f!=r;
    if (isOpen && sdf.OnExteriorCutoff(mid,2.5f*v)) { ++rim; rimLength+=glm::distance(a,b); continue; }
    if (isOpen) { ++open; length+=glm::distance(a,b); } else ++twice;
    ++where[(isOpen?std::string("open "):std::string("twice "))+std::to_string(f)+"/"+std::to_string(r)];
    if (std::getenv("TRIS") && shown++<most) {
      std::printf("%s %d/%d length %.4f at %.3f %.3f %.3f\n",isOpen?"open":"twice",f,r,glm::distance(a,b),mid.x,mid.y,mid.z);
      for (const auto& u:uses) {
        const float area=.5f*glm::length(glm::cross(u.p[1]-u.p[0],u.p[2]-u.p[0]));
        std::printf("   %c chunk %d %d %d  (%.4f %.4f %.4f) (%.4f %.4f %.4f) (%.4f %.4f %.4f) area %.6f\n",u.forward?'>':'<',u.key.x,u.key.y,u.key.z,
          u.p[0].x,u.p[0].y,u.p[0].z,u.p[1].x,u.p[1].y,u.p[1].z,u.p[2].x,u.p[2].y,u.p[2].z,area);
      }
    }
  }
  // A crack has two open sides that lie on each other. A rim has only one.
  struct Open { glm::vec3 a,b; }; std::vector<Open> all;
  for (const auto& [e,uses]:edges) { int f=0,r=0; for (const auto& u:uses) (u.forward?f:r)++; if (f==r) continue; const bool fw=f>r; for (const auto& u:uses) if (u.forward==fw) { all.push_back({u.p[0],u.p[1]}); break; } }
  size_t crack=0; double crackLength=0; float widest=0; int told=0;
  for (size_t i=0;i<all.size();++i) {
    const auto m=.5f*(all[i].a+all[i].b), d=glm::normalize(all[i].b-all[i].a); float least=1e9f; size_t with=0;
    for (size_t j=0;j<all.size();++j) if (j!=i) {
      const auto s=all[j].b-all[j].a; const float ss=glm::dot(s,s); if (!(ss>0) || glm::dot(s,d)>-.5f*std::sqrt(ss)) continue;
      const float x=glm::distance(m,all[j].a+s*glm::clamp(glm::dot(m-all[j].a,s)/ss,0.f,1.f)); if (x<least) {least=x; with=j;}
    }
    if (least<.15f*v) { ++crack; crackLength+=glm::distance(all[i].a,all[i].b); widest=std::max(widest,least);
      if (std::getenv("TRIS") && told++<most) std::printf("crack %.4f wide, %.3f long: %.4f %.4f %.4f -> %.4f %.4f %.4f | other side %.4f %.4f %.4f -> %.4f %.4f %.4f\n",least,glm::distance(all[i].a,all[i].b),all[i].a.x,all[i].a.y,all[i].a.z,all[i].b.x,all[i].b.y,all[i].b.z,all[with].a.x,all[with].a.y,all[with].a.z,all[with].b.x,all[with].b.y,all[with].b.z); }
  }
  // Holes: groups of open edges that hang together and are small.
  std::map<Pos,int> name; std::vector<int> up; const auto find=[&](int x){while(up[x]!=x) x=up[x]=up[up[x]]; return x;};
  const auto id=[&](const glm::vec3& p){auto [it,fresh]=name.emplace(pos(p),int(up.size())); if (fresh) up.push_back(int(up.size())); return it->second;};
  for (const auto& e:all) { const int x=find(id(e.a)), y=find(id(e.b)); up[x]=y; }
  struct Hole { glm::vec3 lo{1e9f},hi{-1e9f}; float length=0; int n=0; }; std::map<int,Hole> holes;
  for (const auto& e:all) { auto& h=holes[find(id(e.a))]; for (const auto& p:{e.a,e.b}) {h.lo=glm::min(h.lo,p); h.hi=glm::max(h.hi,p);} h.length+=glm::distance(e.a,e.b); ++h.n; }
  size_t small=0; float smallLength=0; told=0;
  for (const auto& [k,h]:holes) if (glm::distance(h.lo,h.hi)<3*v) { ++small; smallLength+=h.length; if (told++<most) std::printf("hole of %d edges, %.3f m around, box %.3f %.3f %.3f to %.3f %.3f %.3f\n",h.n,h.length,h.lo.x,h.lo.y,h.lo.z,h.hi.x,h.hi.y,h.hi.z); }
  std::printf("SMALL HOLES %zu (%.2f m) of %zu groups  ",small,smallLength,holes.size());
  std::printf("CRACKS %zu (%.3f m, widest %.4f m)  ",crack,crackLength,widest);
  std::printf("%s: %zu triangles, open %zu (%.2f m), rim %zu (%.2f m), used twice %zu |",argv[1],tris,open,length,rim,rimLength,twice);
  for (const auto& [k,n]:where) std::printf(" %s x%d",k.c_str(),n);
  std::printf("\n");
}
