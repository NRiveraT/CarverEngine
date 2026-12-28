// An edit rebuilds the chunks near it and leaves the others alone. That is right only while two promises hold: the field
// at a place depends on what is near that place, and a chunk does not read it farther away than Near::reach.
#include <doctest/doctest.h>

#include <carver/CaveMesh.h>
#include <carver/Exterior.h>
#include <carver/Near.h>
#include <carver/Sdf.h>

#include <initializer_list>

using namespace cave;
using namespace cave::carver;

TEST_CASE("The ground at a place does not depend on how far the ground reaches")
{
  Layout l;
  Chamber room;
  room.id = l.NewId();
  l.chambers.push_back(room);
  TerrainGrid small, large;
  small.Build(l);
  room.id = l.NewId();
  room.pos = {-83.0f, 0.0f, -61.0f};
  l.chambers.push_back(room);
  large.Build(l);
  int places = 0, different = 0;
  for (float x = -9.0f; x < 9.0f; x += 0.0371f)
    for (float z = -9.0f; z < 9.0f; z += 0.193f) {
      ++places;
      different += small.Height(x, z) != large.Height(x, z);
    }
  CHECK(places > 40000);
  CHECK(different == 0);
  CHECK(small.HeightRange({0.3f, 0.7f}, 5.0f) == large.HeightRange({0.3f, 0.7f}, 5.0f));
}

TEST_CASE("A chunk does not read the field farther away than its reach")
{
  const auto check = [](const char* level, std::initializer_list<ChunkKey> keys) {
    CAPTURE(level);
    Layout l;
    REQUIRE(LoadLayout(level, l));
    const CaveSdf sdf(l);
    for (const auto& key : keys) {
      CAPTURE(key.x);
      CAPTURE(key.y);
      CAPTURE(key.z);
      Near::outside = 0;
      CHECK(!BuildChunk(sdf, l.params, key).mesh.indices.empty());
      CHECK(Near::outside == 0);
    }
  };
  // Drawn rock and roads with many edges and materials: the chunks that read farthest before the edge step kept to its room.
  check("levels/Roost.carver.json", {{2, 0, 0}, {3, 0, -2}, {3, 0, 0}});
  check("levels/BobOmbBattlefield.carver.json", {{2, -1, 2}, {-1, 1, -5}, {-3, 1, -3}});
}
