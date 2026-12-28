#include <doctest/doctest.h>
#include <carver/CaveMesh.h>
#include <carver/SculptField.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <map>

using namespace cave::carver;

namespace {
void EditNode(SculptLayer& layer,glm::ivec3 q,float delta,float pitch=.25f)
{
  layer.spacing=pitch;
  SculptField field(layer);
  const SculptField::Change changes[]={{q,delta}};
  REQUIRE(field.Apply(0,changes,SculptLayer::limit)==SculptField::Result::Changed);
  layer=field.Data();
}

// Every directed edge in this closed test solid needs an exact reverse
// incident edge. This covers both in-chunk transitions and chunk seams.
void CheckSculptShell(const ChunkMap& chunks)
{
  using Point=std::array<float,3>;
  std::map<std::pair<Point,Point>,int> edges;
  for (const auto& [key,chunk]:chunks) {
    const auto& m=chunk.mesh;
    const auto point=[&](size_t i) {
      const auto p=m.vertices.at(m.indices.at(i)).position;
      return Point{p.x,p.y,p.z};
    };
    for (size_t t=0;t<m.indices.size();t+=3)
      for (size_t i=0;i<3;++i)
        ++edges[{point(t+i),point(t+(i+1)%3)}];
  }
  REQUIRE_FALSE(edges.empty());
  size_t bad=0;
  for (const auto& [edge,count]:edges)
    if (count!=1 || !edges.contains({edge.second,edge.first})) ++bad;
  CHECK(bad==0);
}
}

TEST_CASE("Sculpted local detail follows a shape across signed seams and retires on mute")
{
  for (const auto mode:{MesherKind::SurfaceNets,MesherKind::DualContouring}) {
    auto level=NewWorld();
    auto& s=level.shapes.emplace_back();
    s.id=level.NewId();
    s.mode=ShapeMode::Fill;
    s.floorCut=false;
    s.blend=0;
    s.pos={0,4,4};
    s.primitives.emplace_back().size=glm::vec3(2.94f);
    level.params.mesher=mode;
    level.params.voxelSize=.5f;
    level.params.simplify=false;
    CaveMesher mesher;
    mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    const ChunkKey left{-1,0,0},right{0,0,0};
    REQUIRE(mesher.Chunks().contains(left));
    const auto original=mesher.Chunks().at(left).collisionHash;
    EditNode(s.sculpt,{0,12,0},.12f);
    const auto edit=mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    REQUIRE_FALSE(edit.detailFallback);
    CHECK(edit.refinedCells>0);
    CHECK(edit.refinedCells<4096);
    CHECK(mesher.Chunks().at(left).collisionHash!=original);
    CHECK(mesher.LastSdf()->Eval({0,7,4})>0);
    CheckSculptShell(mesher.Chunks());

    s.sculpt.enabled=false;
    CHECK(mesher.Update(level).refinedCells==0);
    REQUIRE(mesher.Error().empty());
    CHECK(mesher.Chunks().at(left).collisionHash==original);
    s.sculpt.enabled=true;
    s.pos.x=16;
    mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    CHECK_FALSE(mesher.Chunks().contains(left));
    CHECK(mesher.Chunks().contains(right));
    CHECK(mesher.LastSdf()->Eval({16,7,4})>0);
    CheckSculptShell(mesher.Chunks());
  }
}

TEST_CASE("World quarter cells meet local half cells and base cells across a chunk seam")
{
  for (const auto mode:{MesherKind::SurfaceNets,MesherKind::DualContouring}) {
    auto level=NewWorld();
    level.params.mesher=mode;
    level.params.voxelSize=.5f;
    level.params.simplify=false;
    auto& solid=level.shapes.emplace_back();
    solid.id=level.NewId();
    solid.mode=ShapeMode::Fill;
    solid.floorCut=false;
    solid.blend=0;
    solid.pos={0,4,4};
    solid.primitives.emplace_back().size=glm::vec3(2.94f);

    // Both edits straddle the ownership boundary at X=0. The lower
    // hemisphere has 25 cm detail, the upper one needs 12.5 cm detail.
    // The unedited equator still uses the original 50 cm lattice.
    EditNode(solid.sculpt,{0,-12,0},.12f);
    CaveMesher mesher;
    mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    const ChunkKey left{-1,0,0},right{0,0,0};
    const auto beforeLeft=mesher.Chunks().at(left).collisionHash;
    const auto beforeRight=mesher.Chunks().at(right).collisionHash;
    const glm::vec3 top{0,7,4.125f};
    REQUIRE(mesher.LastSdf()->Eval(top)<0);
    EditNode(level.sculpt,{0,56,33},.09375f,.125f);
    const auto refined=mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    REQUIRE_FALSE(refined.detailFallback);
    CHECK(mesher.LastSdf()->Eval(top)>0);
    CHECK(mesher.Chunks().at(left).collisionHash!=beforeLeft);
    CHECK(mesher.Chunks().at(right).collisionHash!=beforeRight);
    CheckSculptShell(mesher.Chunks());

    // Retiring only the upper tier must restore both chunks exactly.
    level.sculpt={};
    mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    CHECK(mesher.Chunks().at(left).collisionHash==beforeLeft);
    CHECK(mesher.Chunks().at(right).collisionHash==beforeRight);
    CheckSculptShell(mesher.Chunks());
  }
}

