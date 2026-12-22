#include <doctest/doctest.h>
#include <engine/gpu/TerrainSubdivision.h>

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <map>

using namespace cave;

namespace {
using Sub=TerrainSubdivision;
using Levels=Sub::Levels;

MeshData Face()
{
  MeshData result;
  result.vertices={{{0,0,0},{0,0,1}},{{1,0,0},{0,0,1}},{{0,1,0},{0,0,1}}};
  result.indices={0,1,2};
  return result;
}

size_t Payload(const MeshData& m)
{
  return m.vertices.size()*sizeof(Vertex)+m.indices.size()*sizeof(uint32_t);
}

bool SameVertex(const Vertex& a,const Vertex& b)
{
  for(unsigned i=0;i<3;++i) {
    if(std::bit_cast<uint32_t>(a.position[i])!=std::bit_cast<uint32_t>(b.position[i])) return false;
    if(std::bit_cast<uint32_t>(a.normal[i])!=std::bit_cast<uint32_t>(b.normal[i])) return false;
  }
  return a.texcoord==b.texcoord;
}
}

TEST_CASE("38A each subdivision mask exactly tiles its original triangle")
{
  const MeshData source=Face();
  for(uint8_t ab=0;ab<=Sub::maxLevel;++ab) for(uint8_t bc=0;bc<=Sub::maxLevel;++bc)
  for(uint8_t ca=0;ca<=Sub::maxLevel;++ca) for(uint8_t inside=0;inside<=Sub::maxLevel;++inside) {
    CAPTURE(int(ab)); CAPTURE(int(bc)); CAPTURE(int(ca)); CAPTURE(int(inside));
    std::array<Levels,1> plan{{{ab,bc,ca,inside}}};
    const size_t bytes=Payload(source)+Sub::ExtraBytes(plan[0]);
    MeshData mesh;
    REQUIRE(Sub::Build(source,plan,bytes,mesh));
    CHECK(Payload(mesh)==bytes);
    for(unsigned i=0;i<3;++i) CHECK(SameVertex(source.vertices[i],mesh.vertices[i]));

    struct Uses { unsigned count=0; int orientation=0; };
    std::map<std::pair<uint32_t,uint32_t>,Uses> edges;
    double area=0;
    for(size_t i=0;i<mesh.indices.size();i+=3) {
      const auto* id=mesh.indices.data()+i;
      for(unsigned s=0;s<3;++s) {
        const auto a=id[s],b=id[(s+1)%3];
        REQUIRE(a<mesh.vertices.size());
        auto& edge=edges[std::minmax(a,b)];
        ++edge.count;
        edge.orientation+=a<b ? 1 : -1;
      }
      auto a=mesh.vertices[id[0]].position,b=mesh.vertices[id[1]].position,c=mesh.vertices[id[2]].position;
      float twice=glm::cross(b-a,c-a).z;
      CHECK(twice>0);
      area+=twice;
    }
    CHECK(area==doctest::Approx(1).epsilon(1e-6));
    std::array<unsigned,3> boundary{};
    for(const auto& [ends,uses]:edges) {
      if(uses.count==2) {
        CHECK(uses.orientation==0);
        continue;
      }
      REQUIRE(uses.count==1);
      auto a=mesh.vertices[ends.first].position,b=mesh.vertices[ends.second].position;
      unsigned s=3;
      if(a.y==0 && b.y==0) s=0;
      if(a.x+a.y==1 && b.x+b.y==1) s=1;
      if(a.x==0 && b.x==0) s=2;
      REQUIRE(s<3); // any unmatched interior edge indicates a hole or T-junction
      ++boundary[s];
      CHECK(std::abs(s==2 ? a.y-b.y : a.x-b.x)==1.f/float(1u<<plan[0].Edge(s)));
    }
    for(unsigned s=0;s<3;++s) CHECK(boundary[s]==(1u<<plan[0].Edge(s)));
  }
}

