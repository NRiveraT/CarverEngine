#pragma once
// Finds where plants stand on the finished rock, square by square on worker threads. A square is made
// again only when something near it changed, so an edit leaves all other plants where they are.
//
// Every land has its own grid of 16 m squares that moves and turns with it. The rules of one square:
// the ground must belong to the land, carry its material and not be too steep; cuts, roads, rooms,
// buildings and water keep plants out, and next to those and to free edges they stay shorter.
#include <carver/CaveMesh.h>
#include <engine/scene/PlantGround.h>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <span>

namespace cave { struct Scene; }

namespace cave::carver {

class PlantPlaces {
public:
  struct Rock {ChunkKey key; const ChunkMesh* mesh; uint64_t revision;};
  // The finished level. "rock" lists all chunks and is asked only after "revision" has changed.
  struct World {
    const Layout* layout=nullptr;
    const Scene* scene=nullptr;
    std::shared_ptr<const CaveSdf> field;
    std::function<void(std::vector<Rock>&)> rock;
    uint64_t revision=0;
    glm::vec3 eye{0};
  };
  // How far beyond its own ground a square looks, metres. An edit farther away cannot change it.
  static constexpr float reach=4.f;

  PlantPlaces();
  ~PlantPlaces();
  // Starts and collects work. True when Ground() is new.
  bool Update(const World& world);
  // The same, until nothing is left to do.
  void Finish(const World& world);
  std::shared_ptr<const plant::Ground> Ground() const {return ground_;}
  size_t Waiting() const {return waiting_;} // squares still to make
  size_t Made() const {return made_;}       // since the start
  double Milliseconds() const {return ms_;} // of work per square, on one thread

private:
  struct Faces;
  struct Solid;
  struct Job;
  struct Square {
    uint64_t wanted=0,built=0;
    bool fine=false;
    std::shared_ptr<const plant::Piece> piece;
  };
  using Key=std::tuple<uint32_t,int,int>;   // land, x, z
  struct Rules;
  void Look(const World& world);            // compares the level with what the squares were made from
  bool Collect();
  void Start(const World& world);
  void Publish();
  std::shared_ptr<const Faces> FacesOf(const Rock& rock);

  std::vector<plant::Land> lands_;
  std::map<uint32_t,uint32_t> place_;       // of a land in lands_
  std::map<Key,Square> squares_;
  std::map<uint32_t,std::shared_ptr<const Solid>> solids_;
  std::map<std::pair<int,int>,std::vector<Rock>> columns_;
  std::map<std::pair<int,int>,std::shared_ptr<const plant::CoverPage>> pages_;
  struct Kept {uint64_t revision; std::shared_ptr<const Faces> faces; uint64_t used;};
  std::unordered_map<ChunkKey,Kept,ChunkKeyHash> faces_;
  std::shared_ptr<const Rules> rules_;
  uint64_t rock_=0,inputs_=0,turn_=0,worked_=0;
  bool known_=false;
  std::shared_ptr<const plant::Ground> ground_;
  std::future<std::unique_ptr<Job>> job_;
  size_t waiting_=0,made_=0;
  uint64_t version_=0;
  double ms_=0;
};

} // namespace cave::carver
