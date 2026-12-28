#include "ClusterTree.h"
#include <glm/gtc/packing.hpp>
#include <meshoptimizer.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable:4244 4267 4018)
#endif
// MIT, Arseny Kapoulkine, https://github.com/zeux/meshoptimizer/blob/v1.2/demo/clusterlod.h
#define CLUSTERLOD_IMPLEMENTATION
#include <clusterlod.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace cave {
namespace {
constexpr size_t triangles=128;
// The smallest error a simplified cluster has, in metres. Flat ground loses nothing, but
// its full detail must win where someone asks for no error at all.
constexpr float leastError=1e-4f;

uint64_t NextId() {
  static std::atomic<uint64_t> next{1};
  return next++;
}
glm::vec4 Sphere(const clodBounds& b) {return {b.center[0],b.center[1],b.center[2],b.radius};}
float Error(const clodBounds& b) {return b.error>=ClusterRow::never ? ClusterRow::never : std::max(b.error,leastError);}

void Box(ClusterRow& row,const Vertex* vertices,std::span<const uint32_t> indices) {
  row.lo=glm::vec3(1e30f);
  row.hi=glm::vec3(-1e30f);
  for(auto i:indices) {
    row.lo=glm::min(row.lo,vertices[i].position);
    row.hi=glm::max(row.hi,vertices[i].position);
  }
}

// What a simplification may not lose besides the shape: the light and the second set of numbers.
struct Attributes {
  glm::vec3 normal;
  glm::vec2 texcoord;
};
std::vector<Attributes> Unpack(std::span<const Vertex> vertices) {
  std::vector<Attributes> out(vertices.size());
  for(size_t i=0;i<vertices.size();++i) out[i]={vertices[i].normal,glm::unpackHalf2x16(vertices[i].texcoord)};
  return out;
}

clodConfig Settings() {
  auto config=clodDefaultConfig(triangles);
  // Triangles of less than a pixel are gone, whatever they were lit like.
  config.simplify_error_edge_limit=1;
  return config;
}
clodMesh View(const std::vector<Vertex>& vertices,const std::vector<Attributes>& attributes) {
  // Relative to the size of a group, as in meshoptimizer's own example. Less on the normal
  // of rock saves a third of its far triangles, but slopes change their light in the flight.
  static constexpr float weights[]={.5f,.5f,.5f,.25f,.25f};
  clodMesh mesh{};
  mesh.vertex_count=vertices.size();
  mesh.vertex_positions=&vertices.front().position.x;
  mesh.vertex_positions_stride=sizeof(Vertex);
  mesh.vertex_attributes=&attributes.front().normal.x;
  mesh.vertex_attributes_stride=sizeof(Attributes);
  mesh.attribute_weights=weights;
  mesh.attribute_count=5;
  return mesh;
}
bool Sound(const MeshData& mesh,std::span<const uint32_t> counts) {
  if(mesh.skin || mesh.vertices.empty() || mesh.indices.empty()) return false;
  size_t total=0;
  for(auto n:counts) {
    if(n%3) return false;
    total+=n;
  }
  if(total!=mesh.indices.size()) return false;
  for(auto i:mesh.indices) if(i>=mesh.vertices.size() ||
      !glm::all(glm::lessThan(glm::abs(mesh.vertices[i].position),glm::vec3(1e15f)))) return false;
  return true;
}
// Locks every point on an edge with a triangle on one side only.
void LockOutline(std::vector<unsigned char>& locks,const std::vector<uint32_t>& place,std::span<const uint32_t> corners) {
  std::unordered_map<uint64_t,int> sides;
  sides.reserve(corners.size());
  const auto name=[](uint32_t a,uint32_t b) {return uint64_t(std::min(a,b))<<32|std::max(a,b);};
  const auto each=[&](const auto& use) {
    for(size_t k=0;k<corners.size();k+=3) for(int e=0;e<3;++e) use(place[corners[k+e]],place[corners[k+(e+1)%3]]);
  };
  each([&](uint32_t a,uint32_t b) {sides[name(a,b)]+=a<b ? 1 : -1;});
  std::vector<bool> open(place.size());
  each([&](uint32_t a,uint32_t b) {if(sides[name(a,b)]) open[a]=open[b]=true;});
  for(size_t i=0;i<place.size();++i) if(open[place[i]]) locks[i]=meshopt_SimplifyVertex_Lock;
}
} // namespace

