#pragma once
#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

namespace fr {

struct SelectionState {
  int primary = -1;
  int anchor = -1;
  std::unordered_set<std::string> selectedGuids;
  std::unordered_set<std::string> hiddenGuids; // Editor-only visibility
  std::unordered_set<std::string> lockedGuids; // Editor-only edit lock
  bool inspectorPinned = false;
  std::string pinnedGuid;

  void clear() {
    primary = -1;
    anchor = -1;
    selectedGuids.clear();
  }

  void clearTransient() {
    clear();
    hiddenGuids.clear();
    lockedGuids.clear();
    inspectorPinned = false;
    pinnedGuid.clear();
  }

  bool isSelected(const std::string &guid) const {
    return selectedGuids.contains(guid);
  }

  bool isHidden(const std::string &guid) const {
    return hiddenGuids.contains(guid);
  }

  bool isLocked(const std::string &guid) const {
    return lockedGuids.contains(guid);
  }

  void toggleHidden(const std::string &guid) {
    if (!hiddenGuids.erase(guid))
      hiddenGuids.insert(guid);
  }

  void toggleLocked(const std::string &guid) {
    if (!lockedGuids.erase(guid))
      lockedGuids.insert(guid);
  }

  template <typename Objects>
  void selectSingle(const Objects &objs, int idx) {
    selectedGuids.clear();
    if (idx >= 0 && idx < int(objs.size())) {
      primary = idx;
      anchor = idx;
      selectedGuids.insert(objs[idx].guid);
    } else {
      primary = -1;
      anchor = -1;
    }
  }

  template <typename Objects>
  void toggle(const Objects &objs, int idx) {
    if (idx < 0 || idx >= int(objs.size()))
      return;
    const auto &g = objs[idx].guid;
    if (selectedGuids.contains(g)) {
      selectedGuids.erase(g);
      if (primary == idx) {
        primary = -1;
        for (int i = 0; i < int(objs.size()); ++i) {
          if (selectedGuids.contains(objs[i].guid)) {
            primary = i;
            break;
          }
        }
      }
    } else {
      selectedGuids.insert(g);
      primary = idx;
      anchor = idx;
    }
  }

  template <typename Objects>
  void selectRange(const Objects &objs, const std::vector<int> &visibleOrder,
                   int idx) {
    if (idx < 0 || idx >= int(objs.size()))
      return;
    int startIdx = (anchor >= 0 && anchor < int(objs.size())) ? anchor : idx;
    auto itA = std::find(visibleOrder.begin(), visibleOrder.end(), startIdx);
    auto itB = std::find(visibleOrder.begin(), visibleOrder.end(), idx);
    if (itA == visibleOrder.end() || itB == visibleOrder.end()) {
      selectSingle(objs, idx);
      return;
    }
    if (itA > itB)
      std::swap(itA, itB);
    selectedGuids.clear();
    for (auto it = itA; it <= itB; ++it)
      selectedGuids.insert(objs[*it].guid);
    primary = idx;
  }

  template <typename Objects>
  void syncIndices(const Objects &objs) {
    if (primary >= int(objs.size()))
      primary = int(objs.size()) - 1;
    std::unordered_set<std::string> valid;
    for (const auto &o : objs)
      valid.insert(o.guid);
    for (auto it = selectedGuids.begin(); it != selectedGuids.end();) {
      if (!valid.contains(*it))
        it = selectedGuids.erase(it);
      else
        ++it;
    }
    if (primary >= 0 && primary < int(objs.size()) &&
        !selectedGuids.contains(objs[primary].guid)) {
      primary = -1;
      for (int i = 0; i < int(objs.size()); ++i) {
        if (selectedGuids.contains(objs[i].guid)) {
          primary = i;
          break;
        }
      }
    }
    if (inspectorPinned && !valid.contains(pinnedGuid)) {
      inspectorPinned = false;
      pinnedGuid.clear();
    }
  }

  template <typename Objects>
  std::vector<int> sortedIndices(const Objects &objs) const {
    std::vector<int> res;
    for (int i = 0; i < int(objs.size()); ++i)
      if (selectedGuids.contains(objs[i].guid))
        res.push_back(i);
    return res;
  }

  template <typename Objects>
  int inspectorIndex(const Objects &objs) const {
    if (inspectorPinned && !pinnedGuid.empty()) {
      for (int i = 0; i < int(objs.size()); ++i)
        if (objs[i].guid == pinnedGuid)
          return i;
    }
    return primary;
  }
};

} // namespace fr
