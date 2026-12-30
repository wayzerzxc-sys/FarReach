#include "ui_context.hpp"
#include <algorithm>
#include <cmath>

namespace fr {
namespace {
void appendUtf8(std::string &out, uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(char(cp));
  } else if (cp < 0x800) {
    out.push_back(char(0xC0 | (cp >> 6)));
    out.push_back(char(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(char(0xE0 | (cp >> 12)));
    out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(char(0x80 | (cp & 0x3F)));
  } else if (cp <= 0x10FFFF) {
    out.push_back(char(0xF0 | (cp >> 18)));
    out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(char(0x80 | (cp & 0x3F)));
  }
}
size_t utf8PrevChar(const std::string &s, size_t pos) {
  if (pos == 0)
    return 0;
  --pos;
  while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
    --pos;
  return pos;
}
size_t utf8NextChar(const std::string &s, size_t pos) {
  if (pos >= s.size())
    return s.size();
  ++pos;
  while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
    ++pos;
  return pos;
}
size_t utf8Len(const std::string &s) {
  size_t n = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80)
      ++n;
  return n;
}
} // namespace

std::string UIContext::hitTest(float mx, float my, bool wantDropTarget) const {
  std::string modalId;
  for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
    const auto &w = widgets_.at(*it);
    if (w.type == UIWidgetType::Modal && w.visible && w.modalOpen) {
      modalId = w.id;
      break;
    }
  }
  auto isInsideModal = [&](const UIWidget &w) -> bool {
    if (modalId.empty())
      return true;
    std::string cur = w.id;
    while (!cur.empty()) {
      if (cur == modalId)
        return true;
      auto it = widgets_.find(cur);
      cur = it != widgets_.end() ? it->second.parentId : std::string{};
    }
    return false;
  };

  for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
    const auto &w = widgets_.at(*it);
    if (!w.visible || w.resolved.opacity <= 0.01f)
      continue;
    if (w.type == UIWidgetType::Tooltip)
      continue;
    if (!isInsideModal(w))
      continue;
    if (wantDropTarget) {
      if (!w.droppable || w.id == draggingId_)
        continue;
    } else {
      if (!w.interactive && !w.draggable && !w.blocksInput &&
          w.callbacks.empty() && w.tooltipText.empty())
        continue;
    }
    UIRect hit = w.rect.intersect(w.clipRect);
    if (hit.w > 0.f && hit.h > 0.f && hit.contains(mx, my))
      return w.id;
  }
  return {};
}

void UIContext::collectFocusable(std::vector<std::string> &out) const {
  out.clear();
  std::string modalId;
  for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
    const auto &w = widgets_.at(*it);
    if (w.type == UIWidgetType::Modal && w.visible && w.modalOpen) {
      modalId = w.id;
      break;
    }
  }
  auto inModal = [&](const UIWidget &w) -> bool {
    if (modalId.empty())
      return true;
    std::string cur = w.id;
    while (!cur.empty()) {
      if (cur == modalId)
        return true;
      auto it = widgets_.find(cur);
      cur = it != widgets_.end() ? it->second.parentId : std::string{};
    }
    return false;
  };
  for (const auto &id : drawOrder_) {
    const auto &w = widgets_.at(id);
    if (w.focusable && w.enabled && w.visible && inModal(w))
      out.push_back(id);
  }
}

void UIContext::cycleFocus(int dir) {
  std::vector<std::string> list;
  collectFocusable(list);
  if (list.empty())
    return;
  auto it = std::find(list.begin(), list.end(), focusedId_);
  if (it == list.end()) {
    focus(dir >= 0 ? list.front() : list.back());
    return;
  }
  int idx = int(it - list.begin());
  idx = (idx + dir + int(list.size())) % int(list.size());
  focus(list[size_t(idx)]);
}

void UIContext::moveFocusSpatial(int dx, int dy) {
  std::vector<std::string> list;
  collectFocusable(list);
  if (list.empty())
    return;
  if (focusedId_.empty() ||
      std::find(list.begin(), list.end(), focusedId_) == list.end()) {
    focus(list.front());
    return;
  }
  const auto &cur = widgets_.at(focusedId_);
  glm::vec2 cc{cur.rect.x + cur.rect.w * 0.5f, cur.rect.y + cur.rect.h * 0.5f};
  std::string best;
  float bestScore = 1e30f;
  for (const auto &id : list) {
    if (id == focusedId_)
      continue;
    const auto &w = widgets_.at(id);
    glm::vec2 wc{w.rect.x + w.rect.w * 0.5f, w.rect.y + w.rect.h * 0.5f};
    glm::vec2 d = wc - cc;
    float primary = float(dx) * d.x + float(dy) * d.y;
    if (primary <= 4.f)
      continue;
    float secondary =
        dx != 0 ? std::abs(d.y) : std::abs(d.x);
    float score = primary + secondary * 2.2f;
    if (score < bestScore) {
      bestScore = score;
      best = id;
    }
  }
  if (!best.empty())
    focus(best);
  else
    cycleFocus(dx + dy >= 0 ? 1 : -1);
}

