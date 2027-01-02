#pragma once
#include "../ui/Theme.hpp"
#include "../ui/Widgets.hpp"
#include <Game.hpp>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace fr {

struct PaletteAction {
  std::string label;
  std::string shortcut;
  std::function<void()> run;
};

struct QuickOverlaysState {
  bool showAssetFinder = false;
  bool showCommandPalette = false;
  char assetQuery[128]{};
  char cmdQuery[128]{};
  bool focusAssetInput = false;
  bool focusCmdInput = false;
  std::deque<ToastMessage> toasts;

  void openAssetFinder();
  void openCommandPalette();
  void pushToast(const std::string &text, ToastMessage::Level level,
                 double now, double duration = 3.2);
};

struct ProjectLoadOverlay {
  bool active = false;
  bool indeterminate = false;
  std::string title;
  std::string detail;
  float fraction = 0.f;
  size_t completed = 0;
  size_t total = 0;
  std::function<void()> onCancel;
};

void drawQuickOverlays(QuickOverlaysState &state,
                       const std::vector<fs::path> &allAssets,
                       const std::vector<PaletteAction> &actions,
                       const std::function<void(const fs::path &)> &onOpenAsset,
                       size_t importQueueSize,
                       const ProjectLoadOverlay &projectLoad,
                       const ThemePalette &pal,
                       const EditorFonts &fonts, double now);

} // namespace fr
