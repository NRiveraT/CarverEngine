#pragma once
// Where level files live. A relative level path is relative to the project
// root (the folder with CMakeLists.txt and levels/), never to the current
// directory: Cave.exe started from build/<cfg>/bin (double-click, a shortcut)
// must still open and save the real levels/.

#include <filesystem>
#include <string>

namespace cave {

// Walks up from `start` to the first folder holding both CMakeLists.txt and
// levels/. Empty if there is none.
std::filesystem::path FindProjectRoot(const std::filesystem::path& start);

// An absolute path stays as it is; a relative one is taken from `root` (or
// from the current directory when root is empty). The result is absolute and
// normalised.
std::string ResolveLevelPath(const std::string& path, const std::filesystem::path& root);

// The project root for this run: from the executable's folder, then the
// source folder the build was configured from (CAVE_SOURCE_DIR), else empty.
std::filesystem::path ProjectRoot();

// Where this computer keeps what belongs to no project: render settings and
// copies of unsaved work. Empty when the system names no such folder.
std::filesystem::path LocalDataFolder();

}  // namespace cave