const ClusterSet::Part* ClusterSet::Find(uint32_t first,uint32_t count) const {
  for(const auto& part:parts) if(part.first==first && part.count==count) return &part;
  return nullptr;
}

ClusterBuild BuildClusters(const MeshData& mesh,std::span<const uint32_t> counts,bool touched,const std::atomic<bool>* stop) {
  ClusterBuild out;
  if(!Sound(mesh,counts)) return out;
  const auto attributes=Unpack(mesh.vertices);
  std::vector<unsigned char> locks(mesh.vertices.size());
  std::vector<uint32_t> place(mesh.vertices.size());
  if(touched || counts.size()>1) meshopt_generatePositionRemap(place.data(),&mesh.vertices.front().position.x,mesh.vertices.size(),sizeof(Vertex));
  if(touched) LockOutline(locks,place,mesh.indices);
  // A place where two draw ranges meet stays, as each range simplifies on its own.
  if(counts.size()>1) {
    std::vector<uint32_t> user(mesh.vertices.size(),UINT32_MAX);
    std::vector<bool> shared(mesh.vertices.size());
    size_t at=0;
    for(uint32_t part=0;part<counts.size();++part) for(const auto end=at+counts[part];at<end;++at) {
      auto& first=user[place[mesh.indices[at]]];
      if(first==UINT32_MAX) first=part;
      else if(first!=part) shared[place[mesh.indices[at]]]=true;
    }
    for(size_t i=0;i<locks.size();++i) if(shared[place[i]]) locks[i]=meshopt_SimplifyVertex_Lock;
  }
  auto view=View(mesh.vertices,attributes);
  view.vertex_lock=locks.data();
  view.attribute_protect_mask=(1u<<3)|(1u<<4); // edges of the texture layout
  out.set=std::make_shared<ClusterSet>();
  auto& rows=out.set->rows;
  uint32_t first=0;
  for(const auto count:counts) {
    ClusterSet::Part part{first,count,uint32_t(rows.size()),0};
    if(count) {
      view.indices=mesh.indices.data()+first;
      view.index_count=count;
      std::vector<clodBounds> made;
      // All leaves, and what a step up adds where its clusters came out badly filled.
      std::vector<uint32_t> cut;
      std::vector<uint32_t> taken;
      clodBuild(Settings(),view,[&](clodGroup group,const clodCluster* clusters,size_t n) {
        for(size_t i=0;i<n;++i) {
          const auto& c=clusters[i];
          ClusterRow row;
          row.first=uint32_t(mesh.indices.size()+out.indices.size());
          row.count=uint32_t(c.index_count);
          Box(row,mesh.vertices.data(),{c.indices,c.index_count});
          if(c.refined>=0) {
            row.own=Sphere(made[size_t(c.refined)]);
            row.error=Error(made[size_t(c.refined)]);
            row.level=1;
          }
          row.above=Sphere(group.simplified);
          row.aboveError=Error(group.simplified);
          row.level=c.refined>=0 ? uint32_t(group.depth) : 0u;
          out.indices.insert(out.indices.end(),c.indices,c.indices+c.index_count);
          rows.push_back(row);
        }
        for(size_t i=0;i<n;++i) {
          if(clusters[i].refined>=0) ++cut[size_t(clusters[i].refined)];
          else ++part.most;
        }
        taken.push_back(uint32_t(n));
        cut.push_back(0);
        made.push_back(group.simplified);
        return int(made.size())-1;
      });
      part.rows=uint32_t(rows.size())-part.row;
      for(size_t g=0;g<cut.size();++g) if(cut[g]>taken[g]) part.most+=cut[g]-taken[g];
      part.most=std::min(part.most,part.rows);
      if(stop && *stop) return {};
    }
    out.set->parts.push_back(part);
    first+=count;
  }
  out.set->id=NextId();
  return out;
}

