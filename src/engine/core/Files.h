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
// A file that already says the same, whatever its line ends, stays as it is: opening a level must not touch sources.
bool WriteFileAtomic(const std::string& path, const std::string& text);

}  // namespace cave
