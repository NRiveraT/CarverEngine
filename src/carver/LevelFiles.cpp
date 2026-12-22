#include "LevelFiles.h"
#include "Layout.h"
#include <engine/core/Files.h>
#include <engine/scene/Scene.h>
#include <array>
#include <cstdint>
#include <utility>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace cave::carver {
namespace {
namespace fs = std::filesystem;

// Another editor must never interpret an in-progress publication as a crash.
struct LevelGuard {
#ifdef _WIN32
  HANDLE mutex = nullptr;
  explicit LevelGuard(const std::string&) {
    mutex = CreateMutexW(nullptr, FALSE, L"Local\\CarverEngine.LevelFiles");
    const auto result = mutex ? WaitForSingleObject(mutex, 0) : WAIT_FAILED;
    if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) {
      if (mutex) CloseHandle(mutex);
      throw std::runtime_error("Level files are busy. Try again.");
    }
  }
  ~LevelGuard() { ReleaseMutex(mutex); CloseHandle(mutex); }
#else
  int fd = -1;
  explicit LevelGuard(const std::string& path) {
    auto dir = fs::path(path).parent_path();
    fd = open(dir.empty() ? "." : dir.c_str(), O_RDONLY);
    if (fd == -1 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
      if (fd != -1) close(fd);
      throw std::runtime_error("Level files are busy. Try again.");
    }
  }
  ~LevelGuard() { close(fd); }
#endif
};

// Limit each JSON input before parsing, and checksum copies with fixed scratch.
// A zero signature denotes an absent file, including legacy scene-only levels.
constexpr size_t maxDocument = 32u * 1024 * 1024;
using Paths = std::array<std::string, 2>;
using Signatures = std::array<uint64_t, 2>;

uint64_t Signature(const std::string& path)
{
  if (!fs::exists(path)) return 0;
  if (!fs::is_regular_file(path) || fs::file_size(path) > maxDocument)
    throw std::runtime_error("Expected a level file up to 32 MiB: " + path);
  std::ifstream in(path, std::ios::binary);
  uint64_t hash = 14695981039346656037ull;
  char block[16384];
  while (in) {
    in.read(block, sizeof block);
    for (std::streamsize i = 0; i < in.gcount(); ++i)
      hash = (hash ^ static_cast<unsigned char>(block[i])) * 1099511628211ull;
  }
  if (in.bad() || !in.eof()) throw std::runtime_error("Cannot read " + path);
  return hash ? hash : 1;
}

Signatures Inspect(const Paths& files)
{
  return {Signature(files[0]), Signature(files[1])};
}

void Decode(const Paths& files, Signatures present, Scene& scene, Layout& layout, bool startup)
{
  std::string error;
  if (!present[0]) {
    if (!startup) throw std::runtime_error("Missing scene: " + files[0]);
    scene = MakeDefaultScene();
  } else if (!LoadScene(files[0], scene, &error)) {
    throw std::runtime_error("Cannot load " + files[0] + ": " + error);
  }
  if (!present[1]) {
    layout = startup ? MakeSpikeLayout() : NewWorld();
  } else if (!LoadLayout(files[1], layout, &error)) {
    throw std::runtime_error("Cannot load " + files[1] + ": " + error);
  }
}

void Validate(const Paths& files, Signatures present)
{
  if (present == Signatures{}) return;
  Scene scene;
  Layout layout;
  Decode(files, present, scene, layout, true);
}

// Alternating backup slots leave the last committed backup intact while
// preparing a new one. The only commit point is pending -> index. No paths
// are read from disk, so a broken journal cannot redirect file operations.
struct Record {
  int slot = 0;
  Signatures before{}, after{}, older{};
  static Record Read(const std::string& path) {
    if (fs::file_size(path) > 1024) throw std::runtime_error("Invalid recovery record: " + path);
    const auto text = ReadTextFile(path);
    if (!text) throw std::runtime_error("Cannot read " + path);
    auto data = json::parse(*text);
    Record result{data.at("slot").get<int>(), data.at("before").get<Signatures>(), data.at("after").get<Signatures>()};
    result.older = data.value("older", Signatures{});
    if (data.at("version") != 1 || (result.slot != 0 && result.slot != 1) || !result.after[0] || !result.after[1])
      throw std::runtime_error("Invalid recovery record: " + path);
    return result;
  }
  void Write(const std::string& path) const {
    json data{{"version", 1}, {"slot", slot}, {"before", before}, {"after", after}, {"older", older}};
    if (!WriteFileAtomic(path, data.dump())) throw std::runtime_error("Cannot prepare recovery: " + path);
  }
};

struct Transaction {
  Paths files;
  std::string pending = files[0] + ".recovery-pending.json";
  std::string index = files[0] + ".recovery-index.json";

