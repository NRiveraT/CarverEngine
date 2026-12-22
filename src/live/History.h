#pragma once
// A tool retains one serialized document and reversible edits. Common bytes
// (even inside a UTF-8 code point) are shared. Parse only complete documents.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <utility>

namespace cave {

class SnapshotHistory {
  struct Change {
    size_t at;
    std::string removed, inserted;
    size_t Bytes() const { return sizeof(Change)+removed.capacity()+inserted.capacity(); }
  };

public:
  explicit SnapshotHistory(size_t limit = 256, size_t bytes = 64u*1024*1024)
      : limit_(limit), budget_(bytes) {}

  void Reset(const nlohmann::json& state)
  {
    std::string text=state.dump();
    changes_.clear();
    index_=bytes_=0;
    Fit(text);
    current_.swap(text);
  }

  bool Commit(const nlohmann::json& state)
  {
    auto text=state.dump();
    if (text==current_) return false;
    Fit(text);
    if (current_.empty() && text.empty()) return false;
    if (current_.empty() || text.empty()) {
      changes_.clear();
      index_=bytes_=0;
      current_.swap(text);
      return true;
    }

    const auto common=std::min(current_.size(),text.size());
    size_t begin=0, tail=0;
    while (begin<common && current_[begin]==text[begin]) ++begin;
    while (tail<common-begin && current_[current_.size()-1-tail]==text[text.size()-1-tail]) ++tail;
    const auto erase=current_.size()-begin-tail, insert=text.size()-begin-tail;
    while (changes_.size()>index_) {
      bytes_-=changes_.back().Bytes()+changes_.back().removed.size();
      changes_.pop_back();
    }
    // For any undo point, the current document can grow by at most the
    // sum of removed bytes. Reserve that space too, even after a large delete.
    if (text.size()+2*erase+insert+sizeof(Change)<=budget_ && limit_>1) {
      Change delta{begin,current_.substr(begin,erase),text.substr(begin,insert)};
      bytes_+=delta.Bytes()+erase;
      changes_.push_back(std::move(delta));
    } else {
      changes_.clear();
      bytes_=0;
    }
    while (!changes_.empty() && (changes_.size()>=limit_ || text.capacity()+bytes_>budget_)) {
      bytes_-=changes_.front().Bytes()+changes_.front().removed.size();
      changes_.pop_front();
    }
    index_=changes_.size();
    current_.swap(text);
    return true;
  }

  size_t UndoCount() const { return index_; }
  bool CanUndo() const { return index_!=0; }
  bool CanRedo() const { return index_<changes_.size(); }
  nlohmann::json Undo() { return CanUndo()?Apply(false):Current(); }
  nlohmann::json Redo() { return CanRedo()?Apply(true):Current(); }

private:
  // dump() may return a string with spare capacity far beyond its size.
  void Fit(std::string& text) const {
    if (text.capacity()<=budget_) return;
    if (text.size()<=budget_) std::string(text.data(),text.size()).swap(text);
    if (text.capacity()>budget_) std::string{}.swap(text);
  }
  nlohmann::json Current() const {
    return current_.empty()?nlohmann::json{}:nlohmann::json::parse(current_);
  }
  nlohmann::json Apply(bool forward)
  {
    const auto& edit=changes_[forward?index_:index_-1];
    const auto& drop=forward?edit.removed:edit.inserted;
    const auto& add=forward?edit.inserted:edit.removed;
    std::string next;
    next.reserve(current_.size()-drop.size()+add.size());
    next.append(current_,0,edit.at);
    next.append(add);
    next.append(current_,edit.at+drop.size(),std::string::npos);
    auto result=nlohmann::json::parse(next);
    current_.swap(next);
    if (forward) ++index_;
    else --index_;
    return result;
  }

  std::deque<Change> changes_;
  std::string current_;
  size_t index_=0, bytes_=0;
  size_t limit_, budget_;
};

}  // namespace cave
