#include "editor.hpp"
#include "hud_draw.hpp"
#include "panels/EnvironmentPanel.hpp"
#include "panels/PreferencesPanel.hpp"
#include "panels/Toolbar.hpp"
#include <algorithm>

namespace fr {
namespace ui = ImGui;

void Editor::drawGameHudOverlay() {
  if (!showingGame())
    return;
  auto *d = ui::GetBackgroundDrawList();
  bool interactive = viewport.gameHovered && !ui::GetIO().WantTextInput &&
                     !playState.paused;
  drawGameHud(*playState.game, d, viewport.rect.x, viewport.rect.y,
              viewport.rect.w, viewport.rect.h, fonts.regular, fonts.semibold,
              interactive);
  playState.uiRenderer.tickAndRender(
      engine, *playState.game, d, viewport.rect.x, viewport.rect.y,
      viewport.rect.w, viewport.rect.h, ui::GetIO().DeltaTime, fonts.regular,
      fonts.semibold, interactive);
}

void Editor::setGameFullscreen(bool enabled) {
  if (enabled == gameFullscreen)
    return;
  if (enabled) {
    if (!playState.active)
      play(true);
    if (!playState.active)
      return;
    restoreMaximized = glfwGetWindowAttrib(win, GLFW_MAXIMIZED);
    if (restoreMaximized)
      glfwRestoreWindow(win);
    engine.setWindowMode(WindowMode::Borderless);
  } else {
    engine.setWindowMode(WindowMode::Windowed);
    if (restoreMaximized)
      glfwMaximizeWindow(win);
    viewport.wasPlaying = false;
  }
  gameFullscreen = enabled;
}

void Editor::handleShortcuts() {
  ImGuiIO &io = ui::GetIO();
  if (ui::IsKeyPressed(ImGuiKey_F11, false))
    setGameFullscreen(!gameFullscreen);
  if (ui::IsKeyPressed(ImGuiKey_F5, false))
    play(!playState.active);
  if (gameFullscreen || io.WantTextInput)
    return;

  // Global tool/app shortcuts
  if (io.KeyCtrl && io.KeyShift && ui::IsKeyPressed(ImGuiKey_P, false))
    overlays.openCommandPalette();
  else if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_P, false))
    overlays.openAssetFinder();

  if (io.KeyCtrl && io.KeyShift && ui::IsKeyPressed(ImGuiKey_S, false) &&
      !playState.active && !isBusyLoading())
    saveAs();
  else if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_S, false) &&
           !playState.active && !isBusyLoading())
    save();

  if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_B, false) && !playState.active &&
      !isBusyLoading())
    build();

  if (io.KeyShift && ui::IsKeyPressed(ImGuiKey_Space, false))
    dock.viewportMaximized = !dock.viewportMaximized;

  if (ui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
    prefs.showConsole = true;
    console.focusInput = true;
  }

  if (ui::IsKeyPressed(ImGuiKey_Escape, false)) {
    if (overlays.showAssetFinder || overlays.showCommandPalette) {
      overlays.showAssetFinder = false;
      overlays.showCommandPalette = false;
    } else if (!playState.active) {
      selection.clear();
    }
  }

  // Edit-only shortcuts (never conflict with RMB+WASD camera fly!)
  if (playState.active || look)
    return;

  if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_Z, false))
    performUndo();
  if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_Y, false))
    performRedo();
  if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_D, false))
    duplicateSelected();

  if (ui::IsKeyPressed(ImGuiKey_W, false) && !io.KeyCtrl)
    gizmo.tool = GizmoTool::Move;
  if (ui::IsKeyPressed(ImGuiKey_E, false) && !io.KeyCtrl)
    gizmo.tool = GizmoTool::Rotate;
  if (ui::IsKeyPressed(ImGuiKey_R, false) && !io.KeyCtrl)
    gizmo.tool = GizmoTool::Scale;

  if (ui::IsKeyPressed(ImGuiKey_F, false) && selection.primary >= 0)
    focusObject(selection.primary);
  if (ui::IsKeyPressed(ImGuiKey_F2, false) && selection.primary >= 0 &&
      selection.primary < int(doc.objects.size()))
    hierarchy.beginRename(doc.objects[selection.primary]);

  if (ui::IsKeyPressed(ImGuiKey_Home, false))
    home();
  if (ui::IsKeyPressed(ImGuiKey_Delete, false))
    remove();
  if (ui::IsKeyPressed(ImGuiKey_G, false))
    prefs.showGrid = !prefs.showGrid;
}