  Paths Backups(int slot) const {
    const char* suffix = slot ? ".recovery-b.json" : ".recovery-a.json";
    return {files[0] + suffix, files[1] + suffix};
  }
  Paths Staged() const { return {files[0] + ".partial", files[1] + ".partial"}; }

  bool Recover() const {
    if (!fs::exists(pending)) return false;
    const auto record = Record::Read(pending);
    const auto backup = Backups(record.slot);
    if (Inspect(backup) != record.before) throw std::runtime_error("Recovery copies are damaged. Original files preserved.");
    const auto current = Inspect(files);
    for (int i = 0; i < 2; ++i)
      if (current[i] != record.before[i] && current[i] != record.after[i])
        throw std::runtime_error("Level changed outside the interrupted save. Original files preserved.");
    // Repeatable after a second interruption, including partial creation.
    for (int i = 0; i < 2; ++i) {
      if (current[i] == record.before[i]) continue;
      if (!record.before[i]) fs::remove(files[i]);
      else {
        fs::copy_file(backup[i], Staged()[i], fs::copy_options::overwrite_existing);
        fs::rename(Staged()[i], files[i]);
      }
    }
    if (Inspect(files) != record.before)
      throw std::runtime_error("Cannot restore the previous level. Recovery copies preserved.");
    fs::remove(pending);
    return true;
  }

  Signatures Primary() const {
    auto current = Inspect(files);
    // Once a pair has been committed, a lost side must not become a default
    // scene or spike layout. Legacy levels with no index can be single files.
    if ((!current[0] || !current[1]) && fs::exists(index))
      throw std::runtime_error("A saved level file is missing.");
    return current;
  }
};
} // namespace

bool LevelFiles::Load(Scene& sceneOut, Layout& layoutOut, std::string& message, bool startup) const
{
  message.clear();
  try {
    LevelGuard guard(scene);
    Transaction tx{{scene, layout}};
    Scene next;
    Layout terrain;
    try {
      if (tx.Recover()) message = "Restored the last complete level after an interrupted save.";
      Decode(tx.files, tx.Primary(), next, terrain, startup);
    } catch (const std::exception& error) {
      if (!fs::exists(tx.index)) throw;
      const auto record = Record::Read(tx.index);
      bool found = false;
      for (int i = 0; i < 2; ++i) {
        const auto backup = tx.Backups(record.slot ^ i);
        const auto expected = i ? record.older : record.before;
        if (!expected[0]) continue;
        try {
          if (Inspect(backup) != expected) continue;
          Decode(backup, expected, next, terrain, startup);
          found = true;
          break;
        } catch (const std::exception&) { continue; }
      }
      if (!found) throw;
      message = std::string(error.what()) + " Opened the previous backup. Use Save As to keep it.";
    }
    sceneOut = std::move(next);
    layoutOut = std::move(terrain);
    return true;
  } catch (const std::exception& e) {
    message = e.what();
    return false;
  }
}

bool LevelFiles::Save(const Scene& data, const Layout& terrain, std::string& error, bool createOnly) const
{
  error.clear();
  try {
    if (scene.empty() || layout.empty() || scene == layout) throw std::runtime_error("Invalid level paths.");
    const auto folder = fs::path(scene).parent_path();
    if (!folder.empty()) fs::create_directories(folder);
    LevelGuard guard(scene);
    Transaction tx{{scene, layout}};
    tx.Recover();
    Record record;
    record.before = tx.Primary();
    if (createOnly && record.before != Signatures{})
      throw std::runtime_error("That level already exists. Choose another name.");
    Validate(tx.files, record.before);
    if (fs::exists(tx.index)) {
      const auto previous = Record::Read(tx.index);
      record.slot = 1 - previous.slot;
      record.older = previous.before;
    }
    const auto stage = tx.Staged();
    if (!SaveScene(stage[0], data, &error) || !SaveLayout(stage[1], terrain, &error)) return false;
    record.after = Inspect(stage);
    if (!record.after[0] || !record.after[1]) throw std::runtime_error("Missing staged level file.");
    Validate(stage, record.after);
    const auto backup = tx.Backups(record.slot);
    for (int i = 0; i < 2; ++i) {
      if (record.before[i]) fs::copy_file(tx.files[i], backup[i], fs::copy_options::overwrite_existing);
      else if (fs::is_regular_file(backup[i])) fs::remove(backup[i]);
    }
    if (Inspect(backup) != record.before || Inspect(tx.files) != record.before)
      throw std::runtime_error("Level changed while saving. Try again.");
    record.Write(tx.pending);
    try {
      // Publish the scene last so new levels appear only once both files exist.
      fs::rename(stage[1], layout);
      fs::rename(stage[0], scene);
      fs::rename(tx.pending, tx.index);
    } catch (...) {
      tx.Recover();
      throw;
    }
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
}
} // namespace cave::carver