TEST_CASE("38A opposite chunk winding and unrelated vertex IDs give bit-identical edge samples")
{
  MeshData left=Face(),right=Face(),a,b;
  left.vertices[0]={{-5.123f,.015f,0},{.1f,.99f,.02f},glm::packHalf2x16(glm::vec2(.42f,.34f))};
  left.vertices[1]={{2.39f,.185f,0},{.6f,.8f,0},glm::packHalf2x16(glm::vec2(.63f,.17f))};
  left.vertices[2].position.z=1;
  right.vertices[0]=left.vertices[1];
  right.vertices[1]=left.vertices[0];
  right.vertices[2].position.z=-1;
  for(uint8_t level=0;level<=Sub::maxLevel;++level) {
    REQUIRE(Sub::Build(left,std::array<Levels,1>{{{level,3,0,4}}},65536,a));
    REQUIRE(Sub::Build(right,std::array<Levels,1>{{{level,0,1,0}}},65536,b));
    auto boundary=[](const MeshData& mesh) {
      std::vector<Vertex> result;
      for(auto v:mesh.vertices) if(v.position.z==0) result.push_back(v);
      std::sort(result.begin(),result.end(),[](auto x,auto y){return x.position.x<y.position.x;});
      return result;
    };
    const auto x=boundary(a),y=boundary(b);
    REQUIRE(x.size()==(1u<<level)+1);
    REQUIRE(x.size()==y.size());
    for(size_t i=0;i<x.size();++i) CHECK(SameVertex(x[i],y[i]));
  }
}

TEST_CASE("38A split material runs share edge vertices and reject inconsistent or over-budget plans atomically")
{
  MeshData src=Face(),mesh;
  src.vertices.push_back({{1,1,0},{0,0,1}});
  src.indices.insert(src.indices.end(),{2,1,3});
  std::array<Levels,2> plan{{{0,4,0,3},{4,0,0,1}}};
  std::vector<uint32_t> offsets;
  REQUIRE(Sub::Build(src,plan,65536,mesh,&offsets));
  REQUIRE(offsets.size()==3);
  CHECK(offsets.front()==0);
  CHECK(offsets.back()==mesh.indices.size());
  unsigned shared=0;
  const auto middle=mesh.indices.begin()+offsets[1];
  for(uint32_t i=0;i<mesh.vertices.size();++i) {
    if(std::find(mesh.indices.begin(),middle,i)!=middle && std::find(middle,mesh.indices.end(),i)!=mesh.indices.end())
      ++shared;
  }
  CHECK(shared==17);
  const size_t budget=Payload(mesh)+offsets.size()*sizeof(uint32_t);
  CHECK(Sub::Build(src,plan,budget,mesh,&offsets));
  const auto originalOffsets=offsets,originalIndices=mesh.indices;
  CHECK_FALSE(Sub::Build(src,plan,budget-1,mesh,&offsets));
  plan[1].ab=0;
  CHECK_FALSE(Sub::Build(src,plan,budget,mesh,&offsets));
  plan[1].ab=Sub::maxLevel+1;
  CHECK_FALSE(Sub::Build(src,plan,budget,mesh,&offsets));
  plan[1].ab=4;
  src.vertices[1].position.x=std::numeric_limits<float>::quiet_NaN();
  CHECK_FALSE(Sub::Build(src,plan,budget,mesh,&offsets));
  CHECK(mesh.indices==originalIndices);
  CHECK(offsets==originalOffsets);
}

TEST_CASE("38A locked zero-area input faces preserve indices without disabling nearby detail")
{
  MeshData source=Face(),mesh;
  source.vertices.push_back({{.5f,0,0},{0,0,1}});
  source.indices.insert(source.indices.end(),{1,0,3});
  std::array<Levels,2> plan{{{0,2,1,2},{0,0,0,0}}};
  std::vector<uint32_t> offsets;
  REQUIRE(Sub::Build(source,plan,65536,mesh,&offsets));
  REQUIRE(offsets.size()==3);
  CHECK(offsets[1]>3);
  REQUIRE(offsets[2]==offsets[1]+3);
  CHECK(std::equal(source.indices.begin()+3,source.indices.end(),mesh.indices.begin()+offsets[1]));
  plan[1].inside=1;
  CHECK_FALSE(Sub::Build(source,plan,65536,mesh));
  plan[1].inside=0;
  plan[0].ab=1;
  CHECK_FALSE(Sub::Build(source,plan,65536,mesh));
}