void Editor::panels() {
  double now = glfwGetTime();
  selection.syncIndices(doc.objects);
  handleShortcuts();
  if (gameFullscreen) {
    if (dock.dockspaceId)
      ui::DockSpace(dock.dockspaceId, {}, ImGuiDockNodeFlags_KeepAliveOnly);
    auto size = ui::GetIO().DisplaySize;
    viewport.rect = {0, 0, size.x, size.y};
    viewport.activeIsGame = viewport.gameHovered = true;
    viewport.sceneHovered = viewport.gizmoInteracting = false;
    drawGameHudOverlay();
    return;
  }

  // Build Toolbar context & callbacks
  ToolbarContext tctx;
  tctx.projectName = current.empty() ? doc.title : utf(current.stem());
  tctx.dirty = dirty;
  tctx.playing = playState.active;
  tctx.paused = playState.paused;
  tctx.busyImport = isBusyLoading();
  tctx.hasSelection = (selection.primary >= 0);
  tctx.mcpConnected = !bridge.empty();
  tctx.canUndo = undo.canUndo();
  tctx.canRedo = undo.canRedo();
  tctx.undoLabel = undo.undoLabel();
  tctx.redoLabel = undo.redoLabel();
  tctx.undoSteps = int(undo.stepCount());
  tctx.gpuName = gpu;
  tctx.presentMode = engine.presentMode();
  tctx.vramText = ram;
  tctx.fps = ui::GetIO().Framerate;
  tctx.frameMs = tctx.fps > 1.f ? 1000.f / tctx.fps : 0.f;
  tctx.gpuMs = gpuMs;
  tctx.visibleDraws = stats.visible;
  tctx.indirectCalls = stats.indirectCalls;
  tctx.importQueueCount = assets.queue.size();
  if (projectLoad.active()) {
    if (projectLoad.stage == ProjectLoadStage::ReadingProject) {
      tctx.projectLoadText =
          "Загрузка: " + utf(projectLoad.targetPath.stem()) + "...";
    } else {
      tctx.projectLoadText =
          "Загрузка: " + utf(projectLoad.targetPath.stem()) + " (" +
          std::to_string(projectLoad.loader.completed()) + "/" +
          std::to_string(projectLoad.loader.total()) + ")";
    }
  }
  tctx.camPos = doc.camera.position;

  ToolbarCallbacks tcb;
  tcb.openHub = [this] { openHub = true; };
  tcb.browseImport = [this] { browse(); };
  tcb.save = [this] { save(); };
  tcb.saveAs = [this] { saveAs(); };
  tcb.build = [this] { build(); };
  tcb.exitEditor = [this] { glfwSetWindowShouldClose(win, GLFW_TRUE); };
  tcb.undo = [this] { performUndo(); };
  tcb.redo = [this] { performRedo(); };
  tcb.duplicateSelected = [this] { duplicateSelected(); };
  tcb.deleteSelected = [this] { remove(); };
  tcb.focusSelected = [this] {
    if (selection.primary >= 0)
      focusObject(selection.primary);
  };
  tcb.resetCamera = [this] { home(); };
  tcb.createEntity = [this](const std::string &k) { createEntityByKind(k); };
  tcb.addComponent = [this](const std::string &k) {
    if (playState.active || selection.primary < 0 ||
        selection.primary >= int(doc.objects.size()))
      return;
    Object &o = doc.objects[selection.primary];
    Object before = o;
    if (k == "collider") o.body = Body::Static;
    else if (k == "rigidbody") o.body = Body::Dynamic;
    else if (k == "character") o.body = Body::Character;
    else if (k == "light") o.light = true;
    else if (k == "script") { pickScript(o, false); return; }
    else if (k == "new_script") { pickScript(o, true); return; }
    undo.recordModify(before, o, selection.primary, "Добавление компонента",
                      "", glfwGetTime());
    markDirty();
  };
  tcb.setPlay = [this](bool active) { play(active); };
  tcb.togglePause = [this] { playState.paused = !playState.paused; };
  tcb.stepFrame = [this] { playState.singleFrame = true; };
  tcb.openAssetFinder = [this] { overlays.openAssetFinder(); };
  tcb.openCommandPalette = [this] { overlays.openCommandPalette(); };
  tcb.resetWorkspace = [this] { dock.requestReset(); };
  tcb.toggleViewportMax = [this] {
    dock.viewportMaximized = !dock.viewportMaximized;
  };
  tcb.connectMcp = [this] { connectBridge(); };
  tcb.savePrefs = [this] { saveEditorPrefs(prefs); };
  tcb.applyTheme = [this] { refreshTheme(); };

  drawMainMenuBar(tctx, prefs, dock, palette, tcb);
  drawToolbar(tctx, prefs, gizmo, dock, palette, fonts, tcb);
  drawStatusBar(tctx, prefs, dock, palette, fonts);

  dock.beginFrame(prefs, palette);

  // When viewport is maximized, hide side/bottom panels cleanly without changing user's saved prefs.
  bool showH = !dock.viewportMaximized && prefs.showHierarchy;
  bool showI = !dock.viewportMaximized && prefs.showInspector;
  bool showE = !dock.viewportMaximized && prefs.showEnvironment;
  bool showA = !dock.viewportMaximized && prefs.showAssetBrowser;
  bool showC = !dock.viewportMaximized && prefs.showConsole;

  // ── Viewport (Scene & Game tabs) ──
  ViewportCallbacks vcb;
  vcb.rig = [this](Mesh mesh) { return engine.rig(mesh); };
  vcb.pickCache = &pickCache;
  vcb.dropModel = [this](const fs::path &mp, const glm::dvec3 &dropPos) {
    import(mp, dropPos);
  };
  vcb.dropScript = [this](int idx, const fs::path &sp) {
    if (idx >= 0 && idx < int(doc.objects.size())) {
      Object before = doc.objects[idx];
      doc.objects[idx].script = sp;
      undo.recordModify(before, doc.objects[idx], idx, "Назначение скрипта",
                        "", glfwGetTime());
      markDirty();
      notify("Скрипт прикреплён: " + utf(sp.filename()));
    }
  };
  vcb.markDirty = [this] { markDirty(); };
  vcb.toggleMaximize = [this] {
    dock.viewportMaximized = !dock.viewportMaximized;
  };
  vcb.fullscreen = [this] { setGameFullscreen(true); };
  vcb.resetCamera = [this] { home(); };
  drawViewportPanels(viewport, doc, selection, gizmo, undo, prefs, dock,
                     playState.active, playState.paused, playState.game.get(),
                     palette, fonts, vcb, now);

  // ── Hierarchy ──
  HierarchyCallbacks hcb;
  hcb.createEntity = tcb.createEntity;
  hcb.duplicateSelected = tcb.duplicateSelected;
  hcb.deleteSelected = tcb.deleteSelected;
  hcb.focusObject = [this](int idx) { focusObject(idx); };
  hcb.importModel = [this](const fs::path &p) { import(p); };
  hcb.assignScript = vcb.dropScript;
  hcb.markDirty = [this] { markDirty(); };
  if (showH)
    drawHierarchyPanel(hierarchy, doc, selection, undo, playState.active,
                       palette, fonts, hcb, &prefs.showHierarchy, now);

  // ── Inspector ──
  InspectorCallbacks icb;
  icb.rig = [this](Mesh mesh) { return engine.rig(mesh); };
  icb.focusObject = hcb.focusObject;
  icb.pickScript = [this](int idx, bool create) {
    if (idx >= 0 && idx < int(doc.objects.size())) {
      Object before = doc.objects[idx];
      pickScript(doc.objects[idx], create);
      if (doc.objects[idx].script != before.script) {
        undo.recordModify(before, doc.objects[idx], idx, "Выбор скрипта", "",
                          glfwGetTime());
        markDirty();
      }
    }
  };
  icb.openFileAtLine = [this](const fs::path &file, int line) {
    openInExternalEditor(file, line, prefs);
  };
  icb.reloadScript = [this](const fs::path &file) {
    notify("Hot reload отслеживает: " + utf(file.filename()));
  };
  icb.markDirty = [this] { markDirty(); };
  icb.deleteSelected = tcb.deleteSelected;
  icb.hasLuaError = [this](const fs::path &scriptPath) {
    std::string fname = utf(scriptPath.filename());
    for (auto it = console.entries.rbegin(); it != console.entries.rend(); ++it) {
      if (it->category == LogCategory::Lua &&
          it->text.find(fname) != std::string::npos &&
          (it->text.find("error") != std::string::npos ||
           it->text.find("Ошибка") != std::string::npos ||
           it->text.find("traceback") != std::string::npos))
        return true;
    }
    return false;
  };
  if (showI)
    drawInspectorPanel(inspectorState, doc, selection, undo, playState.active,
                       playState.game.get(), prefs, palette, fonts, icb,
                       &prefs.showInspector, now, &gizmo.selectedIkIndex);

  // ── Environment / World Settings ──
  EnvironmentCallbacks ecb;
  ecb.applyPreset = [this](const std::string &name) { applyPreset(name); };
  ecb.savePreset = [this](const std::string &name) { savePreset(name); };
  ecb.userPresets = [this] { return userPresets(); };
  ecb.markDirty = [this] { markDirty(); };
  ecb.giStatus = [this]() -> std::string {
    if (!playState.active || !playState.game)
      return "активны в Play";
    const auto st = playState.game->probeVolumeStats();
    if (!st.valid)
      return "не запечены";
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%dx%dx%d (%d проб, %.0f мс)",
                  st.dims.x, st.dims.y, st.dims.z, st.validProbes, st.bakeMs);
    return buf;
  };
  ecb.bakeGi = [this] {
    if (!playState.active || !playState.game)
      return;
    if (playState.game->bakeProbeVolume()) {
      const auto st = playState.game->probeVolumeStats();
      char buf[128];
      std::snprintf(buf, sizeof(buf), "GI запечён: %dx%dx%d за %.0f мс",
                    st.dims.x, st.dims.y, st.dims.z, st.bakeMs);
      notify(buf);
    } else {
      notify("GI: нет подходящей статической геометрии", true);
    }
  };
  if (showE)
    drawEnvironmentPanel(doc, engine, prefs, playState.active, gpu, palette,
                         fonts, ecb, &prefs.showEnvironment);

  // ── Asset Browser ──
  AssetBrowserCallbacks acb;
  acb.importModel = [this](const fs::path &p) { import(p); };
  acb.openProject = [this](const fs::path &p) { openProject(p); };
  acb.assignScriptToSelected = [this](const fs::path &p) {
    if (selection.primary >= 0 && selection.primary < int(doc.objects.size())) {
      Object before = doc.objects[selection.primary];
      doc.objects[selection.primary].script = p;
      undo.recordModify(before, doc.objects[selection.primary],
                        selection.primary, "Назначение скрипта", "",
                        glfwGetTime());
      markDirty();
      notify("Скрипт назначен: " + utf(p.filename()));
    } else {
      notify("Сначала выберите объект.", true);
    }
  };
  acb.openInExternalEditor = [this](const fs::path &p) {
    openInExternalEditor(p, 1, prefs);
  };
  acb.notify = [this](const std::string &msg, bool err) { notify(msg, err); };
  acb.browseImport = [this] { browse(); };
  if (showA)
    drawAssetBrowserPanel(assetBrowser, prefs, engine, jobs, playState.active,
                          palette, fonts, acb, &prefs.showAssetBrowser);

  // ── Console ──
  ConsoleCallbacks ccb;
  ccb.executeCommand = [this](const std::string &cmd) { command(cmd); };
  ccb.openFileAtLine = icb.openFileAtLine;
  if (showC)
    drawConsolePanel(console, prefs, palette, fonts, ccb, &prefs.showConsole);

  dock.endFrame();

  // ── Editor Preferences Window ──
  PreferencesCallbacks pcb;
  pcb.applyThemeAndScale = [this] { refreshTheme(); };
  pcb.reloadFonts = [this] { pendingFontReload = true; };
  pcb.resetLayout = [this] { dock.requestReset(); };
  pcb.savePrefs = [this] { saveEditorPrefs(prefs); };
  pcb.setVsync = [this](bool v) { engine.setVsync(v); };
  drawPreferencesPanel(prefs, palette, fonts, pcb);

  // ── Quick Overlays (Ctrl+P, Ctrl+Shift+P, Toasts, Import progress) ──
  std::vector<PaletteAction> paletteActions = {
      {"Сохранить проект", "Ctrl+S", tcb.save},
      {"Сохранить проект как...", "Ctrl+Shift+S", tcb.saveAs},
      {"Собрать игру (Windows x64)", "Ctrl+B", tcb.build},
      {"Запуск / Остановка Play Mode", "F5", [this] { play(!playState.active); }},
      {"Создать пустой объект", "", [this] { createEntityByKind("empty"); }},
      {"Создать точечный свет", "", [this] { createEntityByKind("light"); }},
      {"Создать Box Collider", "", [this] { createEntityByKind("collider"); }},
      {"Создать Rigidbody Box", "", [this] { createEntityByKind("rigidbody"); }},
      {"Создать Character Controller", "", [this] { createEntityByKind("character"); }},
      {"Дублировать выделенный объект", "Ctrl+D", tcb.duplicateSelected},
      {"Удалить выделенный объект", "Delete", tcb.deleteSelected},
      {"Фокус камеры на объекте", "F", tcb.focusSelected},
      {"Сбросить камеру", "Home", tcb.resetCamera},
      {"Отменить действие", "Ctrl+Z", tcb.undo},
      {"Повторить действие", "Ctrl+Y", tcb.redo},
      {"Открыть настройки редактора", "", [this] { prefs.showPreferences = true; }},
      {"Открыть FarReach Hub", "", [this] { openHub = true; }},
      {"Сбросить раскладку панелей", "", tcb.resetWorkspace},
      {"Развернуть / свернуть вьюпорт", "Shift+Space", tcb.toggleViewportMax},
  };
  ProjectLoadOverlay loadOverlay;
  if (projectLoad.active()) {
    loadOverlay.active = true;
    loadOverlay.indeterminate =
        (projectLoad.stage == ProjectLoadStage::ReadingProject ||
         projectLoad.loader.total() == 0);
    loadOverlay.title = utf(projectLoad.targetPath.stem());
    loadOverlay.detail = projectLoad.statusLabel;
    loadOverlay.fraction = projectLoad.loader.fraction();
    loadOverlay.completed = projectLoad.loader.completed();
    loadOverlay.total = projectLoad.loader.total();
    loadOverlay.onCancel = [this] { cancelProjectLoad(true); };
  }
  drawQuickOverlays(overlays, assetBrowser.allRecursiveFiles, paletteActions,
                    [this](const fs::path &p) { import(p); },
                    assets.queue.size(), loadOverlay, palette, fonts, now);

  drawGameHudOverlay();
}

} // namespace fr
