#pragma once
// Where people can walk: a grid of 25 cm over the collision of the level. A place is looked at when a way comes near it for
// the first time, so nothing has to be built and a level may be as large as it likes. Ways are found with A* (Hart, Nilsson
// and Raphael 1968) and pulled straight where the line between two corners is free ("Theta*", Nash and others 2007).
#include <engine/physics/Physics.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <queue>
#include <unordered_map>
#include <vector>

namespace cave {

class WalkGrid {
public:
  static constexpr float kCell = .25f;
  struct Body { float radius = .3f, height = 1.8f, climb = .4f; };
  explicit WalkGrid(const Physics& physics) : physics_(physics) {}
  void Clear();
  void Tick(float dt) { now_ += dt; }

  // The ground a person could step to at this place, coming from the height at.y. False: a wall, a drop, too steep.
  bool At(glm::vec3 at, const Body& body, float& height) { const auto* f = Floor(Index(at.x), Index(at.z), at.y, body); if (f) height = f->y; return f != nullptr; }
  // The nearest such place, at most `far` metres away.
  bool Nearest(glm::vec3 at, const Body& body, float far, glm::vec3& out);
  // Straight from one place to the other with free ground all the way.
  bool Line(glm::vec3 from, glm::vec3 to, const Body& body);

  // A search that goes on over several pictures.
  struct Search {
    glm::vec3 from{0}, to{0};
    Body body;
    enum { Idle, Busy, Found, Nothing } state = Idle;
    std::vector<glm::vec3> way;   // corners after the start, the last one is the goal
    bool whole = true;            // false: it goes only as near as it gets
    struct Node { int x, z; float y; float cost; int before; bool done; };
    std::vector<Node> nodes;
    std::unordered_map<uint64_t, int> known;
    struct Open { float total; int node; bool operator<(const Open& o) const { return total > o.total; } };
    std::priority_queue<Open> open;
    int best = 0;
    float bestLeft = 0;
  };
  void Begin(Search& search, glm::vec3 from, glm::vec3 to, const Body& body);
  // At most `budget` places further. Returns how many were looked at.
  int Go(Search& search, int budget);

  size_t Known() const { return cells_.size(); }

private:
  struct Cell { float y = 0; bool ok = false, edge = false; float until = 0; };
  static int Index(float v) { return int(std::floor(v / kCell)); }
  static float Middle(int i) { return (float(i) + .5f) * kCell; }
  const Cell* Floor(int x, int z, float from, const Body& body);
  bool Edge(int x, int z, float y, const Body& body);
  void Finish(Search& search, int node);
  const Physics& physics_;
  std::unordered_map<uint64_t, Cell> cells_;
  float now_ = 0;
};

}  // namespace cave
