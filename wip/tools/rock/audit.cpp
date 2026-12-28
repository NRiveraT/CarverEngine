#include <mutex>
// Where do the dark specks on an edge come from? Builds a level's rock without the engine and checks every stage of the mesh:
//   raw    after the cuts along the edges        final  after the simplifier        lod1, lod2  the copies drawn from further away
// audit.exe level.carver.json [picture prefix] [camera x,y,z,yaw,pitch] [fov] [width x height] [sun azimuth,elevation]
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <engine/gpu/ClusterLod.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
using namespace cave; using namespace cave::carver;
struct Tri { glm::vec3 p[3],n[3]; };
struct Stage { const char* name; std::vector<Tri> tris; };
static void Collect(const MeshData& m,const uint32_t* index,size_t count,std::vector<Tri>& out) {
  for (size_t k=0;k+2<count;k+=3) { Tri t; for (int q=0;q<3;++q) {t.p[q]=m.vertices[index[k+q]].position; t.n[q]=m.vertices[index[k+q]].normal;} out.push_back(t); }
}
static bool Truth(const CaveSdf& sdf,float v,glm::vec3 p,glm::vec3& n,float& off) {
  const auto start=p; glm::vec3 g{};
  for (int r=0;r<5;++r) { const float f=sdf.Eval(p); g=sdf.Gradient(p,.01f*v); const float gg=glm::dot(g,g); if (!(gg>1e-4f)) return false; if (std::abs(f)<1e-4f) break; p-=g*(f/gg); }
  n=-glm::normalize(g); off=glm::distance(p,start); return true;
}
static float Deg(float c) { return glm::degrees(std::acos(glm::clamp(c,-1.f,1.f))); }
int main(int argc,char** argv) {
  Layout layout; std::string error;
  if (argc<2 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  CaveMesher mesher; mesher.Update(layout);
  std::vector<ChunkKey> keys; for (const auto& [k,c]:mesher.Chunks()) keys.push_back(k);
  const CaveSdf sdf(layout); const float v=layout.params.voxelSize;
  Stage stage[4]={{"raw"},{"final"},{"lod1"},{"lod2"}};
  float bx[6]={-1e9f,-1e9f,-1e9f,1e9f,1e9f,1e9f}; if (const char* b=std::getenv("BOX")) std::sscanf(b,"%f,%f,%f,%f,%f,%f",bx,bx+1,bx+2,bx+3,bx+4,bx+5);
  const unsigned threads=6; std::atomic<size_t> next{0}; std::atomic<uint64_t> hash{0}; std::atomic<size_t> made{0};
  std::vector<std::array<std::vector<Tri>,4>> parts(threads); std::vector<double> spent(threads); std::vector<std::thread> pool;
  for (unsigned t=0;t<threads;++t) pool.emplace_back([&,t]{
    for (size_t i;(i=next++)<keys.size();) {
      { const auto box=ChunkBounds(keys[i],v); if (box.max.x<bx[0]||box.max.y<bx[1]||box.max.z<bx[2]||box.min.x>bx[3]||box.min.y>bx[4]||box.min.z>bx[5]) continue; }
      const auto c=BuildChunk(sdf,layout.params,keys[i],nullptr,true);
      spent[t]+=c.buildMs;
      { uint64_t h=1469598103934665603ull; const auto eat=[&](const void* p,size_t n){const auto* b=static_cast<const unsigned char*>(p); for (size_t q=0;q<n;++q) h=(h^b[q])*1099511628211ull;};
        eat(&keys[i],sizeof keys[i]); eat(c.mesh.vertices.data(),c.mesh.vertices.size()*sizeof c.mesh.vertices[0]); eat(c.mesh.indices.data(),c.mesh.indices.size()*sizeof c.mesh.indices[0]);
        hash^=h; made+=c.mesh.indices.size()/3;
        if (const char* list=std::getenv("LIST")) { static std::mutex lock; std::lock_guard hold(lock); static FILE* f=std::fopen(list,"w"); std::fprintf(f,"%d %d %d %016llx %zu %zu\n",keys[i].x,keys[i].y,keys[i].z,(unsigned long long)h,c.mesh.vertices.size(),c.mesh.indices.size()/3); std::fflush(f); } }
      if (std::getenv("TIMEONLY")) continue;
      Collect(c.raw,c.raw.indices.data(),c.raw.indices.size(),parts[t][0]);
      Collect(c.mesh,c.mesh.indices.data(),c.mesh.indices.size(),parts[t][1]);
      ClusterLod lod; lod.BuildRuns(c.mesh,ClusterLod::indexBudget,c.terrainSlots);
      for (int level=1;level<=2;++level) {
        // The cut that draws every group at this level, or at the nearest finer one that exists.
        std::vector<char> hidden(c.mesh.indices.size()/3,0);
        if (lod.ranges.empty()) { Collect(c.mesh,c.mesh.indices.data(),c.mesh.indices.size(),parts[t][1+level]); continue; }
        size_t start=0;
        const auto at=[&](uint32_t k){return k<c.mesh.indices.size()?c.mesh.indices[k]:lod.extra[k-c.mesh.indices.size()];};
        std::vector<char> covered(c.mesh.indices.size(),0);
        for (size_t k=0;k<lod.ranges.size();++k) {
          const auto& r=lod.ranges[k];
          if (r.sourceFirst!=lod.ranges[start].sourceFirst) start=k;
          if (int(r.depth)>level) continue;
          if (int(r.depth)<level && r.parent && int(lod.ranges[start+r.parent-1].depth)<=level) continue;
          std::vector<uint32_t> ids; const bool coarse=r.depth>0;
          for (uint32_t q=0;q<(coarse?r.coarseCount:r.count);++q) ids.push_back(at((coarse?r.coarseFirst:r.first)+q));
          Collect(c.mesh,ids.data(),ids.size(),parts[t][1+level]);
          std::fill_n(covered.begin()+r.sourceFirst,r.sourceCount,1);
        }
        std::vector<uint32_t> rest; for (size_t k=0;k<covered.size();++k) if (!covered[k]) rest.push_back(c.mesh.indices[k]);
        Collect(c.mesh,rest.data(),rest.size(),parts[t][1+level]);
      }
    }
  });
  for (auto& x:pool) x.join(); pool.clear();
  // BOX=x0,y0,z0,x1,y1,z1 keeps only triangles whose middle lies inside
  for (auto& p:parts) for (int s=0;s<4;++s) for (const auto& t:p[s]) {
    const auto m=(t.p[0]+t.p[1]+t.p[2])/3.f;
    if (m.x>bx[0] && m.y>bx[1] && m.z>bx[2] && m.x<bx[3] && m.y<bx[4] && m.z<bx[5]) stage[s].tris.push_back(t);
  }
  { double all=0; for (double x:spent) all+=x; std::printf("building the chunks: %.0f ms of one processor thread, %zu triangles, hash %016llx\n",all,made.load(),(unsigned long long)hash.load()); if (std::getenv("TIMEONLY")) return 0; }
  // numbers
  for (auto& s:stage) {
    struct Sum { double area=0,light[4]{},tilt[3]{}; size_t flipped=0,against=0,sliver=0; double flippedArea=0,againstArea=0; std::vector<std::pair<float,glm::vec3>> worst; };
    std::vector<Sum> sums(threads); next=0;
    for (unsigned t=0;t<threads;++t) pool.emplace_back([&,t]{
      auto& u=sums[t];
      for (size_t i;(i=next.fetch_add(256))<s.tris.size();) for (size_t k=i;k<std::min(i+256,s.tris.size());++k) {
        const auto& x=s.tris[k]; const auto c=glm::cross(x.p[1]-x.p[0],x.p[2]-x.p[0]); const float area=.5f*glm::length(c);
        const float longest=std::max({glm::distance(x.p[0],x.p[1]),glm::distance(x.p[1],x.p[2]),glm::distance(x.p[2],x.p[0])});
        if (area<1e-8f) continue;
        const auto face=glm::normalize(c);
        if (2*area/longest<.01f*v) ++u.sliver;
        u.area+=area;
        glm::vec3 truth; float off;
        if (Truth(sdf,v,(x.p[0]+x.p[1]+x.p[2])/3.f,truth,off)) {
          const float d=glm::dot(truth,face);
          if (d<0) {++u.flipped; u.flippedArea+=area; u.worst.push_back({area,(x.p[0]+x.p[1]+x.p[2])/3.f});}
          for (int q=0;q<3;++q) if (Deg(d)>std::array{10.f,25.f,45.f}[q]) u.tilt[q]+=area;
        }
        if (std::min({glm::dot(x.n[0],face),glm::dot(x.n[1],face),glm::dot(x.n[2],face)})<0) {++u.against; u.againstArea+=area; if (std::getenv("BEHIND")) std::printf("   behind %.5f m2 at %.3f %.3f %.3f (%s)\n",area,(x.p[0].x+x.p[1].x+x.p[2].x)/3,(x.p[0].y+x.p[1].y+x.p[2].y)/3,(x.p[0].z+x.p[1].z+x.p[2].z)/3,s.name);}
        constexpr float w[6][3]={{.6f,.2f,.2f},{.2f,.6f,.2f},{.2f,.2f,.6f},{.45f,.45f,.1f},{.1f,.45f,.45f},{.45f,.1f,.45f}};
        for (const auto& b:w) {
          const auto n=glm::normalize(b[0]*x.n[0]+b[1]*x.n[1]+b[2]*x.n[2]);
          if (!Truth(sdf,v,b[0]*x.p[0]+b[1]*x.p[1]+b[2]*x.p[2],truth,off)) continue;
          for (int q=0;q<4;++q) if (Deg(glm::dot(n,truth))>std::array{5.f,10.f,20.f,40.f}[q]) u.light[q]+=area/6;
        }
      }
    });
    for (auto& x:pool) x.join(); pool.clear();
    Sum a; for (auto& u:sums) { a.area+=u.area; for (int q=0;q<4;++q) a.light[q]+=u.light[q]; for (int q=0;q<3;++q) a.tilt[q]+=u.tilt[q]; a.flipped+=u.flipped; a.flippedArea+=u.flippedArea; a.against+=u.against; a.againstArea+=u.againstArea; a.sliver+=u.sliver; a.worst.insert(a.worst.end(),u.worst.begin(),u.worst.end()); }
    std::printf("%-5s %7zu triangles %6.0f m2 | light wrong by over 5/10/20/40 deg %.3f %.3f %.3f %.3f %% | triangle tilted by over 10/25/45 deg %.3f %.3f %.3f %% | turned over %zu (%.4f m2) | a normal points behind its triangle %zu (%.4f m2) | thin %zu\n",
      s.name,s.tris.size(),a.area,100*a.light[0]/a.area,100*a.light[1]/a.area,100*a.light[2]/a.area,100*a.light[3]/a.area,100*a.tilt[0]/a.area,100*a.tilt[1]/a.area,100*a.tilt[2]/a.area,a.flipped,a.flippedArea,a.against,a.againstArea,a.sliver);
    std::sort(a.worst.begin(),a.worst.end(),[](auto& x,auto& y){return x.first>y.first;});
    for (int i=0;i<(std::getenv("WORST")?atoi(std::getenv("WORST")):4) && i<int(a.worst.size());++i) std::printf("        turned over %.5f m2 at %.2f %.2f %.2f\n",a.worst[i].first,a.worst[i].second.x,a.worst[i].second.y,a.worst[i].second.z);
  }
  if (argc<4) return 0;
  // pictures: what the mesh alone gives, no shadows, no filters
  float cx,cy,cz,yaw,pitch; std::sscanf(argv[3],"%f,%f,%f,%f,%f",&cx,&cy,&cz,&yaw,&pitch);
  const float fov=argc>4?float(atof(argv[4])):20; int W=2000,H=1100; if (argc>5) std::sscanf(argv[5],"%dx%d",&W,&H);
  float az=60,el=42; if (argc>6) std::sscanf(argv[6],"%f,%f",&az,&el);
  const glm::vec3 eye(cx,cy,cz);
  const float y=glm::radians(yaw),q=glm::radians(pitch);
  const glm::vec3 dir(-std::sin(y)*std::cos(q),std::sin(q),-std::cos(y)*std::cos(q)), right=glm::normalize(glm::cross(dir,glm::vec3(0,1,0))), up=glm::cross(right,dir);
  const float focal=.5f*H/std::tan(glm::radians(fov)*.5f);
  const float a0=glm::radians(az),e0=glm::radians(el); const glm::vec3 sun(std::cos(e0)*std::sin(a0),std::sin(e0),std::cos(e0)*std::cos(a0));
  for (int si=0;si<4;++si) {
    std::vector<float> depth(size_t(W)*H,1e30f); struct Px { glm::vec3 p,n,f; }; std::vector<Px> px(size_t(W)*H,Px{glm::vec3(0),glm::vec3(0),glm::vec3(0)});
    for (const auto& t:stage[si].tris) {
      glm::vec3 s[3]; bool ok=true;
      for (int k=0;k<3;++k) { const auto d=t.p[k]-eye; const float z=glm::dot(d,dir); if (z<.1f) {ok=false;break;} s[k]={W*.5f+focal*glm::dot(d,right)/z,H*.5f-focal*glm::dot(d,up)/z,1/z}; }
      if (!ok) continue;
      const float det=(s[1].x-s[0].x)*(s[2].y-s[0].y)-(s[2].x-s[0].x)*(s[1].y-s[0].y); if (det>=0) continue; // back faces are not drawn
      const int x0=std::max(0,int(std::floor(std::min({s[0].x,s[1].x,s[2].x})))),x1=std::min(W-1,int(std::ceil(std::max({s[0].x,s[1].x,s[2].x}))));
      const int y0=std::max(0,int(std::floor(std::min({s[0].y,s[1].y,s[2].y})))),y1=std::min(H-1,int(std::ceil(std::max({s[0].y,s[1].y,s[2].y}))));
      const auto f=glm::normalize(glm::cross(t.p[1]-t.p[0],t.p[2]-t.p[0]));
      for (int iy=y0;iy<=y1;++iy) for (int ix=x0;ix<=x1;++ix) {
        const float X=ix+.5f,Y=iy+.5f;
        const float b1=((X-s[0].x)*(s[2].y-s[0].y)-(s[2].x-s[0].x)*(Y-s[0].y))/det,b2=((s[1].x-s[0].x)*(Y-s[0].y)-(X-s[0].x)*(s[1].y-s[0].y))/det,b0=1-b1-b2;
        if (b0<0 || b1<0 || b2<0) continue;
        const float iz=b0*s[0].z+b1*s[1].z+b2*s[2].z,z=1/iz; auto& d=depth[size_t(iy)*W+ix]; if (z>=d) continue; d=z;
        const float w0=b0*s[0].z*z,w1=b1*s[1].z*z,w2=b2*s[2].z*z;
        px[size_t(iy)*W+ix]={w0*t.p[0]+w1*t.p[1]+w2*t.p[2],w0*t.n[0]+w1*t.n[1]+w2*t.n[2],f};
      }
    }
    for (int mode=0;mode<3;++mode) {
      static const char* names[3]={"light","facet","wrong"};
      std::vector<unsigned char> img(size_t(W)*H*3,20); std::atomic<int> row{0};
      for (unsigned t=0;t<threads;++t) pool.emplace_back([&]{ for (int iy;(iy=row++)<H;) for (int ix=0;ix<W;++ix) {
        const auto& p=px[size_t(iy)*W+ix]; if (depth[size_t(iy)*W+ix]>1e29f) continue; glm::vec3 col;
        const auto n=glm::normalize(p.n);
        if (mode==0) col=glm::vec3(.18f+.10f*n.y)+glm::vec3(.62f)*std::max(0.f,glm::dot(n,sun));
        else if (mode==1) col=glm::vec3(.18f+.10f*p.f.y)+glm::vec3(.62f)*std::max(0.f,glm::dot(p.f,sun));
        else { glm::vec3 truth; float off; if (!Truth(sdf,v,p.p,truth,off)) col={1,0,1}; else { const float g=Deg(glm::dot(n,truth)); col=g<3?glm::vec3(.15f):g<8?glm::vec3(.2f,.35f,.6f):g<20?glm::vec3(.9f,.8f,.1f):glm::vec3(1,.1f,.05f); } }
        for (int c=0;c<3;++c) img[(size_t(iy)*W+ix)*3+2-c]=static_cast<unsigned char>(255*std::pow(glm::clamp(col[c],0.f,1.f),mode==2?1.f:1/2.2f));
      }});
      for (auto& x:pool) x.join(); pool.clear();
      const std::string file=std::string(argv[2])+"_"+stage[si].name+"_"+names[mode]+".bmp"; std::ofstream o(file,std::ios::binary);
      const int stride=(W*3+3)&~3; unsigned char h[54]={'B','M'}; const auto put=[&](int at,uint32_t x){for (int k=0;k<4;++k) h[at+k]=(x>>(8*k))&255;};
      put(2,54+stride*H); put(10,54); put(14,40); put(18,W); put(22,uint32_t(-H)); h[26]=1; h[28]=24; put(34,stride*H); o.write(reinterpret_cast<char*>(h),54);
      std::vector<char> line(stride,0); for (int iy=0;iy<H;++iy) { std::copy_n(img.data()+size_t(iy)*W*3,W*3,line.data()); o.write(line.data(),stride); }
    }
  }
}
