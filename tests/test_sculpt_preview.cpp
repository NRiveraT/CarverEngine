#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <algorithm>
#include <chrono>
#include <thread>

using namespace cave::carver;

namespace {
CaveMesher::Preview WaitForSculptPreview(CaveMesher& mesher)
{
  CaveMesher::Preview result;
  const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(30);
  while (!mesher.PollPreview(result)) {
    if (std::chrono::steady_clock::now()>=limit) {
      result.error="Sculpt preview timed out.";
      break;
    }
    std::this_thread::yield();
  }
  return result;
}
}

TEST_CASE("Sculpt preview keeps the published mesh and field until the stroke commits")
{
  auto level=NewWorld();
  level.params.voxelSize=.5f;
  level.params.simplify=false;
  auto& base=level.shapes.emplace_back();
  base.id=level.NewId();
  base.mode=ShapeMode::Fill;
  base.pos={8,4,8};
  base.floorCut=false;
  base.blend=0;
  auto& box=base.primitives.emplace_back();
  box.kind=PrimitiveKind::Box;
  box.size={3,1,3};
  box.smooth=0;
  CaveMesher mesher;
  mesher.Update(level);
  const ChunkKey key{0,0,0};
  REQUIRE(mesher.Chunks().count(key));
  auto sdf=mesher.LastSdf();
  const auto hash=mesher.Chunks().at(key).collisionHash;

  Layout draft=level;
  REQUIRE(draft.CanAddBrushes(1,65));
  auto& stroke=draft.shapes.emplace_back();
  stroke.id=draft.NewId();
  stroke.mode=ShapeMode::Fill;
  stroke.pos={6,5,8};
  stroke.floorCut=false;
  stroke.blend=0;
  for (int i=0;i<65;++i) {
    auto& stamp=stroke.primitives.emplace_back();
    stamp.kind=PrimitiveKind::Sphere;
    stamp.size=glm::vec3(.75f);
    stamp.pos={float(i)/16.f,0,0};
    stamp.smooth=0;
  }
  REQUIRE(mesher.Begin(draft,true));
  CHECK(mesher.Previewing());
  CHECK_FALSE(mesher.Poll());
  auto result=WaitForSculptPreview(mesher);
  REQUIRE(result.error.empty());
  CHECK_FALSE(mesher.Busy());
  CHECK(mesher.LastSdf()==sdf);
  CHECK(mesher.Chunks().at(key).collisionHash==hash);
  auto it=std::find(result.keys.begin(),result.keys.end(),key);
  REQUIRE(it!=result.keys.end());
  const auto& preview=result.meshes.at(it-result.keys.begin());
  CHECK(preview.collisionIndices.empty());
  CHECK(std::any_of(preview.mesh.vertices.begin(),preview.mesh.vertices.end(),
                    [](const auto& v){return v.position.y>5.4f;}));
  mesher.Update(level);
  CHECK(mesher.Changed().empty());
  mesher.Update(draft);
  // While dragging, the plain grid of the same rock is shown. The finished chunk adds its edges.
  const auto plain=BuildChunk(*mesher.LastSdf(),draft.params,key,nullptr,false,true,true,nullptr,false);
  CHECK(plain.mesh.indices==preview.mesh.indices);
  CHECK(mesher.Chunks().at(key).collisionHash!=hash);
}

TEST_CASE("Invalid sculpt previews do not poison the next committed build")
{
  auto level=NewWorld();
  CaveMesher mesher;
  mesher.Update(level);
  auto sdf=mesher.LastSdf();
  auto draft=level;
  draft.params.voxelSize=0;
  REQUIRE(mesher.Begin(draft,true));
  auto result=WaitForSculptPreview(mesher);
  CHECK_FALSE(result.error.empty());
  CHECK_FALSE(mesher.Busy());
  CHECK(mesher.LastSdf()==sdf);
  CHECK(mesher.Error().empty());
  mesher.Update(level);
  CHECK(mesher.Error().empty());
}
