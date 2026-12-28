#pragma once
// Everything solid in a level, rock and buildings alike, has a place in one order: the order of placing. A cut removes
// what it touches of everything that was there before it. What is placed later stays whole.
//
// Rock is a distance field and buildings are exact solids. Each of the two gets every cut in its own form
// (carver/SharedCuts.h), so this order is the only thing they have to agree on.

#include <engine/reflect/Reflect.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace manifold { class Manifold; }

namespace cave {

enum class CutScope { Everything, Rock, Buildings, OneRock, OneBuilding };
BOOST_DESCRIBE_ENUM(CutScope, Everything, Rock, Buildings, OneRock, OneBuilding)

struct CutRule {
  CutScope scope = CutScope::Everything;
  uint32_t target = 0;    // the one object of OneRock and OneBuilding. It is cut whatever its place in the order is
  bool inherit = true;    // the inside looks like what was cut. Off: it keeps the look of the cut
  std::string material;   // that look, for the cuts of the rock side. Empty is the level's own rock. Objects have materials already
  bool Rock() const { return scope == CutScope::Everything || scope == CutScope::Rock || scope == CutScope::OneRock; }
  bool Buildings() const { return scope == CutScope::Everything || scope == CutScope::Buildings || scope == CutScope::OneBuilding; }
  bool One() const { return scope == CutScope::OneRock || scope == CutScope::OneBuilding; }
  bool operator==(const CutRule&) const = default;
};
BOOST_DESCRIBE_STRUCT(CutRule, (), (scope, target, inherit, material))

// Files from before the one order: everything in them has the same place, and their cuts keep to their own kind.
template <class Item> void KeepOldCut(Item& item, CutScope own)
{
  if (item.order) return;
  item.order = 1;
  item.cut.scope = own;
  item.cut.inherit = false;
}

// 0 is not placed yet, for example while it still hangs on the mouse: after everything else.
inline uint32_t Turn(uint32_t order) { return order ? order : ~0u; }

// Scene and layout count their ids separately. Where one of them handles an item of the other, the id has this bit.
constexpr uint32_t kOtherSide = 0x40000000u;

// A cut of the rock side as an exact solid.
struct CutBody {
  virtual ~CutBody() = default;
  // At least the part of it inside this box.
  virtual manifold::Manifold Solid(glm::vec3 min, glm::vec3 max) const = 0;
  // The true direction of its wall, which its triangles only approximate. Points into the open side.
  virtual glm::vec3 Normal(glm::vec3 p, glm::vec3 facet) const = 0;
};

struct RockCut {
  uint32_t id = 0;      // with kOtherSide
  uint32_t order = 0;
  CutRule rule;
  uint64_t key = 0;     // of everything its shape depends on
  glm::vec3 min{0}, max{0};
  std::shared_ptr<const CutBody> body;
  bool operator==(const RockCut& o) const { return id == o.id && order == o.order && rule == o.rule && key == o.key; }
};

}  // namespace cave