ClusterBuild BuildLeaves(const MeshData& mesh,std::span<const uint32_t> counts) {
  ClusterBuild out;
  if(!Sound(mesh,counts)) return out;
  out.set=std::make_shared<ClusterSet>();
  out.indices.reserve(mesh.indices.size());
  const auto config=Settings();
  clodMesh view{};
  view.vertex_count=mesh.vertices.size();
  view.vertex_positions=&mesh.vertices.front().position.x;
  view.vertex_positions_stride=sizeof(Vertex);
  uint32_t first=0;
  for(const auto count:counts) {
    ClusterSet::Part part{first,count,uint32_t(out.set->rows.size()),0};
    if(count) for(const auto& c:clod::clusterize(config,view,mesh.indices.data()+first,count)) {
      ClusterRow row;
      row.first=uint32_t(mesh.indices.size()+out.indices.size());
      row.count=uint32_t(c.indices.size());
      Box(row,mesh.vertices.data(),c.indices);
      row.own=Sphere(clod::boundsCompute(view,c.indices,0));
      out.indices.insert(out.indices.end(),c.indices.begin(),c.indices.end());
      out.set->rows.push_back(row);
    }
    part.rows=part.most=uint32_t(out.set->rows.size())-part.row;
    out.set->parts.push_back(part);
    first+=count;
  }
  out.set->id=NextId();
  return out;
}

