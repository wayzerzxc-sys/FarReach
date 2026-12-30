#include "Dockspace.hpp"
#include <filesystem>
#include <imgui_internal.h>

namespace fr {
namespace ui = ImGui;

void DockLayout::buildDefault(ImGuiID dockId, ImVec2 workSize) {
  ui::DockBuilderRemoveNode(dockId);
  ui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
  ui::DockBuilderSetNodeSize(dockId, workSize);

  ImGuiID center = dockId;
  ImGuiID left = 0, right = 0, bottom = 0;

  // Tuned for 1600x900: Hierarchy ~16%, Inspector ~21.5% (344px), Bottom ~24.5%, Scene gets generous center!
  ui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.16f, &left, &center);
  ui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.255f, &right, &center);
  ui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.245f, &bottom, &center);

  // Left: Hierarchy
  ui::DockBuilderDockWindow(PanelIds::Hierarchy, left);

  // Center: Scene & Game tabs
  ui::DockBuilderDockWindow(PanelIds::Scene, center);
  ui::DockBuilderDockWindow(PanelIds::Game, center);

  // Right: Inspector & Environment tabs (clean separation, zero clutter!)
  ui::DockBuilderDockWindow(PanelIds::Inspector, right);
  ui::DockBuilderDockWindow(PanelIds::Environment, right);

  // Bottom: Asset Browser & Console tabs
  ui::DockBuilderDockWindow(PanelIds::Assets, bottom);
  ui::DockBuilderDockWindow(PanelIds::Console, bottom);

  ui::DockBuilderFinish(dockId);
  ui::SetWindowFocus(PanelIds::Scene);
  ui::SetWindowFocus(PanelIds::Inspector);
  ui::SetWindowFocus(PanelIds::Assets);
}

void DockLayout::beginFrame(const EditorPrefs &prefs, const ThemePalette &pal) {
  const ImGuiViewport *vp = ui::GetMainViewport();
  float menuH = ui::GetFrameHeight();
  float topOffset = menuH + toolbarHeight;
  float bottomOffset = prefs.showStatusBar ? statusHeight : 0.f;

  ImVec2 workPos{vp->WorkPos.x, vp->Pos.y + topOffset};
  ImVec2 workSize{vp->Size.x,
                  std::max(100.f, vp->Size.y - topOffset - bottomOffset)};

  ui::SetNextWindowPos(workPos);
  ui::SetNextWindowSize(workSize);
  ui::SetNextWindowViewport(vp->ID);

  ImGuiWindowFlags hostFlags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDocking;

  ui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
  ui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
  ui::Begin("##FarReachDockHost", nullptr, hostFlags);
  ui::PopStyleVar(3);

  dockspaceId = ui::GetID("FarReachDockSpace");

  if (!initialized) {
    initialized = true;
    std::error_code ec;
    if (!ui::GetIO().IniFilename ||
        !std::filesystem::exists(editorLayoutPath(), ec))
      resetRequested = true;
  }

  if (resetRequested) {
    resetRequested = false;
    viewportMaximized = false;
    buildDefault(dockspaceId, workSize);
  }

  // Keep root dockspace background transparent so Vulkan renders straight through Scene/Game!
  // Individual side/bottom panels draw their own solid bgPanel fill.
  ImGuiDockNodeFlags dockFlags = ImGuiDockNodeFlags_PassthruCentralNode;
  ui::PushStyleColor(ImGuiCol_WindowBg, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_DockingEmptyBg, {0, 0, 0, 0});
  ui::DockSpace(dockspaceId, {0.f, 0.f}, dockFlags);
  ui::PopStyleColor(2);
  (void)pal;
}

void DockLayout::endFrame() { ui::End(); }

} // namespace fr
