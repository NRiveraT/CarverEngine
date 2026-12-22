#pragma once
#include <string>

namespace cave {
struct Scene;
namespace carver {
struct Layout;

// The two standard JSON files remain independently readable. Only publish
// in-memory state after both documents have passed their normal loaders.
struct LevelFiles {
  std::string scene, layout;

  // A successful recovery returns a nonempty message for the editor.
  bool Load(Scene&, Layout&, std::string& message, bool startup = false) const;
  bool Save(const Scene&, const Layout&, std::string& error, bool createOnly = false) const;
};
} // namespace carver
} // namespace cave
