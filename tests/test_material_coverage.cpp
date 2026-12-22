#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <map>
#include <thread>

using namespace cave::carver;

namespace {
Layout PaintSlab()
{
  auto layout=NewWorld();
  layout.params.voxelSize=.5f;
  layout.params.materialTransition=1.f;
  auto slab=MakeShapePreset(ShapePreset::Box);
  slab.id=layout.NewId();
  slab.mode=ShapeMode::Fill;
  slab.pos={0,.125f,6};
  slab.primitives.front().size={5,1,5};
  layout.shapes={slab};
  return layout;
}

PaintStamp Coat(const char* name,float strength)
{
  PaintStamp stamp;
  // The two surface nets chunks share the cell immediately left of x=0.
  stamp.center={-.25f,1.125f,6.25f};
  stamp.radius=1.5f;
  stamp.materialId=name;
  stamp.strength=strength;
  return stamp;
}

std::map<float,uint32_t> Seam(const ChunkMesh& chunk)
{
  std::map<float,uint32_t> result;
  for (const auto& v:chunk.mesh.vertices)
    if (v.position.x==-.25f && v.normal.y>.999f && v.position.z>=5.25f && v.position.z<=7.25f)
      result.emplace(v.position.z,v.texcoord);
  return result;
}
} // namespace

TEST_CASE("Paint changes both copies of a chunk boundary and removing it restores the surface")
{
  const auto layout=PaintSlab();
  const ChunkKey left{-1,0,0},right{0,0,0};
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  const auto original=Seam(mesher.Chunks().at(left));
  REQUIRE(original.size()==5);
  REQUIRE(original==Seam(mesher.Chunks().at(right)));

  // Only the left chunk encounters slate first. A 50/50 overlap must still
  // round to the same two bytes on both sides, even after simplification.
  auto early=Coat("slate",1);
  early.center={-2.75f,1.125f,3.25f};
  const std::vector<PaintStamp> paint{early,Coat("slate",1),Coat("ochre",.5f)};
  mesher.Update(layout,paint);
  REQUIRE(mesher.Error().empty());
  CHECK_FALSE(mesher.FullBuild());
  for (auto key:{left,right}) {
    const auto& changed=mesher.Changed();
    CHECK(std::find(changed.begin(),changed.end(),key)!=changed.end());
    const auto& palette=mesher.Chunks().at(key).palette;
    REQUIRE(palette.Active());
    CHECK(palette.names[0]=="ochre");
    CHECK(palette.names[1]=="slate");
  }
  const auto seam=Seam(mesher.Chunks().at(left));
  REQUIRE(seam.size()==original.size());
  CHECK(seam==Seam(mesher.Chunks().at(right)));
  const auto center=glm::unpackHalf2x16(seam.at(6.25f));
  const auto edge=glm::unpackHalf2x16(seam.at(7.25f));
  CHECK(center.x==doctest::Approx(.5f).epsilon(.005));
  CHECK(center.y==doctest::Approx(.5f).epsilon(.005));
  CHECK(center.x+center.y==doctest::Approx(1.f).epsilon(.001));
  CHECK(edge.x>0);
  CHECK(edge.x<center.x);
  CHECK(edge.y>0);
  CHECK(edge.y<center.y);
  CHECK(mesher.Update(layout,paint).chunksRebuilt==0);

  // A rejected job must not discard the published palette or the stamp
  // snapshot that identifies which chunks to invalidate on undo.
  auto invalid=early;
  invalid.radius=-1;
  mesher.Update(layout,{invalid});
  CHECK_FALSE(mesher.Error().empty());
  CHECK(Seam(mesher.Chunks().at(left))==seam);
  REQUIRE(mesher.Begin(layout,false,{}));
  CHECK(Seam(mesher.Chunks().at(right))==seam);
  while (!mesher.Poll()) std::this_thread::yield();
  REQUIRE(mesher.Error().empty());
  CHECK_FALSE(mesher.FullBuild());
  for (auto key:{left,right}) {
    const auto& chunk=mesher.Chunks().at(key);
    CHECK_FALSE(chunk.palette.Active());
    CHECK(Seam(chunk)==original);
    CHECK(std::all_of(chunk.mesh.vertices.begin(),chunk.mesh.vertices.end(),
                      [](const auto& v){return v.texcoord==0;}));
  }
  CHECK(mesher.Update(layout).chunksRebuilt==0);
}

TEST_CASE("Exceeding the terrain palette clears every partial weight and undo restores blending")
{
  CaveMesher mesher;
  const auto layout=PaintSlab();
  std::vector<PaintStamp> paint{Coat("slate",.5f),Coat("ochre",.5f),Coat("moss",.5f)};
  mesher.Update(layout,paint);
  REQUIRE(mesher.Error().empty());
  const ChunkKey key{0,0,0};
  const auto& chunk=mesher.Chunks().at(key);
  CHECK(chunk.palette.overflow);
  CHECK_FALSE(chunk.palette.Active());
  CHECK(std::all_of(chunk.mesh.vertices.begin(),chunk.mesh.vertices.end(),
                    [](const auto& v){return v.texcoord==0;}));

  paint.pop_back();
  mesher.Update(layout,paint);
  REQUIRE(mesher.Error().empty());
  const auto& restored=mesher.Chunks().at(key);
  CHECK(restored.palette.Active());
  CHECK_FALSE(restored.palette.overflow);
  const auto center=glm::unpackHalf2x16(Seam(restored).at(6.25f));
  CHECK(center.x==doctest::Approx(.5f).epsilon(.005));
  CHECK(center.y==doctest::Approx(.25f).epsilon(.005));
}

TEST_CASE("Changing transition width publishes each terrain key once")
{
  auto layout=PaintSlab();
  CaveMesher mesher;
  const std::vector<PaintStamp> paint{Coat("slate",1)};
  mesher.Update(layout,paint);
  REQUIRE(mesher.Error().empty());
  layout.params.materialTransition=0;
  mesher.Update(layout,paint);
  REQUIRE(mesher.Error().empty());
  REQUIRE(mesher.FullBuild());
  const auto& changed=mesher.Changed();
  for (const auto& [key,chunk]:mesher.Chunks()) {
    CHECK(std::count(changed.begin(),changed.end(),key)==1);
    CHECK_FALSE(chunk.palette.Active());
  }
}