void UIContext::activateWidget(UIWidget &w) {
  if (!w.enabled || !w.visible)
    return;
  switch (w.type) {
  case UIWidgetType::Button:
  case UIWidgetType::ImageButton:
    emitCallback(w, "on_click");
    break;
  case UIWidgetType::Checkbox:
  case UIWidgetType::Toggle:
    w.checked = !w.checked;
    w.selected = w.checked;
    emitCallback(w, "on_change", UIEvent::ArgKind::Bool, 0.0, w.checked);
    emitCallback(w, "on_click");
    break;
  case UIWidgetType::Radio: {
    if (!w.group.empty()) {
      for (auto &[_, other] : widgets_) {
        if (other.type == UIWidgetType::Radio && other.group == w.group) {
          other.checked = (other.id == w.id);
          other.selected = other.checked;
        }
      }
    } else {
      w.checked = true;
      w.selected = true;
    }
    emitCallback(w, "on_change", UIEvent::ArgKind::Bool, 0.0, true);
    emitCallback(w, "on_click");
    break;
  }
  case UIWidgetType::Dropdown:
    if (openDropdownId_ == w.id) {
      closeDropdown();
    } else {
      closeDropdown();
      w.dropdownOpen = true;
      openDropdownId_ = w.id;
    }
    break;
  case UIWidgetType::Input:
    emitCallback(w, "on_submit", UIEvent::ArgKind::String, 0.0, false, w.text);
    break;
  default:
    emitCallback(w, "on_click");
    break;
  }
}

