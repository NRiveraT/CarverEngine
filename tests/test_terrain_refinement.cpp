#include <carver/CaveMesh.h>
#include <engine/Paths.h>
#include <doctest/doctest.h>
#include <engine/gpu/TerrainRefinement.h>
#include <glm/gtc/matrix_transform.hpp>
#include <set>

using namespace cave;

namespace {
using Cut=TerrainRefinement;
Cut::View DetailView(float height=1080.f) {
  Cut::View v;
  v.forward={0,0,-1};
  v.pad=.02f;
  v.pixels=height*.5f;
  v.vp=glm::perspectiveRH_ZO(glm::radians(90.f),16.f/9,0.05f,100.f);
  return v;
}
Cut::Source Patch(bool right) {
  Cut::Source s{right ? 8u : 7u};
  s.mesh.vertices={{{0,-.5f,-2},{0,0,1}},{{0,.5f,-2},{0,0,1}},
                   {{right ? 1.f:-1.f,0,-2},{0,0,1}}};
  s.mesh.indices=right ? std::vector<uint32_t>{1,0,2} : std::vector<uint32_t>{0,1,2};
  return s;
}
}

TEST_CASE("38A projected shell error gates subdivision before sampling") {
  const auto a=glm::vec3(0,-.5f,-2),b=glm::vec3(0,.5f,-2),c=glm::vec3(1,0,-2);
  auto v=DetailView();
  const auto high=Cut::Demand(v,a,b,c);
  CHECK(high>1.f);
  CHECK(high>Cut::Demand(DetailView(540),a,b,c));
  v.laptop=true;
  CHECK(high>Cut::Demand(v,a,b,c));
  v.pad=.0001f;
  CHECK(Cut::Demand(v,a,b,c)==0);
  v.pad=.02f;
  v.eye.z=10;
  CHECK(Cut::Demand(v,a,b,c)==0);
  CHECK(Cut::Build(v,{Patch(false),Patch(true)}).added==0);
}

TEST_CASE("38A adjacent snapshots share the full edge or both leave it locked") {
  auto v=DetailView();
  auto left=Patch(false),right=Patch(true);
  auto pair=Cut::Build(v,{left,right});
  REQUIRE(pair.ranges.size()==2);
  REQUIRE(pair.added>0);
  CHECK(pair.mesh.vertices.size()*sizeof(Vertex)<=Cut::vertexBytes);
  CHECK(pair.mesh.indices.size()*sizeof(uint32_t)<=Cut::indexBytes);
  auto samples=[](const Cut::Result& r,size_t chunk) {
    std::set<float> y;
    const auto& span=r.ranges.at(chunk).first;
    for(auto i=span.front();i<span.back();++i) {
      auto p=r.mesh.vertices.at(r.mesh.indices.at(i)).position;
      if(p.x==0.f) y.insert(p.y);
    }
    return y;
  };
  // Wire overlay classification uses global vertex IDs, including the
  // second chunk's non-zero base. Both ranges contain old and new vertices.
  size_t base=0;
  for(const auto& r:pair.ranges) {
    CHECK(r.firstAdded==base+3);
    const auto begin=pair.mesh.indices.begin()+r.first.front();
    const auto end=pair.mesh.indices.begin()+r.first.back();
    CHECK(*std::min_element(begin,end)==base);
    base=*std::max_element(begin,end)+1;
    CHECK(base>r.firstAdded);
  }
  CHECK(base==pair.mesh.vertices.size());
  auto seam=samples(pair,0);
  CHECK(seam.size()>2);
  CHECK(seam==samples(pair,1));
  CHECK(pair.ranges[0].first.back()==pair.ranges[1].first.front());
  CHECK(pair.ranges[1].first.back()==pair.mesh.indices.size());
  auto one=Cut::Build(v,{left});
  REQUIRE(one.ranges.size()==1);
  CHECK(samples(one,0).size()==2);
  right.mesh.vertices[2].position={0,0,-2};
  auto pinned=Cut::Build(v,{left,right});
  REQUIRE(pinned.ranges.size()==1);
  CHECK(samples(pinned,0).size()==2);
  right.mesh.indices[1]=300;
  CHECK(Cut::Build(v,{left,right}).ranges.empty());
  std::vector<Cut::Source> excess(Cut::maxChunks+1,left);
  CHECK(Cut::Build(v,excess).added==0);
}

TEST_CASE("38A a view reuses a cut only inside its guard band") {
  auto v=DetailView(),moved=v;
  moved.eye.x=.1f;
  CHECK(moved.Close(v));
  moved.eye.x=.26f;
  CHECK_FALSE(moved.Close(v));
  moved=v;
  moved.pad=.01f;
  CHECK_FALSE(moved.Close(v));
  moved=v;
  moved.laptop=true;
  CHECK_FALSE(moved.Close(v));
}


TEST_CASE("38A Locker Hub 1 preserves the two-chunk boundary through a camera cut") {
  using namespace cave::carver;
  const auto file=ProjectRoot()/"levels"/"DavyJonesLocker.carver.json";
  if(!std::filesystem::exists(file)) return;
  Layout layout;
  REQUIRE(LoadLayout(file.string(),layout));
  auto hub=std::find_if(layout.chambers.begin(),layout.chambers.end(),[](auto& c){return c.name=="Hub 1";});
  if(hub==layout.chambers.end()) return;
  const float cell=layout.params.voxelSize*kChunkCells;
  REQUIRE(cell>0);
  const glm::ivec3 key=glm::ivec3(glm::floor(hub->pos/cell));
  auto v=DetailView();
  v.eye={key.x*cell,hub->pos.y+1.65f,hub->pos.z};
  if(glm::distance(hub->pos,v.eye)>hub->radius) return;
  v.forward=glm::normalize(glm::vec3(0,-1,-.45f));
  v.vp*=glm::lookAtRH(v.eye,v.eye+v.forward,glm::vec3(0,1,0));
  CaveSdf sdf(layout);
  std::vector<Cut::Source> src;
  for(int x:{key.x-1,key.x}) {
    auto chunk=BuildChunk(sdf,layout.params,{x,key.y,key.z},nullptr,false,true,true,nullptr,false);
    REQUIRE_FALSE(chunk.mesh.indices.empty());
    src.push_back({src.size()+1,std::move(chunk.mesh)});
  }

  // Compare open edges in world space including normals. A crack anywhere
  // on the common edge creates unmatched children or a T-junction. Outer
  // edges must still meet the unrefined neighbours point for point.
  using Key=std::array<float,6>;
  using Boundary=std::set<std::pair<Key,Key>>;
  auto toggle=[](Boundary& open,const MeshData& mesh) {
    auto point=[&](size_t i) {
      const auto& v=mesh.vertices.at(mesh.indices.at(i));
      return Key{v.position.x,v.position.y,v.position.z,v.normal.x,v.normal.y,v.normal.z};
    };
    for(size_t i=0;i<mesh.indices.size();i+=3) for(unsigned j=0;j<3;++j) {
      auto a=point(i+j),b=point(i+(j+1)%3);
      if(b<a) std::swap(a,b);
      if(!open.erase({a,b})) open.emplace(a,b);
    }
  };
  Boundary original;
  for(auto& s:src) toggle(original,s.mesh);
  for(bool laptop:{false,true}) {
    v.laptop=laptop;
    auto result=Cut::Build(v,src);
    REQUIRE(result.ranges.size()==2);
    REQUIRE(result.added>0);
    Boundary after;
    toggle(after,result.mesh);
    CHECK(after==original);
  }
}