TEST_CASE("AlpineStudy sculpt resolves half and quarter cells and keeps dirty work local")
{
  // Isolate the actual basin from the summit, paths and artist strokes,
  // retaining AlpineStudy's meshing and simplification settings.
  const auto root=std::filesystem::path(__FILE__).parent_path().parent_path();
  Layout source;
  REQUIRE(LoadLayout((root/"levels"/"AlpineStudy.carver.json").string(),source));
  const auto basin=std::find_if(source.shapes.begin(),source.shapes.end(),
      [](const Shape& s){return s.name=="Basin floor";});
  REQUIRE(basin!=source.shapes.end());
  auto level=NewWorld();
  level.params=source.params;
  level.shapes.push_back(*basin);
  auto& base=level.shapes.front();
  base.id=level.NewId();
  base.sculpt={};
  level.params.voxelSize=.5f;
  CaveMesher mesher;
  const auto initial=mesher.Update(level);
  REQUIRE(mesher.Error().empty());
  const ChunkKey key{0,0,0};
  REQUIRE(mesher.Chunks().contains(key));
  const auto original=mesher.Chunks().at(key).collisionHash;
  const auto* land=mesher.LastSdf()->Land();
  const auto changed=[&]() {
    const auto stats=mesher.Update(level);
    REQUIRE(mesher.Error().empty());
    CHECK_FALSE(mesher.FullBuild());
    CHECK_FALSE(stats.detailFallback);
    CHECK(stats.chunksRebuilt>0);
    CHECK(stats.chunksRebuilt<initial.chunksRebuilt);
    CHECK(mesher.LastSdf()->Land()==land);
    CHECK(level.PrimitiveCount()==0);
  };

  // All base samples miss this feature. It lies at x=z=8.25 m, between
  // 50 cm nodes, with less height than the default simplification error.
  EditNode(level.sculpt,{33,0,33},.125f);
  changed();
  const auto& sculpted=mesher.Chunks().at(key);
  CHECK(sculpted.collisionHash!=original);
  const auto& vertices=sculpted.mesh.vertices;
  CHECK(std::any_of(vertices.begin(),vertices.end(),[](const auto& v){return v.position.y>.01f;}));
  const auto coarse=BuildChunk(*mesher.LastSdf(),level.params,key,nullptr,false,false,false,nullptr,true);
  // Collision simplification also checks the actual field, so compare
  // the render surface here rather than assuming identical reductions.
  REQUIRE_FALSE(coarse.mesh.vertices.empty());
  CHECK(std::none_of(coarse.mesh.vertices.begin(),coarse.mesh.vertices.end(),
      [](const auto& v){return v.position.y>.001f;}));

  // Replace that feature with an even smaller one. The four 25 cm
  // samples around it all still sit on the original flat basin.
  level.sculpt={};
  EditNode(level.sculpt,{65,0,65},.0625f,.125f);
  changed();
  const auto sdf=mesher.LastSdf();
  for (float x:{8.f,8.25f}) for (float z:{8.f,8.25f})
    CHECK(sdf->Eval({x,0,z})==doctest::Approx(0.f));
  CHECK(sdf->Eval({8.125f,0,8.125f})==doctest::Approx(.0625f));
  const auto& quarter=mesher.Chunks().at(key);
  CHECK(quarter.collisionHash!=original);
  CHECK(std::any_of(quarter.mesh.vertices.begin(),quarter.mesh.vertices.end(),
      [](const auto& v){return v.position.y>.005f;}));

  level.sculpt={};
  changed();
  CHECK(mesher.Chunks().at(key).collisionHash==original);
  EditNode(base.sculpt,{33,0,33},.125f);
  changed();
  CHECK(mesher.Chunks().at(key).collisionHash!=original);
  const auto noEdit=mesher.Update(level);
  CHECK(noEdit.chunksRebuilt==0);
}
