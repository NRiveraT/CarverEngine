#include <doctest/doctest.h>
#include <engine/scene/BlockResize.h>
#include <engine/scene/BevelProfile.h>
#include <engine/scene/Picking.h>

using namespace cave;

namespace {
Object Box(uint32_t id, float x)
{
  Object o;
  o.id = id;
  o.transform.position.x = x;
  return o;
}

uint32_t Pick(const Scene& scene, float x)
{
  float t;
  uint32_t id = 0;
  RaycastObjects(scene, {x, .01f, 3}, {0, 0, -1}, t, id);
  return id;
}
}  // namespace

TEST_CASE("One world cutter spans two boxes and hierarchy order restores the opening")
{
  Scene scene;
  Object bore = Box(3, 0);
  bore.shape = PrimitiveShape::Cylinder;
  bore.transform.rotationDeg.x = 90;
  bore.transform.scale.y = 3;
  bore.brushType = BrushType::Subtractive;
  scene.objects = {Box(1, -.45f), Box(2, .45f), bore};
  CHECK(Pick(scene, -.25f) == 0);
  CHECK(Pick(scene, .25f) == 0);
  CHECK(Pick(scene, -.8f) == 1);
  CHECK(Pick(scene, .8f) == 2);
  float t;
  uint32_t id;
  REQUIRE(RaycastObjects(scene, {0, .01f, 0}, {1, 0, 0}, t, id));
  CHECK(id == 3);
  auto fill = Box(4, 0);
  fill.transform.scale = glm::vec3(.3f);
  scene.objects.push_back(fill);
  CHECK(Pick(scene, .07f) == 4);
  scene.MoveObject(4, 3, false);
  CHECK(Pick(scene, .07f) == 0);
  scene.MoveObject(4, 3, true);
  CHECK(Pick(scene, .07f) == 4);
  auto restored = json(scene).get<Scene>();
  CHECK(Pick(restored, .07f) == 4);
  CHECK(Pick(restored, -.25f) == 0);
  restored.objects[2].transform.position.x = 4;
  CHECK(Pick(restored, -.25f) == 1);
}

TEST_CASE("Standalone mesh survives a full subtraction and moving it leaves CSG cached")
{
  Scene scene;
  auto cut = Box(2, 0);
  cut.transform.scale = glm::vec3(3);
  cut.brushType = BrushType::Subtractive;
  auto prop = Box(3, 0);
  prop.shape = PrimitiveShape::Sphere;
  prop.brushType = BrushType::Standalone;
  scene.objects = {Box(1, 0), prop, cut};
  CHECK(scene.Geometry()->surfaces.empty());
  CHECK(Pick(scene, .1f) == 3);
  const auto cached = scene.Geometry();
  scene.objects[1].transform.position.x = 1;
  CHECK(Pick(scene, .1f) == 0);
  CHECK(scene.Geometry() == cached);
  scene.MoveObject(2, 1, false);
  CHECK(Pick(scene, .1f) == 1);
}

TEST_CASE("All primitive types can be independent additive brushes")
{
  for (auto shape : {PrimitiveShape::Sphere, PrimitiveShape::Cylinder, PrimitiveShape::Plane, PrimitiveShape::Box}) {
    Scene scene;
    scene.objects.push_back(Box(1, 0));
    scene.objects.front().shape = shape;
    float t;
    uint32_t id;
    REQUIRE(RaycastObjects(scene, {.01f, 2, .02f}, {0, -1, 0}, t, id));
    CHECK(id == 1);
  }
}

TEST_CASE("Rotated face drags anchor the opposite side and Alt preserves the center")
{
  auto object = Box(1, 0);
  object.transform.rotationDeg.y = 90;
  const auto axis = RotationMatrix(object.transform.rotationDeg)[0];
  ResizeBlock(object, 0, 1, false, {}, glm::vec3(1), 2);
  CHECK(object.transform.scale.x == 3);
  CHECK(glm::length(object.transform.position - axis) < .0001f);
  ResizeBlock(object, 1, -1, true, axis, object.transform.scale, .25f);
  CHECK(object.transform.scale.y == doctest::Approx(1.5));
  CHECK(object.transform.position == axis);
}

TEST_CASE("Independent brush groups retain their meshes until connected")
{
  Scene scene;
  scene.objects = {Box(1, 0), Box(2, 10)};
  const auto first = scene.Geometry();
  REQUIRE(first->islands.size() == 2);
  scene.objects[1].transform.position.x = 9;
  const auto second = scene.Geometry();
  CHECK(second->rebuilt == 1);
  CHECK(first->surfaces.at(1) == second->surfaces.at(1));
  scene.objects.push_back(Box(3, 5));
  scene.objects.back().transform.scale.x = 11;
  CHECK(scene.Geometry()->islands.size() == 1);
}

