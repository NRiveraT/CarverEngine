#pragma once
// Undo/redo as whole-document snapshots. After an edit settles (no widget or
// gizmo held), the document's JSON is compared with the last snapshot and
// recorded if different. Documents are small, so this is cheap and needs no
// command per edit type.

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace cave {

class SnapshotHistory {
public:
  explicit SnapshotHistory(size_t limit = 256) : limit_(limit) {}

  void Reset(const nlohmann::json& state)
  {
    states_.assign(1, state.dump());
    index_ = 0;
  }

  // Records the state if it differs from the current snapshot.
  bool Commit(const nlohmann::json& state)
  {
    std::string text = state.dump();
    if (!states_.empty() && states_[index_] == text) return false;
    states_.resize(states_.empty() ? 0 : index_ + 1);  // drop the redo branch
    states_.push_back(std::move(text));
    // A combined level can be larger than an individual tool document.
    size_t bytes=0;
    for (const auto& snapshot:states_) bytes+=snapshot.size();
    while (states_.size()>1 && (states_.size()>limit_ || bytes>64u*1024*1024)) {
      bytes-=states_.front().size();
      states_.erase(states_.begin());
    }
    index_ = states_.size() - 1;
    return true;
  }

  bool CanUndo() const { return index_ > 0; }
  bool CanRedo() const { return index_ + 1 < states_.size(); }
  nlohmann::json Undo() { return nlohmann::json::parse(states_[CanUndo() ? --index_ : index_]); }
  nlohmann::json Redo() { return nlohmann::json::parse(states_[CanRedo() ? ++index_ : index_]); }

private:
  std::vector<std::string> states_;
  size_t index_ = 0;
  size_t limit_;
};

}  // namespace cave
