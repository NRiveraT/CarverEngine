#pragma once
#include <engine/scene/MeshData.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <utility>
#include <vector>

namespace cave {

// Render-only refinement of indexed Carver triangles. Selection supplies the
// same level on both sides of an edge, including across chunk boundaries.
// Each triangle is free to refine its interior independently.
struct TerrainSubdivision {
  static constexpr unsigned maxLevel=4;
  static constexpr size_t maxIndices=32u*32u*32u*18u; // three owned quads per cell
  struct Levels {
    uint8_t ab=0,bc=0,ca=0,inside=0;
    unsigned Edge(unsigned i) const { return i==0 ? ab : (i==1 ? bc : ca); }
    bool Valid() const { return ab<=maxLevel && bc<=maxLevel && ca<=maxLevel && inside<=maxLevel; }
    bool Empty() const { return !(ab|bc|ca|inside); }
  };

private:
  struct EdgeRef { uint32_t lo,hi,at; };

  // A regular n-segment triangle has (n-1)(n-2)/2 interior vertices.
  // With no inner ring, use a centre only for a requested interior split
  // or a long edge needing a fan. Ordinary midpoint splits use 2-4 faces.
  static unsigned Interior(Levels l) {
    if(l.inside>=2) {
      unsigned n=1u<<l.inside;
      return (n-1)*(n-2)/2;
    }
    return (l.ab>1 || l.bc>1 || l.ca>1 || (l.inside && !(l.ab|l.bc|l.ca))) ? 1 : 0;
  }

  static Vertex Sample(const Vertex& a,const Vertex& b,const Vertex& c,glm::vec3 w) {
    Vertex v{};
    v.position=w.x*a.position+w.y*b.position+w.z*c.position;
    glm::vec3 normal=w.x*a.normal+w.y*b.normal+w.z*c.normal;
    float len2=glm::dot(normal,normal);
    v.normal=len2>1e-12f ? normal/std::sqrt(len2) : a.normal;
    if(a.texcoord|b.texcoord|c.texcoord)
      v.texcoord=glm::packHalf2x16(w.x*glm::unpackHalf2x16(a.texcoord)+
                                    w.y*glm::unpackHalf2x16(b.texcoord)+
                                    w.z*glm::unpackHalf2x16(c.texcoord));
    return v;
  }

  static bool Before(glm::vec3 a,glm::vec3 b) {
    if(a.x!=b.x) return a.x<b.x;
    if(a.y!=b.y) return a.y<b.y;
    return a.z<b.z;
  }

  static bool Valid(const Vertex& v) {
    float norm=glm::dot(v.normal,v.normal);
    return std::isfinite(v.position.x) && std::isfinite(v.position.y) &&
           std::isfinite(v.position.z) && std::isfinite(norm) && norm>0;
  }

public:
  // Upper bound above the unrefined payload, counting a shared edge twice.
  // Euler's formula adds one triangle per new boundary vertex, two per interior.
  static size_t ExtraBytes(Levels l) {
    if(!l.Valid()) return SIZE_MAX;
    unsigned edge=(1u<<l.ab)+(1u<<l.bc)+(1u<<l.ca)-3,inside=Interior(l);
    return (edge+inside)*sizeof(Vertex)+(edge+2*inside)*3*sizeof(uint32_t);
  }

  static constexpr size_t ScratchBytes(size_t indexCount) {
    return indexCount>maxIndices ? SIZE_MAX : 2048+indexCount*(sizeof(EdgeRef)+sizeof(uint32_t));
  }

