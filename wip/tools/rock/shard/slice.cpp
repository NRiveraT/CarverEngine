// slice.exe level out.bmp px cx cy cz ux uy uz width height : a cut through rock and mesh. Brown rock, white air, thin lines the grid,
// blue the mesh. The cut runs along u and straight up.
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (!LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  const CaveSdf sdf(layout); CaveMesher mesher; mesher.Update(layout); const float px=float(atof(argv[3])); const glm::vec3 c(atof(argv[4]),atof(argv[5]),atof(argv[6])),u=glm::normalize(glm::vec3(atof(argv[7]),atof(argv[8]),atof(argv[9]))),up(0,1,0); const auto n=glm::normalize(glm::cross(u,up));
  const float W=float(atof(argv[10])),H=float(atof(argv[11])); const int w=int(W*px),h=int(H*px); std::vector<glm::vec3> o(size_t(w)*h);
  const float v=layout.params.voxelSize; const auto at=[&](float x,float y){return c+u*((x-w*.5f)/px)+up*((h*.5f-y)/px);};
  for (int y=0;y<h;++y) for (int x=0;x<w;++x) { const auto p=at(x+.5f,y+.5f); const float f=sdf.Eval(p); auto q=f>0?glm::vec3(.75f,.62f,.45f):glm::vec3(1);
    if (std::abs(u.x)>.9f||std::abs(u.z)>.9f) { const float a=std::abs(u.x)>.9f?p.x:p.z; if (std::abs(a/v-std::round(a/v))*v*px<.6f || std::abs(p.y/v-std::round(p.y/v))*v*px<.6f) q*=.82f; }
    o[size_t(y)*w+x]=q; }
  const auto line=[&](glm::vec3 a,glm::vec3 b,glm::vec3 col) { const float ax=glm::dot(a-c,u)*px+w*.5f,ay=h*.5f-(a.y-c.y)*px,bx=glm::dot(b-c,u)*px+w*.5f,by=h*.5f-(b.y-c.y)*px; const int s=int(std::max(std::abs(bx-ax),std::abs(by-ay))*2)+1;
    for (int i=0;i<=s;++i) { const float t=float(i)/s; const int x=int(ax+(bx-ax)*t),y=int(ay+(by-ay)*t); for (int dy=0;dy<2;++dy) for (int dx=0;dx<2;++dx) if (x+dx>=0&&x+dx<w&&y+dy>=0&&y+dy<h) o[size_t(y+dy)*w+x+dx]=col; } };
  for (const auto& [key,chunk]:mesher.Chunks()) { const auto& m=chunk.mesh; for (size_t k=0;k+2<m.indices.size();k+=3) { glm::vec3 p[3]; float d[3]; for (int i=0;i<3;++i) { p[i]=m.vertices[m.indices[k+i]].position; d[i]=glm::dot(p[i]-c,n); }
    glm::vec3 e[3]; int count=0; for (int i=0;i<3;++i) { const int j=(i+1)%3; if ((d[i]<0)!=(d[j]<0)) e[count++]=p[i]+(p[j]-p[i])*(d[i]/(d[i]-d[j])); }
    if (count==2) { const auto f=glm::cross(p[1]-p[0],p[2]-p[0]); (void)f; line(e[0],e[1],{.1f,.2f,.9f}); } } }
  const int row=(w*3+3)&~3; std::vector<unsigned char> file(54+size_t(row)*h); auto put=[&](int a,uint32_t q){memcpy(&file[a],&q,4);}; file[0]='B'; file[1]='M'; put(2,uint32_t(file.size())); put(10,54); put(14,40); put(18,w); put(22,h); file[26]=1; file[28]=24; put(34,row*h);
  for (int y=0;y<h;++y) for (int x=0;x<w;++x) for (int i=0;i<3;++i) file[54+size_t(row)*(h-1-y)+x*3+i]=(unsigned char)(255*glm::clamp(o[size_t(y)*w+x][2-i],0.f,1.f));
  FILE* fp=fopen(argv[2],"wb"); fwrite(file.data(),1,file.size(),fp); fclose(fp);
}
