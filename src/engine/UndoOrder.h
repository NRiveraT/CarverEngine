#pragma once
// One undo order across tools (as in Unreal: a single transaction list).
// Each tool keeps its own snapshot history; this only remembers which tool
// made each step, so Ctrl+Z undoes the most recent edit wherever it was made,
// whatever panel has the focus.

#include <algorithm>
#include <string>
#include <vector>

namespace cave {

class ToolLayer;

class UndoOrder {
public:
  struct Step {
    ToolLayer* owner = nullptr;
    std::string label;  // "World Settings", "Cave edit", ...
  };

  // A new step by `owner`: what could be redone is gone (in every tool).
  void Record(ToolLayer* owner, std::string label, size_t retained = kLimit)
  {
    undo_.push_back({owner, std::move(label)});
    redo_.clear();
    // A tool may have discarded edits to stay within its byte budget.
    // Remove only that owner's oldest entries, preserving mixed tool order.
    size_t count=0;
    for (const auto& step:undo_) if (step.owner==owner) ++count;
    if (count>retained) {
      auto excess=count-retained;
      std::erase_if(undo_,[&](const Step& step) {
        if (step.owner!=owner || !excess) return false;
        --excess;
        return true;
      });
    }
    if (undo_.size() > kLimit) undo_.erase(undo_.begin());
  }
  // The owner's history was reset (reload): its steps can't be undone.
  void Forget(const ToolLayer* owner)
  {
    std::erase_if(undo_, [&](const Step& s) { return s.owner == owner; });
    std::erase_if(redo_, [&](const Step& s) { return s.owner == owner; });
  }
  void Clear()
  {
    undo_.clear();
    redo_.clear();
  }

  const Step* NextUndo() const { return undo_.empty() ? nullptr : &undo_.back(); }
  const Step* NextRedo() const { return redo_.empty() ? nullptr : &redo_.back(); }
  Step PopUndo()
  {
    Step s = undo_.back();
    undo_.pop_back();
    redo_.push_back(s);
    return s;
  }
  Step PopRedo()
  {
    Step s = redo_.back();
    redo_.pop_back();
    undo_.push_back(s);
    return s;
  }

private:
  static constexpr size_t kLimit = 512;
  std::vector<Step> undo_, redo_;
};

}  // namespace cave
