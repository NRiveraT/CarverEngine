// Which grid triangles does the cut step get wrong, and what do they look like?
#include <cstdlib>
#define private public
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <carver/Turns.h>
#undef private
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <cstdarg>
#include <vector>
static std::string text; static void Say(const char* f,...) { char b[2048]; va_list a; va_start(a,f); std::vsnprintf(b,sizeof b,f,a); va_end(a); text+=b; }
using namespace cave; using namespace cave::carver;
static float Deg(float c) { return glm::degrees(std::acos(glm::clamp(c,-1.f,1.f))); }
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) return 1;
  float b[6]; std::sscanf(argv[2],"%f,%f,%f,%f,%f,%f",b,b+1,b+2,b+3,b+4,b+5); const int show=argc>3?atoi(argv[3]):6;
  const CaveSdf sdf(layout); const float v=layout.params.voxelSize;
  // the grid mesh without cuts
  _putenv("CL_TURN="); CaveMesher mesher; mesher.Update(layout); std::vector<ChunkKey> keys; for (const auto& [k,c]:mesher.Chunks()) keys.push_back(k);
  auto params=layout.params; params.simplify=false; params.mesher=MesherKind::SurfaceNets;
  int cases[8]{}; double areas[8]{}; std::vector<std::pair<float,std::string>> reports; size_t all=0,bad=0;
  for (const auto& key:keys) {
    const auto box=ChunkBounds(key,v); if (box.max.x<b[0]||box.max.y<b[1]||box.max.z<b[2]||box.min.x>b[3]||box.min.y>b[4]||box.min.z>b[5]) continue;
    auto c=BuildChunk(sdf,params,key,nullptr,true); MeshData mesh=c.raw; std::vector<unsigned char> locks(mesh.vertices.size());
    Turns t(sdf,mesh,locks,v);
    const auto before=mesh; for (auto& x:mesh.vertices) {t.Ground(x); t.Aside(x);}
    const auto in=mesh.indices;
    for (size_t k=0;k+2<in.size();k+=3) {
      std::vector<uint32_t> out; const auto m=(mesh.vertices[in[k]].position+mesh.vertices[in[k+1]].position+mesh.vertices[in[k+2]].position)/3.f;
      if (m.x<b[0]||m.y<b[1]||m.z<b[2]||m.x>b[3]||m.y>b[4]||m.z>b[5]) continue;
      t.Triangle(in[k],in[k+1],in[k+2],out); ++all;
      float worst=0; double area=0; glm::vec3 where{};
      for (size_t q=0;q+2<out.size();q+=3) {
        const auto &x=mesh.vertices[out[q]].position,&y=mesh.vertices[out[q+1]].position,&z=mesh.vertices[out[q+2]].position; const auto n=glm::cross(y-x,z-x); const float a=.5f*glm::length(n); if (a<2e-5f) continue;
        Turns::Spot s{(x+y+z)/3.f,{}}; if (!t.Settle(s,v)) continue; const auto light=glm::normalize(mesh.vertices[out[q]].normal+mesh.vertices[out[q+1]].normal+mesh.vertices[out[q+2]].normal); const float d=std::getenv("LIGHT")?Deg(glm::dot(light,s.n)):Deg(glm::dot(glm::normalize(n),s.n)); if (d>(std::getenv("LIGHT")?8:25)) {area+=a; if (d>worst) {worst=d; where=s.p;}}
      }
      if (area<=0) continue;
      ++bad; int cuts=0; for (int e=0;e<3;++e) cuts+=!t.Between(in[k+e],in[k+(e+1)%3]).at.empty();
      ++cases[cuts]; areas[cuts]+=area;
      { text.clear();
        Say("--- %d cut edges, %.4f m2 wrong, worst %.0f deg at %.2f %.2f %.2f\n",cuts,area,worst,where.x,where.y,where.z);
        for (int e=0;e<3;++e) { const auto& x=mesh.vertices[in[k+e]]; Say("  corner %.3f %.3f %.3f  n %.2f %.2f %.2f\n",x.position.x,x.position.y,x.position.z,x.normal.x,x.normal.y,x.normal.z);
          Say("     grid point was %.3f %.3f %.3f\n",before.vertices[in[k+e]].position.x,before.vertices[in[k+e]].position.y,before.vertices[in[k+e]].position.z);
          const auto cut=t.Between(in[k+e],in[k+(e+1)%3]); for (const auto& q:cut.at) { const auto& p=mesh.vertices[q.near]; const auto& r=mesh.vertices[q.far]; Say("     cut %.3f %.3f %.3f  n %.2f %.2f %.2f",p.position.x,p.position.y,p.position.z,p.normal.x,p.normal.y,p.normal.z); if (q.near!=q.far) Say(" | %.2f %.2f %.2f",r.normal.x,r.normal.y,r.normal.z); Say("\n"); }
          // the true path between the two corners
          const auto& y=mesh.vertices[in[k+(e+1)%3]]; std::string path; for (int q=1;q<10;++q) { Turns::Spot s{glm::mix(x.position,y.position,q/10.f),{}}; char w[64]; if (t.Settle(s,v)) std::snprintf(w,64," (%.2f %.2f %.2f)",s.n.x,s.n.y,s.n.z); else std::snprintf(w,64," (-)"); path+=w; } Say("     true%s\n",path.c_str()); }
        for (size_t q=0;q+2<out.size();q+=3) { const auto &x=mesh.vertices[out[q]],&y=mesh.vertices[out[q+1]],&z=mesh.vertices[out[q+2]]; const auto n=glm::cross(y.position-x.position,z.position-x.position); const float ar=.5f*glm::length(n); Turns::Spot s{(x.position+y.position+z.position)/3.f,{}}; const auto mid=s.p; const bool ok=t.Settle(s,v); const auto f=ar>0?glm::normalize(n):n;
          Say("     tri %.5f m2 face %.2f %.2f %.2f true %.2f %.2f %.2f off %.0f moved %.3f :",ar,f.x,f.y,f.z,s.n.x,s.n.y,s.n.z,ok?Deg(glm::dot(f,s.n)):-1.f,glm::distance(mid,s.p)); for (const auto* w:{&x,&y,&z}) Say(" (%.3f %.3f %.3f | %.2f %.2f %.2f)",w->position.x,w->position.y,w->position.z,w->normal.x,w->normal.y,w->normal.z); Say("\n"); }
      reports.push_back({float(area),text}); }
    }
  }
  std::sort(reports.begin(),reports.end(),[](auto& x,auto& y){return x.first>y.first;}); for (int k=0;k<show && k<int(reports.size());++k) std::printf("%s",reports[k].second.c_str());
  std::printf("%zu grid triangles, %zu wrong\n",all,bad); for (int k=0;k<4;++k) std::printf("  %d cut edges: %d triangles, %.4f m2\n",k,cases[k],areas[k]);
}
