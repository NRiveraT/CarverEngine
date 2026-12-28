#include "LevelFiles.h"
#include "LandStore.h"
#include "Layout.h"
#include "SharedCuts.h"
#include <engine/core/Files.h>
#include <engine/scene/Scene.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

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
  // One lock for each level. Reading or saving takes a moment, so a second Carver waits instead of giving up.
  explicit LevelGuard(const std::string& path) {
    std::error_code ignored;
    auto name = fs::weakly_canonical(path, ignored).wstring();
    if (!name.empty()) CharLowerBuffW(name.data(), DWORD(name.size()));
    uint64_t hash = 14695981039346656037ull;
    for (const wchar_t c : name) hash = (hash ^ uint64_t(c)) * 1099511628211ull;
    mutex = CreateMutexW(nullptr, FALSE, (L"Local\\CarverEngine.LevelFiles." + std::to_wstring(hash)).c_str());
    const auto result = mutex ? WaitForSingleObject(mutex, 3000) : WAIT_FAILED;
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

constexpr uint64_t hashStart = 14695981039346656037ull;
uint64_t Hash(uint64_t hash, const char* data, size_t size)
{
  for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<unsigned char>(data[i])) * 1099511628211ull;
  return hash;
}

uint64_t Signature(const std::string& path)
{
  if (!fs::exists(path)) return 0;
  if (!fs::is_regular_file(path) || fs::file_size(path) > maxDocument)
    throw std::runtime_error("Expected a level file up to 32 MiB: " + path);
  std::ifstream in(path, std::ios::binary);
  uint64_t hash = hashStart;
  char block[16384];
  while (in) {
    in.read(block, sizeof block);
    hash = Hash(hash, block, static_cast<size_t>(in.gcount()));
  }
  if (in.bad() || !in.eof()) throw std::runtime_error("Cannot read " + path);
  return hash ? hash : 1;
}

// The plan of a mountain is part of the layout. A copy lies beside the level as a text file that somebody may edit
// (LandStore.h), and a text that differs from the plan counts as such an edit when the level is opened. A save writes
// these copies after its commit. Until then its record names every text that still holds something else, with the
// signature of what it holds. So a save that stopped in between is finished later, and what it left behind is never
// read as an edit.
uint64_t TextSignature(const std::string& text)
{
  const auto hash = Hash(hashStart, text.data(), text.size());
  return hash ? hash : 1;
}

