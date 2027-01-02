#include "ViewportPanel.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace fr {
namespace ui = ImGui;

// A separate transparent button keeps the menu clickable above the dock tab bar.
static void drawViewportMenu(const ViewportRect &rect, const ThemePalette &pal,
                             const ViewportCallbacks &cb, bool maximized) {
  const float side = ui::GetFrameHeight();
  if (rect.w < side * 3.f || rect.y < side)
    return;
  ui::SetNextWindowPos({rect.x + rect.w - side - 4.f, rect.y - side});
  ui::SetNextWindowSize({side, side});
  ui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
  ui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
  const bool visible = ui::Begin("##ViewportMenu", nullptr,
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing);
  ui::PopStyleVar(3);
  if (visible) {
    if (ui::InvisibleButton("##Menu", {side, side}))
      ui::OpenPopup("##ViewportOptions");
    const bool hot = ui::IsItemHovered() || ui::IsPopupOpen("##ViewportOptions");
    auto *dl = ui::GetWindowDrawList();
    auto p = ui::GetItemRectMin();
    if (hot)
      dl->AddRectFilled({p.x+1, p.y+1}, {p.x+side-1, p.y+side-1},
                        toU32(pal.bgHover), 4.f);
    for (int i = -1; i <= 1; ++i) {
      float y = std::floor(p.y + side * (0.5f + i * 0.16f));
      dl->AddLine({p.x + side * .23f, y}, {p.x + side * .77f, y},
                  toU32(hot ? pal.accent : pal.text), 1.5f);
    }
    if (ui::BeginPopup("##ViewportOptions")) {
      if (ui::MenuItem("Max", "F11"))
        cb.fullscreen();
      if (ui::MenuItem(maximized ? "Вернуть панели" : "Скрыть панели", "Shift+Space"))
        cb.toggleMaximize();
      ui::EndPopup();
    }
  }
  ui::End();
}

void ViewportState::startFocus(const Camera &cam, const glm::dvec3 &targetPos,
                               float dist) {
  focusStartPos = cam.position;
  glm::vec3 fwd = glm::normalize(cam.rotation * glm::vec3(0, 0, -1));
  focusTargetPos = targetPos - glm::dvec3(fwd * std::max(2.f, dist));
  focusProgress = 0.f;
  focusing = true;
}

void ViewportState::updateFocus(Camera &cam, float dt) {
  if (!focusing)
    return;
  focusProgress = std::min(1.f, focusProgress + dt * 6.5f);
  float t = 1.f - std::pow(1.f - focusProgress, 3.f); // smooth ease-out
  cam.position = focusStartPos + (focusTargetPos - focusStartPos) * double(t);
  if (focusProgress >= 1.f)
    focusing = false;
}

