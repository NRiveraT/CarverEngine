// line.exe level x0,y0,z0,x1,y1,z1 : triangles of the finished rock in a box whose light differs from their own direction, or that are thin
#include <carver/CaveMesh.h>
#include <carver/Layout.h>
#include <carver/Sdf.h>
#include <cstdio>
#include <string>
using namespace cave; using namespace cave::carver;
int main(int argc,char** argv) {
  Layout layout; std::string error; if (argc<3 || !LoadLayout(argv[1],layout,&error)) {std::printf("%s\n",error.c_str()); return 1;}
  float b[6]; std::sscanf(argv[2],"%f,%f,%f,%f,%f,%f",b,b+1,b+2,b+3,b+4,b+5);
  CaveMesher mesher; mesher.Update(layout); int n=0;
  for (const auto& [k,c]:mesher.Chunks()) { const auto& m=c.mesh;
    const auto box=ChunkBounds(k,layout.params.voxelSize); if (box.max.x<b[0]||box.max.y<b[1]||box.max.z<b[2]||box.min.x>b[3]||box.min.y>b[4]||box.min.z>b[5]) continue;
    int in=0; for (size_t t=0;t+2<m.indices.size();t+=3) { const Vertex* q[3]; for (int e=0;e<3;++e) q[e]=&m.vertices[m.indices[t+e]];
      const auto mid=(q[0]->position+q[1]->position+q[2]->position)/3.f; if (mid.x<b[0]||mid.y<b[1]||mid.z<b[2]||mid.x>b[3]||mid.y>b[4]||mid.z>b[5]) continue; ++in;
      const auto f=glm::cross(q[1]->position-q[0]->position,q[2]->position-q[0]->position); const float l=glm::length(f); const auto g=l>0?f/l:glm::vec3(0);
      float worst=1; for (auto* x:q) worst=std::min(worst,glm::dot(x->normal,g));
      const float size=std::max({glm::distance(q[0]->position,q[1]->position),glm::distance(q[1]->position,q[2]->position),glm::distance(q[2]->position,q[0]->position)});
      if (((g.y>.97f && worst<.985f) || (l>0 && l<.01f*size*size)) && n++<400) { std::printf("chunk %d %d %d area %.5f size %.2f light off %.3f\n",k.x,k.y,k.z,l/2,size,worst); for (auto* x:q) std::printf("   %.4f %.4f %.4f  n %.3f %.3f %.3f  uv %08x\n",x->position.x,x->position.y,x->position.z,x->normal.x,x->normal.y,x->normal.z,x->texcoord); }
    }
    std::printf("chunk %d %d %d: %d triangles here, palette %s | %s\n",k.x,k.y,k.z,in,c.palette.names[0].c_str(),c.palette.names[1].c_str());
  }
}
