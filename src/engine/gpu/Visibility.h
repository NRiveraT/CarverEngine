#pragma once
#include <engine/scene/MeshData.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace cave {
// Keep a few large, real faces per uploaded mesh. Never use a bounding
// box as evidence of opaque coverage. Adjacent triangles may share a
// diagonal even when their mesh indices differ (split normals or UVs).
struct FaceSamples {
  struct Face {
    glm::vec3 p[4];
    unsigned first, count;
    float weight;
  };
  std::array<Face,6> faces{};
  unsigned size=0;

  void Build(const MeshData& mesh) {
    size=0;
    auto point=[&](size_t i){return mesh.vertices[mesh.indices[i]].position;};
    auto valid=[&](size_t i){
      return i+2<mesh.indices.size() && mesh.indices[i]<mesh.vertices.size() &&
        mesh.indices[i+1]<mesh.vertices.size() && mesh.indices[i+2]<mesh.vertices.size();
    };
    for(size_t i=0;i+2<mesh.indices.size();i+=3) {
      if(!valid(i)) continue;
      Face f{{point(i),point(i+1),point(i+2),{}},unsigned(i),3,0};
      auto n=glm::cross(f.p[1]-f.p[0],f.p[2]-f.p[0]);
      f.weight=glm::dot(n,n);
      if(!(f.weight>0) || (size==faces.size() && f.weight<=faces.back().weight)) continue;
      if(valid(i+3)) {
        for(int a=0;a<3 && f.count==3;++a) for(int b=0;b<3;++b) {
          if(f.p[a]!=point(i+3+(b+1)%3) || f.p[(a+1)%3]!=point(i+3+b)) continue;
          std::rotate(f.p,f.p+a,f.p+3);
          f.p[3]=f.p[2];
          f.p[2]=f.p[1];
          f.p[1]=point(i+3+(b+2)%3);
          f.count=6;
          break;
        }
      }
      if(size<faces.size()) ++size;
      unsigned j=size-1;
      while(j && faces[j-1].weight<f.weight) {faces[j]=faces[j-1]; --j;}
      faces[j]=f;
    }
  }
};

struct ScreenBounds {
  glm::vec2 lo{1},hi{-1};
  float nearest=0;
  bool valid=false;

  static ScreenBounds Project(const glm::mat4& vp,glm::vec3 a,glm::vec3 b) {
    ScreenBounds r;
    for(int i=0;i<8;++i) {
      auto q=vp*glm::vec4(i&1?b.x:a.x,i&2?b.y:a.y,i&4?b.z:a.z,1);
      if(!(q.w>0 && q.z>0 && q.z<q.w)) return {};
      auto p=glm::vec2(q)/q.w;
      if(!std::isfinite(p.x) || !std::isfinite(p.y)) return {};
      r.lo=glm::min(r.lo,p);
      r.hi=glm::max(r.hi,p);
      r.nearest=std::max(r.nearest,q.z/q.w);
    }
    r.valid=true;
    return r;
  }
  float Coverage() const {
    if(!valid) return 1;
    auto d=glm::max(glm::min(hi,glm::vec2(1))-glm::max(lo,glm::vec2(-1)),glm::vec2(0));
    return .25f*d.x*d.y;
  }
};

// Current-frame two-level screen hierarchy. A coarse cell lists possible
// blockers. The fine test requires the entire projected box to be strictly
// inside one convex silhouette and behind its farthest reverse-Z depth.
class Visibility {
  struct Blocker {
    glm::vec2 p[4];
    float farthest;
    int count;
  };
  std::array<Blocker,64> blockers{};
  std::array<uint64_t,16*9> cells{};
  unsigned used=0;
  glm::vec2 margin;

  static glm::ivec2 Cell(glm::vec2 p) {
    return glm::ivec2((glm::clamp(p,-1.f,1.f)+1.f)*glm::vec2(7.999f,4.499f));
  }
  static float Cross(glm::vec2 a,glm::vec2 b) {return a.x*b.y-a.y*b.x;}
public:
  Visibility(float width,float height):margin(4.f/std::max(width,1.f),4.f/std::max(height,1.f)) {}
  unsigned Count() const {return used;}
  void Add(const FaceSamples& samples,const glm::mat4& mvp,unsigned first,unsigned count) {
    for(unsigned k=0;k<samples.size && used<blockers.size();++k) {
      const auto& face=samples.faces[k];
      if(face.first<first || face.count>count || face.first-first>count-face.count ||
         (face.first-first)%3) continue;
      Blocker b{};
      b.count=face.count==6 ? 4 : 3;
      b.farthest=1;
      glm::vec2 lo(1),hi(-1);
      bool ok=true;
      for(int i=0;i<b.count;++i) {
        auto q=mvp*glm::vec4(face.p[i],1);
        if(!(q.w>0 && q.z>0 && q.z<q.w)) {ok=false; break;}
        auto p=glm::vec2(q)/q.w;
        if(!(glm::abs(p.x)<16 && glm::abs(p.y)<16)) {ok=false; break;}
        b.p[i]=p;
        lo=glm::min(lo,p);
        hi=glm::max(hi,p);
        b.farthest=std::min(b.farthest,q.z/q.w);
      }
      if(!ok || glm::any(glm::lessThan(hi-lo,glm::vec2(.08f)))) continue;
      // Mesh pipeline uses counter-clockwise front faces. Every corner
      // must turn left, rejecting back faces, folds and degenerate pairs.
      for(int i=0;i<b.count;++i) {
        auto a=b.p[i],v=b.p[(i+1)%b.count],c=b.p[(i+2)%b.count];
        if(!(Cross(v-a,c-v)>1e-5f)) ok=false;
      }
      if(!ok) continue;
      auto start=Cell(lo),end=Cell(hi);
      for(int y=start.y;y<=end.y;++y) for(int x=start.x;x<=end.x;++x)
        cells[y*16+x]|=uint64_t(1)<<used;
      blockers[used++]=b;
    }
  }

  bool Hidden(const ScreenBounds& r) const {
    if(!used || !r.valid) return false;
    auto lo=r.lo-margin,hi=r.hi+margin;
    auto a=Cell(lo),b=Cell(hi);
    auto mask=cells[a.y*16+a.x]&cells[b.y*16+b.x];
    while(mask) {
      const auto& face=blockers[std::countr_zero(mask)];
      mask&=mask-1;
      if(!(r.nearest+1e-5f<face.farthest)) continue;
      bool inside=true;
      for(int i=0;i<face.count;++i) {
        auto p=face.p[i],edge=face.p[(i+1)%face.count]-p;
        glm::vec2 worst(edge.y>0?hi.x:lo.x,edge.x>0?lo.y:hi.y);
        if(!(Cross(edge,worst-p)>1e-6f)) {inside=false; break;}
      }
      if(inside) return true;
    }
    return false;
  }
};
} // namespace cave
