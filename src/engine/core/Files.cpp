#include "Files.h"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace cave {

std::optional<std::string> ReadTextFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::nullopt;
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::optional<std::vector<unsigned char>> ReadBinaryFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return std::nullopt;
  std::vector<unsigned char> data(static_cast<size_t>(f.tellg()));
  f.seekg(0);
  f.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
  return data;
}

bool WriteFileAtomic(const std::string& path, const void* data, size_t size)
{
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path target(path);
  if (target.has_parent_path()) fs::create_directories(target.parent_path(), ec);
  const fs::path temp = target.string() + ".partial";
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    f.close();
    if (!f) return false;
  }
  fs::rename(temp, target, ec);  // replaces an existing file
  return !ec;
}

bool WriteFileAtomic(const std::string& path, const std::string& text)
{
  if (auto old = ReadTextFile(path)) {
    const bool same = *old == text || (std::erase(*old, '\r'), *old == text);
    if (same) return true;
  }
  return WriteFileAtomic(path, text.data(), text.size());
}

}  // namespace cave