void drawViewportPanels(ViewportState &state, Project &doc,
                        SelectionState &sel, GizmoState &gizmo,
                        UndoHistory &undo, EditorPrefs &prefs,
                        DockLayout &dock, bool playing, bool paused,
                        const Game *liveGame, const ThemePalette &pal,
                        const EditorFonts &fonts, const ViewportCallbacks &cb,
                        double now) {
  state.gizmoInteracting = false;
  state.sceneHovered = false;
  state.gameHovered = false;
  bool sceneVisible = false;
  state.activeIsGame = false;
  const bool switchTab = playing != state.wasPlaying;
  state.wasPlaying = playing;
  if (switchTab) {
    auto *target = ui::FindWindowByName(playing ? PanelIds::Game : PanelIds::Scene);
    if (target && target->DockNode && target->DockNode->TabBar)
      target->DockNode->TabBar->NextSelectedTabId = target->TabId;
  }

  ImGuiWindowFlags vpFlags =
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
      ImGuiWindowFlags_NoBackground;

  // ── Scene Tab ──
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
  ui::PushStyleColor(ImGuiCol_WindowBg, {0, 0, 0, 0});
  ui::SetNextWindowBgAlpha(0.f);
  if (switchTab && !playing)
    ui::SetNextWindowFocus();
  if (ui::Begin(PanelIds::Scene, nullptr, vpFlags)) {
    sceneVisible = true;
    state.activeIsGame = false;
    ImVec2 p = ui::GetCursorScreenPos();
    ImVec2 sz = ui::GetContentRegionAvail();
    if (sz.x > 8.f && sz.y > 8.f)
      state.rect = {p.x, p.y, sz.x, sz.y};
    state.sceneHovered =
        ui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    // Reserve invisible rect for drag-drop acceptance
    ui::Dummy(sz);
    if (!playing && ui::BeginDragDropTarget()) {
      if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_MODEL")) {
        fs::path mp = fs::u8path(static_cast<const char *>(pl->Data));
        Ray r = screenToRay(doc.camera, state.rect, ui::GetIO().MousePos);
        glm::dvec3 dropPos{0, 0, 0};
        if (std::abs(r.dir.y) > 1e-4) {
          double t = -r.origin.y / r.dir.y;
          if (t > 0.1 && t < 200.0)
            dropPos = r.origin + r.dir * t;
          else
            dropPos = r.origin + r.dir * 6.0;
        } else {
          dropPos = r.origin + r.dir * 6.0;
        }
        if (cb.dropModel)
          cb.dropModel(mp, dropPos);
      }
      if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_SCRIPT")) {
        fs::path sp = fs::u8path(static_cast<const char *>(pl->Data));
        int hit = pickObject(doc, sel, doc.camera, state.rect,
                             ui::GetIO().MousePos, cb.pickCache);
        if (hit >= 0 && cb.dropScript)
          cb.dropScript(hit, sp);
      }
      ui::EndDragDropTarget();
    }

    auto *dl = ui::GetWindowDrawList();

    // Subtle border tint in Play Mode
    if (playing) {
      dl->AddRect({p.x + 1, p.y + 1}, {p.x + sz.x - 1, p.y + sz.y - 1},
                  toU32(pal.playTint, 0.85f), 0.f, 0, 2.5f);
    }

    // Scene wireframe overlays & interactive 3D gizmos
    if (!playing) {
      drawSceneOverlays(dl, doc, sel, doc.camera, state.rect, prefs, pal,
                        cb.pickCache);
      drawAnimationDebugOverlays(dl, doc, sel, doc.camera, state.rect, prefs,
                                 pal, cb.rig, nullptr, gizmo.selectedIkIndex);
      bool dirty = false;
      state.gizmoInteracting =
          gizmo.updateAndDraw(dl, doc, sel, doc.camera, state.rect, prefs, pal,
                              undo, dirty, now);
      if (dirty && cb.markDirty)
        cb.markDirty();
    } else if (liveGame) {
      drawAnimationDebugOverlays(dl, doc, sel, doc.camera, state.rect, prefs,
                                 pal, cb.rig, liveGame, -1);
    }

    // Floating compact top-left view mode pill (Perspective/Ortho + presets + grid)
    ui::SetCursorScreenPos({p.x + 10.f, p.y + 10.f});
    ui::PushStyleColor(ImGuiCol_ChildBg, {0.07f, 0.08f, 0.09f, 0.84f});
    ui::PushStyleColor(ImGuiCol_Border, pal.border);
    ui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.f);
    ui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.f);
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6.f, 3.f});
    if (ui::BeginChild("##vppill", {0.f, 0.f},
                       ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysAutoResize |
                           ImGuiChildFlags_AutoResizeX |
                           ImGuiChildFlags_AutoResizeY,
                       ImGuiWindowFlags_NoScrollbar)) {
      if (fonts.small)
        ui::PushFont(fonts.small);
      if (ui::SmallButton(state.orthographic ? "Орто" : "Персп.")) {
        state.orthographic = !state.orthographic;
        doc.camera.orthographic = state.orthographic;
        if (state.orthographic) {
          doc.camera.orthoSize = std::max(0.5f, state.orthoSize);
        } else {
          state.orthoSize = doc.camera.orthoSize;
        }
      }
      showTooltip("Переключить Перспективную / Ортографическую камеру");
      ui::SameLine(0, 4);
      if (ui::SmallButton("Вид"))
        ui::OpenPopup("##viewdir");
      if (ui::BeginPopup("##viewdir")) {
        auto snapView = [&](float yaw, float pitch) {
          doc.yaw = yaw;
          doc.pitch = pitch;
          doc.camera.rotation = orientation(yaw, pitch);
        };
        if (ui::MenuItem("Сверху (Top)")) snapView(0.f, -89.f);
        if (ui::MenuItem("Снизу (Bottom)")) snapView(0.f, 89.f);
        if (ui::MenuItem("Спереди (Front)")) snapView(0.f, 0.f);
        if (ui::MenuItem("Сзади (Back)")) snapView(180.f, 0.f);
        if (ui::MenuItem("Справа (Right)")) snapView(90.f, 0.f);
        if (ui::MenuItem("Слева (Left)")) snapView(-90.f, 0.f);
        ui::Separator();
        ui::SetNextItemWidth(130.f);
        if (doc.camera.orthographic) {
          if (ui::SliderFloat("Размер орто", &doc.camera.orthoSize, 0.5f, 100.f,
                              "%.1f м", ImGuiSliderFlags_Logarithmic)) {
            state.orthoSize = doc.camera.orthoSize;
            if (cb.markDirty)
              cb.markDirty();
          }
        } else if (ui::SliderFloat("FOV", &doc.camera.verticalFov, 25.f, 110.f,
                                   "%.0f°") &&
                   cb.markDirty) {
          cb.markDirty();
        }
        ui::SetNextItemWidth(130.f);
        if (ui::SliderFloat("Near", &doc.camera.nearPlane, 0.005f, 0.5f,
                            "%.3f м", ImGuiSliderFlags_Logarithmic) &&
            cb.markDirty)
          cb.markDirty();
        showTooltip("Ближняя плоскость отсечения камеры (как Near Clip Plane в Unity)");
        ui::Separator();
        if (ui::MenuItem("Сброс камеры", "Home") && cb.resetCamera)
          cb.resetCamera();
        ui::EndPopup();
      }
      ui::SameLine(0, 4);
      if (ui::SmallButton("Сетка"))
        ui::OpenPopup("##gridcfg");
      if (ui::BeginPopup("##gridcfg")) {
        ui::Checkbox("Показывать сетку (G)", &prefs.showGrid);
        ui::SliderFloat("Прозрачность", &doc.env.gridOpacity, 0.f, 1.f, "%.2f");
        ui::Separator();
        ui::Checkbox("Скелет", &prefs.showSkeleton);
        ui::Checkbox("Имена костей", &prefs.showBoneNames);
        ui::Checkbox("IK цели и pole", &prefs.showIKTargets);
        ui::Checkbox("Лучи ног (Foot IK)", &prefs.showFootRays);
        ui::Checkbox("Траектория Root Motion", &prefs.showRootMotionPath);
        ui::EndPopup();
      }
      ui::SameLine(0, 8);
      if (ui::SmallButton(dock.viewportMaximized ? "Свернуть" : "Макс."))
        if (cb.toggleMaximize)
          cb.toggleMaximize();
      if (fonts.small)
        ui::PopFont();
    }
    ui::EndChild();
    ui::PopStyleVar(3);
    ui::PopStyleColor(2);

    // Wireframe projection box overlay for selected Decal entities
    if (!playing && sel.primary >= 0 && sel.primary < int(doc.objects.size())) {
      const auto &selObj = doc.objects[sel.primary];
      Decal dec{};
      if (readDecal(selObj, dec) && dec.enabled) {
        glm::quat rot = orientation(selObj.angles.y, selObj.angles.x, selObj.angles.z);
        glm::vec3 h = dec.size * selObj.scale * 0.5f;
        glm::vec3 local[8] = {
            {-h.x, -h.y, -h.z}, {h.x, -h.y, -h.z}, {h.x, h.y, -h.z}, {-h.x, h.y, -h.z},
            {-h.x, -h.y,  h.z}, {h.x, -h.y,  h.z}, {h.x, h.y,  h.z}, {-h.x, h.y,  h.z}};
        ImVec2 scr[8]{};
        bool vis[8]{};
        for (int i = 0; i < 8; ++i)
          vis[i] = projectPoint(doc.camera, state.rect,
                                selObj.pos + glm::dvec3(rot * local[i]), scr[i]);
        static const int edges[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0},
            {4, 5}, {5, 6}, {6, 7}, {7, 4},
            {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        const ImU32 col = toU32(pal.accent, 0.9f);
        for (auto &e : edges)
          if (vis[e[0]] && vis[e[1]])
            dl->AddLine(scr[e[0]], scr[e[1]], col, 1.5f);
      }
      WaterSurface ws{};
      if (readWaterSurface(selObj, ws) && ws.enabled) {
        glm::vec2 h = ws.size * glm::vec2(selObj.scale.x, selObj.scale.z) * 0.5f;
        glm::dvec3 corners[4] = {
            selObj.pos + glm::dvec3(-h.x, 0.0, -h.y),
            selObj.pos + glm::dvec3( h.x, 0.0, -h.y),
            selObj.pos + glm::dvec3( h.x, 0.0,  h.y),
            selObj.pos + glm::dvec3(-h.x, 0.0,  h.y)};
        ImVec2 scr[4]{};
        bool vis[4]{};
        for (int i = 0; i < 4; ++i)
          vis[i] = projectPoint(doc.camera, state.rect, corners[i], scr[i]);
        const ImU32 wcol = IM_COL32(64, 210, 245, 220);
        for (int i = 0; i < 4; ++i) {
          int j = (i + 1) % 4;
          if (vis[i] && vis[j])
            dl->AddLine(scr[i], scr[j], wcol, 1.8f);
        }
      }
      FluidEmitter fe{};
      if (readFluidEmitter(selObj, fe) && fe.enabled) {
        glm::quat q(glm::radians(selObj.angles));
        glm::vec3 d = glm::length(fe.direction) > 1e-5f
                          ? glm::normalize(fe.direction)
                          : glm::vec3(0.f, 0.f, 1.f);
        glm::dvec3 p0 = selObj.pos + glm::dvec3(q * fe.localOffset);
        glm::dvec3 p1 = p0 + glm::dvec3(q * d) * 1.25;
        ImVec2 s0{}, s1{};
        if (projectPoint(doc.camera, state.rect, p0, s0) &&
            projectPoint(doc.camera, state.rect, p1, s1)) {
          ImU32 fcol = IM_COL32(int(std::clamp(fe.color.r, 0.f, 1.f) * 255),
                                int(std::clamp(fe.color.g, 0.f, 1.f) * 255),
                                int(std::clamp(fe.color.b, 0.f, 1.f) * 255), 235);
          dl->AddCircleFilled(s0, 4.5f, fcol);
          dl->AddLine(s0, s1, fcol, 2.2f);
          dl->AddCircle(s1, 3.0f, fcol, 12, 1.6f);
        }
      }
      Vehicle veh{};
      if (readVehicle(selObj, veh) && veh.enabled) {
        const glm::quat q(glm::radians(selObj.angles));
        const glm::vec3 scl = glm::max(selObj.scale, glm::vec3(0.01f));
        const glm::vec3 h = veh.chassisSize * scl * 0.5f;
        const glm::vec3 off = veh.chassisOffset * scl;
        glm::vec3 local[8] = {
            off + glm::vec3(-h.x, -h.y, -h.z), off + glm::vec3(h.x, -h.y, -h.z),
            off + glm::vec3( h.x,  h.y, -h.z), off + glm::vec3(-h.x, h.y, -h.z),
            off + glm::vec3(-h.x, -h.y,  h.z), off + glm::vec3(h.x, -h.y,  h.z),
            off + glm::vec3( h.x,  h.y,  h.z), off + glm::vec3(-h.x, h.y,  h.z)};
        ImVec2 scr[8]{};
        bool vis[8]{};
        for (int i = 0; i < 8; ++i)
          vis[i] = projectPoint(doc.camera, state.rect,
                                selObj.pos + glm::dvec3(q * local[i]), scr[i]);
        static const int edges[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0},
            {4, 5}, {5, 6}, {6, 7}, {7, 4},
            {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        const ImU32 bodyCol = IM_COL32(250, 150, 68, 220);
        for (auto &e : edges)
          if (vis[e[0]] && vis[e[1]])
            dl->AddLine(scr[e[0]], scr[e[1]], bodyCol, 1.5f);

        // Center-of-mass marker + forward direction arrow
        glm::vec3 fwd = veh.forward;
        fwd.y = 0.f;
        fwd = glm::length(fwd) > 1e-4f ? glm::normalize(fwd) : glm::vec3(0.f, 0.f, 1.f);
        glm::dvec3 comW =
            selObj.pos + glm::dvec3(q * ((veh.chassisOffset + veh.centerOfMassOffset) * scl));
        ImVec2 comS{}, fwdS{};
        if (projectPoint(doc.camera, state.rect, comW, comS)) {
          dl->AddCircleFilled(comS, 4.0f, IM_COL32(255, 225, 80, 240));
          if (projectPoint(doc.camera, state.rect,
                           comW + glm::dvec3(q * (fwd * std::max(1.2f, h.z * 0.9f))), fwdS)) {
            dl->AddLine(comS, fwdS, toU32(pal.accent, 0.95f), 2.2f);
            dl->AddCircleFilled(fwdS, 3.0f, toU32(pal.accent, 0.95f));
          }
        }

        // Suspension struts & wheel rings
        for (const auto &w : veh.wheels) {
          glm::vec3 attach = w.position * scl;
          float restLen = 0.5f * (w.suspensionMin + w.suspensionMax) * scl.y;
          float maxLen = w.suspensionMax * scl.y;
          float rad = std::max(0.05f, w.radius * scl.y);
          glm::dvec3 pTop = selObj.pos + glm::dvec3(q * attach);
          glm::dvec3 pBot = selObj.pos + glm::dvec3(q * (attach - glm::vec3(0.f, maxLen, 0.f)));
          glm::dvec3 pCenter = selObj.pos + glm::dvec3(q * (attach - glm::vec3(0.f, restLen, 0.f)));
          ImVec2 sTop{}, sBot{};
          if (projectPoint(doc.camera, state.rect, pTop, sTop) &&
              projectPoint(doc.camera, state.rect, pBot, sBot)) {
            dl->AddLine(sTop, sBot, IM_COL32(220, 225, 235, 190), 1.4f);
            dl->AddCircleFilled(sTop, 2.5f, IM_COL32(220, 225, 235, 210));
          }
          const ImU32 wCol = w.maxSteerAngle > 1.f
                                 ? IM_COL32(95, 235, 145, 235)
                                 : (w.driven ? IM_COL32(250, 185, 70, 235)
                                             : IM_COL32(90, 200, 245, 235));
          constexpr int kSeg = 16;
          ImVec2 ring[kSeg]{};
          bool ringVis[kSeg]{};
          for (int si = 0; si < kSeg; ++si) {
            float ang = (float(si) / float(kSeg)) * 6.2831853f;
            glm::vec3 offLocal = fwd * (std::cos(ang) * rad) +
                                 glm::vec3(0.f, std::sin(ang) * rad, 0.f);
            ringVis[si] = projectPoint(
                doc.camera, state.rect, pCenter + glm::dvec3(q * offLocal), ring[si]);
          }
          for (int si = 0; si < kSeg; ++si) {
            int nj = (si + 1) % kSeg;
            if (ringVis[si] && ringVis[nj])
              dl->AddLine(ring[si], ring[nj], wCol, 1.8f);
          }
        }
      }
    }

    // Interactive Orientation Cube (top-right corner of viewport)
    if (prefs.showOrientationCube && sz.x > 180.f && sz.y > 160.f) {
      ImVec2 cubeCenter{p.x + sz.x - 48.f, p.y + 48.f};
      auto cubeRes = drawOrientationCube(
          dl, doc.camera, cubeCenter, 72.f, pal, fonts,
          !ImGui::IsMouseDown(ImGuiMouseButton_Right));
      if (cubeRes.clicked) {
        doc.yaw = cubeRes.targetYaw;
        doc.pitch = cubeRes.targetPitch;
        doc.camera.rotation = orientation(doc.yaw, doc.pitch);
        state.gizmoInteracting = true;
      }
    }

    // Compact navigation hint pill (bottom-left)
    if (sz.x > 340.f && sz.y > 120.f) {
      const char *hintTxt =
          playing ? "ПКМ+WASD/QE полёт  |  Колесо приближение"
                  : "ПКМ+WASD/QE полёт  |  W/E/R гизмо  |  F фокус  |  ЛКМ выбор";
      if (fonts.small)
        ui::PushFont(fonts.small);
      ImVec2 ts = ui::CalcTextSize(hintTxt);
      ImVec2 hp{p.x + 10.f, p.y + sz.y - ts.y - 12.f};
      dl->AddRectFilled({hp.x - 6.f, hp.y - 3.f},
                        {hp.x + ts.x + 6.f, hp.y + ts.y + 3.f},
                        IM_COL32(14, 16, 20, 175), 4.f);
      dl->AddText(hp, IM_COL32(205, 212, 224, 210), hintTxt);
      if (fonts.small)
        ui::PopFont();
    }

    // Left-click geometry picking (when not dragging gizmo, cube, or RMB flying)
    if (!playing && !state.gizmoInteracting && state.sceneHovered &&
        !ui::IsMouseDown(ImGuiMouseButton_Right) &&
        ui::IsMouseClicked(ImGuiMouseButton_Left)) {
      ImVec2 mp = ui::GetIO().MousePos;
      // Ignore clicks on floating pill bar
      bool onPill = (mp.x >= p.x + 8.f && mp.x <= p.x + 310.f &&
                     mp.y >= p.y + 8.f && mp.y <= p.y + 40.f);
      if (!onPill) {
        int picked =
            pickObject(doc, sel, doc.camera, state.rect, mp, cb.pickCache);
        if (picked >= 0) {
          if (ui::GetIO().KeyCtrl)
            sel.toggle(doc.objects, picked);
          else
            sel.selectSingle(doc.objects, picked);
        } else if (!ui::GetIO().KeyCtrl) {
          sel.clear();
        }
      }
    }
  }
  ui::End();
  ui::PopStyleColor();
  ui::PopStyleVar();

  // ── Game Tab ──
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
  ui::PushStyleColor(ImGuiCol_WindowBg, {0, 0, 0, 0});
  ui::SetNextWindowBgAlpha(0.f);
  if (switchTab && playing)
    ui::SetNextWindowFocus();
  if (ui::Begin(PanelIds::Game, nullptr, vpFlags)) {
    // Split docks share a single render target. Route it to the focused view.
    state.activeIsGame = !sceneVisible || ui::IsWindowFocused();
    ImVec2 p = ui::GetCursorScreenPos();
    ImVec2 sz = ui::GetContentRegionAvail();
    if (sz.x > 8.f && sz.y > 8.f && state.activeIsGame)
      state.rect = {p.x, p.y, sz.x, sz.y};
    state.gameHovered = ui::IsWindowHovered();

    auto *dl = ui::GetWindowDrawList();
    if (playing) {
      dl->AddRect({p.x + 1, p.y + 1}, {p.x + sz.x - 1, p.y + sz.y - 1},
                  toU32(pal.playTint, 0.9f), 0.f, 0, 2.5f);
      if (paused) {
        const char *pt = "ПАУЗА";
        ImVec2 ts = ui::CalcTextSize(pt);
        ImVec2 bp{p.x + sz.x * 0.5f - ts.x * 0.5f - 10.f, p.y + 12.f};
        dl->AddRectFilled(bp, {bp.x + ts.x + 20.f, bp.y + ts.y + 8.f},
                          toU32(pal.playTint, 0.92f), 4.f);
        dl->AddText({bp.x + 10.f, bp.y + 4.f}, toU32(pal.accentInk), pt);
      }
    } else if (!sceneVisible) {
      const char *gt = "Нажмите Play (F5) для запуска игры";
      ImVec2 ts = ui::CalcTextSize(gt);
      dl->AddText({p.x + (sz.x - ts.x) * 0.5f, p.y + 16.f},
                  toU32(pal.textMuted), gt);
    }
  }
  ui::End();
  ui::PopStyleColor();
  ui::PopStyleVar();
  drawViewportMenu(state.rect, pal, cb, dock.viewportMaximized);
}

} // namespace fr
