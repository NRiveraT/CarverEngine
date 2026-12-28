#pragma once
#include <future>
#include <memory>

// Rock and buildings obey the same cuts. The scene holds the buildings and the layout holds the rock, so a cut of one is
// handed to the other here, in the form the other works with: a cut of a building becomes a shape of the distance field,
// and a cut of the rock becomes an exact solid. This is the only place that knows both.

namespace cave {
struct Scene;
namespace carver {
struct Layout;

// Gives everything placed since the last call the next numbers in the one order (engine/scene/Cut.h). Solids come before
// cuts when several were placed together. True when a number changed.
bool SettleOrder(Scene& scene, Layout& layout);

// Puts every list into the order of its numbers, after they were changed.
void SortByOrder(Scene& scene, Layout& layout);

// Hands over the cuts: Scene::rockCuts and Layout::fromBuildings. Cheap when nothing changed.
void ShareCuts(Scene& scene, Layout& layout);

// The same for every frame of the editor. While something is dragged, the buildings are cut again on a worker and keep
// their last cuts until it is ready, so a large building does not hold up the pointer.
class CutSharing {
public:
  void Update(Scene& scene, Layout& layout, bool dragging);
  bool Busy() const { return job_.valid(); }

private:
  std::future<std::unique_ptr<Scene>> job_;
};

// Whether the buildings cut the rock the same way in both.
bool SameSharedCuts(const Layout& a, const Layout& b);

}  // namespace carver
}  // namespace cave
