#pragma once
#include <string>

namespace cave {
struct Scene;
namespace carver {
struct Layout;

// The two standard JSON files remain independently readable. Only publish
// in-memory state after both documents have passed their normal loaders.
// The text files of the level's mountains (LandStore.h) belong to the same save: Save writes them after the two
// files, and Load reads a text as somebody's edit only when it lies beside the very save that was opened.
struct LevelFiles {
  std::string scene, layout;

  // A successful recovery returns a nonempty message for the editor. A level opened from its backup keeps the
  // mountain plans of that backup.
  bool Load(Scene&, Layout&, std::string& message, bool startup = false) const;
  // Reads the layout again for a level that is open, from the level's own two files only. A backup holds an earlier
  // save and does not belong to the scene that is open, so nothing is taken from one: false, and `message` says why.
  bool Reload(Layout&, std::string& message) const;
  // False with the two files saved when a mountain text could not be written: the next Load or Save finishes it.
  bool Save(const Scene&, const Layout&, std::string& error, bool createOnly = false) const;
};
} // namespace carver
} // namespace cave
