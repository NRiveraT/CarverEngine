#include <doctest/doctest.h>
#include <carver/TerrainColumns.h>
#include <carver/Shapes.h>
#include <array>
#include <map>

using namespace cave;
using namespace cave::carver;

namespace {
Layout TestRidge()
{
  Layout layout = NewWorld();
  auto shape = MakeShapePreset(ShapePreset::Landmass);
  shape.id = layout.NewId();
  shape.terrain.relief.enabled = true;
  shape.terrain.relief.height = 7;
  shape.terrain.depth = 18;
  layout.params.voxelSize = .125f;
  layout.shapes.push_back(shape);
  return layout;
}
}

TEST_CASE("37F mountain span rejection matches dense padded sampling")
{
  auto layout = TestRidge();
  auto& shape = layout.shapes.front();
  shape.terrain.skirt = -1.5f;
  shape.terrain.noise = .3f;
  shape.pathPoints.front().y = 1;
  shape.layer.strength = .75f;
  CaveSdf sdf(layout);
  REQUIRE(sdf.HasLandmass());
  const auto& land = sdf.Land()->Forms().front();
  float v = layout.params.voxelSize;
  for (const ChunkKey key : {ChunkKey{0,-2,0}, ChunkKey{0,-7,0}, ChunkKey{0,4,0},
                             ChunkKey{4,-3,0}, ChunkKey{-5,-2,0}}) {
    CAPTURE(key.x);
    CAPTURE(key.y);
    CAPTURE(key.z);
    const auto column = TerrainColumn::Measure(land,key.x,key.z,v);
    REQUIRE(column.Empty(key.y,v));
    auto mesh = BuildChunk(sdf,layout.params,key,nullptr,false,false);
    CHECK(mesh.mesh.indices.empty());
  }
  CHECK_FALSE(TerrainColumn::Measure(land,0,0,v).Empty(-5,v)); // bottom surface
}

TEST_CASE("37F terrain columns keep a buried cut and retire its old surface")
{
  auto layout = TestRidge();
  auto cutter = MakeShapePreset(ShapePreset::Box);
  cutter.id = layout.NewId();
  cutter.floorCut = false;
  cutter.pos = {2,-6,2};
  layout.shapes.push_back(cutter);
  const ChunkKey middle{0,-2,0};
  CaveMesher mesher;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  REQUIRE(mesher.Chunks().contains(middle));
  const auto brute = BuildChunk(*mesher.LastSdf(),layout.params,middle,nullptr,false,false);
  CHECK(mesher.Chunks().at(middle).mesh.indices == brute.mesh.indices);
  layout.shapes.pop_back();
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  CHECK_FALSE(mesher.Chunks().contains(middle));
  const auto previous = mesher.LastSdf();
  layout.params.voxelSize = .01f;
  for (auto& p : layout.shapes.front().pathPoints) p *= 20;
  mesher.Update(layout);
  CHECK_FALSE(mesher.Error().empty());
  CHECK(mesher.LastSdf() == previous);
}

TEST_CASE("37F paths and overlapping relief keep separate sparse shells and buried cross-border edits")
{
  auto layout=TestRidge();
  layout.params.voxelSize=.25f; // 8 m chunks
  auto& first=layout.shapes.front();
  first.terrain.depth=24;
  for (auto& p:first.pathPoints) p*=1.35f;
  auto second=first;
  auto path=MakeShapePreset(ShapePreset::SurfacePath);
  path.id=layout.NewId();
  path.terrain.reach=1;
  path.layer.support=first.id;
  path.terrain.relative=true;
  layout.shapes.push_back(path);

  const ChunkKey middle{0,-2,0};
  const ChunkKey left{-1,-2,0};
  CaveMesher mesher;
  auto skipped=[&](ChunkKey key) {
    const auto& changed=mesher.Changed();
    CHECK(std::find(changed.begin(),changed.end(),key)==changed.end());
    CHECK_FALSE(mesher.Chunks().contains(key));
  };
  auto matches=[&](ChunkKey key) {
    const auto brute=BuildChunk(*mesher.LastSdf(),layout.params,key,nullptr,false,false);
    const auto it=mesher.Chunks().find(key);
    if (brute.mesh.indices.empty()) {
      CHECK(it==mesher.Chunks().end());
      return;
    }
    REQUIRE(it!=mesher.Chunks().end());
    CHECK(it->second.mesh.indices==brute.mesh.indices);
    const auto& vertices=it->second.mesh.vertices;
    REQUIRE(vertices.size()==brute.mesh.vertices.size());
    bool same=true;
    for (size_t i=0;i<vertices.size();++i)
      same &= vertices[i].position==brute.mesh.vertices[i].position && vertices[i].normal==brute.mesh.vertices[i].normal;
    CHECK(same);
  };
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  skipped(middle); // a surface path must not restore the entire subsurface volume
  matches({0,0,0});
  matches({-1,0,0});

  second.id=layout.NewId();
  second.pos={2,1,0};
  second.terrain.relief.seed+=1;
  layout.shapes.push_back(second);
  auto cut=MakeShapePreset(ShapePreset::Box);
  cut.mode=ShapeMode::Carve;
  cut.floorCut=false;
  // Independent corner cuts must not force the interior of their joint AABB.
  for (float c:{-11.75f,11.75f}) {
    cut.id=layout.NewId();
    cut.pos={c,-12,c};
    layout.shapes.push_back(cut);
  }
  mesher.Clear();
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  skipped(middle);
  matches({0,0,0});
  matches({-1,0,0});

  cut.id=layout.NewId();
  cut.pos={0,-12,2};
  layout.shapes.push_back(cut);
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  REQUIRE(mesher.Chunks().contains(left));
  REQUIRE(mesher.Chunks().contains(middle));
  matches(left);
  matches(middle);
  layout.shapes.pop_back();
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  CHECK_FALSE(mesher.Chunks().contains(middle));
  CHECK_FALSE(mesher.Chunks().contains(left));

  // Removing the upper land exposes the first cap again. Old high chunks
  // must retire, even when no current candidate has their Y coordinate.
  layout.shapes[2].pos.y=10;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  matches({0,1,0});
  layout.shapes[2].layer.enabled=false;
  mesher.Update(layout);
  REQUIRE(mesher.Error().empty());
  matches({0,0,0});
  matches({0,1,0});
}

