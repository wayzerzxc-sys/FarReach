#include "HierarchyPanel.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace fr {
namespace ui = ImGui;
namespace {

std::string lowStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

std::pair<Icon, ImVec4> objectIcon(const Object &o, const ThemePalette &pal) {
  if (o.light)
    return {Icon::Light, {0.98f, 0.80f, 0.34f, 1.f}};
  if (o.body == Body::Character)
    return {Icon::Character, {0.42f, 0.86f, 0.62f, 1.f}};
  if (o.trigger)
    return {Icon::Trigger, {0.95f, 0.68f, 0.28f, 1.f}};
  if (o.body == Body::Dynamic || o.body == Body::Static)
    return {Icon::Physics, {0.46f, 0.82f, 0.56f, 1.f}};
  if (!o.meshes.empty() || !o.source.empty())
    return {Icon::Cube, pal.accent};
  if (!o.script.empty())
    return {Icon::Script, {0.44f, 0.68f, 0.96f, 1.f}};
  return {Icon::Layers, pal.textMuted};
}

bool passesFilter(const Object &o, HierarchyFilter f, const std::string &q) {
  if (!q.empty() && lowStr(o.name).find(q) == std::string::npos &&
      lowStr(o.tag).find(q) == std::string::npos)
    return false;
  switch (f) {
  case HierarchyFilter::All:
    return true;
  case HierarchyFilter::Meshes:
    return !o.meshes.empty() || !o.source.empty();
  case HierarchyFilter::Lights:
    return o.light;
  case HierarchyFilter::Physics:
    return o.body != Body::None;
  case HierarchyFilter::Scripts:
    return !o.script.empty();
  }
  return true;
}

bool isDescendantOf(const Project &doc, const std::string &candidateGuid,
                    const std::string &potentialAncestorGuid) {
  std::unordered_map<std::string, std::string> parentOf;
  for (const auto &o : doc.objects)
    parentOf[o.guid] = o.parentGuid;
  std::string cur = candidateGuid;
  int guard = 0;
  while (!cur.empty() && guard++ < 256) {
    if (cur == potentialAncestorGuid)
      return true;
    auto it = parentOf.find(cur);
    if (it == parentOf.end())
      break;
    cur = it->second;
  }
  return false;
}

void drawNode(int idx, Project &doc, HierarchyState &state, SelectionState &sel,
              UndoHistory &undo, bool playing,
              const std::unordered_map<std::string, std::vector<int>> &children,
              const ThemePalette &pal, const EditorFonts &fonts,
              const HierarchyCallbacks &cb, double now) {
  if (idx < 0 || idx >= int(doc.objects.size()))
    return;
  Object &o = doc.objects[idx];
  state.lastVisibleOrder.push_back(idx);

  auto cit = children.find(o.guid);
  bool hasKids = (cit != children.end() && !cit->second.empty());
  bool isSel = sel.isSelected(o.guid);
  bool isHidden = sel.isHidden(o.guid);
  bool isLocked = sel.isLocked(o.guid);

  ui::PushID(o.guid.c_str());
  ImVec2 rowStart = ui::GetCursorScreenPos();
  float availW = ui::GetContentRegionAvail().x;
  float btnSpace = 44.f; // eye + lock buttons on right edge

  bool isRenaming = (state.renamingGuid == o.guid);
  bool open = false;

  if (isRenaming) {
    ui::SetNextItemWidth(std::max(80.f, availW - btnSpace));
    if (state.startRenameFocus) {
      ui::SetKeyboardFocusHere();
      state.startRenameFocus = false;
    }
    if (ui::InputText("##rn", state.renameBuf, sizeof(state.renameBuf),
                      ImGuiInputTextFlags_EnterReturnsTrue |
                          ImGuiInputTextFlags_AutoSelectAll)) {
      if (state.renameBuf[0] && o.name != state.renameBuf) {
        Object before = o;
        o.name = state.renameBuf;
        undo.recordModify(before, o, idx, "Переименование", "", now);
        if (cb.markDirty)
          cb.markDirty();
      }
      state.renamingGuid.clear();
    } else if (ui::IsKeyPressed(ImGuiKey_Escape) ||
               (!ui::IsItemActive() && ui::IsMouseClicked(0) &&
                !ui::IsItemHovered())) {
      state.renamingGuid.clear();
    }
    open = hasKids;
  } else {
    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth |
        ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_AllowOverlap;
    if (!hasKids)
      flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (isSel)
      flags |= ImGuiTreeNodeFlags_Selected;
    if (hasKids)
      flags |= ImGuiTreeNodeFlags_DefaultOpen;

    if (!o.enabled || isHidden)
      ui::PushStyleColor(ImGuiCol_Text, pal.textDim);
    else if (isSel)
      ui::PushStyleColor(ImGuiCol_Text, pal.text);
    else
      ui::PushStyleColor(ImGuiCol_Text, pal.text);

    ui::PushStyleVar(ImGuiStyleVar_FramePadding, {2.f, 2.5f});
    std::string label = "     " + o.name;
    open = ui::TreeNodeEx("##n", flags, "%s", label.c_str());
    ui::PopStyleVar();
    ui::PopStyleColor();

    ImVec2 rmin = ui::GetItemRectMin(), rmax = ui::GetItemRectMax();
    float cy = (rmin.y + rmax.y) * 0.5f;
    auto [ic, icCol] = objectIcon(o, pal);
    drawIcon(ui::GetWindowDrawList(), ic, {rmin.x + 26.f, cy}, 13.f,
             toU32((!o.enabled || isHidden) ? pal.textDim : icCol), 1.35f);

    if (ui::IsItemClicked(ImGuiMouseButton_Left) && !ui::IsItemToggledOpen()) {
      ImGuiIO &io = ui::GetIO();
      if (io.KeyCtrl)
        sel.toggle(doc.objects, idx);
      else if (io.KeyShift)
        sel.selectRange(doc.objects, state.lastVisibleOrder, idx);
      else
        sel.selectSingle(doc.objects, idx);
    }
    if (ui::IsItemHovered() && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (cb.focusObject)
        cb.focusObject(idx);
    }

    // Drag source for reparenting
    if (!playing && !isLocked && ui::BeginDragDropSource()) {
      std::string g = o.guid;
      ui::SetDragDropPayload("HIERARCHY_OBJ", g.c_str(), g.size() + 1);
      ui::TextUnformatted(o.name.c_str());
      ui::EndDragDropSource();
    }

    // Drop target: reparent object or drop Lua script onto object
    if (!playing && ui::BeginDragDropTarget()) {
      if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("HIERARCHY_OBJ")) {
        std::string draggedGuid(static_cast<const char *>(pl->Data));
        if (draggedGuid != o.guid && !isDescendantOf(doc, o.guid, draggedGuid)) {
          for (int k = 0; k < int(doc.objects.size()); ++k) {
            if (doc.objects[k].guid == draggedGuid &&
                doc.objects[k].parentGuid != o.guid) {
              Object before = doc.objects[k];
              doc.objects[k].parentGuid = o.guid;
              undo.recordModify(before, doc.objects[k], k, "Изменение иерархии",
                                "", now);
              if (cb.markDirty)
                cb.markDirty();
              break;
            }
          }
        }
      }
      if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_SCRIPT")) {
        fs::path sp = fs::u8path(static_cast<const char *>(pl->Data));
        if (cb.assignScript)
          cb.assignScript(idx, sp);
      }
      ui::EndDragDropTarget();
    }

