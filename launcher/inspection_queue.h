#pragma once
#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace cave::launcher {
// Owned by the UI thread. A worker only receives the single index returned
// by Take(). Consult the live selection at each handoff, not a history of clicks.
class InspectionQueue {
 public:
  explicit InspectionQueue(size_t count):pending_(count,true) {}
  void RefreshAll() {std::fill(pending_.begin(),pending_.end(),true);}
  void RefreshOne(size_t index) {pending_.at(index)=true;}
  bool Active() const {return active_.has_value();}
  bool Pending(size_t index) const {return active_==index || pending_.at(index);}
  std::optional<size_t> Take(size_t selected) {
    if(active_)return {};
    if(selected<pending_.size() && pending_[selected])active_=selected;
    else {
      const auto next=std::find(pending_.begin(),pending_.end(),true);
      if(next==pending_.end())return {};
      active_=size_t(next-pending_.begin());
    }
    pending_[*active_]=false;
    return active_;
  }
  std::optional<size_t> Finish() {
    auto index=active_;
    active_.reset();
    // A data/config change during this check queued a replacement.
    if(index && pending_[*index])return {};
    return index;
  }
 private:
  std::vector<bool> pending_;
  std::optional<size_t> active_;
};
}
