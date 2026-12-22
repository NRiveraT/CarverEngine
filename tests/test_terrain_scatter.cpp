#include <doctest/doctest.h>
#include <carver/TerrainScatter.h>

using namespace cave;
using namespace cave::carver;

TEST_CASE("37H projection stays deterministic and rejects oversized or damaged terrain inputs")
{
  ChunkMap chunks;
  for (int level=0;level<2;++level) {
    auto& mesh=chunks[{0,level,0}].mesh;
    const float h=float(level)*16;
    mesh.vertices={{{0,h,0},{0,1,0}},{{0,h,16},{0,1,0}},
                   {{16,h,16},{0,1,0}},{{16,h,0},{0,1,0}}};
    mesh.indices={0,1,2,0,2,3};
  }
  ScatterRule rule;
  rule.center={8,8};
  rule.radius=6;
  rule.spacing=1;
  rule.density=1.f;
  rule.stamps.push_back({{8,16,8},2,false});
  std::vector<ScatterPlacement> a,b;
  const glm::vec3 spawn{0,0,0};
  CHECK(dressing::ScatterCells(rule,spawn,chunks,.5f,nullptr,a).empty());
  REQUIRE_FALSE(a.empty());
  chunks.rehash(64);
  CHECK(dressing::ScatterCells(rule,spawn,chunks,.5f,nullptr,b).empty());
  REQUIRE(a.size()==b.size());
  for (size_t i=0;i<a.size();++i) {
    CHECK(a[i].model==b[i].model);
    CHECK(a[i].thinning==b[i].thinning);
    CHECK(a[i].base.y==doctest::Approx(16.f));
    CHECK(glm::distance(a[i].base,glm::vec3(8,16,8))>2.f);
  }
  rule.radius=512;
  CHECK_FALSE(dressing::ScatterCells(rule,spawn,chunks,.5f,nullptr,a).empty());
  CHECK(a.empty());
  rule.radius=6;
  chunks.begin()->second.mesh.indices[0]=1000;
  CHECK_FALSE(dressing::ScatterCells(rule,spawn,chunks,.5f,nullptr,b).empty());
  CHECK(b.empty());
}