    // Right-click context menu
    if (ui::BeginPopupContextItem("##octx")) {
      if (!isSel)
        sel.selectSingle(doc.objects, idx);
      if (ui::MenuItem("Фокус камеры", "F"))
        if (cb.focusObject)
          cb.focusObject(idx);
      ui::Separator();
      if (ui::MenuItem("Переименовать", "F2", false, !playing))
        state.beginRename(o);
      if (ui::MenuItem("Дублировать", "Ctrl+D", false, !playing))
        if (cb.duplicateSelected)
          cb.duplicateSelected();
      if (!o.parentGuid.empty() &&
          ui::MenuItem("Вынести на верхний уровень", nullptr, false, !playing)) {
        Object before = o;
        o.parentGuid.clear();
        undo.recordModify(before, o, idx, "Открепление объекта", "", now);
        if (cb.markDirty)
          cb.markDirty();
      }
      ui::Separator();
      if (ui::MenuItem(isHidden ? "Показать в редакторе"
                                : "Скрыть в редакторе"))
        sel.toggleHidden(o.guid);
      if (ui::MenuItem(isLocked ? "Разблокировать" : "Заблокировать"))
        sel.toggleLocked(o.guid);
      ui::Separator();
      if (ui::MenuItem("Удалить", "Delete", false, !playing))
        if (cb.deleteSelected)
          cb.deleteSelected();
      ui::EndPopup();
    }

