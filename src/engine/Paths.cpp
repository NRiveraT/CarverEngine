#include <engine/Paths.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <memory>
#include <string_view>
#include <system_error>

namespace cave {

namespace fs = std::filesystem;

fs::path FindProjectRoot(const fs::path& start)
{
  std::error_code ec;
  fs::path dir = fs::absolute(start, ec);
  if (ec) return {};
  for (;;) {
    if (fs::is_regular_file(dir / "CMakeLists.txt", ec) && fs::is_directory(dir / "levels", ec)) return dir;
    const fs::path parent = dir.parent_path();
    if (parent.empty() || parent == dir) return {};
    dir = parent;
  }
}

std::string ResolveLevelPath(const std::string& path, const fs::path& root)
{
  std::error_code ec;
  fs::path p = fs::path(path);
  if (p.is_relative()) p = root.empty() ? fs::absolute(p, ec) : root / p;
  return p.lexically_normal().string();
}

fs::path ProjectRoot()
{
  if (const char* base = SDL_GetBasePath()) {
    const fs::path root = FindProjectRoot(fs::path(base));
    if (!root.empty()) return root;
  }
#ifdef CAVE_SOURCE_DIR
  const fs::path root = FindProjectRoot(fs::path(CAVE_SOURCE_DIR));
  if (!root.empty()) return root;
#endif
  return {};
}

fs::path LocalDataFolder()
{
  // SDL hands out UTF-8 whatever the code page.
  const auto path = [](std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); };
#ifdef _WIN32
  // Not SDL's folder, which roams with the user's profile to other machines.
  if (const char* local = SDL_getenv("LOCALAPPDATA"); local && *local) return path(local) / "CarverEngine";
#endif
  const std::unique_ptr<char, decltype(&SDL_free)> folder(SDL_GetPrefPath("CarverEngine", "CarverEngine"), SDL_free);
  return folder ? path(folder.get()) : fs::path{};
}

}  // namespace cave
