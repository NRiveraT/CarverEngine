#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <engine/scene/ClusterTree.h>
#include <carver/WorldLighting.h>
#include <engine/scene/Scene.h>
#include <execution>
#include <map>
#include <numeric>
#include <random>
#include <set>

// The rule of the GPU, compiled as it is.
namespace rule {
using uint=uint32_t;
using float3=glm::vec3;
using float4=glm::vec4;
using glm::dot;
using std::abs;
using std::max;
using std::min;
using std::sqrt;
#include "../shaders/clusters.hlsli"
}

using namespace cave;
using namespace cave::carver;

namespace {
Layout Land(float voxel=.5f) {
  Layout l;
  l.params.voxelSize=voxel;
  auto land=MakeShapePreset(ShapePreset::Landmass);
  land.id=l.NewId();
  land.terrain.depth=10;
  land.terrain.material="rock";
  for(auto& p:land.pathPoints) p*=glm::vec3(4,1,4);
  l.shapes.push_back(land);
  return l;
}
void Parallel(size_t count,const std::function<void(size_t)>& body) {
  std::vector<size_t> all(count);
  std::iota(all.begin(),all.end(),size_t(0));
  std::for_each(std::execution::par,all.begin(),all.end(),body);
}
struct Rock {
  std::map<std::tuple<int,int,int>,std::pair<const ChunkMesh*,ClusterBuild>> chunks;
  std::vector<ClusterForest::Source> Sources() const {
    std::vector<ClusterForest::Source> out;
    for(const auto& [key,c]:chunks) {
      ClusterForest::Source s{c.second.set,&c.first->mesh.vertices,&c.second.indices,uint32_t(c.first->mesh.indices.size()),{}};
      s.looks.assign(c.second.set->parts.size(),0);
      out.push_back(std::move(s));
    }
    return out;
  }
  void Take(const CaveMesher& mesher,bool all) {
    std::set<std::tuple<int,int,int>> changed;
    for(const auto& k:mesher.Changed()) changed.insert({k.x,k.y,k.z});
    std::erase_if(chunks,[&](auto& c){return all || changed.contains(c.first);});
    for(const auto& [k,c]:mesher.Chunks()) {
      const std::tuple at{k.x,k.y,k.z};
      if(chunks.contains(at)) {chunks[at].first=&c; continue;}
      std::vector<uint32_t> counts;
      for(const auto& r:c.terrainSlots) counts.push_back(r.count);
      if(counts.empty()) counts.push_back(uint32_t(c.mesh.indices.size()));
      auto built=BuildLeaves(c.mesh,counts);
      if(built.set) chunks[at]={&c,std::move(built)};
    }
  }
};
using Spot=std::array<float,3>;
using Edges=std::map<std::pair<Spot,Spot>,int>;
Spot At(glm::vec3 p) {return {p.x+0.f,p.y+0.f,p.z+0.f};}
void Add(Edges& edges,const Vertex* v,const uint32_t* index,uint32_t count) {
  for(uint32_t k=0;k<count;k+=3) for(int e=0;e<3;++e) {
    const auto a=At(v[index[k+e]].position),b=At(v[index[k+(e+1)%3]].position);
    if(a==b) continue;
    if(a<b) ++edges[{a,b}]; else --edges[{b,a}];
  }
}
Edges Open(Edges all) {std::erase_if(all,[](auto& e){return !e.second;}); return all;}

struct Eye {glm::vec3 at; float pixels;}; // error allowed for every metre of distance
struct Cut {Edges edges; size_t triangles=0,clusters=0;};
Cut Choose(const ClusterForest& f,std::span<const ClusterForest::Source> sources,const std::vector<uint32_t>& state,const Eye& eye,uint32_t gone=0) {
  Cut cut;
  const auto look=[&](const ClusterSet& set,const Vertex* v,const uint32_t* indices,uint32_t base) {
    const auto first=f.owners.at(set.id);
    for(uint32_t r=0;r<set.rows.size();++r) {
      const auto& row=set.rows[r];
      const auto& link=f.rows[first+r];
      const auto seen=[&](glm::vec4 sphere,float error) {return rule::ClusterPixels(glm::vec3(sphere),sphere.w,error,{eye.at,1},1);};
      if(!rule::ClusterPicked(state[first+r],gone!=0,seen(row.own,row.error),seen(link.above,link.error),eye.pixels)) continue;
      Add(cut.edges,v,indices+(row.first-base),row.count);
      cut.triangles+=row.count/3;
      ++cut.clusters;
    }
  };
  for(const auto& s:sources) if(s.set) look(*s.set,s.vertices->data(),s.leaves->data(),s.base);
  for(const auto& c:f.cells) if(!c->groups.empty()) look(*c->set,c->vertices.data(),c->indices.data(),0);
  cut.edges=Open(std::move(cut.edges));
  return cut;
}
size_t Total(std::span<const ClusterForest::Source> sources) {
  size_t n=0;
  for(const auto& s:sources) if(s.set) n+=s.leaves->size()/3;
  return n;
}
} // namespace

