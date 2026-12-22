#pragma once
#include "TerrainSubdivision.h"
#include "Frustum.h"
#include <array>
#include <tuple>

namespace cave {

// Triangle adaptation of GPU Gems 2, ch. 7. The input here is an already
// polygonized field, not a set of Catmull-Clark control cages. Refinement
// samples the continuous displacement shell in the camera vertex shader.
struct TerrainRefinement {
  using Levels=TerrainSubdivision::Levels;
  static constexpr size_t KiB=1024, maxChunks=16, maxFaces=16384;
  static constexpr size_t inputBytes=768*KiB, vertexBytes=2048*KiB, indexBytes=1536*KiB;
  struct View {
    glm::vec3 eye{},forward{};
    glm::mat4 vp{1};
    float pixels=0,pad=0;
    bool laptop=false;
    float baseBound=0,cliffBound=0,baseAbove=2;
    bool SameSurface(const View& b) const {
      return pad==b.pad && laptop==b.laptop && baseBound==b.baseBound &&
             cliffBound==b.cliffBound && baseAbove==b.baseAbove;
    }
    bool Close(const View& b) const {
      auto d=eye-b.eye;
      return SameSurface(b) && glm::dot(d,d)<.0625f &&
          glm::dot(forward,b.forward)>.992f && std::abs(pixels-b.pixels)<.02f*pixels &&
          std::abs(glm::length(glm::vec3(vp[0][0],vp[1][0],vp[2][0]))-
                   glm::length(glm::vec3(b.vp[0][0],b.vp[1][0],b.vp[2][0])))<.02f;
    }
  };
  struct Source {uint64_t revision; MeshData mesh;};
  struct Range {
    uint64_t revision;
    uint32_t firstAdded=0; // first generated vertex in this chunk's packed stream
    std::vector<uint32_t> first; // original triangle -> packed index offset, plus end
  };
  struct Result {
    View view;
    MeshData mesh;
    std::vector<Range> ranges;
    unsigned added=0;
  };

