#pragma once
#include <Game.hpp>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace fr {

struct UndoAction {
  enum class Kind { Modify, Create, Delete, BatchModify };
  Kind kind = Kind::Modify;
  std::string label;
  std::string mergeKey;
  double timestamp = 0.0;

  // Per-object DTO snapshots without live GPU mesh handles.
  struct Entry {
    std::string guid;
    int index = -1;
    Object before;
    Object after;
  };
  std::vector<Entry> entries;
  size_t approxBytes = 0;
};

class UndoHistory {
  std::deque<UndoAction> undoStack;
  std::vector<UndoAction> redoStack;
  size_t totalBytes = 0;
  size_t maxBytes = 16 * 1024 * 1024;
  size_t maxSteps = 200;

  // In-progress interactive edit (slider drag, gizmo drag, text edit)
  bool editing = false;
  std::string activeMergeKey;
  std::string activeLabel;
  std::vector<UndoAction::Entry> activeEntries;

  static Object stripMeshes(const Object &o);
  static size_t estimateBytes(const Object &o);
  static size_t estimateActionBytes(const UndoAction &a);
  static bool objectsEqual(const Object &a, const Object &b);
  void enforceLimits();
  void applySnapshot(Project &doc, Engine &engine, const Object &snap,
                     int hintIndex, bool restoreMeshes);

public:
  void clear();
  bool canUndo() const { return !undoStack.empty(); }
  bool canRedo() const { return !redoStack.empty(); }
  std::string undoLabel() const {
    return undoStack.empty() ? std::string{} : undoStack.back().label;
  }
  std::string redoLabel() const {
    return redoStack.empty() ? std::string{} : redoStack.back().label;
  }
  size_t stepCount() const { return undoStack.size(); }
  size_t memoryBytes() const { return totalBytes; }

  void push(UndoAction action, double now = 0.0);

  // Instant record helpers (for discrete actions & MCP/console)
  void recordCreate(const Object &created, int index, const std::string &label = "Создание объекта");
  void recordDelete(const Object &deleted, int index, const std::string &label = "Удаление объекта");
  void recordModify(const Object &before, const Object &after, int index,
                    const std::string &label, const std::string &mergeKey = "",
                    double now = 0.0);

  // Interactive gesture helpers (for ImGui drags, color edits, gizmos)
  void beginEdit(const std::string &mergeKey, const std::string &label,
                 const Project &doc, const std::vector<int> &indices);
  void endEdit(const Project &doc, double now = 0.0);
  void cancelEdit();
  bool isEditing() const { return editing; }
  const std::string &currentMergeKey() const { return activeMergeKey; }

  bool undo(Project &doc, Engine &engine);
  bool redo(Project &doc, Engine &engine);
};

} // namespace fr