TEST_CASE("Clusters over touching chunks close at every distance and follow an edit") {
  auto layout=Land(.25f);
  CaveMesher mesher;
  mesher.Update(layout);
  Rock rock;
  rock.Take(mesher,true);
  auto sources=rock.Sources();
  REQUIRE(sources.size()>4);
  auto forest=ClusterForest::Build(sources,nullptr,Parallel);
  REQUIRE(forest);
  REQUIRE(!forest->groups.empty());
  // Every step up is farther off and shows from a larger sphere.
  for(const auto& row:forest->rows) if(row.maker!=ClusterForest::none && row.taker!=ClusterForest::none)
    for(uint32_t k=0;k<forest->groups[row.maker].inputs;++k) {
      const auto& below=forest->rows[forest->inputs[forest->groups[row.maker].input+k]];
      CHECK(below.error<=row.error);
      CHECK(glm::distance(glm::vec3(below.above),glm::vec3(row.above))+below.above.w<=row.above.w*1.001f+.001f);
    }
  std::vector<uint8_t> present(forest->rows.size(),1);
  std::vector<uint32_t> state;
  forest->Mark(present,state);
  const auto full=Choose(*forest,sources,state,{{0,0,0},0});
  CHECK(full.triangles==Total(sources));
  std::mt19937 random(7);
  const auto number=[&](float a,float b) {return std::uniform_real_distribution<float>(a,b)(random);};
  size_t least=full.triangles;
  for(int k=0;k<40;++k) {
    const Eye eye{{number(-40,40),number(0,60),number(-40,40)},std::exp2(number(-14,-2))};
    const auto cut=Choose(*forest,sources,state,eye);
    CHECK(cut.edges==full.edges); // no crack, whatever the mix of levels
    least=std::min(least,cut.triangles);
  }
  const auto far=Choose(*forest,sources,state,{{0,1e5f,0},1});
  CHECK(far.edges==full.edges);
  MESSAGE("Chunks "<<sources.size()<<", triangles "<<full.triangles<<", least seen "<<least<<", far "<<far.triangles<<" in "<<far.clusters
          <<" clusters, cells "<<forest->cells.size()<<", pitch "<<forest->pitch<<" m, "<<forest->milliseconds<<" ms");
  CHECK(far.triangles<full.triangles/16);

  // Take a chunk away: what stood for it goes too, and the rest still fits together.
  auto missing=sources;
  const auto lost=missing[missing.size()/2].set->id;
  missing.erase(missing.begin()+missing.size()/2);
  const auto first=forest->owners.at(lost);
  for(uint32_t r=0;r<sources[sources.size()/2].set->rows.size();++r) present[first+r]=0;
  forest->Mark(present,state);
  const auto rest=Choose(*forest,missing,state,{{0,0,0},0});
  for(int k=0;k<10;++k)
    CHECK(Choose(*forest,missing,state,{{number(-40,40),number(0,60),number(-40,40)},std::exp2(number(-14,-2))}).edges==rest.edges);
  // The same for a chunk that is only needed in full.
  std::fill(present.begin(),present.end(),uint8_t(1));
  for(uint32_t r=0;r<sources[sources.size()/2].set->rows.size();++r) present[first+r]=3;
  forest->Mark(present,state);
  CHECK(Choose(*forest,sources,state,{{0,1e5f,0},1}).triangles==far.triangles);
  const auto kept=Choose(*forest,sources,state,{{0,1e5f,0},1},1);
  CHECK(kept.edges==full.edges);
  CHECK(kept.triangles>far.triangles);

  // An edit in one corner takes most cells over.
  auto bump=MakeShapePreset(ShapePreset::Boulder);
  bump.id=layout.NewId();
  bump.pos={12,6,12};
  layout.shapes.push_back(bump);
  mesher.Update(layout);
  REQUIRE(mesher.Changed().size()<mesher.Chunks().size());
  rock.Take(mesher,false);
  sources=rock.Sources();
  auto next=ClusterForest::Build(sources,forest.get(),Parallel);
  REQUIRE(next);
  MESSAGE("After an edit of "<<mesher.Changed().size()<<" chunks "<<next->built<<" of "<<next->cells.size()<<" cells built, "<<next->milliseconds<<" ms");
  CHECK(next->built<next->cells.size());
  present.assign(next->rows.size(),1);
  next->Mark(present,state);
  const auto after=Choose(*next,sources,state,{{0,0,0},0});
  for(int k=0;k<10;++k)
    CHECK(Choose(*next,sources,state,{{number(-40,40),number(0,60),number(-40,40)},std::exp2(number(-14,-2))}).edges==after.edges);
}

