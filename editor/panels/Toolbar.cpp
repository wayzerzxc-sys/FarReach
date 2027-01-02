#include "Toolbar.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>

namespace fr {
namespace ui = ImGui;

void drawMainMenuBar(const ToolbarContext &ctx, EditorPrefs &prefs,
                     DockLayout &dock, const ThemePalette &pal,
                     const ToolbarCallbacks &cb) {
  (void)pal;
  if (!ui::BeginMainMenuBar())
    return;

  if (ui::BeginMenu("Файл")) {
    if (ui::MenuItem("FarReach Hub...", nullptr, false, !ctx.playing))
      if (cb.openHub) cb.openHub();
    if (ui::MenuItem("Открыть проект / импорт...", nullptr, false, !ctx.playing))
      if (cb.browseImport) cb.browseImport();
    ui::Separator();
    if (ui::MenuItem("Сохранить", "Ctrl+S", false, !ctx.playing && !ctx.busyImport))
      if (cb.save) cb.save();
    if (ui::MenuItem("Сохранить как...", "Ctrl+Shift+S", false, !ctx.playing && !ctx.busyImport))
      if (cb.saveAs) cb.saveAs();
    ui::Separator();
    if (ui::MenuItem("Собрать игру (Windows x64)...", "Ctrl+B", false, !ctx.playing && !ctx.busyImport))
      if (cb.build) cb.build();
    ui::Separator();
    if (ui::MenuItem("Выход", "Alt+F4"))
      if (cb.exitEditor) cb.exitEditor();
    ui::EndMenu();
  }

  if (ui::BeginMenu("Правка")) {
    std::string uTxt = ctx.canUndo ? "Отменить: " + ctx.undoLabel : "Отменить";
    std::string rTxt = ctx.canRedo ? "Повторить: " + ctx.redoLabel : "Повторить";
    if (ui::MenuItem(uTxt.c_str(), "Ctrl+Z", false, ctx.canUndo && !ctx.playing))
      if (cb.undo) cb.undo();
    if (ui::MenuItem(rTxt.c_str(), "Ctrl+Y", false, ctx.canRedo && !ctx.playing))
      if (cb.redo) cb.redo();
    ui::Separator();
    if (ui::MenuItem("Дублировать", "Ctrl+D", false, ctx.hasSelection && !ctx.playing))
      if (cb.duplicateSelected) cb.duplicateSelected();
    if (ui::MenuItem("Удалить", "Delete", false, ctx.hasSelection && !ctx.playing))
      if (cb.deleteSelected) cb.deleteSelected();
    ui::Separator();
    if (ui::MenuItem("Настройки редактора...", nullptr, prefs.showPreferences))
      prefs.showPreferences = true;
    ui::EndMenu();
  }

  if (ui::BeginMenu("Объект")) {
    bool en = !ctx.playing;
    if (ui::MenuItem("Пустой объект", nullptr, false, en) && cb.createEntity)
      cb.createEntity("empty");
    if (ui::MenuItem("Точечный свет", nullptr, false, en) && cb.createEntity)
      cb.createEntity("light");
    ui::Separator();
    if (ui::MenuItem("Box Collider", nullptr, false, en) && cb.createEntity)
      cb.createEntity("collider");
    if (ui::MenuItem("Rigidbody Box", nullptr, false, en) && cb.createEntity)
      cb.createEntity("rigidbody");
    if (ui::MenuItem("Character Controller", nullptr, false, en) && cb.createEntity)
      cb.createEntity("character");
    ui::Separator();
    if (ui::MenuItem("Фокус камеры", "F", false, ctx.hasSelection) && cb.focusSelected)
      cb.focusSelected();
    if (ui::MenuItem("Сбросить камеру", "Home") && cb.resetCamera)
      cb.resetCamera();
    ui::EndMenu();
  }

  if (ui::BeginMenu("Компонент")) {
    bool en = ctx.hasSelection && !ctx.playing;
    if (ui::MenuItem("Box Collider", nullptr, false, en) && cb.addComponent)
      cb.addComponent("collider");
    if (ui::MenuItem("Rigidbody + Box", nullptr, false, en) && cb.addComponent)
      cb.addComponent("rigidbody");
    if (ui::MenuItem("Character Controller", nullptr, false, en) && cb.addComponent)
      cb.addComponent("character");
    if (ui::MenuItem("Point Light", nullptr, false, en) && cb.addComponent)
      cb.addComponent("light");
    ui::Separator();
    if (ui::MenuItem("Lua Script...", nullptr, false, en) && cb.addComponent)
      cb.addComponent("script");
    if (ui::MenuItem("Новый Lua Script...", nullptr, false, en) && cb.addComponent)
      cb.addComponent("new_script");
    ui::EndMenu();
  }

  if (ui::BeginMenu("Окно")) {
    bool changed = false;
    changed |= ui::MenuItem("Иерархия", nullptr, &prefs.showHierarchy);
    changed |= ui::MenuItem("Инспектор", nullptr, &prefs.showInspector);
    changed |= ui::MenuItem("Окружение / Свет", nullptr, &prefs.showEnvironment);
    changed |= ui::MenuItem("Ресурсы", nullptr, &prefs.showAssetBrowser);
    changed |= ui::MenuItem("Консоль", "`", &prefs.showConsole);
    changed |= ui::MenuItem("Строка состояния", nullptr, &prefs.showStatusBar);
    if (changed && cb.savePrefs)
      cb.savePrefs();
    ui::Separator();
    if (ui::MenuItem(dock.viewportMaximized ? "Восстановить панели"
                                            : "Развернуть вьюпорт",
                     "Shift+Space") && cb.toggleViewportMax)
      cb.toggleViewportMax();
    if (ui::MenuItem("Сбросить рабочее пространство") && cb.resetWorkspace)
      cb.resetWorkspace();
    ui::EndMenu();
  }

  if (ui::BeginMenu("Инструменты")) {
    if (ui::MenuItem("Поиск ресурсов...", "Ctrl+P") && cb.openAssetFinder)
      cb.openAssetFinder();
    if (ui::MenuItem("Палитра команд...", "Ctrl+Shift+P") && cb.openCommandPalette)
      cb.openCommandPalette();
    ui::Separator();
    if (ui::MenuItem(ctx.mcpConnected ? "MCP подключён" : "Подключить MCP",
                     nullptr, ctx.mcpConnected, !ctx.mcpConnected) && cb.connectMcp)
      cb.connectMcp();
    ui::EndMenu();
  }

  if (ui::BeginMenu("Справка")) {
    ui::TextDisabled("FarReach Editor 0.6 / Vulkan 1.3");
    ui::Separator();
    ui::TextDisabled("ПКМ + WASD / QE — полёт камеры");
    ui::TextDisabled("W / E / R — Перемещение / Поворот / Масштаб");
    ui::TextDisabled("F — фокус на объекте | Home — сброс камеры");
    ui::TextDisabled("Ctrl+Z / Y — Отмена / Повтор");
    ui::TextDisabled("Ctrl+P — ресурсы | Ctrl+Shift+P — команды");
    ui::TextDisabled("F5 — Play / Stop | Ctrl+S — сохранить");
    ui::EndMenu();
  }

  ui::EndMainMenuBar();
}

void drawToolbar(const ToolbarContext &ctx, EditorPrefs &prefs,
                 GizmoState &gizmo, DockLayout &dock, const ThemePalette &pal,
                 const EditorFonts &fonts, const ToolbarCallbacks &cb) {
  const ImGuiViewport *vp = ui::GetMainViewport();
  float menuH = ui::GetFrameHeight();
  ui::SetNextWindowPos({vp->Pos.x, vp->Pos.y + menuH});
  ui::SetNextWindowSize({vp->Size.x, dock.toolbarHeight});
  ui::SetNextWindowViewport(vp->ID);

  ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoBringToFrontOnFocus;

  ui::PushStyleColor(ImGuiCol_WindowBg,
                     ctx.playing ? ImVec4{pal.bgToolbar.x + 0.04f,
                                          pal.bgToolbar.y + 0.015f,
                                          pal.bgToolbar.z, 1.f}
                                 : pal.bgToolbar);
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.f, 6.f});
  ui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
  ui::Begin("##FarReachToolbar", nullptr, flags);

  auto *dl = ui::GetWindowDrawList();
  ImVec2 wp = ui::GetWindowPos();
  ImVec2 ws = ui::GetWindowSize();
  // Bottom hairline divider (amber tint in Play Mode!)
  dl->AddLine({wp.x, wp.y + ws.y - 1.f}, {wp.x + ws.x, wp.y + ws.y - 1.f},
              toU32(ctx.playing ? pal.playTint : pal.border),
              ctx.playing ? 2.f : 1.f);

  float bh = ws.y - 12.f;

  // ── Left: Brand + Hub + Transform tools ──
  drawIcon(dl, Icon::Logo, {wp.x + 20.f, wp.y + ws.y * 0.5f}, 20.f,
           toU32(ctx.playing ? pal.playTint : pal.accent));
  ui::SetCursorPosX(36.f);
  ui::PushStyleColor(ImGuiCol_Button, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
  if (fonts.semibold)
    ui::PushFont(fonts.semibold);
  if (ui::Button("FarReach", {0, bh}) && cb.openHub)
    cb.openHub();
  if (fonts.semibold)
    ui::PopFont();
  ui::PopStyleColor(2);
  showTooltip("Открыть FarReach Hub");

  ui::SameLine(0, 10);
  dl->AddLine({ui::GetCursorScreenPos().x, wp.y + 9.f},
              {ui::GetCursorScreenPos().x, wp.y + ws.y - 9.f},
              toU32(pal.border), 1.f);
  ui::Dummy({8, bh});
  ui::SameLine(0, 0);

  // Move / Rotate / Scale
  auto toolBtn = [&](const char *id, Icon ic, GizmoTool t, const char *tip) {
    bool act = (gizmo.tool == t);
    if (iconButton(id, ic, bh, toU32(act ? pal.accent : pal.textMuted), act, tip))
      gizmo.tool = t;
    ui::SameLine(0, 3);
  };
  toolBtn("t_move", Icon::Move, GizmoTool::Move, "Перемещение (W)");
  toolBtn("t_rot", Icon::Rotate, GizmoTool::Rotate, "Поворот (E)");
  toolBtn("t_scl", Icon::Scale, GizmoTool::Scale, "Масштаб (R)");

  // Local / World toggle
  bool isLocal = (gizmo.space == GizmoSpace::Local);
  if (iconButton("space", isLocal ? Icon::Local : Icon::World, bh,
                 toU32(isLocal ? pal.accent : pal.textMuted), isLocal,
                 isLocal ? "Локальные координаты (клик — мировые)"
                         : "Мировые координаты (клик — локальные)"))
    gizmo.space = isLocal ? GizmoSpace::World : GizmoSpace::Local;

  ui::SameLine(0, 6);
  // Snap toggle + popover
  if (iconButton("snap", Icon::Magnet, bh,
                 toU32(prefs.snapEnabled ? pal.accent : pal.textMuted),
                 prefs.snapEnabled, "Привязка (Snap) — ПКМ настройки"))
    prefs.snapEnabled = !prefs.snapEnabled;
  if (ui::BeginPopupContextItem("snap_cfg", ImGuiPopupFlags_MouseButtonRight)) {
    ui::TextUnformatted("Настройки привязки");
    ui::Separator();
    ui::DragFloat("Шаг XYZ", &prefs.snapMove, 0.05f, 0.01f, 50.f, "%.2f м");
    ui::DragFloat("Шаг угла", &prefs.snapRotate, 1.f, 1.f, 90.f, "%.0f°");
    ui::DragFloat("Шаг масш.", &prefs.snapScale, 0.05f, 0.01f, 5.f, "%.2f");
    if (ui::IsItemDeactivatedAfterEdit() && cb.savePrefs)
      cb.savePrefs();
    ui::EndPopup();
  }

  ui::SameLine(0, 4);
  if (iconButton("grid_tb", Icon::Grid, bh,
                 toU32(prefs.showGrid ? pal.accent : pal.textMuted),
                 prefs.showGrid, "Сетка сцены (G)"))
    prefs.showGrid = !prefs.showGrid;
  ui::SameLine(0, 3);
  if (iconButton("ovl_tb", Icon::BoxOutline, bh,
                 toU32(prefs.showBoundingBox || prefs.showColliders
                           ? pal.accent
                           : pal.textMuted),
                 false, "Отображение сцены (контуры, коллайдеры, свет)"))
    ui::OpenPopup("##sceneovl");
  if (ui::BeginPopup("##sceneovl")) {
    bool ch = false;
    ch |= ui::Checkbox("Контур выделения", &prefs.showBoundingBox);
    ch |= ui::Checkbox("Коллайдеры и триггеры", &prefs.showColliders);
    ch |= ui::Checkbox("Иконки света", &prefs.showLightGizmos);
    ch |= ui::Checkbox("Куб ориентации", &prefs.showOrientationCube);
    ch |= ui::Checkbox("Сетка сцены", &prefs.showGrid);
    if (ch && cb.savePrefs)
      cb.savePrefs();
    ui::EndPopup();
  }

  // ── Center: Play / Pause / Step / Stop ──
  float centerBlockW = ctx.playing ? 124.f : 84.f;
  float centerX = std::max(ui::GetCursorPosX() + 16.f,
                           (ws.x - centerBlockW) * 0.5f);
  ui::SameLine(centerX);
  if (!ctx.playing) {
    ui::PushStyleColor(ImGuiCol_Button, pal.accent);
    ui::PushStyleColor(ImGuiCol_ButtonHovered, pal.accentHover);
    ui::PushStyleColor(ImGuiCol_ButtonActive, pal.accent);
    ui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
    ui::PushStyleColor(ImGuiCol_Text, pal.accentInk);
    if (fonts.semibold)
      ui::PushFont(fonts.semibold);
    bool playClick = ui::Button("   Play", {84.f, bh});
    if (fonts.semibold)
      ui::PopFont();
    ImVec2 rmin = ui::GetItemRectMin(), rmax = ui::GetItemRectMax();
    drawIcon(dl, Icon::Play, {rmin.x + 20.f, (rmin.y + rmax.y) * 0.5f}, 14.f,
             toU32(pal.accentInk));
    ui::PopStyleColor(5);
    showTooltip("Запустить игру (F5)");
    if (playClick && cb.setPlay)
      cb.setPlay(true);
  } else {
    ui::PushStyleColor(ImGuiCol_Button, pal.danger);
    ui::PushStyleColor(ImGuiCol_ButtonHovered, {1.f, 0.48f, 0.48f, 1.f});
    ui::PushStyleColor(ImGuiCol_ButtonActive, {0.78f, 0.28f, 0.28f, 1.f});
    ui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
    bool stopClick = ui::Button("##stop", {34.f, bh});
    ImVec2 rmin = ui::GetItemRectMin(), rmax = ui::GetItemRectMax();
    drawIcon(dl, Icon::Stop, {(rmin.x + rmax.x) * 0.5f, (rmin.y + rmax.y) * 0.5f},
             13.f, IM_COL32(255, 255, 255, 255));
    ui::PopStyleColor(4);
    showTooltip("Остановить симуляцию (F5)");
    if (stopClick && cb.setPlay)
      cb.setPlay(false);

    ui::SameLine(0, 4);
    if (iconButton("pause", ctx.paused ? Icon::Play : Icon::Pause, bh,
                   toU32(ctx.paused ? pal.playTint : pal.text), ctx.paused,
                   ctx.paused ? "Продолжить" : "Пауза"))
      if (cb.togglePause)
        cb.togglePause();

    ui::SameLine(0, 4);
    ui::BeginDisabled(!ctx.paused);
    if (iconButton("step", Icon::Step, bh, toU32(pal.text), false,
                   "Один шаг физики"))
      if (cb.stepFrame)
        cb.stepFrame();
    ui::EndDisabled();
  }

  // ── Right: Project name + dirty indicator + Build + Save + Preferences ──
  std::string projLabel =
      (ctx.projectName.empty() ? std::string("Без проекта") : ctx.projectName) +
      (ctx.dirty ? " *" : "");
  float rightW = ui::CalcTextSize(projLabel.c_str()).x + 148.f;
  float rx = ws.x - rightW - 10.f;
  if (rx > ui::GetCursorPosX() + 12.f)
    ui::SameLine(rx);
  else
    ui::SameLine(0, 12);

  ui::AlignTextToFramePadding();
  ui::TextColored(ctx.dirty ? pal.warning : pal.textMuted, "%s",
                  projLabel.c_str());
  showTooltip(ctx.dirty ? "Есть несохранённые изменения"
                        : "Все изменения сохранены");
  ui::SameLine(0, 8);
  ui::BeginDisabled(ctx.playing || ctx.busyImport);
  if (iconButton("tb_save", Icon::Save, bh,
                 toU32(ctx.dirty ? pal.warning : pal.textMuted), false,
                 "Сохранить (Ctrl+S)"))
    if (cb.save)
      cb.save();
  ui::SameLine(0, 3);
  if (iconButton("tb_build", Icon::Build, bh, toU32(pal.accent), false,
                 "Быстрая сборка игры (Ctrl+B)"))
    if (cb.build)
      cb.build();
  ui::EndDisabled();
  ui::SameLine(0, 3);
  if (iconButton("tb_prefs", Icon::Settings, bh, toU32(pal.textMuted),
                 prefs.showPreferences, "Настройки редактора"))
    prefs.showPreferences = !prefs.showPreferences;

  ui::End();
  ui::PopStyleVar(2);
  ui::PopStyleColor();
}

