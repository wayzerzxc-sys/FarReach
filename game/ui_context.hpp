#pragma once
#include "ui_style.hpp"
#include <deque>
#include <functional>

namespace fr {

struct UIAssetMetrics {
  std::function<glm::vec2(const std::string &fontPath, float fontSize,
                          const std::string &text, float wrapWidth, bool bold)>
      measureText;
  std::function<glm::vec2(const std::string &imagePath)> imageSize;
};

class UIContext {
  std::unordered_map<std::string, UIWidget> widgets_;
  std::vector<std::string> drawOrder_; // sorted parent->child / z-order cache
  std::unordered_map<std::string, UITheme> themes_;
  UITheme activeTheme_ = defaultUITheme();
  std::unordered_map<std::string, UIStyle> styles_;
  std::vector<UIAnimation> animations_;
  std::deque<UIEvent> events_;

  uint64_t nextOrder_ = 1;
  uint64_t autoIdCounter_ = 1;
  std::string hoveredId_;
  std::string pressedId_;
  std::string focusedId_;
  std::string activeSliderId_;
  std::string openDropdownId_;
  std::string activeScrollId_;
  float scrollDragOffsetY_ = 0.f;

  // Drag & drop state
  std::string dragCandidateId_;
  glm::vec2 dragStartPos_{};
  std::string draggingId_;
  std::string dragPayload_;
  glm::vec2 dragPos_{};
  glm::vec2 dragOffset_{};

  // Tooltip tracking
  float hoverTime_ = 0.f;
  std::string lastTooltipTarget_;
  std::string activeTooltipId_;

  // Viewport / scale cache
  float vpX_ = 0.f, vpY_ = 0.f, vpW_ = 1280.f, vpH_ = 720.f;
  float uiScale_ = 1.f;
  float dpiScale_ = 1.f;
  float virtualW_ = 1280.f, virtualH_ = 720.f;

  // Frame state flags
  bool blocksGameInput_ = false;
  bool wantsCursorUnlock_ = false;
  bool wantsTextInput_ = false;
  bool dirtyStyle_ = true;
  bool releaseUnusedRequested_ = false;

  // Key rebinding capture
  bool listeningKey_ = false;
  entt::entity listenOwner_ = entt::null;
  uint64_t listenEpoch_ = 0;
  uint64_t listenCallbackId_ = 0;

  // Text input blink timer
  float clock_ = 0.f;
  float navRepeatTimer_ = 0.f;
  int lastNavDir_ = 0;

  UIAssetMetrics metrics_;

public:
  UIContext();

  void setMetrics(UIAssetMetrics metrics) { metrics_ = std::move(metrics); }

  // Theme & Style management
  void registerTheme(const std::string &name, UITheme theme);
  void setTheme(UITheme theme);
  bool switchTheme(const std::string &name);
  const UITheme &theme() const { return activeTheme_; }
  void setStyle(const std::string &name, UIStyle style);
  const UIStyle *findStyle(const std::string &name) const;
  const std::unordered_map<std::string, UIStyle> &styles() const {
    return styles_;
  }
  void markStylesDirty() { dirtyStyle_ = true; }

  // Widget CRUD
  std::string nextAutoId(UIWidgetType type);
  UIWidget &upsert(const std::string &id, UIWidgetType type, entt::entity owner,
                   uint64_t epoch);
  UIWidget *find(const std::string &id);
  const UIWidget *find(const std::string &id) const;
  bool remove(const std::string &id);
  void clearAll();
  void clearByOwner(entt::entity owner);
  void invalidateOwnerEpoch(entt::entity owner, uint64_t newEpoch);
  void reparent(const std::string &id, const std::string &newParentId);
  const std::unordered_map<std::string, UIWidget> &widgets() const {
    return widgets_;
  }
  std::unordered_map<std::string, UIWidget> &widgetsMut() { return widgets_; }

  // Focus
  void focus(const std::string &id);
  void blur();
  const std::string &focusedId() const { return focusedId_; }
  const std::string &hoveredId() const { return hoveredId_; }
  const std::string &pressedId() const { return pressedId_; }
  const std::string &openDropdownId() const { return openDropdownId_; }
  void closeDropdown() {
    if (!openDropdownId_.empty()) {
      if (auto *w = find(openDropdownId_))
        w->dropdownOpen = false;
      openDropdownId_.clear();
    }
  }

  // Drag & drop getters for renderer
  const std::string &draggingId() const { return draggingId_; }
  glm::vec2 dragPos() const { return dragPos_; }
  glm::vec2 dragOffset() const { return dragOffset_; }

  // Tooltip getter for renderer
  const std::string &activeTooltipId() const { return activeTooltipId_; }
  float clock() const { return clock_; }

  // Key rebinding capture
  void startKeyListen(entt::entity owner, uint64_t epoch, uint64_t callbackId);
  bool isListeningKey() const { return listeningKey_; }
  void cancelKeyListen() { listeningKey_ = false; }

  // Animations
  void addAnimation(UIAnimation anim);
  void stopAnimations(const std::string &widgetId);
  void clearAnimationsByOwner(entt::entity owner);

  // Per-frame update (runs even when game.is_paused() == true!)
  void update(float unscaledDt, const UIInputFrame &input);
  void layout(float vx, float vy, float vw, float vh, float dpiScale = 1.f);
  void processInput(float unscaledDt, const UIInputFrame &input);
  void updateStylesAndAnimations(float unscaledDt);

  // Viewport info
  float uiScale() const { return uiScale_; }
  float virtualWidth() const { return virtualW_; }
  float virtualHeight() const { return virtualH_; }
  UIRect viewportRect() const { return {vpX_, vpY_, vpW_, vpH_}; }

  // Input/cursor blocking queries
  bool blocksInput() const { return blocksGameInput_; }
  bool wantsCursorUnlock() const { return wantsCursorUnlock_; }
  bool wantsTextInput() const { return wantsTextInput_; }
  bool hasActiveModal() const;

  // Events
  void pushEvent(UIEvent ev);
  bool popEvent(UIEvent &out);
  bool hasEvents() const { return !events_.empty(); }

  // Resource eviction flag
  void requestReleaseUnused() { releaseUnusedRequested_ = true; }
  bool consumeReleaseUnused() {
    bool r = releaseUnusedRequested_;
    releaseUnusedRequested_ = false;
    return r;
  }

  // Draw order (computed by layout)
  const std::vector<std::string> &drawOrder() const { return drawOrder_; }

  // Helpers
  static UIState computeState(const UIWidget &w);
  void applyAnimatedOverrides(const UIWidget &w, UIResolvedStyle &s) const;
  std::vector<std::string> sortedChildren(const UIWidget &parent) const;
  std::vector<std::string> sortedRoots() const;

private:
  void detachFromParent(UIWidget &w);
  void removeRecursive(const std::string &id);
  void collectFocusable(std::vector<std::string> &out) const;
  void cycleFocus(int dir);
  void moveFocusSpatial(int dx, int dy);
  void activateWidget(UIWidget &w);
  void emitCallback(UIWidget &w, const char *eventName,
                    UIEvent::ArgKind kind = UIEvent::ArgKind::None,
                    double num = 0.0, bool flag = false,
                    const std::string &str = {}, const std::string &str2 = {});
  void measureWidget(UIWidget &w, float availW, float availH, float scale);
  void layoutWidget(UIWidget &w, const UIRect &parentRect,
                    const UIRect &parentClip, float scale);
  void rebuildDrawOrder();
  void refreshFlags();
  std::string hitTest(float mx, float my, bool wantDropTarget) const;
};

} // namespace fr