TEST_CASE("35G CSG selected edge, corner and cylinder rims survive storage and rebuild only their island")
{
  Scene scene;
  scene.objects = {Box(1,0),Box(2,5)};
  const auto old = scene.Geometry();
  auto& o = scene.objects.front();
  auto support = [&](glm::vec3 direction) {
    const auto g = scene.Geometry();
    float far = -1000;
    for (const auto& v : g->surfaces.at(1)->vertices)
      far = std::max(far, glm::dot(direction,v.position));
    return far;
  };
  o.bevels.width[3] = .2f; // positive Y, positive Z
  CHECK(support({0,1,1}) == doctest::Approx(.8f));
  CHECK(support({0,1,-1}) == doctest::Approx(1.f));
  CHECK(scene.Geometry()->rebuilt == 1);
  CHECK(scene.Geometry()->surfaces.at(2) == old->surfaces.at(2));
  CHECK(json(o).get<Object>().bevels == o.bevels);
  o.bevels = {};
  o.bevels.width[19] = .25f;
  CHECK(support({1,1,1}) == doctest::Approx(1.25f));
  CHECK(support({-1,1,1}) == doctest::Approx(1.5f));
  o.bevels = {};
  o.shape = PrimitiveShape::Cylinder;
  o.bevels.width[21] = .1f;
  CHECK(support({1,1,0}) == doctest::Approx(.9f));
  CHECK(support({1,-1,0}) == doctest::Approx(1.f));
  o.bevels.width[20] = .15f;
  CHECK(support({1,-1,0}) == doctest::Approx(.85f));
  o.transform.scale = {.02f,.02f,.2f};
  CHECK(support({1,1,0}) > 0);
  CHECK(o.bevels.width[21] == .1f);
}

TEST_CASE("35G CSG cut bevels use the actual edge and survive group motion")
{
  for (bool concave : {false,true}) {
    Scene scene;
    auto outer = Box(1,0), inner = Box(2,0);
    outer.transform.scale = {4,2,4};
    inner.transform.scale = {1,3,1};
    inner.brushType = concave ? BrushType::Additive : BrushType::Subtractive;
    scene.objects = {outer,inner};
    auto geometry = scene.Geometry();
    const auto& cuts = geometry->islands.at(1)->cuts;
    REQUIRE(cuts.size() == 8);
    const auto edge = cuts.front();
    CHECK(edge.concave == concave);
    auto& o = scene.objects.front();
    o.cutBevels.entries.push_back({edge.other,edge.a,edge.b,.15f});
    CHECK(json(o).get<Object>().cutBevels == o.cutBevels);
    auto hasChamfer = [&](glm::vec3 normal) {
      auto g = scene.Geometry();
      for (const auto& v : g->surfaces.at(1)->vertices)
        if (std::abs(glm::dot(v.normal,normal)) > .999f) return true;
      return false;
    };
    const auto normal = glm::normalize(edge.sideA + edge.sideB);
    CHECK(hasChamfer(normal));
    CHECK(scene.Geometry() != geometry);
    for (auto& obj : scene.objects) {
      obj.transform.position = {11,7,-3};
      obj.transform.rotationDeg = {0,27,0};
    }
    CHECK(hasChamfer(RotationMatrix(o.transform.rotationDeg)*normal));
    scene.objects[1].transform.position += glm::vec3(10,0,0);
    CHECK_FALSE(hasChamfer(RotationMatrix(o.transform.rotationDeg)*normal));
  }
  CutBevel cut{2,{0,0,0},{2,0,0},.1f};
  CHECK(MatchesCut(cut,2,{1,.0001f,0},{0,0,0}));
  CHECK_FALSE(MatchesCut(cut,2,{2,0,0},{3,0,0}));
  CHECK_FALSE(MatchesCut(cut,3,{1,0,0},{0,0,0}));
  CHECK_FALSE(MatchesCut(cut,2,{0,.01f,0},{1,.01f,0}));
}