  // Either the displaced point or its piecewise linear reconstruction
  // can be anywhere inside the amplitude ball. Their separation is at
  // most twice its radius. Project with the nearest possible depth and
  // include the x/z and y/z change from displacement along the view ray.
  // Independently stop at the raster footprint or the resident height
  // sample floor. A budget/level stop is not a one-pixel guarantee.
  static float Demand(const View& v,glm::vec3 a,glm::vec3 b,glm::vec3 c,float bound=-1) {
    const auto low=glm::min(a,glm::min(b,c)),high=glm::max(a,glm::max(b,c));
    const float nearDistance=glm::length(glm::clamp(v.eye,low,high)-v.eye);
    if(!(nearDistance<12 && v.pad>0 && v.pixels>0)) return 0;
    const float radius=(bound<0 ? v.pad : bound)*(1-glm::smoothstep(4.f,12.f,nearDistance));
    const float depth=std::max(.05f,std::min({glm::dot(a-v.eye,v.forward),
        glm::dot(b-v.eye,v.forward),glm::dot(c-v.eye,v.forward)})-radius);
    const float longest=std::max({glm::length(a-b),glm::length(b-c),glm::length(c-a)});
    const float projection=v.pixels/depth;
    const float extent=std::max({glm::length(a-v.eye),glm::length(b-v.eye),glm::length(c-v.eye)})+radius;
    const float error=2*radius*projection*std::max(1.f,extent/depth);
    const float tolerance=v.laptop ? 1.5f : 1.f;
    if(error<=tolerance) return 0;
    // Spend fewer samples as the worst-case deviation nears the tolerance.
    const float spacing=std::max(.01875f,(v.laptop?22.f:16.f)/projection);
    return longest/spacing*std::min(1.f,error/(4*tolerance));
  }

private:
  struct Edge {
    glm::vec3 a,b;
    uint32_t corner;
    static auto Key(glm::vec3 p) {return std::tuple{p.x,p.y,p.z};}
    bool operator<(const Edge& e) const {
      if(a!=e.a) return Key(a)<Key(e.a);
      return Key(b)<Key(e.b);
    }
  };
  struct Face {
    float demand=0;
    bool pinned=false;
    uint32_t neighbour[3]{UINT32_MAX,UINT32_MAX,UINT32_MAX};
    Levels levels{};
  };
  static uint8_t Level(float demand,float scale) {
    uint8_t l=0;
    while(l<TerrainSubdivision::maxLevel && demand>scale*float(1u<<l)) ++l;
    return l;
  }
  // Resolve the whole cut before allocating output. An unmatched edge
  // meets the unmodified mesh (or an opening) and stays a single segment.
  // A triangle can still have any number of interior rings behind it.
  static bool Plan(std::vector<Face>& faces,float scale,size_t extra) {
    for(auto& f:faces) f.levels.inside=Level(f.demand,scale);
    for(auto& f:faces) {
      auto edge=[&](unsigned j)->uint8_t {
        auto n=f.neighbour[j];
        return f.pinned || n==UINT32_MAX || faces[n].pinned ? 0 : std::max(f.levels.inside,faces[n].levels.inside);
      };
      f.levels={edge(0),edge(1),edge(2),f.levels.inside};
      const auto bytes=TerrainSubdivision::ExtraBytes(f.levels);
      if(bytes>extra) return false;
      extra-=bytes;
    }
    return true;
  }

public:
  // Worker input is a bounded copy. No live DrawItem, GPU or editor pointers.
  static Result Build(View view,const std::vector<Source>& sources) {
    Result none{view};
    if(sources.empty() || sources.size()>maxChunks) return none;
    size_t triangles=0,bytes=0;
    for(auto& src:sources) {
      auto& m=src.mesh;
      if(!src.revision || m.indices.empty() || m.indices.size()%3 ||
         m.indices.size()>3*(maxFaces-triangles) || m.vertices.size()>inputBytes/sizeof(Vertex)) return none;
      triangles+=m.indices.size()/3;
      bytes+=m.vertices.size()*sizeof(Vertex)+m.indices.size()*sizeof(uint32_t);
      if(bytes>inputBytes) return none;
    }
    const auto frustum=Frustum::FromViewProjection(view.vp);
    std::vector<Face> faces(triangles);
    {
      std::vector<Edge> edges;
      edges.reserve(3*triangles);
      unsigned t=0;
      for(auto& src:sources) {
        const auto& m=src.mesh;
        for(size_t i=0;i<m.indices.size();i+=3,++t) {
          glm::vec3 p[3];
          for(unsigned j=0;j<3;++j) {
            auto id=m.indices[i+j];
            if(id>=m.vertices.size()) return none;
            p[j]=m.vertices[id].position;
            if(!std::isfinite(glm::dot(p[j],p[j]))) return none;
          }
          for(unsigned j=0;j<3;++j) {
            auto a=p[j],b=p[(j+1)%3];
            if(Edge::Key(b)<Edge::Key(a)) std::swap(a,b);
            edges.push_back({a,b,3*t+j});
          }
          const auto area=glm::cross(p[1]-p[0],p[2]-p[0]);
          if(glm::dot(area,area)<=1e-16f) {
            faces[t].pinned=true;
            continue;
          }
          auto lo=glm::min(p[0],glm::min(p[1],p[2])),hi=glm::max(p[0],glm::max(p[1],p[2]));
          // Guard band for camera hysteresis and asynchronous publication.
          float guard=view.pad+.35f+.15f*glm::length(glm::clamp(view.eye,lo,hi)-view.eye);
          if(!frustum.Intersects(lo-guard,hi+guard)) continue;
          // The normalized interpolation of upward normals stays inside
          // their cone. Only use a smaller single-layer bound if even the
          // strongest weather shift cannot reach the slope transition.
          float bound=view.pad;
          if(view.baseAbove<=1) {
            float up=1;
            for(unsigned j=0;j<3;++j) {
              const auto n=m.vertices[m.indices[i+j]].normal;
              up=std::min(up,n.y/std::max(1e-8f,glm::length(n)));
            }
            if(up>=view.baseAbove) bound=view.baseBound;
          }
          faces[t].demand=Demand(view,p[0],p[1],p[2],bound);
        }
      }
      std::sort(edges.begin(),edges.end());
      for(size_t i=0;i<edges.size();) {
        size_t end=i+1;
        while(end<edges.size() && edges[end].a==edges[i].a && edges[end].b==edges[i].b) ++end;
        if(end-i==2) {
          const auto a=edges[i].corner,b=edges[i+1].corner;
          faces[a/3].neighbour[a%3]=b/3;
          faces[b/3].neighbour[b%3]=a/3;
        }
        i=end;
      }
    }
    // Each extra index triplet is paired with at least half a vertex in
    // ExtraBytes. Each extra vertex is paired with >=1 triangle. Thus
    // <=70% vertex and <=47% index bytes, even before shared edge reuse.
    const size_t extra=(view.laptop?1152:1792)*KiB;
    static_assert(inputBytes+1792*KiB*7/10<=vertexBytes);
    static_assert(3*maxFaces*sizeof(uint32_t)+1792*KiB/2<=indexBytes);
    float scale=1;
    for(int attempt=0;attempt<24;++attempt,scale*=1.25f) {
      if(!Plan(faces,scale,extra)) continue;
      Result result{view};
      size_t base=0;
      bool failed=false;
      for(const auto& src:sources) {
        const auto& mesh=src.mesh;
        const size_t count=mesh.indices.size()/3;
        const auto start=base;
        base+=count;
        std::vector<Levels> levels;
        levels.reserve(count);
        bool split=false;
        for(size_t i=start;i<base;++i) {
          levels.push_back(faces[i].levels);
          split|=!levels.back().Empty();
        }
        if(!split) continue;
        MeshData refined;
        Range range{src.revision};
        if(!TerrainSubdivision::Build(mesh,levels,vertexBytes+indexBytes,refined,&range.first)) {
          failed=true;
          break;
        }
        auto& out=result.mesh;
        if((out.vertices.size()+refined.vertices.size())*sizeof(Vertex)>vertexBytes ||
           (out.indices.size()+refined.indices.size())*sizeof(uint32_t)>indexBytes) return none;
        if(result.ranges.empty()) {
          out.vertices.reserve(vertexBytes/sizeof(Vertex));
          out.indices.reserve(indexBytes/sizeof(uint32_t));
        }
        for(auto& offset:range.first) offset+=uint32_t(out.indices.size());
        // Subdivision retains the source vertices as an exact prefix.
        range.firstAdded=uint32_t(out.vertices.size()+mesh.vertices.size());
        result.ranges.push_back(std::move(range));
        result.added+=unsigned((refined.indices.size()-mesh.indices.size())/3);
        for(auto id:refined.indices) out.indices.push_back(id+uint32_t(out.vertices.size()));
        out.vertices.insert(out.vertices.end(),refined.vertices.begin(),refined.vertices.end());
      }
      if(!failed) return result;
      // A collapsed child at extreme coordinates invalidates the entire
      // cut. Retry a coarser cut, never publish just one side of the edge.
      scale*=1.6f;
    }
    return none;
  }
};
} // namespace cave