TEST_CASE("Clusters of a model keep its draw ranges, its triangles and its outline") {
  // A bumpy sheet in two materials.
  MeshData grid;
  for(unsigned y=0;y<=64;++y) for(unsigned x=0;x<=64;++x)
    grid.vertices.push_back({{float(x),float(y),.2f*std::sin(.4f*float(x))*std::cos(.3f*float(y))},{0,0,1}});
  for(unsigned y=0;y<64;++y) for(unsigned x=0;x<64;++x) {
    const auto a=65*y+x;
    grid.indices.insert(grid.indices.end(),{a,a+1,a+65,a+1,a+66,a+65});
  }
  const auto half=uint32_t(grid.indices.size()/2);
  const std::array counts{half,half};
  const auto built=BuildClusters(grid,counts,true);
  REQUIRE(built.set);
  REQUIRE(built.set->parts.size()==2);
  const auto base=uint32_t(grid.indices.size());
  const auto cut=[&](const ClusterSet::Part& part,float allowed,Eye eye) {
    Cut out;
    for(uint32_t r=part.row;r<part.row+part.rows;++r) {
      const auto& row=built.set->rows[r];
      const auto seen=[&](glm::vec4 s,float error) {return rule::ClusterPixels(glm::vec3(s),s.w,error,{eye.at,1},1);};
      if(!rule::ClusterPicked(row.state,false,seen(row.own,row.error),seen(row.above,row.aboveError),allowed)) continue;
      Add(out.edges,grid.vertices.data(),built.indices.data()+row.first-base,row.count);
      out.triangles+=row.count/3;
      ++out.clusters;
    }
    out.edges=Open(std::move(out.edges));
    return out;
  };
  for(const auto& part:built.set->parts) {
    CHECK(built.set->Find(part.first,part.count)==&part);
    Edges outline;
    Add(outline,grid.vertices.data(),grid.indices.data()+part.first,part.count);
    outline=Open(std::move(outline));
    const auto full=cut(part,0,{{32,32,5},0});
    CHECK(full.triangles==half/3);
    CHECK(full.edges==outline);
    size_t before=full.triangles;
    for(float allowed:{1e-5f,1e-4f,1e-3f,1e-2f,1.f}) {
      const auto some=cut(part,allowed,{{-10,32,20},0});
      CHECK(some.edges==outline); // also along the line where the materials meet
      CHECK(some.clusters<=part.most);
      CHECK(some.triangles<=before);
      before=some.triangles;
    }
    CHECK(before<half/3/4);
  }
  // What can not be cut into clusters says so.
  CHECK_FALSE(BuildClusters(grid,std::array{half,half-3}).set);
  auto broken=grid;
  broken.indices.back()=UINT32_MAX;
  CHECK_FALSE(BuildClusters(broken,counts).set);
}

