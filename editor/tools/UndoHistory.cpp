#include "UndoHistory.hpp"
#include <algorithm>
#include <cstring>

namespace fr {

Object UndoHistory::stripMeshes(const Object &o) {
  Object copy = o;
  copy.meshes.clear();
  return copy;
}

size_t UndoHistory::estimateBytes(const Object &o) {
  size_t b = sizeof(Object) + o.name.size() + o.tag.size() + o.guid.size() +
             o.parentGuid.size() + o.source.native().size() * sizeof(wchar_t) +
             o.script.native().size() * sizeof(wchar_t);
  for (const auto &[k, v] : o.parameters)
    b += k.size() + sizeof(double) + 32;
  for (const auto &[k, v] : o.extensions)
    b += k.size() + 32 + v.estimateBytes();
  b += o.animConfig.ikConstraints.size() * sizeof(IKConstraintDesc);
  b += o.animConfig.sockets.size() * sizeof(SocketConfig);
  b += o.animConfig.events.size() * sizeof(AnimationEvent);
  return b;
}

size_t UndoHistory::estimateActionBytes(const UndoAction &a) {
  size_t b = sizeof(UndoAction) + a.label.size() + a.mergeKey.size();
  for (const auto &e : a.entries)
    b += sizeof(e) + e.guid.size() + estimateBytes(e.before) +
         estimateBytes(e.after);
  return b;
}

bool UndoHistory::objectsEqual(const Object &a, const Object &b) {
  return a.guid == b.guid && a.parentGuid == b.parentGuid && a.name == b.name &&
         a.tag == b.tag && a.trigger == b.trigger && a.source == b.source &&
         a.script == b.script && a.parameters == b.parameters &&
         a.pos == b.pos && a.angles == b.angles && a.scale == b.scale &&
         a.animation.current.clip == b.animation.current.clip &&
         a.animation.current.loop == b.animation.current.loop &&
         a.animation.speed == b.animation.speed &&
         a.animConfig == b.animConfig &&
         a.spin == b.spin && a.enabled == b.enabled && a.light == b.light &&
         a.color == b.color && a.power == b.power && a.radius == b.radius &&
         a.lightType == b.lightType && a.innerCone == b.innerCone &&
         a.outerCone == b.outerCone && a.castShadows == b.castShadows &&
         a.body == b.body && a.collider == b.collider &&
         a.compoundShapes == b.compoundShapes &&
         a.size == b.size && a.offset == b.offset &&
         a.mass == b.mass && a.speed == b.speed && a.jump == b.jump &&
         a.height == b.height && a.width == b.width && a.follow == b.follow &&
         a.extensions == b.extensions;
}

void UndoHistory::clear() {
  undoStack.clear();
  redoStack.clear();
  totalBytes = 0;
  inTx_ = false;
  txLabel_.clear();
  txBeforeSnapshot_.clear();
  txEntries_.clear();
  checkpoints_.clear();
  ++rev_;
  cancelEdit();
}

void UndoHistory::enforceLimits() {
  while (!undoStack.empty() &&
         (undoStack.size() > maxSteps || totalBytes > maxBytes)) {
    totalBytes -= undoStack.front().approxBytes;
    undoStack.pop_front();
  }
}

void UndoHistory::push(UndoAction action, double now) {
  if (action.entries.empty())
    return;
  if (inTx_ && action.kind != UndoAction::Kind::Transaction) {
    for (auto &e : action.entries) {
      if (action.kind == UndoAction::Kind::Create)
        e.op = UndoAction::Entry::Op::Create;
      else if (action.kind == UndoAction::Kind::Delete)
        e.op = UndoAction::Entry::Op::Delete;
      else
        e.op = UndoAction::Entry::Op::Modify;
      txEntries_.push_back(std::move(e));
    }
    ++rev_;
    return;
  }
  action.timestamp = now;
  action.approxBytes = estimateActionBytes(action);
  redoStack.clear();
  ++rev_;

  // Coalesce rapid successive actions sharing the same non-empty mergeKey.
  if (!action.mergeKey.empty() && !undoStack.empty()) {
    auto &top = undoStack.back();
    if (top.kind == action.kind && top.mergeKey == action.mergeKey &&
        top.entries.size() == action.entries.size() &&
        (now == 0.0 || top.timestamp == 0.0 ||
         (now - top.timestamp) < 1.2)) {
      bool sameGuids = true;
      for (size_t i = 0; i < top.entries.size(); ++i)
        if (top.entries[i].guid != action.entries[i].guid) {
          sameGuids = false;
          break;
        }
      if (sameGuids) {
        totalBytes -= top.approxBytes;
        for (size_t i = 0; i < top.entries.size(); ++i)
          top.entries[i].after = std::move(action.entries[i].after);
        top.timestamp = now;
        top.label = std::move(action.label);
        top.approxBytes = estimateActionBytes(top);
        totalBytes += top.approxBytes;
        enforceLimits();
        return;
      }
    }
  }

  totalBytes += action.approxBytes;
  undoStack.push_back(std::move(action));
  enforceLimits();
}

void UndoHistory::recordCreate(const Object &created, int index,
                               const std::string &label) {
  UndoAction a;
  a.kind = UndoAction::Kind::Create;
  a.label = label;
  a.entries.push_back({UndoAction::Entry::Op::Create, created.guid, index, {}, stripMeshes(created)});
  push(std::move(a));
}

void UndoHistory::recordDelete(const Object &deleted, int index,
                               const std::string &label) {
  UndoAction a;
  a.kind = UndoAction::Kind::Delete;
  a.label = label;
  a.entries.push_back({UndoAction::Entry::Op::Delete, deleted.guid, index, stripMeshes(deleted), {}});
  push(std::move(a));
}

void UndoHistory::recordModify(const Object &before, const Object &after,
                               int index, const std::string &label,
                               const std::string &mergeKey, double now) {
  if (objectsEqual(before, after))
    return;
  UndoAction a;
  a.kind = UndoAction::Kind::Modify;
  a.label = label;
  a.mergeKey = mergeKey;
  a.entries.push_back(
      {UndoAction::Entry::Op::Modify, after.guid, index, stripMeshes(before), stripMeshes(after)});
  push(std::move(a), now);
}

void UndoHistory::beginTransaction(const std::string &label, const Project &doc) {
  if (inTx_)
    return;
  inTx_ = true;
  txLabel_ = label;
  txEntries_.clear();
  txBeforeSnapshot_.clear();
  txBeforeSnapshot_.reserve(doc.objects.size());
  for (const auto &o : doc.objects)
    txBeforeSnapshot_.push_back(stripMeshes(o));
}

bool UndoHistory::commitTransaction(double now) {
  if (!inTx_)
    return false;
  inTx_ = false;
  if (txEntries_.empty()) {
    txBeforeSnapshot_.clear();
    txLabel_.clear();
    return false;
  }
  UndoAction a;
  a.kind = UndoAction::Kind::Transaction;
  a.label = std::move(txLabel_);
  a.entries = std::move(txEntries_);
  txBeforeSnapshot_.clear();
  txEntries_.clear();
  push(std::move(a), now);
  return true;
}

void UndoHistory::rollbackTransaction(Project &doc, Engine &engine) {
  if (!inTx_)
    return;
  for (auto &o : doc.objects)
    for (auto m : o.meshes)
      engine.release(m);
  doc.objects = std::move(txBeforeSnapshot_);
  for (auto &o : doc.objects) {
    if (!o.source.empty()) {
      try {
        o.meshes = engine.acquireAsset(o.source);
      } catch (...) {
        o.meshes.clear();
      }
    }
  }
  inTx_ = false;
  txLabel_.clear();
  txEntries_.clear();
  txBeforeSnapshot_.clear();
  ++rev_;
}

std::vector<HistoryItem> UndoHistory::history(size_t limit) const {
  std::vector<HistoryItem> out;
  size_t start = undoStack.size() > limit ? undoStack.size() - limit : 0;
  for (size_t i = start; i < undoStack.size(); ++i)
    out.push_back({int(i), undoStack[i].label, undoStack[i].entries.size(), true});
  for (size_t i = redoStack.size(); i > 0; --i)
    out.push_back({int(redoStack.size() - i), redoStack[i - 1].label,
                   redoStack[i - 1].entries.size(), false});
  return out;
}

uint64_t UndoHistory::createCheckpoint(const std::string &label,
                                       const Project &doc, double now) {
  Project snap = doc;
  for (auto &o : snap.objects)
    o.meshes.clear();
  uint64_t id = nextCheckpointId_++;
  Checkpoint cp;
  cp.info = {id, label, rev_, snap.objects.size(), now};
  cp.snapshot = std::move(snap);
  checkpoints_.push_back(std::move(cp));
  if (checkpoints_.size() > 16)
    checkpoints_.erase(checkpoints_.begin());
  return id;
}

bool UndoHistory::restoreCheckpoint(uint64_t id, Project &doc, Engine &engine) {
  auto it = std::find_if(checkpoints_.begin(), checkpoints_.end(),
                         [&](const Checkpoint &c) { return c.info.id == id; });
  if (it == checkpoints_.end())
    return false;
  for (auto &o : doc.objects)
    for (auto m : o.meshes)
      engine.release(m);
  doc = it->snapshot;
  for (auto &o : doc.objects) {
    if (!o.source.empty()) {
      try {
        o.meshes = engine.acquireAsset(o.source);
      } catch (...) {
        o.meshes.clear();
      }
    }
  }
  ++rev_;
  return true;
}

std::vector<CheckpointInfo> UndoHistory::listCheckpoints() const {
  std::vector<CheckpointInfo> out;
  out.reserve(checkpoints_.size());
  for (const auto &c : checkpoints_)
    out.push_back(c.info);
  return out;
}

void UndoHistory::beginEdit(const std::string &mergeKey,
                            const std::string &label, const Project &doc,
                            const std::vector<int> &indices) {
  editing = true;
  activeMergeKey = mergeKey;
  activeLabel = label;
  activeEntries.clear();
  for (int idx : indices) {
    if (idx < 0 || idx >= int(doc.objects.size()))
      continue;
    activeEntries.push_back(
        {UndoAction::Entry::Op::Modify, doc.objects[idx].guid, idx, stripMeshes(doc.objects[idx]), {}});
  }
}

void UndoHistory::endEdit(const Project &doc, double now) {
  if (!editing)
    return;
  UndoAction a;
  a.kind = activeEntries.size() > 1 ? UndoAction::Kind::BatchModify
                                    : UndoAction::Kind::Modify;
  a.label = activeLabel;
  a.mergeKey = activeMergeKey;
  for (auto &e : activeEntries) {
    auto it = std::find_if(doc.objects.begin(), doc.objects.end(),
                           [&](const Object &o) { return o.guid == e.guid; });
    if (it == doc.objects.end())
      continue;
    Object after = stripMeshes(*it);
    if (!objectsEqual(e.before, after)) {
      e.after = std::move(after);
      e.index = int(it - doc.objects.begin());
      a.entries.push_back(std::move(e));
    }
  }
  cancelEdit();
  if (!a.entries.empty())
    push(std::move(a), now);
}

void UndoHistory::cancelEdit() {
  editing = false;
  activeMergeKey.clear();
  activeLabel.clear();
  activeEntries.clear();
}

void UndoHistory::applySnapshot(Project &doc, Engine &engine,
                                const Object &snap, int /*hintIndex*/,
                                bool restoreMeshes) {
  auto it = std::find_if(doc.objects.begin(), doc.objects.end(),
                         [&](const Object &o) { return o.guid == snap.guid; });
  if (it == doc.objects.end())
    return;
  auto keptMeshes = std::move(it->meshes);
  fs::path oldSource = it->source;
  *it = snap;
  if (restoreMeshes && oldSource != snap.source) {
    for (auto m : keptMeshes)
      engine.release(m);
    if (!snap.source.empty()) {
      try {
        it->meshes = engine.acquireAsset(snap.source);
      } catch (...) {
        it->meshes.clear();
      }
    }
  } else {
    it->meshes = std::move(keptMeshes);
  }
}

bool UndoHistory::undo(Project &doc, Engine &engine) {
  if (undoStack.empty())
    return false;
  UndoAction a = std::move(undoStack.back());
  undoStack.pop_back();
  totalBytes -= a.approxBytes;

  if (a.kind == UndoAction::Kind::Transaction) {
    for (auto it = a.entries.rbegin(); it != a.entries.rend(); ++it) {
      if (it->op == UndoAction::Entry::Op::Create) {
        auto objIt = std::find_if(doc.objects.begin(), doc.objects.end(),
                                  [&](const Object &o) { return o.guid == it->guid; });
        if (objIt != doc.objects.end()) {
          for (auto m : objIt->meshes)
            engine.release(m);
          doc.objects.erase(objIt);
        }
      } else if (it->op == UndoAction::Entry::Op::Delete) {
        Object restored = it->before;
        if (!restored.source.empty()) {
          try {
            restored.meshes = engine.acquireAsset(restored.source);
          } catch (...) {
            restored.meshes.clear();
          }
        }
        int pos = std::clamp(it->index, 0, int(doc.objects.size()));
        doc.objects.insert(doc.objects.begin() + pos, std::move(restored));
      } else {
        applySnapshot(doc, engine, it->before, it->index, true);
      }
    }
  } else if (a.kind == UndoAction::Kind::Create) {
    for (auto it = a.entries.rbegin(); it != a.entries.rend(); ++it) {
      auto objIt =
          std::find_if(doc.objects.begin(), doc.objects.end(),
                       [&](const Object &o) { return o.guid == it->guid; });
      if (objIt != doc.objects.end()) {
        for (auto m : objIt->meshes)
          engine.release(m);
        doc.objects.erase(objIt);
      }
    }
  } else if (a.kind == UndoAction::Kind::Delete) {
    for (const auto &e : a.entries) {
      Object restored = e.before;
      if (!restored.source.empty()) {
        try {
          restored.meshes = engine.acquireAsset(restored.source);
        } catch (...) {
          restored.meshes.clear();
        }
      }
      int pos = std::clamp(e.index, 0, int(doc.objects.size()));
      doc.objects.insert(doc.objects.begin() + pos, std::move(restored));
    }
  } else {
    for (const auto &e : a.entries)
      applySnapshot(doc, engine, e.before, e.index, true);
  }

  redoStack.push_back(std::move(a));
  ++rev_;
  return true;
}

bool UndoHistory::redo(Project &doc, Engine &engine) {
  if (redoStack.empty())
    return false;
  UndoAction a = std::move(redoStack.back());
  redoStack.pop_back();

  if (a.kind == UndoAction::Kind::Transaction) {
    for (const auto &e : a.entries) {
      if (e.op == UndoAction::Entry::Op::Create) {
        Object restored = e.after;
        if (!restored.source.empty()) {
          try {
            restored.meshes = engine.acquireAsset(restored.source);
          } catch (...) {
            restored.meshes.clear();
          }
        }
        int pos = std::clamp(e.index, 0, int(doc.objects.size()));
        doc.objects.insert(doc.objects.begin() + pos, std::move(restored));
      } else if (e.op == UndoAction::Entry::Op::Delete) {
        auto objIt = std::find_if(doc.objects.begin(), doc.objects.end(),
                                  [&](const Object &o) { return o.guid == e.guid; });
        if (objIt != doc.objects.end()) {
          for (auto m : objIt->meshes)
            engine.release(m);
          doc.objects.erase(objIt);
        }
      } else {
        applySnapshot(doc, engine, e.after, e.index, true);
      }
    }
  } else if (a.kind == UndoAction::Kind::Create) {
    for (const auto &e : a.entries) {
      Object restored = e.after;
      if (!restored.source.empty()) {
        try {
          restored.meshes = engine.acquireAsset(restored.source);
        } catch (...) {
          restored.meshes.clear();
        }
      }
      int pos = std::clamp(e.index, 0, int(doc.objects.size()));
      doc.objects.insert(doc.objects.begin() + pos, std::move(restored));
    }
  } else if (a.kind == UndoAction::Kind::Delete) {
    for (auto it = a.entries.rbegin(); it != a.entries.rend(); ++it) {
      auto objIt =
          std::find_if(doc.objects.begin(), doc.objects.end(),
                       [&](const Object &o) { return o.guid == it->guid; });
      if (objIt != doc.objects.end()) {
        for (auto m : objIt->meshes)
          engine.release(m);
        doc.objects.erase(objIt);
      }
    }
  } else {
    for (const auto &e : a.entries)
      applySnapshot(doc, engine, e.after, e.index, true);
  }

  totalBytes += a.approxBytes;
  undoStack.push_back(std::move(a));
  enforceLimits();
  ++rev_;
  return true;
}

} // namespace fr