// The mountains whose text files a save of this level writes: those that lie beside it under its name. A mountain
// that still names the files of another level never has them written from here.
bool OwnText(const std::string& scene, const Shape& shape)
{
  const auto& r = shape.terrain.relief;
  return !r.plan.empty() && !r.land.empty() && LandStore::Beside(scene, r.land);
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
    // A legacy scene without terrain is an authored level too. Only a fresh
    // startup with neither document gets the sample cave.
    layout = startup && !present[0] ? MakeSpikeLayout() : NewWorld();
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
  // A finished save leaves a record of some 200 bytes. One that stopped also lists its unwritten texts, a few bytes for
  // each mountain, so it stays smaller than the layout that holds their plans.
  static constexpr size_t maxSize = maxDocument;
  int slot = 0;
  Signatures before{}, after{}, older{};
  // Mountain texts that the save of `after` still has to write: the id of the shape and the signature of what its
  // text file held when the save began. Empty and left out of the file once they are written.
  std::vector<std::array<uint64_t, 2>> texts;
  static Record Read(const std::string& path) {
    if (fs::file_size(path) > maxSize) throw std::runtime_error("Invalid recovery record: " + path);
    const auto text = ReadTextFile(path);
    if (!text) throw std::runtime_error("Cannot read " + path);
    auto data = json::parse(*text);
    Record result{data.at("slot").get<int>(), data.at("before").get<Signatures>(), data.at("after").get<Signatures>()};
    result.older = data.value("older", Signatures{});
    result.texts = data.value("texts", decltype(texts){});
    if (data.at("version") != 1 || (result.slot != 0 && result.slot != 1) || !result.after[0] || !result.after[1])
      throw std::runtime_error("Invalid recovery record: " + path);
    return result;
  }
  void Write(const std::string& path) const {
    json data{{"version", 1}, {"slot", slot}, {"before", before}, {"after", after}, {"older", older}};
    if (!texts.empty()) data["texts"] = texts;
    const auto text = data.dump();
    // Never write a record that Read refuses: the level could not be saved again.
    if (text.size() > maxSize || !WriteFileAtomic(path, text)) throw std::runtime_error("Cannot prepare recovery: " + path);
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

// Brings the plans of the opened level and their text files together. A text that somebody changed since the level
// was saved replaces its plan. A text that the save of these very level files did not get to is written now.
std::string SettleTexts(const Transaction& tx, const Signatures& primary, Layout& layout)
{
  Record record;
  bool unfinished = false;
  try {
    if (fs::exists(tx.index)) {
      record = Record::Read(tx.index);
      unfinished = !record.texts.empty() && record.after == primary;
    }
  } catch (const std::exception&) {}  // a record that cannot be read promises nothing
  std::string wrong;
  bool finished = true;
  for (auto& shape : layout.shapes) {
    auto& r = shape.terrain.relief;
    const auto left = unfinished && OwnText(tx.files[0], shape)
        ? std::find_if(record.texts.begin(), record.texts.end(), [&](const auto& text) { return text[0] == shape.id; })
        : record.texts.end();
    if (left != record.texts.end())
      if (const auto text = ReadTextFile(LandStore::TextFile(r)); text && TextSignature(*text) == (*left)[1]) {
        std::string error;
        finished &= LandStore::SaveText(r, error);  // if it cannot be written now, a later load or save does it
        continue;
      }
    if (const auto issue = LandStore::ReadText(r); !issue.empty()) wrong = issue;
  }
  if (unfinished && finished) {
    record.texts.clear();
    try { record.Write(tx.index); } catch (const std::exception&) {}  // the next Load or Save tidies it
  }
  return wrong;
}

constexpr const char* unreadable = "The saved files of this level cannot be read. Use Save As to keep your work. ";

// Reads the two files of a level. With `backups`, a level whose own files cannot be read is opened from its last
// backup. Without, nothing is read then.
bool ReadLevel(const Paths& files, Scene& sceneOut, Layout& layoutOut, std::string& message, bool startup, bool backups)
{
  message.clear();
  try {
    LevelGuard guard(files[0]);
    Transaction tx{files};
    Scene next;
    Layout terrain;
    Signatures primary{};
    bool backup = false;
    try {
      if (tx.Recover()) message = "Restored the last complete level after an interrupted save.";
      primary = tx.Primary();
      Decode(tx.files, primary, next, terrain, startup);
    } catch (const std::exception& error) {
      if (!backups) throw std::runtime_error(std::string(unreadable) + error.what());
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
      backup = true;
      // What to do comes first: a status bar shows the beginning of a long message.
      message = std::string("Opened the previous backup of this level. Use Save As to keep it. ") + error.what();
    }
    // A backup is a whole save of its own, with the plans of its mountains. The text files beside the level belong to
    // a later save, so they are neither read nor written here.
    if (!backup)
      if (const auto wrong = SettleTexts(tx, primary, terrain); !wrong.empty()) message += (message.empty() ? "" : " ") + wrong;
    SettleOrder(next, terrain);
    ShareCuts(next, terrain);
    sceneOut = std::move(next);
    layoutOut = std::move(terrain);
    return true;
  } catch (const std::exception& e) {
    message = e.what();
    return false;
  }
}
} // namespace

bool LevelFiles::Load(Scene& sceneOut, Layout& layoutOut, std::string& message, bool startup) const
{
  return ReadLevel({scene, layout}, sceneOut, layoutOut, message, startup, true);
}

bool LevelFiles::Reload(Layout& layoutOut, std::string& message) const
{
  Scene unused;
  return ReadLevel({scene, layout}, unused, layoutOut, message, false, false);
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
    try {
      Validate(tx.files, record.before);
    } catch (const std::exception& damaged) {
      // They stay as they are, for whoever can repair them, and no backup is replaced by a copy of them.
      throw std::runtime_error(std::string(unreadable) + damaged.what());
    }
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
    for (const auto& shape : terrain.shapes)
      if (const auto& r = shape.terrain.relief; OwnText(scene, shape))
        if (const auto text = ReadTextFile(LandStore::TextFile(r)); text && *text != r.plan)
          record.texts.push_back({shape.id, TextSignature(*text)});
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
    // The level is saved. The texts of its mountains follow, and then the record says that none is left.
    for (const auto& shape : terrain.shapes)
      if (std::string wrong; OwnText(scene, shape) && !LandStore::SaveText(shape.terrain.relief, wrong) && error.empty())
        error = wrong;
    if (!error.empty()) return false;
    if (!record.texts.empty()) {
      record.texts.clear();
      try { record.Write(tx.index); } catch (const std::exception&) {}  // all is saved: the next Load or Save tidies it
    }
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
}
} // namespace cave::carver