TEST_CASE("37F dirty span includes the shared sample row at signed chunk boundaries")
{
  for (float x:{-8.f,0.f,8.f}) {
    const glm::vec3 p(x,0,0);
    const auto span=TerrainChunkSpan::From({p,p},.25f);
    const int chunk=int(x/8.f);
    CHECK(span.Contains({chunk-1,0,0}));
    CHECK(span.Contains({chunk,0,0}));
    CHECK_FALSE(span.Contains({chunk+1,0,0}));
  }
}

namespace {
// Exact positions, with no quantization tolerance: the two workers that
// share a transition must solve the same vertex, even across the origin.
void CheckDetailShell(const ChunkMap& chunks,bool collision)
{
  using Point=std::array<float,3>;
  std::map<std::pair<Point,Point>,int> edges;
  bool valid=true;
  for (const auto& [key,chunk]:chunks) {
    CHECK(chunk.collisionHash==CollisionFingerprint(chunk));
    const auto& indices=collision ? chunk.CollisionIndices() : chunk.mesh.indices;
    auto point=[&](uint32_t i) {
      const auto& p=chunk.mesh.vertices.at(i).position;
      return Point{p.x,p.y,p.z};
    };
    for (size_t i=0;i<indices.size();i+=3) for (int k=0;k<3;++k) {
      const auto a=point(indices[i+k]), b=point(indices[i+(k+1)%3]);
      if (a==b || ++edges[{a,b}]!=1) valid=false;
    }
  }
  REQUIRE_FALSE(edges.empty());
  CHECK(valid);
  size_t missing=0;
  for (const auto& [edge,count]:edges)
    if (!edges.contains({edge.second,edge.first})) ++missing;
  CHECK(missing==0);
}
}

TEST_CASE("37F two-to-one terrain transition closes on chunk faces, inside chunks and across the origin")
{
  for (auto mode:{MesherKind::SurfaceNets,MesherKind::DualContouring}) {
    Layout scene;
    scene.params.mesher=mode;
    scene.params.voxelSize=.5f;
    scene.params.simplify=false;
    auto ground=MakeShapePreset(ShapePreset::Landmass);
    ground.id=scene.NewId();
    ground.pos={.13f,.21f,.17f};
    ground.terrain.depth=3.1f;
    ground.terrain.material="rock";
    scene.shapes.push_back(ground);
    auto path=MakeShapePreset(ShapePreset::SurfacePath);
    path.id=scene.NewId();
    path.pos={2,.29f,0};
    path.terrain.profile={1.f,.5f,.5f,2.f};
    path.terrain.reach=1.f;
    path.terrain.material="soil";
    scene.shapes.push_back(path);

    CaveMesher mesher;
    const auto original=mesher.Update(scene);
    REQUIRE(mesher.Error().empty());
    REQUIRE(original.rawTriangles>0);
    auto& detail=scene.shapes.back().terrain.refine;
    detail=true;
    auto refined=mesher.Update(scene);
    REQUIRE(mesher.Error().empty());
    REQUIRE_FALSE(refined.detailFallback);
    CHECK(refined.refinedCells>0);
    auto triangles=[&] {
      uint64_t count=0;
      for (const auto& [key,chunk]:mesher.Chunks()) count+=chunk.rawTriangles;
      return count;
    };
    CHECK(triangles()>original.rawTriangles);
    CheckDetailShell(mesher.Chunks(),false);
    CheckDetailShell(mesher.Chunks(),true);
    // Moving detail through a signed chunk boundary must retire all the
    // previous half-step cells, including their implicit transition faces.
    scene.shapes.back().pos.x=-2;
    mesher.Update(scene);
    REQUIRE(mesher.Error().empty());
    CheckDetailShell(mesher.Chunks(),false);
    detail=false;
    mesher.Update(scene);
    REQUIRE(mesher.Error().empty());
    CheckDetailShell(mesher.Chunks(),false);
    scene.params.simplify=true;
    detail=true;
    mesher.Update(scene);
    REQUIRE(mesher.Error().empty());
    CheckDetailShell(mesher.Chunks(),false);
    CheckDetailShell(mesher.Chunks(),true);
  }
}