  // byteBudget covers the entire output payload and optional index offsets.
  // Callers account for ScratchBytes separately. On any failure both outputs
  // stay untouched so the complete selection can fall back together.
  static bool Build(const MeshData& source,std::span<const Levels> levels,size_t byteBudget,
                    MeshData& out,std::vector<uint32_t>* offsets=nullptr) try {
    const auto& ids=source.indices;
    const auto& verts=source.vertices;
    if(source.skin || ids.empty() || ids.size()>maxIndices || ids.size()%3 || levels.size()!=ids.size()/3 ||
       verts.empty() || verts.size()>UINT32_MAX || offsets==&out.indices) return false;
    for(auto n:source.faceCounts) if(n) return false; // Carver material runs live outside MeshData
    size_t vertexCount=verts.size(),indexCount=ids.size();
    const size_t offsetCount=offsets ? levels.size()+1 : 0;
    auto fits=[&] {
      return vertexCount<=UINT32_MAX && indexCount<=UINT32_MAX &&
             vertexCount*sizeof(Vertex)+(indexCount+offsetCount)*sizeof(uint32_t)<=byteBudget;
    };
    if(!fits()) return false;
    for(const auto& v:verts) if(!Valid(v)) return false;
    bool hasSplits=false;
    for(size_t t=0;t<levels.size();++t) {
      Levels l=levels[t];
      if(!l.Valid()) return false;
      uint32_t a=ids[3*t],b=ids[3*t+1],c=ids[3*t+2];
      if(a>=verts.size() || b>=verts.size() || c>=verts.size()) return false;
      glm::vec3 cross=glm::cross(verts[b].position-verts[a].position,verts[c].position-verts[a].position);
      float area2=glm::dot(cross,cross);
      if(!std::isfinite(area2)) return false;
      // A simplified input may contain a zero-area face. Preserve its
      // original indices when the selector also locked its incident edges.
      if(l.Empty()) continue;
      if(area2<=0) return false;
      hasSplits|=(l.ab|l.bc|l.ca)!=0;
      unsigned inside=Interior(l);
      vertexCount+=inside;
      indexCount+=3*((1u<<l.ab)+(1u<<l.bc)+(1u<<l.ca)-3+2*inside);
    }
    if(!fits()) return false;

    MeshData mesh;
    std::vector<uint32_t> first;
    if(hasSplits) {
      // One owner for every edge, independent of material or winding. Include
      // zero-level neighbours so an inconsistent plan cannot create a T-junction.
      std::vector<EdgeRef> edges;
      edges.reserve(ids.size());
      for(uint32_t at=0;at<ids.size();++at) {
        uint32_t a=ids[at],b=ids[at%3==2 ? at-2 : at+1];
        edges.push_back({std::min(a,b),std::max(a,b),at});
      }
      std::sort(edges.begin(),edges.end(),[](EdgeRef x,EdgeRef y) {
        return x.lo!=y.lo ? x.lo<y.lo : x.hi<y.hi;
      });
      auto split=[&](EdgeRef e){ return levels[e.at/3].Edge(e.at%3); };
      first.resize(ids.size());
      size_t start=verts.size();
      for(size_t i=0;i<edges.size();) {
        auto e=edges[i];
        unsigned level=split(e);
        do {
          if(split(edges[i])!=level) return false;
          first[edges[i].at]=uint32_t(start);
          ++i;
        } while(i<edges.size() && e.lo==edges[i].lo && e.hi==edges[i].hi);
        unsigned extra=(1u<<level)-1;
        start+=extra;
        vertexCount+=extra;
      }
      if(!fits()) return false;
      mesh.vertices.reserve(vertexCount);
      mesh.vertices.insert(mesh.vertices.end(),verts.begin(),verts.end());
      for(auto e:edges) {
        if(first[e.at]!=mesh.vertices.size()) continue;
        unsigned n=1u<<split(e);
        if(n==1) continue;
        // Adjacent chunks may reverse both indices and winding. Always use
        // identical endpoint order, weights and arithmetic at the same point.
        bool flip=Before(verts[e.hi].position,verts[e.lo].position);
        const auto& a=verts[flip ? e.hi : e.lo];
        const auto& b=verts[flip ? e.lo : e.hi];
        for(unsigned j=1;j<n;++j) {
          float f=float(flip ? n-j : j)/float(n);
          mesh.vertices.push_back(Sample(a,b,a,{1-f,f,0}));
        }
      }
    } else {
      mesh.vertices.reserve(vertexCount);
      mesh.vertices.insert(mesh.vertices.end(),verts.begin(),verts.end());
    }

    std::vector<uint32_t> starts;
    if(offsets) starts.reserve(offsetCount);
    mesh.indices.reserve(indexCount);
    glm::vec3 reference(0);
    bool collapsed=false;
    auto emit=[&](uint32_t a,uint32_t b,uint32_t c) {
      // Reject precision loss at large world coordinates before the shader
      // sees a collapsed or reversed child triangle.
      const auto& v=mesh.vertices;
      const auto cross=glm::cross(v[b].position-v[a].position,v[c].position-v[a].position);
      if(!(glm::dot(cross,reference)>0)) collapsed=true;
      mesh.indices.push_back(a);
      mesh.indices.push_back(b);
      mesh.indices.push_back(c);
    };
    for(uint32_t t=0;t<levels.size();++t) {
      if(offsets) starts.push_back(uint32_t(mesh.indices.size()));
      const uint32_t* id=ids.data()+3*t;
      Levels l=levels[t];
      if(l.Empty()) { mesh.indices.insert(mesh.indices.end(),id,id+3); continue; }
      reference=glm::cross(verts[id[1]].position-verts[id[0]].position,
                           verts[id[2]].position-verts[id[0]].position);
      unsigned segments[]={1u<<l.ab,1u<<l.bc,1u<<l.ca};
      auto outer=[&](unsigned side,unsigned j) {
        uint32_t a=id[side],b=id[(side+1)%3];
        if(j==0) return a;
        if(j==segments[side]) return b;
        return first[3*t+side]+(a<b ? j : segments[side]-j)-1;
      };
      unsigned inside=Interior(l);
      if(!inside) {
        // The eight midpoint masks reduce to three cases under rotation.
        unsigned count=l.ab+l.bc+l.ca;
        if(count==3) {
          uint32_t ab=outer(0,1),bc=outer(1,1),ca=outer(2,1);
          emit(id[0],ab,ca); emit(id[1],bc,ab); emit(id[2],ca,bc); emit(ab,bc,ca);
        } else {
          unsigned s=0;
          while(s<2 && (!l.Edge(s) || (count==2 && !l.Edge(s+1)))) ++s;
          uint32_t a=id[s],b=id[(s+1)%3],c=id[(s+2)%3],ab=outer(s,1);
          emit(a,ab,c);
          if(count==1) emit(ab,b,c);
          else {
            uint32_t bc=outer((s+1)%3,1);
            emit(ab,b,bc); emit(ab,bc,c);
          }
        }
        continue;
      }

      const auto& a=verts[id[0]];
      const auto& b=verts[id[1]];
      const auto& c=verts[id[2]];
      if(inside==1) {
        uint32_t centre=uint32_t(mesh.vertices.size());
        mesh.vertices.push_back(Sample(a,b,c,glm::vec3(1.f/3.f)));
        for(unsigned s=0;s<3;++s) for(unsigned j=0;j<segments[s];++j)
          emit(outer(s,j),outer(s,j+1),centre);
        continue;
      }

      // Keep the regular triangular lattice one step in from the boundary.
      // Fill each of the three remaining strips by advancing the earlier edge
      // midpoint in projected lattice coordinates. The strip consumes exactly
      // the agreed outer samples, even when all four levels differ.
      unsigned n=1u<<l.inside,m=n-3;
      uint32_t row[1u<<maxLevel];
      for(unsigned k=0;k<=m;++k) {
        row[k]=uint32_t(mesh.vertices.size());
        for(unsigned j=0;j<=m-k;++j) {
          glm::vec3 weights=glm::vec3(n-2-j-k,j+1,k+1)/float(n);
          mesh.vertices.push_back(Sample(a,b,c,weights));
        }
      }
      for(unsigned k=0;k<m;++k) for(unsigned j=0;j<m-k;++j) {
        emit(row[k]+j,row[k]+j+1,row[k+1]+j);
        if(j+1<m-k) emit(row[k]+j+1,row[k+1]+j+1,row[k+1]+j);
      }
      for(unsigned s=0;s<3;++s) {
        auto inner=[&](unsigned j) {
          return s==0 ? row[0]+j : (s==1 ? row[j]+m-j : row[m-j]);
        };
        unsigned i=0,j=0,len=segments[s];
        while(i<len || j<m) {
          if(i<len && (j==m || (2*i+1)*n<=(2*j+4)*len)) {
            emit(outer(s,i),outer(s,i+1),inner(j));
            ++i;
          } else {
            emit(outer(s,i),inner(j+1),inner(j));
            ++j;
          }
        }
      }
    }
    if(collapsed || mesh.vertices.size()!=vertexCount || mesh.indices.size()!=indexCount) return false;
    if(offsets) {
      starts.push_back(uint32_t(indexCount));
      offsets->swap(starts);
    }
    out=std::move(mesh);
    return true;
  } catch(const std::bad_alloc&) {
    return false;
  }
};

} // namespace cave
