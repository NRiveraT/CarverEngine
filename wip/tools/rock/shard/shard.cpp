// shard.exe level x y z r [out.bmp w h fov (x y z yaw pitch)...] : triangles that face away from their light, in the mesh before and
// after simplifying, in the whole level and within r of a place. With a file name: a picture of the mesh, lit like march.exe.
// Red: the back of a triangle that nothing covers. CL_STAGE: 0 grid only, 1 points on the surface, 2 and beside edges, 3 everything.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <map>
#include <array>
using namespace cave; using namespace cave::carver;
struct Count { size_t tris=0, flips=0, nearTris=0, nearFlips=0; double area=0, nearArea=0, off=0, all=0, nearOff=0, nearAll=0; };
static void Look(const CaveSdf& sdf, const MeshData& m, glm::vec3 at, float r, Count& c) {
  for (size_t k=0;k+2<m.indices.size();k+=3) {
    const auto &x=m.vertices[m.indices[k]],&y=m.vertices[m.indices[k+1]],&z=m.vertices[m.indices[k+2]];
    const auto n=glm::cross(y.position-x.position,z.position-x.position); const float len=glm::length(n); const auto mid=(x.position+y.position+z.position)/3.f;
    const bool in=glm::distance(mid,at)<r;
    ++c.tris; c.nearTris+=in; if (len<1e-9f) continue;
    if (in) { c.nearAll+=len*.5; c.nearOff+=len*.5*std::min(std::abs(sdf.Eval(mid)),1.f); }
    if (glm::dot(n,x.normal+y.normal+z.normal)<0) { ++c.flips; c.area+=len*.5; if (in) { ++c.nearFlips; c.nearArea+=len*.5; } }
  }
}
struct Picture {
  int w,h; std::vector<glm::vec3> color; std::vector<float> depth; glm::vec3 eye,f,r,u; float k;
  Picture(int w,int h,float fov,const float* c):w(w),h(h),color(size_t(w)*h,glm::vec3(.55f,.65f,.8f)),depth(size_t(w)*h,1e9f) {
    const float yaw=glm::radians(c[3]),pitch=glm::radians(c[4]); eye={c[0],c[1],c[2]};
    f={-std::sin(yaw)*std::cos(pitch),std::sin(pitch),-std::cos(yaw)*std::cos(pitch)}; r={std::cos(yaw),0,-std::sin(yaw)}; u=glm::cross(r,f); k=(h*.5f)/std::tan(glm::radians(fov)/2); }
  std::map<std::array<float,3>,std::pair<int,std::array<float,10>>> seen; std::vector<std::array<float,13>> who; std::vector<int> id;
  void Draw(const MeshData& m) { id.resize(depth.size(),-1); for (size_t t=0;t+2<m.indices.size();t+=3) {
    glm::vec3 q[3]; bool in=true; const Vertex* v[3];
    for (int i=0;i<3;++i) { v[i]=&m.vertices[m.indices[t+i]]; const auto d=v[i]->position-eye; const float z=glm::dot(d,f); if (z<.05f) { in=false; break; } q[i]={w*.5f+k*glm::dot(d,r)/z,h*.5f-k*glm::dot(d,u)/z,1/z}; }
    if (!in) continue; const float a=(q[1].x-q[0].x)*(q[2].y-q[0].y)-(q[2].x-q[0].x)*(q[1].y-q[0].y); if (std::abs(a)<1e-6f) continue;
    const auto n=glm::cross(v[1]->position-v[0]->position,v[2]->position-v[0]->position); const bool back=glm::dot(n,eye-v[0]->position)<0;
    const int x0=std::max(0,int(std::floor(std::min({q[0].x,q[1].x,q[2].x})))),x1=std::min(w-1,int(std::ceil(std::max({q[0].x,q[1].x,q[2].x})))),y0=std::max(0,int(std::floor(std::min({q[0].y,q[1].y,q[2].y})))),y1=std::min(h-1,int(std::ceil(std::max({q[0].y,q[1].y,q[2].y}))));
    for (int y=y0;y<=y1;++y) for (int x=x0;x<=x1;++x) { const float px=x+.5f,py=y+.5f;
      const float b0=((q[1].x-px)*(q[2].y-py)-(q[2].x-px)*(q[1].y-py))/a,b1=((q[2].x-px)*(q[0].y-py)-(q[0].x-px)*(q[2].y-py))/a,b2=1-b0-b1; if (b0<0||b1<0||b2<0) continue;
      const float iz=b0*q[0].z+b1*q[1].z+b2*q[2].z, z=1/iz; auto& d=depth[size_t(y)*w+x]; if (z>=d) continue; d=z;
      if (back) { if (who.empty() || who.back()[0]!=v[0]->position.x || who.back()[1]!=v[0]->position.y || who.back()[4]!=v[1]->position.y || who.back()[8]!=v[2]->position.z) who.push_back({v[0]->position.x,v[0]->position.y,v[0]->position.z,v[1]->position.x,v[1]->position.y,v[1]->position.z,v[2]->position.x,v[2]->position.y,v[2]->position.z,v[0]->normal.x,v[0]->normal.y,v[0]->normal.z,0}); id[size_t(y)*w+x]=int(who.size())-1; } else id[size_t(y)*w+x]=-1;
      auto nn=(v[0]->normal*(b0*q[0].z)+v[1]->normal*(b1*q[1].z)+v[2]->normal*(b2*q[2].z))*z; const float l=glm::length(nn); nn=l>1e-6f?nn/l:glm::vec3(0,1,0);
      const float sun=std::max(glm::dot(nn,glm::normalize(glm::vec3(.45f,.8f,.4f))),0.f), sky=.5f+.5f*nn.y;
      color[size_t(y)*w+x]=back ? glm::vec3(.9f,.1f,.1f) : glm::vec3(.62f,.55f,.46f)*(.25f+.35f*sky+.6f*sun); } } }
};
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  glm::vec3 at(1e9f); float r=0; if (argc>5) { at={atof(argv[2]),atof(argv[3]),atof(argv[4])}; r=float(atof(argv[5])); }
  const CaveSdf sdf(layout); CaveMesher mesher; mesher.SetKeepDebug(true); mesher.Update(layout); Count raw, done;
  for (const auto& [key,c]:mesher.Chunks()) { Look(sdf,c.raw,at,r,raw); Look(sdf,c.mesh,at,r,done); }
  const auto show=[&](const char* name,const Count& c) { std::printf("%-10s %8zu tris, %6zu turned, %8.3f m2 | near: %5zu tris, %4zu turned, %7.3f m2, off the surface %.1f cm on average\n",name,c.tris,c.flips,c.area,c.nearTris,c.nearFlips,c.nearArea,100*c.nearOff/std::max(c.nearAll,1e-9)); };
  show("before",raw); show("simplified",done);
  if (const char* top=std::getenv("TOP")) for (int which=0;which<2;++which) {
    std::vector<std::array<float,12>> list;
    for (const auto& [key,c]:mesher.Chunks()) { const auto& m=which ? c.mesh : c.raw; for (size_t k=0;k+2<m.indices.size();k+=3) {
      const auto &x=m.vertices[m.indices[k]],&y=m.vertices[m.indices[k+1]],&z=m.vertices[m.indices[k+2]]; const auto n=glm::cross(y.position-x.position,z.position-x.position); const float len=glm::length(n); if (len<1e-9f || glm::dot(n,x.normal+y.normal+z.normal)>=0) continue;
      const auto mid=(x.position+y.position+z.position)/3.f; const auto g=-sdf.Gradient(mid,.01f); const float gl=std::max(glm::length(g),1e-9f); const auto light=glm::normalize(x.normal+y.normal+z.normal);
      list.push_back({len*.5f,mid.x,mid.y,mid.z,glm::dot(n,light)/len,glm::dot(g,n)/(gl*len),glm::dot(g,light)/gl,sdf.Eval(mid),n.x/len,n.y/len,n.z/len,0}); } }
    std::sort(list.begin(),list.end(),[](const auto& a,const auto& b){return a[0]>b[0];});
    std::printf("%s: largest turned triangles\n",which ? "simplified" : "before");
    for (int i=0;i<std::min<int>(atoi(top),int(list.size()));++i) { const auto& q=list[i]; std::printf("  %.4f m2 at %.3f,%.3f,%.3f  light %.2f, truth against triangle %.2f, truth against light %.2f, off %.3f, faces %.2f %.2f %.2f\n",q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7],q[8],q[9],q[10]); }
  }
  if (argc>9) {
    const int w=atoi(argv[7]),h=atoi(argv[8]),views=(argc-10)/5; std::vector<glm::vec3> out;
    for (int v=0;v<views;++v) { float c[5]; for (int i=0;i<5;++i) c[i]=float(atof(argv[10+5*v+i])); Picture p(w,h,float(atof(argv[9])),c); for (const auto& [key,chunk]:mesher.Chunks()) p.Draw(chunk.mesh); if (std::getenv("LIST")) { std::map<int,int> n; for (int i:p.id) if (i>=0) ++n[i]; for (auto [i,c]:n) if (c>=atoi(std::getenv("LIST"))) { const auto& q=p.who[i]; std::printf("  view %d: %d points, %.3f %.3f %.3f | %.3f %.3f %.3f | %.3f %.3f %.3f, light %.2f %.2f %.2f\n",v,c,q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7],q[8],q[9],q[10],q[11]); } } out.insert(out.end(),p.color.begin(),p.color.end()); }
    size_t red=0; for (const auto& c:out) red+=c.x>.85f && c.y<.15f; std::printf("%zu of %zu picture points show the back of a triangle\n",red,out.size());
    const int H=h*views,row=(w*3+3)&~3; std::vector<unsigned char> file(54+size_t(row)*H); auto put=[&](int a,uint32_t v){memcpy(&file[a],&v,4);};
    file[0]='B'; file[1]='M'; put(2,uint32_t(file.size())); put(10,54); put(14,40); put(18,w); put(22,H); file[26]=1; file[28]=24; put(34,row*H);
    for (int y=0;y<H;++y) for (int x=0;x<w;++x) for (int i=0;i<3;++i) file[54+size_t(row)*(H-1-y)+x*3+i]=(unsigned char)(255*std::pow(glm::clamp(out[size_t(y)*w+x][2-i],0.f,1.f),1/1.6f));
    FILE* fp=fopen(argv[6],"wb"); fwrite(file.data(),1,file.size(),fp); fclose(fp);
  }
}
