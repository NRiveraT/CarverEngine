#include <doctest/doctest.h>
#include <live/WaterResize.h>
#include <limits>

using namespace cave;

TEST_CASE("Water resize: a turned corner keeps the opposite corner and the water level")
{
  WaterBody pool;
  pool.id=19;
  const glm::vec3 start(8,3.25f,-4);
  const glm::vec2 size(16,12);
  for (float turn : {0.f,35.f,90.f,-147.f}) {
    pool.turnDeg=turn;
    const auto x=pool.Axis(0),z=pool.Axis(1);
    for (float sx : {-1.f,1.f}) for (float sz : {-1.f,1.f}) {
      const glm::vec2 sides(sx,sz);
      const auto opposite=start-.5f*(sx*size.x*x+sz*size.y*z);
      ResizeWater(pool,start,size,sides,{sx*34,sz*18},false);
      CHECK(pool.size==glm::vec2(50,30));
      CHECK(pool.position.y==start.y);
      CHECK(glm::distance(opposite,pool.position-.5f*(sx*pool.size.x*x+sz*pool.size.y*z))<.00001f);
      CHECK(pool.turnDeg==turn);
      CHECK(pool.id==19);
      ResizeWater(pool,start,size,sides,{sx*17,sz*19},true);
      CHECK(pool.position==start);
      CHECK(pool.size==glm::vec2(50,50));
    }
  }
}

TEST_CASE("Water resize: original grip survives limits, reversal and single-axis edits")
{
  WaterBody pool;
  const glm::vec3 start(8,3,-4);
  const glm::vec2 size(16,12);
  const glm::vec2 corner(1,-1);
  ResizeWater(pool,start,size,corner,{-100,-30000},false);
  CHECK(pool.size==glm::vec2(minWaterSpan,maxWaterSpan));
  CHECK(pool.position.x-.5f*pool.size.x==start.x-.5f*size.x);
  CHECK(pool.position.z+.5f*pool.size.y==start.z+.5f*size.y);
  ResizeWater(pool,start,size,corner,{3,7},false);
  CHECK(pool.size==glm::vec2(19,5));
  CHECK(pool.position==glm::vec3(9.5f,3,-.5f));
  ResizeWater(pool,start,size,corner,{0,0},false);
  CHECK(pool.size==size);
  CHECK(pool.position==start);
  ResizeWater(pool,start,size,{-1,0},{-3,12},false);
  CHECK(pool.size==glm::vec2(19,12));
  CHECK(pool.position==glm::vec3(6.5f,3,-4));
  ResizeWater(pool,start,size,{0,-1},{11,1},true);
  CHECK(pool.size==glm::vec2(16,10));
  CHECK(pool.position==start);
}

TEST_CASE("Water resize: seas and invalid pointer data cannot change a body")
{
  WaterBody sea;
  sea.position={0,4,0};
  ResizeWater(sea,{1,2,3},{0,0},{1,1},{10,15},false);
  CHECK(sea.Endless());
  CHECK(sea.position==glm::vec3(0,4,0));
  WaterBody pool;
  pool.size={10,15};
  ResizeWater(pool,{1,2,3},{10,15},{1,1},{2,std::numeric_limits<float>::infinity()},true);
  CHECK(pool.position==glm::vec3(0));
  CHECK(pool.size==glm::vec2(10,15));
}
