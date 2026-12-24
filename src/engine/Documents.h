#pragma once
// The work the editor has open. Every tool layer lists what its files do not
// hold yet (ToolLayer::Documents). Save, the question before something would
// drop work, the status bar and the recovery copies all read that one list.

#include <algorithm>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cave {

struct Document {
  // Copying a document for recovery: the call copies it on the main thread,
  // and the function it returns writes that copy as JSON on another one.
  using Pack = std::function<std::string()>;

  std::string kind;                   // "level", "player", "actor", "board", "fragment", "event"
  std::string title;                  // for people: "Level Sponza"
  std::vector<std::string> files;     // where it is saved. The first one identifies it
  bool unsaved;                       // closing would lose something. False: only an explicit save writes it
  std::function<std::string()> save;  // an error, or empty
  std::function<Pack()> copy;

  // Every part is needed: one left out would be work that cannot be saved or recovered.
  Document(std::string kind, std::string title, std::vector<std::string> files, bool unsaved,
           std::function<std::string()> save, std::function<Pack()> copy)
      : kind(std::move(kind)), title(std::move(title)), files(std::move(files)), unsaved(unsaved),
        save(std::move(save)), copy(std::move(copy)) {}
};

using DocumentList = std::function<std::vector<Document>()>;
using DocumentFilter = std::function<bool(const Document&)>;

inline std::vector<std::string> UnsavedTitles(const std::vector<Document>& documents, const DocumentFilter& wanted = {})
{
  std::vector<std::string> titles;
  for (const Document& d : documents)
    if (d.unsaved && (!wanted || wanted(d))) titles.push_back(d.title);
  return titles;
}

// "Level Sponza, Player, Actor Door and 2 more"
inline std::string NameList(const std::vector<std::string>& names)
{
  constexpr size_t most = 3;
  const size_t shown = names.size() > most ? most : names.size();
  std::string text;
  for (size_t i = 0; i < shown; ++i) text += (!i ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
  if (names.size() > shown) text += " and " + std::to_string(names.size() - shown) + " more";
  return text;
}

struct SaveReport {
  std::vector<std::string> saved;   // titles
  std::vector<std::string> failed;  // a title and why
  bool Done() const { return failed.empty(); }
  std::string Text() const
  {
    std::string text = saved.empty() ? "" : "Saved " + NameList(saved);
    for (const std::string& f : failed) text += (text.empty() ? "Not saved: " : ". Not saved: ") + f;
    return text.empty() ? "Nothing to save" : text;
  }
};

// Saves every listed document. Saving one can change another (an event updates
// the actors that use it), so the list is read again until it holds no unsaved
// work. What a save leaves unsaved is reported, never passed over.
inline SaveReport SaveDocuments(const DocumentList& list, const DocumentFilter& wanted = {})
{
  constexpr int most = 3;  // saves of one document
  SaveReport report;
  std::map<std::string, int> tries;  // by file. Above most: given up
  for (bool again = true; again;) {
    again = false;
    for (const Document& d : list()) {
      int& n = tries[d.files.front()];
      if (n > most || (n && !d.unsaved) || (wanted && !wanted(d))) continue;
      std::string error = n == most ? "It changed again while it was saved." : "";
      try {
        if (error.empty()) error = d.save();
      } catch (const std::exception& e) {
        error = e.what()[0] ? e.what() : "Unknown error.";
      }
      if (!error.empty()) {
        report.failed.push_back(d.title + ": " + error);
        std::erase(report.saved, d.title);
        n = most + 1;
        continue;
      }
      if (!n++) report.saved.push_back(d.title);
      again = true;
    }
  }
  return report;
}

// Something that would drop unsaved work: closing, or replacing the open level.
struct Leaving {
  std::string before;        // "Save changes before <opening Roost>?"
  std::string verb;          // "Save and <open>"
  DocumentFilter drops;      // the documents it would drop. Empty: all
  std::function<void()> go;  // runs once nothing unsaved is at stake, or the user gave it up
};

// The one question asked before unsaved work would be dropped.
class LeaveQuestion {
public:
  enum class Reply { None, Save, Drop, Cancel };

  // A later request replaces an open one: closing wins over opening a level.
  void Ask(Leaving leaving)
  {
    leaving_ = std::make_unique<Leaving>(std::move(leaving));
    reply_ = Reply::None;
    unsaved_.clear();
    failures_.clear();
  }
  bool Open() const { return leaving_ != nullptr; }
  // Open, and there is unsaved work: the user has to answer.
  bool Waiting() const { return leaving_ && !unsaved_.empty(); }
  const Leaving& What() const { return *leaving_; }
  const std::vector<std::string>& Unsaved() const { return unsaved_; }
  const std::vector<std::string>& Failures() const { return failures_; }
  void Answer(Reply reply) { reply_ = reply; }

  // Once a frame, between edits.
  void Step(const DocumentList& list)
  {
    if (!leaving_) return;
    const Reply reply = std::exchange(reply_, Reply::None);
    if (reply == Reply::Cancel) {
      leaving_.reset();
      return;
    }
    const auto dropped = [this](const Document& d) { return d.unsaved && (!leaving_->drops || leaving_->drops(d)); };
    if (reply == Reply::Save) failures_ = SaveDocuments(list, dropped).failed;
    unsaved_ = UnsavedTitles(list(), leaving_->drops);
    if (!unsaved_.empty() && reply != Reply::Drop) return;
    const auto go = std::move(leaving_->go);
    leaving_.reset();
    go();
  }

private:
  std::unique_ptr<Leaving> leaving_;
  Reply reply_ = Reply::None;
  std::vector<std::string> unsaved_, failures_;
};

}  // namespace cave
