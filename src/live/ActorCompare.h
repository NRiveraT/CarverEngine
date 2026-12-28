#pragma once
// Whether two actors would save the same JSON, without building any. The
// editor asks every frame, so it must not allocate.
#include <game/ActorAsset.h>
#include <live/Inspector.h>

namespace cave {

inline bool SameActor(const ActorAsset& a, const ActorAsset& b)
{
  if (a.name != b.name || a.kind != b.kind || a.tags != b.tags || a.category != b.category || a.components.size() != b.components.size()) return false;
  for (size_t i = 0; i < a.components.size(); ++i) {
    if (a.components[i].index() != b.components[i].index()) return false;
    const bool same = std::visit([&](const auto& x) {
      const auto& y = std::get<std::decay_t<decltype(x)>>(b.components[i]);
      // Saved by hand next to the described members, see to_json(Component).
      if (x.componentId != y.componentId) return false;
      if constexpr (requires { x.parentId; }) if (x.parentId != y.parentId) return false;
      return inspect::Same(x, y);
    }, a.components[i]);
    if (!same) return false;
  }
  return inspect::Same(a.input, b.input) && inspect::Same(a.logic, b.logic);
}

inline bool SameActors(const std::vector<ActorAsset>& a, const std::vector<ActorAsset>& b)
{
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), SameActor);
}

// What Save does with an actor. `saved` is the actor as its file was read or last written, null: never.
// Save writes what somebody changed, and what has no file yet. A file in an older format is read the same way every
// time, so it stays as it is until its actor is changed: saving a level does not rewrite the actors of a project.
enum class SaveNeed { None, Write, Unsaved };  // Write: nothing would be lost, but an explicit save writes it

inline SaveNeed NeedOfSave(const ActorAsset* saved, bool hasFile, const ActorAsset& now)
{
  if (!saved || !SameActor(*saved, now)) return SaveNeed::Unsaved;
  return hasFile ? SaveNeed::None : SaveNeed::Write;
}

}  // namespace cave