TEST_CASE("35H round CSG features use the shared chord planes and keep other edges sharp")
{
  Scene scene;
  scene.objects = {Box(1,0)};
  auto& object = scene.objects.front();
  for (int index : {3,19,20,21}) {
    object.shape = index >= 20 ? PrimitiveShape::Cylinder : PrimitiveShape::Box;
    object.bevels = {};
    object.bevels.width[index] = .25f;
    float flat = 1e9f;
    for (int n=1; n<=kMaxBevelSegments; ++n) {
      CAPTURE(index);
      CAPTURE(n);
      object.bevels.segments[index] = uint8_t(n);
      const auto g = scene.Geometry();
      REQUIRE(g->surfaces.contains(1));
      CHECK(g->rebuilt == 1);
      const auto& mesh = *g->surfaces.at(1);
      const auto direction = index < 20 ? BoxFeature(index) : glm::vec3(1,index==20 ? -1 : 1,0);
      float best = -100, opposite = -100;
      std::vector<glm::vec4> planes;
      AppendBevelPlanes(planes,index,glm::vec3(.5f),.25f,n);
      REQUIRE(planes.size() == size_t(index==19 ? n*n : n));
      float violation = 0;
      for (const auto& v : mesh.vertices) {
        auto p = v.position;
        if (index >= 20) p.x = glm::length(glm::vec2(p.x,p.z));
        best = std::max(best,glm::dot(direction,p));
        opposite = std::max(opposite,glm::dot(index < 20 ? -direction : glm::vec3(1,-direction.y,0),p));
        for (const auto& plane : planes) violation = std::max(violation,glm::dot(glm::vec4(p,1),plane));
      }
      CHECK(violation < .0001f);
      CHECK(opposite == doctest::Approx(index==19 ? 1.5f : 1.f));
      if (n==1) flat = best;
      else CHECK(best > flat+.01f);
    }
  }
  object.shape = PrimitiveShape::Box;
  object.bevels = {};
  for (int i=0;i<20;++i) {
    object.bevels.width[i] = .03f + .02f * (i%7);
    object.bevels.segments[i] = 6;
  }
  REQUIRE(scene.Geometry()->surfaces.contains(1));
  CHECK(scene.Geometry()->surfaces.at(1)->indices.size() < 6000);
}

TEST_CASE("35H rounded generated seams retain multiple facets on both convex and concave cuts")
{
  for (bool concave : {false,true}) {
    Scene scene;
    auto a = Box(1,0), b = Box(2,0);
    a.transform.scale = {4,2,4};
    b.transform.scale = {1,3,1};
    b.brushType = concave ? BrushType::Additive : BrushType::Subtractive;
    scene.objects = {a,b};
    const auto original = scene.Geometry();
    REQUIRE_FALSE(original->islands.at(1)->cuts.empty());
    const auto edge = original->islands.at(1)->cuts.front();
    auto& cuts = scene.objects.front().cutBevels.entries;
    cuts.push_back({edge.other,edge.a,edge.b,.18f,4});
    const auto geometry = scene.Geometry();
    REQUIRE(geometry->surfaces.contains(1));
    std::vector<glm::vec3> normals;
    for (const auto& v : geometry->surfaces.at(1)->vertices) {
      const auto n = glm::abs(v.normal);
      if (std::max({n.x,n.y,n.z}) > .999f) continue;
      if (std::none_of(normals.begin(),normals.end(),[&](auto prev){return glm::distance(prev,n)<.001f;}))
        normals.push_back(n);
    }
    CHECK(normals.size() == 4);
    CHECK(json(scene).get<Scene>().objects.front().cutBevels.entries.front().segments == 4);
  }
}

TEST_CASE("35H flat bevel files remain compatible and invalid segment counts stay bounded")
{
  const auto old = json::array({json::array({3,.125f})});
  auto b = old.get<Bevels>();
  CHECK(b.segments[3] == 1);
  CHECK(json(b) == old);
  b.segments[3] = 5;
  CHECK(json(b).get<Bevels>() == b);
  const auto bad = json::array({json::array({0,.25f,-17}),json::array({1,.25f,9999})}).get<Bevels>();
  CHECK(bad.segments[0] == 1);
  CHECK(bad.segments[1] == kMaxBevelSegments);
  for (int n=2; n<=kMaxBevelSegments; ++n) {
    std::vector<glm::vec4> planes;
    AppendBevelPlanes(planes,19,glm::vec3(1),.7f,n);
    for (int i=0; i<=n; ++i) for (int j=0; i+j<=n; ++j) {
      const auto d = glm::vec3(BevelArc(i,n).y,BevelArc(j,n).y,BevelArc(n-i-j,n).y);
      const glm::vec3 p = glm::vec3(1)-.7f*d;
      float distance = -1e9f;
      for (const auto& plane : planes) distance = std::max(distance,glm::dot(glm::vec4(p,1),plane));
      CHECK(std::abs(distance) < .00001f);
    }
  }
}