    // Hover/active eye (hide in editor) & lock icons on right edge
    bool rowHov = ui::IsItemHovered();
    if (rowHov || isHidden || isLocked) {
      ImVec2 backup = ui::GetCursorScreenPos();
      float bx = rmax.x - 40.f;
      ui::SetCursorScreenPos({bx, rmin.y + (rmax.y - rmin.y - 18.f) * 0.5f});
      if (iconButton("##eye", isHidden ? Icon::EyeOff : Icon::Eye, 18.f,
                     toU32(isHidden ? pal.warning : pal.textDim), false,
                     "Скрыть/показать только в редакторе"))
        sel.toggleHidden(o.guid);
      ui::SetCursorScreenPos(
          {bx + 20.f, rmin.y + (rmax.y - rmin.y - 18.f) * 0.5f});
      if (iconButton("##lck", isLocked ? Icon::Lock : Icon::Unlock, 18.f,
                     toU32(isLocked ? pal.warning : pal.textDim), false,
                     "Заблокировать редактирование"))
        sel.toggleLocked(o.guid);
      ui::SetCursorScreenPos(backup);
    }
  }

  (void)rowStart;
  (void)fonts;

  if (open && hasKids) {
    for (int childIdx : cit->second)
      drawNode(childIdx, doc, state, sel, undo, playing, children, pal, fonts,
               cb, now);
    ui::TreePop();
  }
  ui::PopID();
}

} // namespace

void HierarchyState::beginRename(const Object &o) {
  renamingGuid = o.guid;
  snprintf(renameBuf, sizeof(renameBuf), "%s", o.name.c_str());
  startRenameFocus = true;
}

