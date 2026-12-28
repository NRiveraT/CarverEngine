#pragma once
// Where plants can stand in the level: squares of ground with height, slope and growth, and a coarse
// picture of all of it for the ground seen from far away. carver/PlantPlaces makes it from the finished
// rock on worker threads, the renderer reads it. A published piece never changes.
#include <engine/scene/Plants.h>
#include <engine/scene/PlantLod.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace cave::plant {

constexpr int pieceTiles=8;                              // tiles a side
constexpr float pieceSide=pieceTiles*PlantTile;          // metres
constexpr float cellSide=PlantTile/PlantCells;           // metres between samples
constexpr int tileSide=int(PlantCells)+1;                // samples a side
constexpr int coarseSide=tileSide/2+1;                   // of the picture for the distance, .5 m apart

struct Sample {uint32_t ground=0,normal=0;};             // as "ground" in plant_place.hlsl
struct Tile {
  glm::i16vec2 at{0};                                    // in tiles, in the plan of its land
  uint32_t land=0;                                       // place in Ground::lands
  float low=0,range=0;
};
struct Box {
  glm::vec3 lo,hi,normal; float share; bool flowers;
  bool operator==(const Box&) const = default;
};
// Kept free for a tree. Nothing smaller knows about it yet.
struct TreePlace {
  glm::vec3 root{0}; float radius=0,age=0;
  bool operator==(const TreePlace&) const = default;
};

// One square of one land. "at" counts squares in the plan of that land.
struct Piece {
  uint32_t land=0;                                       // place in Ground::lands
  glm::ivec2 at{0};
  std::vector<Tile> tiles;
  std::vector<Box> boxes;                                // one per tile, in the world
  std::vector<Sample> samples;                           // PlantSamples per tile. Empty far from the camera in a very large level
  struct Coarse {float height; uint8_t share;};
  std::vector<Coarse> coarse;                            // coarseSide squared per tile
  std::vector<TreePlace> trees;
  glm::vec3 lo{1e30f},hi{-1e30f};
  double area=0;                                         // square metres with plants
};

// How the plan of a land lies in the world: squares stay with the land when it moves.
struct Plan {
  glm::vec2 origin{0},axis{1,0};                         // axis: where its x points in the world
  glm::vec2 World(glm::vec2 p) const {return origin+p.x*axis+p.y*glm::vec2(-axis.y,axis.x);}
  glm::vec2 Local(glm::vec2 p) const {p-=origin; return {glm::dot(p,axis),glm::dot(p,glm::vec2(-axis.y,axis.x))};}
  bool operator==(const Plan&) const = default;
};
struct Land {
  uint32_t id=0;                                         // of the landmass, 0 all ground without one
  Plan plan;
  PlantLook look;
  uint32_t seed=1;
  bool operator==(const Land&) const = default;
};

// The coarse picture: squares of the world with the highest ground that carries plants, and the lowest.
struct CoverPage {
  static constexpr int side=32;
  static constexpr float texel=.5f,metres=side*texel,quantum=1/32.f;
  glm::ivec2 at{0};
  float base=0;                                          // height of the value 0
  std::array<uint32_t,side*side*2> texels{};             // land 11 bits, height 14, share 7
};

struct Ground {
  std::vector<Land> lands;
  std::vector<std::shared_ptr<const Piece>> pieces;
  std::vector<std::shared_ptr<const CoverPage>> pages;
  uint64_t version=0;                                    // changes with anything above
  double area=0;

  bool Empty() const {return pieces.empty();}
  // The highest ground with plants at a point, for whoever walks there.
  float HeightAt(glm::vec2 world,float below=1e30f) const {
    float best=-1e30f;
    for (const auto& piece:pieces) {
      if (world.x<piece->lo.x || world.y<piece->lo.z || world.x>piece->hi.x || world.y>piece->hi.z) continue;
      const auto p=lands[piece->land].plan.Local(world);
      for (size_t k=0;k<piece->tiles.size();++k) {
        const auto& t=piece->tiles[k];
        const glm::vec2 at=(p-glm::vec2(t.at)*PlantTile)*2.f;
        if (at.x<0 || at.y<0 || at.x>coarseSide-1 || at.y>coarseSide-1) continue;
        const int x=std::min(int(at.x),coarseSide-2),z=std::min(int(at.y),coarseSide-2);
        const auto* c=&piece->coarse[k*coarseSide*coarseSide+size_t(z*coarseSide+x)];
        const float y=glm::mix(glm::mix(c[0].height,c[1].height,at.x-x),glm::mix(c[coarseSide].height,c[coarseSide+1].height,at.x-x),at.y-z);
        if (y<=below) best=std::max(best,y);
      }
    }
    return best;
  }
};

} // namespace cave::plant
