#include "ui_context.hpp"
#include <algorithm>
#include <cmath>

namespace fr {

UIContext::UIContext() { themes_["default"] = activeTheme_; }

void UIContext::registerTheme(const std::string &name, UITheme theme) {
  theme.name = name;
  themes_[name] = std::move(theme);
}

void UIContext::setTheme(UITheme theme) {
  std::string name = theme.name.empty() ? "default" : theme.name;
  theme.name = name;
  themes_[name] = theme;
  activeTheme_ = std::move(theme);
  dirtyStyle_ = true;
}

bool UIContext::switchTheme(const std::string &name) {
  auto it = themes_.find(name);
  if (it == themes_.end())
    return false;
  activeTheme_ = it->second;
  dirtyStyle_ = true;
  return true;
}

void UIContext::setStyle(const std::string &name, UIStyle style) {
  styles_[name] = std::move(style);
  dirtyStyle_ = true;
}

const UIStyle *UIContext::findStyle(const std::string &name) const {
  auto it = styles_.find(name);
  return it != styles_.end() ? &it->second : nullptr;
}

std::string UIContext::nextAutoId(UIWidgetType type) {
  return std::string(widgetTypeName(type)) + "_" +
         std::to_string(autoIdCounter_++);
}

UIWidget &UIContext::upsert(const std::string &id, UIWidgetType type,
                            entt::entity owner, uint64_t epoch) {
  auto it = widgets_.find(id);
  if (it == widgets_.end()) {
    UIWidget w;
    w.id = id;
    w.type = type;
    w.owner = owner;
    w.ownerEpoch = epoch;
    w.order = nextOrder_++;
    w.createdOrder = w.order;
    w.focusable =
        (type == UIWidgetType::Button || type == UIWidgetType::ImageButton ||
         type == UIWidgetType::Slider || type == UIWidgetType::Checkbox ||
         type == UIWidgetType::Toggle || type == UIWidgetType::Dropdown ||
         type == UIWidgetType::Radio || type == UIWidgetType::Input ||
         type == UIWidgetType::List || type == UIWidgetType::Tabs);
    if (!w.blocksInputExplicit) {
      w.blocksInput =
          (w.focusable || type == UIWidgetType::Modal ||
           type == UIWidgetType::Scroll || type == UIWidgetType::Dropdown);
    }
    if (type == UIWidgetType::Modal) {
      w.anchor = {0.5f, 0.5f, 0.5f, 0.5f};
      w.pivot = {0.5f, 0.5f};
      w.layout = UILayoutMode::Vertical;
      w.zIndex = 1000;
      w.showCursor = true;
      w.blocksInput = true;
      w.clip = true;
    } else if (type == UIWidgetType::Scroll) {
      w.clip = true;
      w.layout = UILayoutMode::Vertical;
    } else if (type == UIWidgetType::Tooltip) {
      w.zIndex = 2000;
      w.blocksInput = false;
      w.interactive = false;
    } else if (type == UIWidgetType::Text || type == UIWidgetType::RichText ||
               type == UIWidgetType::Image || type == UIWidgetType::Progress ||
               type == UIWidgetType::Separator) {
      w.interactive = false;
      w.blocksInput = false;
    } else if (type == UIWidgetType::Panel) {
      w.interactive = false;
      w.blocksInput = false;
    }
    it = widgets_.emplace(id, std::move(w)).first;
    dirtyStyle_ = true;
  } else {
    auto &w = it->second;
    w.type = type;
    w.owner = owner;
    w.ownerEpoch = epoch;
  }
  return it->second;
}

UIWidget *UIContext::find(const std::string &id) {
  auto it = widgets_.find(id);
  return it != widgets_.end() ? &it->second : nullptr;
}

const UIWidget *UIContext::find(const std::string &id) const {
  auto it = widgets_.find(id);
  return it != widgets_.end() ? &it->second : nullptr;
}

void UIContext::detachFromParent(UIWidget &w) {
  if (w.parentId.empty())
    return;
  if (auto *p = find(w.parentId)) {
    std::erase(p->children, w.id);
  }
  w.parentId.clear();
}

void UIContext::removeRecursive(const std::string &id) {
  auto it = widgets_.find(id);
  if (it == widgets_.end())
    return;
  auto kids = it->second.children;
  for (const auto &cid : kids)
    removeRecursive(cid);
  if (hoveredId_ == id)
    hoveredId_.clear();
  if (pressedId_ == id)
    pressedId_.clear();
  if (focusedId_ == id)
    focusedId_.clear();
  if (activeSliderId_ == id)
    activeSliderId_.clear();
  if (openDropdownId_ == id)
    openDropdownId_.clear();
  if (activeScrollId_ == id)
    activeScrollId_.clear();
  if (draggingId_ == id)
    draggingId_.clear();
  if (dragCandidateId_ == id)
    dragCandidateId_.clear();
  if (activeTooltipId_ == id)
    activeTooltipId_.clear();
  stopAnimations(id);
  widgets_.erase(id);
}

bool UIContext::remove(const std::string &id) {
  auto *w = find(id);
  if (!w)
    return false;
  detachFromParent(*w);
  removeRecursive(id);
  dirtyStyle_ = true;
  refreshFlags();
  return true;
}

void UIContext::clearAll() {
  widgets_.clear();
  drawOrder_.clear();
  animations_.clear();
  events_.clear();
  hoveredId_.clear();
  pressedId_.clear();
  focusedId_.clear();
  activeSliderId_.clear();
  openDropdownId_.clear();
  activeScrollId_.clear();
  draggingId_.clear();
  dragCandidateId_.clear();
  activeTooltipId_.clear();
  lastTooltipTarget_.clear();
  hoverTime_ = 0.f;
  listeningKey_ = false;
  blocksGameInput_ = false;
  wantsCursorUnlock_ = false;
  wantsTextInput_ = false;
  dirtyStyle_ = true;
}

void UIContext::clearByOwner(entt::entity owner) {
  std::vector<std::string> ids;
  for (const auto &[id, w] : widgets_) {
    if (w.owner == owner)
      ids.push_back(id);
  }
  for (const auto &id : ids)
    remove(id);
  clearAnimationsByOwner(owner);
  std::erase_if(events_, [&](const UIEvent &e) { return e.owner == owner; });
  if (listeningKey_ && listenOwner_ == owner)
    listeningKey_ = false;
}

void UIContext::invalidateOwnerEpoch(entt::entity owner, uint64_t newEpoch) {
  // Drop stale callbacks & events from previous Lua VM epoch without destroying
  // widgets that may still be visually active.
  for (auto &[_, w] : widgets_) {
    if (w.owner == owner && w.ownerEpoch != newEpoch) {
      w.callbacks.clear();
      w.ownerEpoch = newEpoch;
    }
  }
  std::erase_if(events_, [&](const UIEvent &e) {
    return e.owner == owner && e.ownerEpoch != newEpoch;
  });
  for (auto &a : animations_) {
    if (a.owner == owner && a.ownerEpoch != newEpoch)
      a.onCompleteCb = 0;
  }
  if (listeningKey_ && listenOwner_ == owner && listenEpoch_ != newEpoch)
    listeningKey_ = false;
}

void UIContext::reparent(const std::string &id,
                         const std::string &newParentId) {
  auto *w = find(id);
  if (!w)
    return;
  if (w->parentId == newParentId)
    return;
  // Prevent cycles
  if (!newParentId.empty()) {
    std::string cur = newParentId;
    while (!cur.empty()) {
      if (cur == id)
        return;
      auto *p = find(cur);
      cur = p ? p->parentId : std::string{};
    }
  }
  detachFromParent(*w);
  if (!newParentId.empty()) {
    if (auto *p = find(newParentId)) {
      w->parentId = newParentId;
      if (std::find(p->children.begin(), p->children.end(), id) ==
          p->children.end())
        p->children.push_back(id);
    }
  }
}

void UIContext::focus(const std::string &id) {
  if (focusedId_ == id)
    return;
  if (!focusedId_.empty()) {
    if (auto *prev = find(focusedId_)) {
      prev->focused = false;
      emitCallback(*prev, "on_blur");
    }
    focusedId_.clear();
  }
  if (!id.empty()) {
    if (auto *w = find(id); w && w->enabled && w->visible) {
      w->focused = true;
      focusedId_ = id;
      emitCallback(*w, "on_focus");
    }
  }
  refreshFlags();
}

void UIContext::blur() { focus(""); }

void UIContext::startKeyListen(entt::entity owner, uint64_t epoch,
                               uint64_t callbackId) {
  listeningKey_ = true;
  listenOwner_ = owner;
  listenEpoch_ = epoch;
  listenCallbackId_ = callbackId;
}

void UIContext::addAnimation(UIAnimation anim) {
  // Replace any existing animation targeting the same widget & property.
  std::erase_if(animations_, [&](const UIAnimation &a) {
    return a.widgetId == anim.widgetId && a.prop == anim.prop;
  });
  animations_.push_back(std::move(anim));
}

void UIContext::stopAnimations(const std::string &widgetId) {
  std::erase_if(animations_,
                [&](const UIAnimation &a) { return a.widgetId == widgetId; });
}

void UIContext::clearAnimationsByOwner(entt::entity owner) {
  std::erase_if(animations_,
                [&](const UIAnimation &a) { return a.owner == owner; });
}

void UIContext::pushEvent(UIEvent ev) {
  if (events_.size() < 512)
    events_.push_back(std::move(ev));
}

bool UIContext::popEvent(UIEvent &out) {
  if (events_.empty())
    return false;
  out = std::move(events_.front());
  events_.pop_front();
  return true;
}

void UIContext::emitCallback(UIWidget &w, const char *eventName,
                             UIEvent::ArgKind kind, double num, bool flag,
                             const std::string &str, const std::string &str2) {
  auto it = w.callbacks.find(eventName);
  if (it == w.callbacks.end() || it->second == 0)
    return;
  UIEvent ev;
  ev.owner = w.owner;
  ev.ownerEpoch = w.ownerEpoch;
  ev.callbackId = it->second;
  ev.widgetId = w.id;
  ev.name = eventName;
  ev.kind = kind;
  ev.num = num;
  ev.flag = flag;
  ev.str = str;
  ev.str2 = str2;
  pushEvent(std::move(ev));
}

UIState UIContext::computeState(const UIWidget &w) {
  if (!w.enabled)
    return UIState::Disabled;
  if (w.pressed)
    return UIState::Pressed;
  if (w.selected)
    return UIState::Selected;
  if (w.hovered)
    return UIState::Hover;
  if (w.focused)
    return UIState::Focused;
  return UIState::Normal;
}

void UIContext::applyAnimatedOverrides(const UIWidget &w,
                                       UIResolvedStyle &s) const {
  s.opacity = std::clamp(s.opacity * w.animOpacity, 0.f, 1.f);
  s.offsetX += w.animOffsetX;
  s.offsetY += w.animOffsetY;
  s.scaleX *= w.animScaleX;
  s.scaleY *= w.animScaleY;
  if (w.hasAnimBg)
    s.background = w.animBg;
  if (w.hasAnimColor)
    s.color = w.animColor;
  if (w.hasAnimBorder)
    s.borderColor = w.animBorder;
  if (w.hasAnimRadius)
    s.radius = UIRadius::all(w.animRadius);
  if (w.hasAnimBorderW)
    s.borderWidth = w.animBorderW;
  if (w.hasAnimFontSize)
    s.fontSize = w.animFontSize;
  if (w.hasAnimGlowSize) {
    s.glow.enabled = w.animGlowSize > 0.01f;
    s.glow.size = w.animGlowSize;
  }
}

void UIContext::updateStylesAndAnimations(float unscaledDt) {
  clock_ += unscaledDt;

  // 1. Advance active tween animations (works even when paused!).
  for (auto &a : animations_) {
    auto *w = find(a.widgetId);
    if (!w) {
      a.done = true;
      continue;
    }
    if (a.delay > 0.f) {
      a.delay -= unscaledDt;
      continue;
    }
    if (!a.started) {
      a.started = true;
      switch (a.prop) {
      case UIAnimProp::Opacity:
        a.fromF = w->animOpacity;
        break;
      case UIAnimProp::OffsetX:
        a.fromF = w->animOffsetX;
        break;
      case UIAnimProp::OffsetY:
        a.fromF = w->animOffsetY;
        break;
      case UIAnimProp::Scale:
        a.fromF = w->animScaleX;
        break;
      case UIAnimProp::ScaleX:
        a.fromF = w->animScaleX;
        break;
      case UIAnimProp::ScaleY:
        a.fromF = w->animScaleY;
        break;
      case UIAnimProp::X:
        a.fromF = w->x.value;
        break;
      case UIAnimProp::Y:
        a.fromF = w->y.value;
        break;
      case UIAnimProp::Width:
        a.fromF = w->width.value;
        break;
      case UIAnimProp::Height:
        a.fromF = w->height.value;
        break;
      case UIAnimProp::Radius:
        a.fromF = w->hasAnimRadius ? w->animRadius : w->resolved.radius.tl;
        break;
      case UIAnimProp::BorderWidth:
        a.fromF = w->hasAnimBorderW ? w->animBorderW : w->resolved.borderWidth;
        break;
      case UIAnimProp::FontSize:
        a.fromF = w->hasAnimFontSize ? w->animFontSize : w->resolved.fontSize;
        break;
      case UIAnimProp::Value:
        a.fromF = w->value;
        break;
      case UIAnimProp::GlowSize:
        a.fromF = w->hasAnimGlowSize ? w->animGlowSize : w->resolved.glow.size;
        break;
      case UIAnimProp::Background:
        a.fromC = w->hasAnimBg ? w->animBg : w->resolved.background;
        break;
      case UIAnimProp::Color:
        a.fromC = w->hasAnimColor ? w->animColor : w->resolved.color;
        break;
      case UIAnimProp::BorderColor:
        a.fromC = w->hasAnimBorder ? w->animBorder : w->resolved.borderColor;
        break;
      }
    }
    a.elapsed += unscaledDt;
    float rawT = a.duration > 1e-5f ? std::clamp(a.elapsed / a.duration, 0.f, 1.f) : 1.f;
    float eT = evalEasing(a.easing, rawT);
    if (a.isColor) {
      glm::vec4 c = a.fromC + (a.toC - a.fromC) * eT;
      if (a.prop == UIAnimProp::Background) {
        w->hasAnimBg = true;
        w->animBg = c;
      } else if (a.prop == UIAnimProp::Color) {
        w->hasAnimColor = true;
        w->animColor = c;
      } else if (a.prop == UIAnimProp::BorderColor) {
        w->hasAnimBorder = true;
        w->animBorder = c;
      }
    } else {
      float v = a.fromF + (a.toF - a.fromF) * eT;
      switch (a.prop) {
      case UIAnimProp::Opacity:
        w->animOpacity = std::clamp(v, 0.f, 1.f);
        break;
      case UIAnimProp::OffsetX:
        w->animOffsetX = v;
        break;
      case UIAnimProp::OffsetY:
        w->animOffsetY = v;
        break;
      case UIAnimProp::Scale:
        w->animScaleX = w->animScaleY = std::max(0.01f, v);
        break;
      case UIAnimProp::ScaleX:
        w->animScaleX = std::max(0.01f, v);
        break;
      case UIAnimProp::ScaleY:
        w->animScaleY = std::max(0.01f, v);
        break;
      case UIAnimProp::X:
        w->x = UILength::px(v);
        break;
      case UIAnimProp::Y:
        w->y = UILength::px(v);
        break;
      case UIAnimProp::Width:
        w->width = UILength::px(std::max(0.f, v));
        break;
      case UIAnimProp::Height:
        w->height = UILength::px(std::max(0.f, v));
        break;
      case UIAnimProp::Radius:
        w->hasAnimRadius = true;
        w->animRadius = std::max(0.f, v);
        break;
      case UIAnimProp::BorderWidth:
        w->hasAnimBorderW = true;
        w->animBorderW = std::max(0.f, v);
        break;
      case UIAnimProp::FontSize:
        w->hasAnimFontSize = true;
        w->animFontSize = std::max(6.f, v);
        break;
      case UIAnimProp::Value:
        w->value = std::clamp(v, w->minValue, w->maxValue);
        break;
      case UIAnimProp::GlowSize:
        w->hasAnimGlowSize = true;
        w->animGlowSize = std::max(0.f, v);
        break;
      default:
        break;
      }
    }
    if (rawT >= 1.f) {
      a.done = true;
      if (a.onCompleteCb != 0) {
        UIEvent ev;
        ev.owner = a.owner;
        ev.ownerEpoch = a.ownerEpoch;
        ev.callbackId = a.onCompleteCb;
        ev.widgetId = a.widgetId;
        ev.name = "on_complete";
        pushEvent(std::move(ev));
      }
    }
  }
  std::erase_if(animations_, [](const UIAnimation &a) { return a.done; });

  // 2. Resolve styles & smoothly interpolate state transitions.
  for (auto &[_, w] : widgets_) {
    UIState st = computeState(w);
    w.state = st;
    UIResolvedStyle target = resolveWidgetStyle(w, activeTheme_, styles_, st);
    applyAnimatedOverrides(w, target);
    w.resolved = target;
    if (!w.displayInitialized || dirtyStyle_ || target.transition <= 0.001f) {
      w.display = target;
      w.displayInitialized = true;
    } else {
      float rate = 1.f - std::exp(-unscaledDt * (6.f / std::max(0.02f, target.transition)));
      w.display.lerpToward(target, rate);
    }
  }
  dirtyStyle_ = false;
}

bool UIContext::hasActiveModal() const {
  for (const auto &[_, w] : widgets_) {
    if (w.type == UIWidgetType::Modal && w.visible && w.modalOpen)
      return true;
  }
  return false;
}

void UIContext::refreshFlags() {
  bool block = false;
  bool unlock = false;
  bool text = false;
  for (const auto &[_, w] : widgets_) {
    if (!w.visible)
      continue;
    if (w.type == UIWidgetType::Modal && w.modalOpen) {
      block = true;
      if (!w.showCursorExplicit || w.showCursor)
        unlock = true;
    }
    if (w.type == UIWidgetType::Input && w.focused && w.enabled && !w.readOnly) {
      text = true;
      block = true;
    }
    if (w.showCursorExplicit && w.showCursor)
      unlock = true;
  }
  if (!openDropdownId_.empty()) {
    block = true;
    unlock = true;
  }
  if (!hoveredId_.empty()) {
    if (auto *hw = find(hoveredId_); hw && hw->visible && hw->blocksInput)
      block = true;
  }
  if (!pressedId_.empty() || !draggingId_.empty() || !activeSliderId_.empty())
    block = true;
  blocksGameInput_ = block;
  wantsCursorUnlock_ = unlock;
  wantsTextInput_ = text;
}

void UIContext::update(float unscaledDt, const UIInputFrame &input) {
  unscaledDt = std::clamp(unscaledDt, 0.f, 0.1f);
  updateStylesAndAnimations(unscaledDt);
  layout(input.vx, input.vy, input.vw, input.vh, input.dpiScale);
  processInput(unscaledDt, input);
  refreshFlags();
}

} // namespace fr