void drawHierarchyPanel(HierarchyState &state, Project &doc,
                        SelectionState &sel, UndoHistory &undo, bool playing,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const HierarchyCallbacks &cb, bool *open, double now) {
  if (!open || !*open)
    return;
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6.f, 6.f});
  if (!ui::Begin(PanelIds::Hierarchy, open)) {
    ui::End();
    ui::PopStyleVar();
    return;
  }

  // Row 1: Create + Search
  ui::BeginDisabled(playing);
  if (iconButton("add", Icon::Plus, ui::GetFrameHeight(), toU32(pal.accent),
                 false, "Создать объект"))
    ui::OpenPopup("##createobj");
  if (ui::BeginPopup("##createobj")) {
    if (ui::MenuItem("Пустой объект"))
      if (cb.createEntity)
        cb.createEntity("empty");
    if (ui::MenuItem("Точечный свет"))
      if (cb.createEntity)
        cb.createEntity("light");
    ui::Separator();
    if (ui::MenuItem("Box Collider"))
      if (cb.createEntity)
        cb.createEntity("collider");
    if (ui::MenuItem("Rigidbody Box"))
      if (cb.createEntity)
        cb.createEntity("rigidbody");
    if (ui::MenuItem("Character Controller"))
      if (cb.createEntity)
        cb.createEntity("character");
    ui::EndPopup();
  }
  ui::EndDisabled();
  ui::SameLine(0, 4);
  searchBox("##hsearch", state.search, sizeof(state.search), "Поиск...", pal);

  // Row 2: Compact segmented type filter chips (never clips on narrow panels!)
  static const char *kFilters[] = {"Все", "Меш", "Свет", "Физ.", "Lua"};
  if (fonts.small)
    ui::PushFont(fonts.small);
  float chipGap = 3.f;
  float chipW = std::max(34.f, (ui::GetContentRegionAvail().x - chipGap * 4.f) / 5.f);
  for (int i = 0; i < 5; ++i) {
    if (i > 0)
      ui::SameLine(0, chipGap);
    bool active = (int(state.filter) == i);
    ui::PushStyleColor(ImGuiCol_Button, active ? pal.accentSoft : ImVec4{0, 0, 0, 0});
    ui::PushStyleColor(ImGuiCol_Text, active ? pal.accent : pal.textMuted);
    ui::PushStyleColor(ImGuiCol_Border, active ? ImVec4{pal.accent.x, pal.accent.y, pal.accent.z, 0.55f} : pal.border);
    ui::PushStyleVar(ImGuiStyleVar_FramePadding, {2.f, 2.f});
    if (ui::Button(kFilters[i], {chipW, 20.f}))
      state.filter = HierarchyFilter(i);
    ui::PopStyleVar();
    ui::PopStyleColor(3);
  }
  if (fonts.small)
    ui::PopFont();

  ui::Separator();

  // Scene tree area
  state.lastVisibleOrder.clear();
  if (ui::BeginChild("##htree")) {
    // Handle background click to deselect & root drop target
    if (ui::BeginPopupContextWindow("##hbgctx",
                                    ImGuiPopupFlags_MouseButtonRight |
                                        ImGuiPopupFlags_NoOpenOverItems)) {
      ui::BeginDisabled(playing);
      if (ui::MenuItem("Создать пустой объект") && cb.createEntity)
        cb.createEntity("empty");
      if (ui::MenuItem("Создать источник света") && cb.createEntity)
        cb.createEntity("light");
      if (ui::MenuItem("Создать Box Collider") && cb.createEntity)
        cb.createEntity("collider");
      if (ui::MenuItem("Создать Rigidbody Box") && cb.createEntity)
        cb.createEntity("rigidbody");
      if (ui::MenuItem("Создать Character Controller") && cb.createEntity)
        cb.createEntity("character");
      ui::EndDisabled();
      ui::EndPopup();
    }

    if (doc.objects.empty()) {
      ImVec2 avail = ui::GetContentRegionAvail();
      ImVec2 p = ui::GetCursorScreenPos();
      ImVec2 c{p.x + avail.x * 0.5f, p.y + std::clamp(avail.y * 0.35f, 40.f, 120.f)};
      ui::GetWindowDrawList()->AddCircleFilled(c, 24.f, toU32(pal.accentSoft));
      drawIcon(ui::GetWindowDrawList(), Icon::Cube, c, 24.f, toU32(pal.accent),
               1.5f);
      const char *t1 = "Сцена пуста";
      const char *t2 = "Перетащите GLB/glTF или +";
      ImVec2 s1 = ui::CalcTextSize(t1);
      ui::SetCursorScreenPos({c.x - s1.x * 0.5f, c.y + 32.f});
      ui::TextUnformatted(t1);
      if (fonts.small)
        ui::PushFont(fonts.small);
      ImVec2 s2 = ui::CalcTextSize(t2);
      ui::SetCursorScreenPos({c.x - s2.x * 0.5f, c.y + 52.f});
      ui::TextColored(pal.textMuted, "%s", t2);
      if (fonts.small)
        ui::PopFont();
    } else {
      std::string q = lowStr(state.search);
      bool flat = (!q.empty() || state.filter != HierarchyFilter::All);

      if (flat) {
        std::unordered_map<std::string, std::vector<int>> emptyKids;
        for (int i = 0; i < int(doc.objects.size()); ++i) {
          if (passesFilter(doc.objects[i], state.filter, q))
            drawNode(i, doc, state, sel, undo, playing, emptyKids, pal, fonts,
                     cb, now);
        }
      } else {
        std::unordered_set<std::string> existingGuids;
        for (const auto &o : doc.objects)
          existingGuids.insert(o.guid);
        std::unordered_map<std::string, std::vector<int>> children;
        std::vector<int> roots;
        for (int i = 0; i < int(doc.objects.size()); ++i) {
          const auto &pg = doc.objects[i].parentGuid;
          if (!pg.empty() && existingGuids.contains(pg) &&
              pg != doc.objects[i].guid)
            children[pg].push_back(i);
          else
            roots.push_back(i);
        }
        for (int r : roots)
          drawNode(r, doc, state, sel, undo, playing, children, pal, fonts, cb,
                   now);
      }
    }

    // Empty area at bottom acts as drop target to unparent or import model
    ImVec2 rem = ui::GetContentRegionAvail();
    if (rem.y > 24.f) {
      ui::Dummy({rem.x, rem.y});
      if (ui::IsItemClicked(ImGuiMouseButton_Left))
        sel.clear();
      if (!playing && ui::BeginDragDropTarget()) {
        if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("HIERARCHY_OBJ")) {
          std::string draggedGuid(static_cast<const char *>(pl->Data));
          for (int k = 0; k < int(doc.objects.size()); ++k) {
            if (doc.objects[k].guid == draggedGuid &&
                !doc.objects[k].parentGuid.empty()) {
              Object before = doc.objects[k];
              doc.objects[k].parentGuid.clear();
              undo.recordModify(before, doc.objects[k], k,
                                "Вынесение на верхний уровень", "", now);
              if (cb.markDirty)
                cb.markDirty();
              break;
            }
          }
        }
        if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_MODEL")) {
          if (cb.importModel)
            cb.importModel(fs::u8path(static_cast<const char *>(pl->Data)));
        }
        ui::EndDragDropTarget();
      }
    }
  }
  ui::EndChild();

  // Bottom tiny footer showing object & selection counts
  ui::Separator();
  if (fonts.small)
    ui::PushFont(fonts.small);
  ui::TextColored(pal.textDim, "Объектов: %zu   Выбрано: %zu",
                  doc.objects.size(), sel.selectedGuids.size());
  if (fonts.small)
    ui::PopFont();

  ui::End();
  ui::PopStyleVar();
}

} // namespace fr
