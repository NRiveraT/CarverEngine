#pragma once
// Copies of unsaved work, kept on this computer and outside the project. They
// are written every couple of minutes, and at once when the editor has to end
// without asking. Saving a document, or closing without it on purpose, removes
// its copy. What a session leaves behind is offered when the editor starts again.

#include <engine/Documents.h>
#include <engine/reflect/Reflect.h>

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace cave {

struct RecoveryCopy {
  std::filesystem::path path;
  std::string session, kind, title;
  std::vector<std::string> files;  // as in Document
  std::filesystem::file_time_type time;

  json Data() const;  // throws when the copy is damaged
  bool Of(const std::string& file) const;  // a copy of the document saved there
  bool NewerThanFiles() const;
  std::string When() const;  // local time, "24 Dec 10:31"
};

class RecoveryStore {
public:
  // A store that was never opened does nothing. `interval` is the most work
  // (seconds of it) that a crash can take. The copies outlive the store.
  void Open(std::filesystem::path folder, double interval = 120.0);
  bool On() const { return !folder_.empty(); }

  // A few times a second, with the documents as they are. A saved one loses its
  // copy; unsaved ones are copied when Due and nothing is being dragged.
  void Update(const std::vector<Document>& documents, double now, bool settled);
  bool Due(double now) const { return since_ && now - *since_ >= interval_; }
  void WriteNow(const std::vector<Document>& documents);  // and waits for it
  void Clear();                                            // the copies of this session, and waits
  void Wait();
  // Why the last copy could not be written, or empty.
  std::string Problem() const;

  // Copies left by sessions that are over, newest first.
  std::vector<RecoveryCopy> Left();
  void Remove(const RecoveryCopy& copy);

private:
  void Match(const std::vector<Document>& documents, bool write);
  void Write(const Document& document);
  void Post(std::function<void()> job);
  void Work(std::stop_token stop);

  std::filesystem::path folder_;
  double interval_ = 120.0;
  std::optional<double> since_;  // the oldest edit without a copy
  std::string session_;
  std::shared_ptr<void> alive_;  // held while this session runs
  std::map<std::string, std::filesystem::path> copies_;  // by the document's first file
  int written_ = 0;

  std::map<std::string, size_t> texts_;  // worker only: what each copy holds, by its path
  mutable std::mutex mutex_;             // the members below
  std::condition_variable_any changed_;
  std::deque<std::function<void()>> jobs_;
  bool busy_ = false;
  std::string problem_;
  std::jthread worker_;  // last: it finishes the queue before the rest goes
};

// What a copy means to the open editor: how to apply it as unsaved edits, an
// empty function when the saved file already says the same, or nullopt when
// its document is not open here.
using Recoverer = std::function<std::optional<std::function<void()>>(const RecoveryCopy&)>;

// The work one session lost.
struct LostWork {
  struct Part {
    RecoveryCopy copy;
    std::function<void()> apply;
  };
  std::vector<Part> parts;
  std::string When() const { return parts.front().copy.When(); }
  std::vector<std::string> Titles() const;
  void Restore() const;
  void Remove(RecoveryStore& store) const;
};

// The newest session with work that is newer than its files and different from
// them. Copies that say nothing new are removed; the rest wait in the folder.
std::optional<LostWork> FindLostWork(RecoveryStore& store, const Recoverer& recover);

}  // namespace cave