namespace {
struct Input {
  uint64_t owner;
  uint32_t row;
  const ClusterRow* cluster;
  const Vertex* vertices;
  const uint32_t* indices;
  uint32_t look;
};
uint64_t Mix(uint64_t h,uint64_t v) {
  h^=v+0x9e3779b97f4a7c15ull+(h<<6)+(h>>2);
  h*=0xff51afd7ed558ccdull;
  return h^(h>>33);
}

// One level over one cell: groups its clusters and simplifies every group.
std::shared_ptr<ClusterCell> Reduce(const std::vector<Input>& in,int level) {
  auto out=std::make_shared<ClusterCell>();
  auto set=std::make_shared<ClusterSet>();
  set->id=NextId();
  out->set=set;
  out->level=level;
  // One list of points, with those that are equal in every way only once.
  struct Point {Vertex vertex; uint32_t look;};
  static_assert(sizeof(Point)==32);
  std::vector<Point> points;
  std::vector<uint32_t> corner;
  {
    std::unordered_map<uint32_t,uint32_t> local;
    for(const auto& c:in) {
      local.clear();
      for(uint32_t k=0;k<c.cluster->count;++k) {
        const auto [it,fresh]=local.try_emplace(c.indices[k],uint32_t(points.size()));
        if(fresh) points.push_back({c.vertices[c.indices[k]],c.look});
        corner.push_back(it->second);
      }
    }
    std::vector<uint32_t> same(points.size());
    const auto unique=meshopt_generateVertexRemap(same.data(),nullptr,points.size(),points.data(),points.size(),sizeof(Point));
    std::vector<Point> kept(unique);
    meshopt_remapVertexBuffer(kept.data(),points.data(),points.size(),sizeof(Point),same.data());
    for(auto& i:corner) i=same[i];
    points=std::move(kept);
  }
  std::vector<Vertex> vertices(points.size());
  for(size_t i=0;i<points.size();++i) vertices[i]=points[i].vertex;
  const auto attributes=Unpack(vertices);
  auto view=View(vertices,attributes);
  std::vector<uint32_t> place(vertices.size());
  meshopt_generatePositionRemap(place.data(),view.vertex_positions,view.vertex_count,view.vertex_positions_stride);

  // What lies beyond the outline of the cell is simplified by someone else.
  std::vector<unsigned char> outline(vertices.size()),locks(vertices.size());
  LockOutline(outline,place,corner);
  // A line between two looks may only get shorter along its length.
  for(size_t i=0;i<vertices.size();++i) if(const auto r=place[i];r!=i && points[r].look!=points[i].look)
    locks[i]=locks[r]=meshopt_SimplifyVertex_Protect;

  std::vector<clod::Cluster> clusters(in.size());
  std::vector<int> pending(in.size());
  size_t at=0;
  for(size_t i=0;i<in.size();++i) {
    auto& c=clusters[i];
    const auto n=in[i].cluster->count;
    c.indices.assign(corner.begin()+at,corner.begin()+at+n);
    at+=n;
    c.group=c.refined=-1;
    const auto& s=in[i].cluster->own;
    c.bounds={{s.x,s.y,s.z},s.w,in[i].cluster->error};
    pending[i]=int(i);
  }
  auto config=Settings();
  // Rock is one skin. Where it can not get simpler it stays, another cut on the next level may do better.
  config.simplify_fallback_sloppy=false;
  const auto groups=clod::partition(config,view,clusters,pending,place);
  clod::lockBoundary(locks,groups,clusters,place,outline.data());

  struct Piece {uint32_t look; ClusterRow row; uint32_t group; std::vector<uint32_t> indices;};
  std::vector<Piece> pieces;
  for(const auto& group:groups) {
    std::vector<unsigned> merged;
    for(int i:group) merged.insert(merged.end(),clusters[size_t(i)].indices.begin(),clusters[size_t(i)].indices.end());
    const auto give=[&] {for(int i:group) out->stuck.push_back({in[size_t(i)].owner,in[size_t(i)].row});};
    if(group.size()<2) {give(); continue;}
    float error=0;
    const auto simple=clod::simplify(config,view,merged,locks,size_t(merged.size()/3*config.simplify_ratio)*3,&error);
    bool mixed=false;
    for(size_t k=0;k<simple.size();k+=3) mixed|=points[simple[k]].look!=points[simple[k+1]].look || points[simple[k]].look!=points[simple[k+2]].look;
    if(simple.empty() || mixed || simple.size()>merged.size()*config.simplify_threshold) {give(); continue;}
    auto bounds=clod::mergeGroups(clusters,group);
    bounds.error=std::max(bounds.error,error);
    ClusterCell::Group made;
    made.sphere=Sphere(bounds);
    made.error=Error(bounds);
    for(int i:group) made.inputs.push_back({in[size_t(i)].owner,in[size_t(i)].row});
    const auto number=uint32_t(out->groups.size());
    std::map<uint32_t,std::vector<unsigned>> looks;
    for(size_t k=0;k<simple.size();k+=3) {
      auto& to=looks[points[simple[k]].look];
      to.insert(to.end(),simple.begin()+k,simple.begin()+k+3);
    }
    for(const auto& [look,indices]:looks) for(auto& c:clod::clusterize(config,view,indices.data(),indices.size())) {
      Piece piece{look,{},number,std::move(c.indices)};
      Box(piece.row,vertices.data(),piece.indices);
      piece.row.own=made.sphere;
      piece.row.error=made.error;
      piece.row.level=uint32_t(level);
      pieces.push_back(std::move(piece));
    }
    out->groups.push_back(std::move(made));
  }

  // A draw has one look, so rows lie by look and every row remembers its group.
  std::stable_sort(pieces.begin(),pieces.end(),[](auto& a,auto& b) {return a.look<b.look;});
  std::vector<uint32_t> moved(vertices.size(),UINT32_MAX);
  for(auto& piece:pieces) {
    if(out->looks.empty() || out->looks.back()!=piece.look) {
      out->looks.push_back(piece.look);
      set->parts.push_back({uint32_t(out->indices.size()),0,uint32_t(set->rows.size()),0});
    }
    piece.row.first=uint32_t(out->indices.size());
    piece.row.count=uint32_t(piece.indices.size());
    for(auto i:piece.indices) {
      if(moved[i]==UINT32_MAX) {
        moved[i]=uint32_t(out->vertices.size());
        out->vertices.push_back(vertices[i]);
      }
      out->indices.push_back(moved[i]);
    }
    auto& part=set->parts.back();
    part.count+=piece.row.count;
    ++part.rows;
    ++part.most;
    out->members.push_back(piece.group);
    set->rows.push_back(piece.row);
  }
  return out;
}
} // namespace
std::shared_ptr<const ClusterForest> ClusterForest::Build(std::span<const Source> sources,const ClusterForest* before,
                                                          const Parallel& parallel,const std::atomic<bool>* stop) {
  const auto start=std::chrono::steady_clock::now();
  auto forest=std::make_shared<ClusterForest>();
  struct Owner {const ClusterSet* set; const Vertex* vertices; const uint32_t* indices; uint32_t base; const uint32_t* looks;};
  std::unordered_map<uint64_t,Owner> known;
  std::vector<ClusterCell::Ref> pending;
  const auto lookOf=[&](const Owner& o,uint32_t row) {
    for(size_t p=0;p<o.set->parts.size();++p) if(row-o.set->parts[p].row<o.set->parts[p].rows) return o.looks[p];
    return 0u;
  };
  // A cell should hold a few groups. Start from what a cell of the size of a source holds.
  double extent=0;
  for(const auto& s:sources) {
    if(!s.set || s.set->rows.empty()) continue;
    known[s.set->id]={s.set.get(),s.vertices->data(),s.leaves->data(),s.base,s.looks.data()};
    glm::vec3 lo(1e30f),hi(-1e30f);
    for(uint32_t r=0;r<s.set->rows.size();++r) {
      pending.push_back({s.set->id,r});
      lo=glm::min(lo,s.set->rows[r].lo);
      hi=glm::max(hi,s.set->rows[r].hi);
    }
    const auto size=hi-lo;
    extent=std::max(extent,double(std::max({size.x,size.y,size.z})));
  }
  const auto place=[&](const ClusterCell::Ref& r,float edge,float shift) {
    const auto& row=known.at(r.first).set->rows[r.second];
    return glm::ivec3(glm::floor((row.lo+row.hi)*.5f/edge+shift));
  };
  // Every lattice is shifted, so an outline that stays on one level lies inside a group on the next.
  const auto shiftOf=[](int level) {return glm::fract(.381966f*float(level));};
  struct Less {bool operator()(const glm::ivec3& a,const glm::ivec3& b) const {return std::tie(a.x,a.y,a.z)<std::tie(b.x,b.y,b.z);}};
  if(!pending.empty()) {
    const auto held=[&](float edge) {
      std::map<glm::ivec3,int,Less> cells;
      for(const auto& r:pending) ++cells[place(r,edge,shiftOf(1))];
      return double(pending.size())/double(cells.size());
    };
    // Keep the lattice while the rock stays about as dense, so that an edit changes few cells.
    const double now=before && before->pitch>0 ? held(before->pitch) : 0;
    if(now>=12 && now<=96) forest->pitch=before->pitch;
    else {
      float edge=float(std::exp2(std::ceil(std::log2(std::max(extent,1e-3)))));
      while(held(edge)>=48) edge*=.5f;
      for(int k=0;k<24 && held(edge)<24;++k) edge*=2;
      forest->pitch=edge;
    }
  }
  std::map<std::pair<int,std::array<int,3>>,const std::shared_ptr<const ClusterCell>*> old;
  if(before && before->pitch==forest->pitch)
    for(const auto& c:before->cells) old[{c->level,{c->at.x,c->at.y,c->at.z}}]=&c;

  constexpr int levels=40;
  for(int level=1;level<=levels && pending.size()>1;++level) {
    // The area of a cell doubles with every level, as the triangles in it halve.
    const float edge=forest->pitch*std::exp2(.5f*float(level-1));
    const float shift=shiftOf(level);
    std::map<glm::ivec3,std::vector<ClusterCell::Ref>,Less> cells;
    for(const auto& r:pending) cells[place(r,edge,shift)].push_back(r);
    struct Job {glm::ivec3 at; const std::vector<ClusterCell::Ref>* refs; uint64_t key; std::shared_ptr<const ClusterCell> cell;};
    std::vector<Job> jobs;
    std::vector<size_t> open;
    for(const auto& [at,refs]:cells) {
      uint64_t key=refs.size();
      for(const auto& r:refs) key=Mix(Mix(Mix(key,r.first),r.second),lookOf(known.at(r.first),r.second));
      Job job{at,&refs,key,{}};
      if(const auto it=old.find({level,{at.x,at.y,at.z}});it!=old.end() && (*it->second)->key==key) job.cell=*it->second;
      else open.push_back(jobs.size());
      jobs.push_back(std::move(job));
    }
    parallel(open.size(),[&](size_t n) {
      if(stop && *stop) return;
      auto& job=jobs[open[n]];
      std::vector<Input> in;
      in.reserve(job.refs->size());
      for(const auto& r:*job.refs) {
        const auto& o=known.at(r.first);
        const auto& row=o.set->rows[r.second];
        in.push_back({r.first,r.second,&row,o.vertices,o.indices+(row.first-o.base),lookOf(o,r.second)});
      }
      auto cell=Reduce(in,level);
      cell->at=job.at;
      cell->key=job.key;
      job.cell=std::move(cell);
    });
    if(stop && *stop) return {};
    forest->built+=unsigned(open.size());
    pending.clear();
    bool saved=false;
    for(auto& job:jobs) {
      const auto& c=*job.cell;
      pending.insert(pending.end(),c.stuck.begin(),c.stuck.end());
      if(!c.groups.empty()) {
        saved=true;
        known[c.set->id]={c.set.get(),c.vertices.data(),c.indices.data(),0,c.looks.data()};
        for(uint32_t r=0;r<c.set->rows.size();++r) pending.push_back({c.set->id,r});
      }
      forest->cells.push_back(std::move(job.cell));
    }
    if(!saved && cells.size()==1) break;
  }

  // Number all rows and tie the levels together.
  auto& rows=forest->rows;
  for(const auto& s:sources) if(s.set && !s.set->rows.empty()) {
    forest->owners[s.set->id]=uint32_t(rows.size());
    rows.resize(rows.size()+s.set->rows.size());
  }
  for(const auto& c:forest->cells) {
    if(c->groups.empty()) continue;
    const auto first=uint32_t(rows.size()),group=uint32_t(forest->groups.size());
    forest->owners[c->set->id]=first;
    rows.resize(rows.size()+c->set->rows.size());
    for(size_t r=0;r<c->members.size();++r) rows[first+r].maker=group+c->members[r];
    for(const auto& g:c->groups) {
      forest->groups.push_back({uint32_t(forest->inputs.size()),uint32_t(g.inputs.size())});
      for(const auto& in:g.inputs) {
        const auto row=forest->owners.at(in.first)+in.second;
        forest->inputs.push_back(row);
        rows[row].above=g.sphere;
        rows[row].error=g.error;
        rows[row].taker=uint32_t(forest->groups.size())-1;
      }
    }
  }
  forest->milliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
  return forest;
}