TEST_CASE("The error of a cluster on screen follows distance, scale and kind of view") {
  using namespace rule;
  CHECK(ClusterPixels({0,0,10},2,.01f,{0,0,0,1},800)==doctest::Approx(1));
  CHECK(ClusterPixels({0,0,10},2,.01f,{0,0,0,0},100)==doctest::Approx(1)); // a flat view knows no distance
  CHECK(ClusterPixels({0,0,1},2,.01f,{0,0,0,1},800)>1000); // inside the sphere
  CHECK(ClusterPixels({0,0,10},2,0,{0,0,0,1},800)==0);
  glm::mat3 m(glm::vec3(-3,1,.25f),glm::vec3(-.5f,2,0),glm::vec3(.2f,0,.4f));
  for(int j=0;j<64;++j)
    CHECK(glm::length(m*glm::normalize(glm::vec3(std::cos(float(j)),std::sin(float(j)),.03f*float(j))))<=ClusterStretch(m[0],m[1],m[2]));
  CHECK(ClusterStretch({2,0,0},{0,2,0},{0,0,2})==doctest::Approx(2));
  CHECK((ClusterInstance(65535,2,77)&ClusterSlotMask)==65535);
  CHECK((ClusterInstance(3,2,77)>>16&15)==3);
}

TEST_CASE("Clusters of a level" * doctest::skip(std::getenv("CARVER_CLUSTER_LEVEL")==nullptr)) {
  std::string error;
  const std::string name=std::getenv("CARVER_CLUSTER_LEVEL");
  Layout layout;
  REQUIRE(LoadLayout("levels/"+name+".carver.json",layout,&error));
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  Rock rock;
  rock.Take(mesher,true);
  auto sources=rock.Sources();
  auto forest=ClusterForest::Build(sources,nullptr,Parallel);
  REQUIRE(forest);
  size_t rows=0;
  for(auto& s:sources) rows+=s.set->rows.size();
  MESSAGE(name<<": chunks "<<sources.size()<<", triangles "<<Total(sources)<<" in "<<rows<<" clusters, cells "<<forest->cells.size()
          <<", pitch "<<forest->pitch<<", "<<forest->milliseconds<<" ms, "<<forest->Bytes()/1048576.<<" MiB");
  std::map<int,std::array<size_t,4>> levels;
  std::map<int,float> errors;
  for(auto& c:forest->cells) {
    auto& l=levels[c->level];
    ++l[0]; l[1]+=c->set->rows.size(); l[2]+=c->indices.size()/3; l[3]+=c->stuck.size();
    for(auto& g:c->groups) errors[c->level]=std::max(errors[c->level],g.error);
  }
  for(auto& [level,l]:levels) MESSAGE("  level "<<level<<": cells "<<l[0]<<", clusters "<<l[1]<<", triangles "<<l[2]<<", stuck "<<l[3]<<", error "<<errors[level]);
  std::vector<uint8_t> present(forest->rows.size(),1);
  std::vector<uint32_t> state;
  forest->Mark(present,state);
  const auto full=Choose(*forest,sources,state,{{0,0,0},0});
  glm::vec3 lo(1e30f),hi(-1e30f);
  for(auto& s:sources) for(auto& r:s.set->rows) {lo=glm::min(lo,r.lo); hi=glm::max(hi,r.hi);}
  const auto middle=(lo+hi)*.5f;
  const float pixel=1/(1080*.5f/std::tan(glm::radians(30.f)));
  for(float d:{0.f,50.f,100.f,200.f,400.f,800.f}) {
    const auto cut=Choose(*forest,sources,state,{{middle.x,hi.y+d,middle.z},pixel});
    CHECK(cut.edges==full.edges);
    MESSAGE("  "<<d<<" m above: "<<cut.triangles<<" triangles, "<<cut.clusters<<" clusters");
  }
}