void drawStatusBar(const ToolbarContext &ctx, const EditorPrefs &prefs,
                   const DockLayout &dock, const ThemePalette &pal,
                   const EditorFonts &fonts) {
  if (!prefs.showStatusBar)
    return;
  const ImGuiViewport *vp = ui::GetMainViewport();
  ui::SetNextWindowPos({vp->Pos.x, vp->Pos.y + vp->Size.y - dock.statusHeight});
  ui::SetNextWindowSize({vp->Size.x, dock.statusHeight});
  ui::SetNextWindowViewport(vp->ID);

  ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoBringToFrontOnFocus;

  ui::PushStyleColor(ImGuiCol_WindowBg, pal.bgBase);
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10.f, 3.f});
  ui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
  ui::Begin("##FarReachStatus", nullptr, flags);

  auto *dl = ui::GetWindowDrawList();
  ImVec2 wp = ui::GetWindowPos();
  dl->AddLine(wp, {wp.x + vp->Size.x, wp.y},
              toU32(ctx.playing ? pal.playTint : pal.border), 1.f);

  if (fonts.monoSmall)
    ui::PushFont(fonts.monoSmall);

  ui::TextColored(ctx.playing ? pal.playTint : pal.accent, "%.0f FPS", ctx.fps);
  ui::SameLine(0, 14);
  ui::TextColored(pal.textMuted, "%.2f ms", ctx.frameMs);
  ui::SameLine(0, 12);
  ui::TextColored(pal.textDim, "GPU %.2f ms  |  VRAM %s  |  Draw %u  |  MDI %u",
                  ctx.gpuMs, ctx.vramText.c_str(), ctx.visibleDraws,
                  ctx.indirectCalls);

  if (ctx.mcpConnected) {
    ui::SameLine(0, 14);
    ui::TextColored(pal.accent, "MCP");
  }

  // Right side: project load / import progress or camera XYZ
  char rightText[192];
  bool showBusy = !ctx.projectLoadText.empty() || ctx.importQueueCount > 0;
  if (!ctx.projectLoadText.empty())
    snprintf(rightText, sizeof(rightText), "%s", ctx.projectLoadText.c_str());
  else if (ctx.importQueueCount > 0)
    snprintf(rightText, sizeof(rightText), "Импорт: %zu...",
             ctx.importQueueCount);
  else
    snprintf(rightText, sizeof(rightText), "XYZ  %.1f  %.1f  %.1f",
             ctx.camPos.x, ctx.camPos.y, ctx.camPos.z);
  float rw = ui::CalcTextSize(rightText).x;
  ui::SameLine(std::max(ui::GetCursorPosX() + 12.f, vp->Size.x - rw - 12.f));
  ui::TextColored(showBusy ? pal.accent : pal.textDim, "%s",
                  rightText);

  if (fonts.monoSmall)
    ui::PopFont();
  ui::End();
  ui::PopStyleVar(2);
  ui::PopStyleColor();
}

} // namespace fr