void ClusterForest::Mark(std::span<const uint8_t> present,std::vector<uint32_t>& state) const {
  // Bit 0: gone. Bit 1: gone where the ground near the eye keeps all its triangles.
  std::vector<uint8_t> dead(groups.size());
  for(size_t r=0;r<rows.size();++r) if(rows[r].maker!=none && !(present[r]&1)) dead[rows[r].maker]=3;
  for(size_t g=0;g<groups.size();++g) for(uint32_t k=0;k<groups[g].inputs;++k) {
    const auto r=inputs[groups[g].input+k];
    if(!(present[r]&1)) dead[g]=3;
    dead[g]|=present[r]&2;
    if(rows[r].maker!=none) dead[g]|=dead[rows[r].maker];
  }
  state.resize(rows.size());
  for(size_t r=0;r<rows.size();++r) {
    const auto& row=rows[r];
    state[r]=row.maker!=none ? dead[row.maker] : 0u;
    if(row.taker!=none) state[r]|=uint32_t(dead[row.taker])<<2;
    if(row.maker==none && (present[r]&2)) state[r]|=ClusterRow::Displaced;
  }
}

size_t ClusterForest::Bytes() const {
  size_t bytes=0;
  for(const auto& c:cells) bytes+=c->vertices.capacity()*sizeof(Vertex)+c->indices.capacity()*4+c->set->rows.size()*sizeof(ClusterRow)+
                                  c->members.capacity()*4;
  return bytes;
}
} // namespace cave
