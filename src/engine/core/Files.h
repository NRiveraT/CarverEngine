#pragma once
#include <optional>
#include <string>
#include <vector>

namespace cave {

std::optional<std::string> ReadTextFile(const std::string& path);
std::optional<std::vector<unsigned char>> ReadBinaryFile(const std::string& path);

// Writes to <path>.partial, then renames over <path>: a crash mid-write never
// leaves a half-written file behind.
bool WriteFileAtomic(const std::string& path, const void* data, size_t size);
inline bool WriteFileAtomic(const std::string& path, const std::string& text)
{
  return WriteFileAtomic(path, text.data(), text.size());
}

}  // namespace cave