void UIContext::processInput(float unscaledDt, const UIInputFrame &input) {
  if (!input.interactive)
    return;

  // 0. Key rebinding capture takes priority.
  if (listeningKey_ && !input.lastKeyName.empty()) {
    listeningKey_ = false;
    UIEvent ev;
    ev.owner = listenOwner_;
    ev.ownerEpoch = listenEpoch_;
    ev.callbackId = listenCallbackId_;
    ev.name = "on_key_listen";
    ev.kind = UIEvent::ArgKind::Key;
    ev.str = input.lastKeyName;
    pushEvent(std::move(ev));
    return;
  }

  const float mx = input.mouseX;
  const float my = input.mouseY;

  // 1. Handle open dropdown popup interaction first (renders above everything except tooltip).
  if (!openDropdownId_.empty()) {
    auto *dd = find(openDropdownId_);
    if (!dd || !dd->visible || !dd->enabled) {
      closeDropdown();
    } else if (input.keyEscape || input.padCancel) {
      closeDropdown();
      return;
    } else if (input.mouseClicked) {
      float scale = dd->resolvedScale;
      float rowH = std::max(28.f * scale, dd->resolved.fontSize * 1.6f * scale);
      float listH = float(dd->items.size()) * rowH;
      float ly = dd->rect.bottom() + 2.f * scale;
      if (ly + listH > vpY_ + vpH_)
        ly = std::max(vpY_, dd->rect.y - listH - 2.f * scale);
      UIRect popup{dd->rect.x, ly, dd->rect.w, listH};
      if (popup.contains(mx, my)) {
        int idx = int((my - ly) / rowH);
        if (idx >= 0 && idx < int(dd->items.size())) {
          dd->selectedIndex = idx;
          emitCallback(*dd, "on_change", UIEvent::ArgKind::Number,
                       double(idx + 1), false, dd->items[size_t(idx)]);
        }
        closeDropdown();
        return;
      } else if (!dd->rect.contains(mx, my)) {
        closeDropdown();
      }
    }
  }

  // 2. Active slider dragging.
  if (!activeSliderId_.empty()) {
    auto *sl = find(activeSliderId_);
    if (!sl || !sl->visible || !sl->enabled || !input.mouseDown) {
      if (sl) {
        sl->pressed = false;
        emitCallback(*sl, "on_release");
      }
      activeSliderId_.clear();
    } else {
      float padX = sl->resolved.padding.left * sl->resolvedScale;
      float trackX = sl->rect.x + padX;
      float trackW =
          std::max(1.f, sl->rect.w - sl->resolved.padding.hx() * sl->resolvedScale);
      float t = std::clamp((mx - trackX) / trackW, 0.f, 1.f);
      float nv = sl->minValue + t * (sl->maxValue - sl->minValue);
      if (sl->step > 0.f)
        nv = sl->minValue +
             std::round((nv - sl->minValue) / sl->step) * sl->step;
      nv = std::clamp(nv, sl->minValue, sl->maxValue);
      if (std::abs(nv - sl->value) > 1e-5f) {
        sl->value = nv;
        emitCallback(*sl, "on_change", UIEvent::ArgKind::Number, double(nv));
      }
      return;
    }
  }

  // 3. Drag & drop tracking.
  if (!draggingId_.empty()) {
    dragPos_ = {mx, my};
    if (auto *dw = find(draggingId_)) {
      emitCallback(*dw, "on_drag", UIEvent::ArgKind::String, 0.0, false,
                   dragPayload_);
    }
    if (input.mouseReleased || !input.mouseDown) {
      std::string targetId = hitTest(mx, my, true);
      if (!targetId.empty()) {
        if (auto *tw = find(targetId)) {
          emitCallback(*tw, "on_drop", UIEvent::ArgKind::Drop, 0.0, false,
                       draggingId_, dragPayload_);
        }
      }
      draggingId_.clear();
      dragCandidateId_.clear();
      dragPayload_.clear();
    }
    return;
  }
  if (!dragCandidateId_.empty()) {
    if (!input.mouseDown) {
      dragCandidateId_.clear();
    } else if (glm::length(glm::vec2(mx, my) - dragStartPos_) > 6.f) {
      if (auto *dw = find(dragCandidateId_); dw && dw->draggable) {
        draggingId_ = dw->id;
        dragPayload_ = dw->dragPayload;
        dragPos_ = {mx, my};
        dragOffset_ = dragStartPos_ - glm::vec2(dw->rect.x, dw->rect.y);
        emitCallback(*dw, "on_drag_start", UIEvent::ArgKind::String, 0.0,
                     false, dragPayload_);
        dragCandidateId_.clear();
        return;
      }
      dragCandidateId_.clear();
    }
  }

  // 4. Mouse wheel scrolling on hovered scroll container.
  if (std::abs(input.mouseWheel) > 1e-4f) {
    std::string scrollTarget;
    for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
      const auto &w = widgets_.at(*it);
      if (w.type == UIWidgetType::Scroll && w.visible && w.maxScrollY > 0.f &&
          w.rect.intersect(w.clipRect).contains(mx, my)) {
        scrollTarget = w.id;
        break;
      }
    }
    if (!scrollTarget.empty()) {
      auto &sw = widgets_.at(scrollTarget);
      sw.scrollY = std::clamp(sw.scrollY - input.mouseWheel * 48.f * uiScale_,
                              0.f, sw.maxScrollY);
    }
  }

  // 5. Hit testing & hover / enter / leave.
  std::string newHover = hitTest(mx, my, false);
  if (newHover != hoveredId_) {
    if (!hoveredId_.empty()) {
      if (auto *oldW = find(hoveredId_)) {
        oldW->hovered = false;
        emitCallback(*oldW, "on_leave");
      }
    }
    hoveredId_ = newHover;
    hoverTime_ = 0.f;
    activeTooltipId_.clear();
    if (!hoveredId_.empty()) {
      if (auto *nw = find(hoveredId_); nw && nw->enabled) {
        nw->hovered = true;
        emitCallback(*nw, "on_enter");
      }
    }
  } else if (!hoveredId_.empty()) {
    hoverTime_ += unscaledDt;
    if (auto *hw = find(hoveredId_); hw && hw->enabled) {
      emitCallback(*hw, "on_hover");
      if (hoverTime_ >= 0.35f) {
        if (!hw->tooltipText.empty()) {
          activeTooltipId_ = hw->id;
        } else {
          for (const auto &[tid, tw] : widgets_) {
            if (tw.type == UIWidgetType::Tooltip && tw.visible &&
                tw.tooltipFor == hw->id) {
              activeTooltipId_ = tid;
              break;
            }
          }
        }
      }
    }
  }

  // 6. Mouse press / release / click.
  if (input.mouseClicked) {
    if (!hoveredId_.empty()) {
      auto *w = find(hoveredId_);
      if (w && w->enabled) {
        if (w->focusable)
          focus(w->id);
        pressedId_ = w->id;
        w->pressed = true;
        emitCallback(*w, "on_press");
        if (w->draggable) {
          dragCandidateId_ = w->id;
          dragStartPos_ = {mx, my};
        }
        if (w->type == UIWidgetType::Slider) {
          activeSliderId_ = w->id;
          float padX = w->resolved.padding.left * w->resolvedScale;
          float trackX = w->rect.x + padX;
          float trackW = std::max(
              1.f, w->rect.w - w->resolved.padding.hx() * w->resolvedScale);
          float t = std::clamp((mx - trackX) / trackW, 0.f, 1.f);
          float nv = w->minValue + t * (w->maxValue - w->minValue);
          if (w->step > 0.f)
            nv = w->minValue +
                 std::round((nv - w->minValue) / w->step) * w->step;
          w->value = std::clamp(nv, w->minValue, w->maxValue);
          emitCallback(*w, "on_change", UIEvent::ArgKind::Number,
                       double(w->value));
        } else if (w->type == UIWidgetType::Modal && w->showCloseButton) {
          float s = w->resolvedScale;
          float btnSz = 26.f * s;
          UIRect closeR{w->rect.right() - btnSz - 10.f * s,
                        w->rect.y + 10.f * s, btnSz, btnSz};
          if (closeR.contains(mx, my)) {
            w->modalOpen = false;
            w->visible = false;
            emitCallback(*w, "on_close");
          }
        }
      }
    } else {
      // Check modal backdrop click to close
      bool closedModal = false;
      for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
        auto &w = widgets_.at(*it);
        if (w.type == UIWidgetType::Modal && w.visible && w.modalOpen) {
          if (w.closeOnBackdrop && !w.rect.contains(mx, my)) {
            w.modalOpen = false;
            w.visible = false;
            emitCallback(w, "on_close");
            closedModal = true;
          }
          break;
        }
      }
      if (!closedModal && !focusedId_.empty())
        blur();
    }
  }

  if (input.mouseReleased && !pressedId_.empty()) {
    auto pid = pressedId_;
    pressedId_.clear();
    if (auto *w = find(pid)) {
      w->pressed = false;
      emitCallback(*w, "on_release");
      if (pid == hoveredId_ && w->enabled) {
        if (w->type == UIWidgetType::Tabs && !w->items.empty()) {
          float tabX = w->rect.x + w->resolved.padding.left * w->resolvedScale;
          float gap = w->resolved.spacing * w->resolvedScale;
          float padX = w->resolved.padding.hx() * w->resolvedScale;
          float fsz = w->resolved.fontSize * w->resolvedScale;
          for (size_t i = 0; i < w->items.size(); ++i) {
            float tw = metrics_.measureText
                           ? metrics_.measureText(w->resolved.font, fsz,
                                                  w->items[i], 0.f,
                                                  w->resolved.bold)
                                     .x +
                                 padX
                           : float(w->items[i].size()) * fsz * 0.55f + padX;
            if (mx >= tabX && mx <= tabX + tw) {
              if (w->selectedIndex != int(i)) {
                w->selectedIndex = int(i);
                emitCallback(*w, "on_change", UIEvent::ArgKind::Number,
                             double(i + 1), false, w->items[i]);
              }
              break;
            }
            tabX += tw + gap;
          }
        } else if (w->type == UIWidgetType::List && !w->items.empty()) {
          float padT = w->resolved.padding.top * w->resolvedScale;
          float fsz = w->resolved.fontSize * w->resolvedScale;
          float rowH = fsz * w->resolved.lineHeight + 10.f * w->resolvedScale;
          float gap = w->resolved.spacing * w->resolvedScale;
          int idx = int((my - (w->rect.y + padT)) / (rowH + gap));
          if (idx >= 0 && idx < int(w->items.size())) {
            w->selectedIndex = idx;
            emitCallback(*w, "on_change", UIEvent::ArgKind::Number,
                         double(idx + 1), false, w->items[size_t(idx)]);
            emitCallback(*w, "on_click", UIEvent::ArgKind::Number,
                         double(idx + 1), false, w->items[size_t(idx)]);
          }
        } else if (w->type != UIWidgetType::Slider &&
                   w->type != UIWidgetType::Input) {
          activateWidget(*w);
        }
      }
    }
  }

  // 7. Focused widget text editing.
  if (!focusedId_.empty()) {
    if (auto *fw = find(focusedId_);
        fw && fw->type == UIWidgetType::Input && fw->enabled && !fw->readOnly) {
      bool changed = false;
      fw->caret = std::min(fw->caret, fw->text.size());
      for (uint32_t cp : input.typedChars) {
        if (cp < 32 || cp == 127)
          continue;
        if (int(utf8Len(fw->text)) >= fw->maxLength)
          break;
        std::string ch;
        appendUtf8(ch, cp);
        fw->text.insert(fw->caret, ch);
        fw->caret += ch.size();
        changed = true;
      }
      if (input.keyBackspace && fw->caret > 0) {
        size_t prev = utf8PrevChar(fw->text, fw->caret);
        fw->text.erase(prev, fw->caret - prev);
        fw->caret = prev;
        changed = true;
      }
      if (input.keyDelete && fw->caret < fw->text.size()) {
        size_t next = utf8NextChar(fw->text, fw->caret);
        fw->text.erase(fw->caret, next - fw->caret);
        changed = true;
      }
      if (input.keyLeft)
        fw->caret = utf8PrevChar(fw->text, fw->caret);
      if (input.keyRight)
        fw->caret = utf8NextChar(fw->text, fw->caret);
      if (input.keyHome)
        fw->caret = 0;
      if (input.keyEnd)
        fw->caret = fw->text.size();
      if (changed)
        emitCallback(*fw, "on_change", UIEvent::ArgKind::String, 0.0, false,
                     fw->text);
      if (input.keyEnter)
        emitCallback(*fw, "on_submit", UIEvent::ArgKind::String, 0.0, false,
                     fw->text);
      if (input.keyEscape) {
        blur();
        return;
      }
    }
  }

  // 8. Escape closes top modal.
  if (input.keyEscape || input.padCancel) {
    for (auto it = drawOrder_.rbegin(); it != drawOrder_.rend(); ++it) {
      auto &w = widgets_.at(*it);
      if (w.type == UIWidgetType::Modal && w.visible && w.modalOpen &&
          w.closeOnEsc) {
        w.modalOpen = false;
        w.visible = false;
        emitCallback(w, "on_close");
        return;
      }
    }
  }

  // 9. Keyboard & gamepad navigation.
  if (input.keyTab) {
    cycleFocus(input.keyShift ? -1 : 1);
  }
  int navX = (input.keyRight || input.padRight ? 1 : 0) -
             (input.keyLeft || input.padLeft ? 1 : 0);
  int navY = (input.keyDown || input.padDown ? 1 : 0) -
             (input.keyUp || input.padUp ? 1 : 0);

  if (auto *fw = find(focusedId_); fw && fw->enabled && fw->visible) {
    if (fw->type == UIWidgetType::Slider && navX != 0) {
      float step = fw->step > 0.f ? fw->step : (fw->maxValue - fw->minValue) * 0.05f;
      float nv = std::clamp(fw->value + float(navX) * step, fw->minValue,
                            fw->maxValue);
      if (nv != fw->value) {
        fw->value = nv;
        emitCallback(*fw, "on_change", UIEvent::ArgKind::Number, double(nv));
      }
    } else if (fw->type == UIWidgetType::Tabs && navX != 0 &&
               !fw->items.empty()) {
      int n = int(fw->items.size());
      fw->selectedIndex = (fw->selectedIndex + navX + n) % n;
      emitCallback(*fw, "on_change", UIEvent::ArgKind::Number,
                   double(fw->selectedIndex + 1), false,
                   fw->items[size_t(fw->selectedIndex)]);
    } else if (fw->type == UIWidgetType::List && navY != 0 &&
               !fw->items.empty()) {
      int n = int(fw->items.size());
      fw->selectedIndex = (fw->selectedIndex + navY + n) % n;
      emitCallback(*fw, "on_change", UIEvent::ArgKind::Number,
                   double(fw->selectedIndex + 1), false,
                   fw->items[size_t(fw->selectedIndex)]);
    } else if (navX != 0 || navY != 0) {
      moveFocusSpatial(navX, navY);
    }
    if ((input.keyEnter || input.padSubmit) &&
        fw->type != UIWidgetType::Input) {
      activateWidget(*fw);
    }
  } else if (navX != 0 || navY != 0) {
    moveFocusSpatial(navX, navY);
  }

  // LB / RB switch visible tabs widget globally.
  if (input.padPrevTab || input.padNextTab) {
    int dir = input.padNextTab ? 1 : -1;
    for (const auto &id : drawOrder_) {
      auto &w = widgets_.at(id);
      if (w.type == UIWidgetType::Tabs && w.visible && w.enabled &&
          !w.items.empty()) {
        int n = int(w.items.size());
        w.selectedIndex = (w.selectedIndex + dir + n) % n;
        emitCallback(w, "on_change", UIEvent::ArgKind::Number,
                     double(w.selectedIndex + 1), false,
                     w.items[size_t(w.selectedIndex)]);
        break;
      }
    }
  }
}

} // namespace fr
