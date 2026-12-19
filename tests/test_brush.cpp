#include <doctest/doctest.h>
#include <engine/scene/BlockResize.h>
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
