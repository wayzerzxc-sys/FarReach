#include "ui_context.hpp"
#include <algorithm>
#include <cmath>

namespace fr {
namespace {
float computeUIScale(float vw, float vh, const UITheme &theme, float dpi) {
  if (theme.refWidth <= 1.f || theme.refHeight <= 1.f)
    return dpi;
  float sx = vw / theme.refWidth;
  float sy = vh / theme.refHeight;
  switch (theme.scaleMode) {
  case UIScaleMode::Fit:
    return std::min(sx, sy);
  case UIScaleMode::Expand:
    return std::max(sx, sy);
  case UIScaleMode::Width:
    return sx;
  case UIScaleMode::Height:
    return sy;
  case UIScaleMode::None:
    return dpi > 0.f ? dpi : 1.f;
  }
  return std::min(sx, sy);
}
} // namespace

std::vector<std::string> UIContext::sortedChildren(const UIWidget &parent) const {
  std::vector<std::string> out;
  out.reserve(parent.children.size());
  for (const auto &cid : parent.children) {
    if (widgets_.contains(cid))
      out.push_back(cid);
  }
  std::stable_sort(out.begin(), out.end(),
                   [&](const std::string &a, const std::string &b) {
                     const auto &wa = widgets_.at(a);
                     const auto &wb = widgets_.at(b);
                     if (wa.zIndex != wb.zIndex)
                       return wa.zIndex < wb.zIndex;
                     return wa.order < wb.order;
                   });
  return out;
}

std::vector<std::string> UIContext::sortedRoots() const {
  std::vector<std::string> out;
  for (const auto &[id, w] : widgets_) {
    if (w.parentId.empty() || !widgets_.contains(w.parentId))
      out.push_back(id);
  }
  std::stable_sort(out.begin(), out.end(),
                   [&](const std::string &a, const std::string &b) {
                     const auto &wa = widgets_.at(a);
                     const auto &wb = widgets_.at(b);
                     if (wa.zIndex != wb.zIndex)
                       return wa.zIndex < wb.zIndex;
                     return wa.order < wb.order;
                   });
  return out;
}

void UIContext::measureWidget(UIWidget &w, float availW, float availH,
                              float scale) {
  if (!w.visible) {
    w.contentW = w.contentH = 0.f;
    return;
  }
  const auto &s = w.resolved;
  const float padX = s.padding.hx() * scale;
  const float padY = s.padding.vy() * scale;
  const float fsz = s.fontSize * scale;

  auto textSize = [&](const std::string &txt, float wrapW) -> glm::vec2 {
    if (txt.empty())
      return {0.f, fsz * s.lineHeight};
    if (metrics_.measureText)
      return metrics_.measureText(s.font, fsz, txt, wrapW, s.bold);
    // Fallback heuristic for headless tests
    float approxW = float(txt.size()) * fsz * 0.52f;
    return {wrapW > 0.f ? std::min(approxW, wrapW) : approxW,
            fsz * s.lineHeight};
  };

  float cw = 0.f, ch = 0.f;
  switch (w.type) {
  case UIWidgetType::Text: {
    float wrapW = s.wrap ? std::max(0.f, availW - padX) : 0.f;
    auto ts = textSize(w.text, wrapW);
    cw = ts.x + padX;
    ch = ts.y + padY;
    break;
  }
  case UIWidgetType::RichText: {
    // Strip BBCode-style tags ([color=...], [b], [size=...], [/...]) before measuring
    // and compute height using the same lineH = fsz * s.lineHeight as ui_render.cpp.
    std::string plain;
    plain.reserve(w.text.size());
    for (size_t i = 0; i < w.text.size();) {
      if (w.text[i] == '[') {
        size_t close = w.text.find(']', i + 1);
        if (close != std::string::npos) {
          std::string_view tag(w.text.data() + i + 1, close - i - 1);
          if (tag == "b" || tag == "/b" || tag == "/color" || tag == "/size" ||
              tag.starts_with("color=") || tag.starts_with("size=")) {
            i = close + 1;
            continue;
          }
        }
      }
      plain.push_back(w.text[i++]);
    }
    float wrapW = s.wrap ? std::max(0.f, availW - padX) : 0.f;
    auto ts = textSize(plain, wrapW);
    size_t lines = 1;
    for (char ch0 : plain)
      if (ch0 == '\n')
        ++lines;
    float lineH = fsz * s.lineHeight;
    cw = ts.x + padX;
    ch = std::max(ts.y, float(lines) * lineH) + padY;
    break;
  }
  case UIWidgetType::Button:
  case UIWidgetType::Tooltip: {
    auto ts = textSize(w.text, 0.f);
    float iconExtra = 0.f;
    if (!s.icon.empty()) {
      float isz = (s.iconSize > 0.f ? s.iconSize : s.fontSize) * scale;
      if (s.iconPos == UIIconPos::Left || s.iconPos == UIIconPos::Right)
        iconExtra = isz + 8.f * scale;
      else if (s.iconPos == UIIconPos::Top || s.iconPos == UIIconPos::Bottom)
        ch += isz + 6.f * scale;
      else
        iconExtra = isz;
    }
    cw = ts.x + iconExtra + padX;
    ch += std::max(ts.y, fsz) + padY;
    break;
  }
  case UIWidgetType::ImageButton:
  case UIWidgetType::Image: {
    const std::string &img = !s.image.empty() ? s.image : s.icon;
    if (!img.empty() && metrics_.imageSize) {
      auto is = metrics_.imageSize(img);
      if (is.x > 0.f && is.y > 0.f) {
        cw = is.x * scale + padX;
        ch = is.y * scale + padY;
        break;
      }
    }
    cw = 48.f * scale + padX;
    ch = 48.f * scale + padY;
    break;
  }
  case UIWidgetType::Slider: {
    cw = 200.f * scale;
    ch = std::max(24.f, s.fontSize + 10.f) * scale;
    break;
  }
  case UIWidgetType::Checkbox: {
    float box = std::max(18.f, s.fontSize) * scale;
    auto ts = textSize(w.text, 0.f);
    cw = box + (w.text.empty() ? 0.f : 10.f * scale + ts.x) + padX;
    ch = std::max(box, ts.y) + padY;
    break;
  }
  case UIWidgetType::Toggle: {
    float tw = 46.f * scale, th = 24.f * scale;
    auto ts = textSize(w.text, 0.f);
    cw = tw + (w.text.empty() ? 0.f : 10.f * scale + ts.x) + padX;
    ch = std::max(th, ts.y) + padY;
    break;
  }
  case UIWidgetType::Radio: {
    float rsz = std::max(18.f, s.fontSize) * scale;
    auto ts = textSize(w.text, 0.f);
    cw = rsz + (w.text.empty() ? 0.f : 10.f * scale + ts.x) + padX;
    ch = std::max(rsz, ts.y) + padY;
    break;
  }
  case UIWidgetType::Dropdown: {
    std::string cur =
        (w.selectedIndex >= 0 && w.selectedIndex < int(w.items.size()))
            ? w.items[size_t(w.selectedIndex)]
            : w.placeholder;
    auto ts = textSize(cur, 0.f);
    cw = std::max(160.f * scale, ts.x + padX + 28.f * scale);
    ch = std::max(32.f * scale, ts.y + padY);
    break;
  }
  case UIWidgetType::Input: {
    cw = 220.f * scale;
    ch = std::max(34.f * scale, fsz * s.lineHeight + padY);
    break;
  }
  case UIWidgetType::Progress: {
    cw = 220.f * scale;
    ch = 16.f * scale;
    break;
  }
  case UIWidgetType::Separator: {
    cw = w.horizontal ? availW : 2.f * scale;
    ch = w.horizontal ? 2.f * scale : availH;
    break;
  }
  case UIWidgetType::Tabs: {
    float totalW = 0.f;
    float maxH = 0.f;
    for (size_t i = 0; i < w.items.size(); ++i) {
      auto ts = textSize(w.items[i], 0.f);
      totalW += ts.x + padX;
      if (i > 0)
        totalW += s.spacing * scale;
      maxH = std::max(maxH, ts.y + padY);
    }
    cw = std::max(totalW, 120.f * scale);
    ch = std::max(maxH, 34.f * scale);
    break;
  }
  case UIWidgetType::List: {
    float rowH = fsz * s.lineHeight + 10.f * scale;
    cw = 220.f * scale;
    ch = float(std::max<size_t>(1, w.items.size())) * rowH +
         float(w.items.size() > 1 ? w.items.size() - 1 : 0) * s.spacing * scale +
         padY;
    break;
  }
  case UIWidgetType::Panel:
  case UIWidgetType::Scroll:
  case UIWidgetType::Modal: {
    auto kids = sortedChildren(w);
    float innerAvailW = std::max(0.f, availW - padX);
    float innerAvailH = std::max(0.f, availH - padY);
    float gap = s.spacing * scale;
    float accW = 0.f, accH = 0.f;
    int visCount = 0;
    if (w.layout == UILayoutMode::Grid) {
      int cols = std::max(1, w.columns);
      int rows = 0;
      float maxCellW = w.cellWidth * scale;
      float maxCellH = w.cellHeight * scale;
      for (const auto &cid : kids) {
        auto &c = widgets_.at(cid);
        if (!c.visible)
          continue;
        measureWidget(c, innerAvailW / cols, innerAvailH, scale);
        float cW = c.width.kind == UILength::Pixels
                       ? c.width.value * scale
                       : (c.width.kind == UILength::Percent
                              ? c.width.resolve(innerAvailW, scale)
                              : c.contentW);
        float cH = c.height.kind == UILength::Pixels
                       ? c.height.value * scale
                       : (c.height.kind == UILength::Percent
                              ? c.height.resolve(innerAvailH, scale)
                              : c.contentH);
        maxCellW = std::max(maxCellW, cW + c.resolved.margin.hx() * scale);
        maxCellH = std::max(maxCellH, cH + c.resolved.margin.vy() * scale);
        ++visCount;
      }
      rows = (visCount + cols - 1) / cols;
      accW = cols * maxCellW + std::max(0, cols - 1) * gap;
      accH = rows * maxCellH + std::max(0, rows - 1) * gap;
    } else {
      for (const auto &cid : kids) {
        auto &c = widgets_.at(cid);
        if (!c.visible)
          continue;
        measureWidget(c, innerAvailW, innerAvailH, scale);
        float cW = c.width.kind == UILength::Pixels
                       ? c.width.value * scale
                       : (c.width.kind == UILength::Percent
                              ? c.width.resolve(innerAvailW, scale)
                              : c.contentW);
        float cH = c.height.kind == UILength::Pixels
                       ? c.height.value * scale
                       : (c.height.kind == UILength::Percent
                              ? c.height.resolve(innerAvailH, scale)
                              : c.contentH);
        cW += c.resolved.margin.hx() * scale;
        cH += c.resolved.margin.vy() * scale;
        if (w.layout == UILayoutMode::Horizontal) {
          if (visCount > 0)
            accW += gap;
          accW += cW;
          accH = std::max(accH, cH);
        } else if (w.layout == UILayoutMode::Vertical) {
          if (visCount > 0)
            accH += gap;
          accH += cH;
          accW = std::max(accW, cW);
        } else {
          accW = std::max(accW, c.x.resolve(innerAvailW, scale) + cW);
          accH = std::max(accH, c.y.resolve(innerAvailH, scale) + cH);
        }
        ++visCount;
      }
    }
    if (w.type == UIWidgetType::Modal && !w.text.empty()) {
      accH += fsz * 1.45f + gap;
    }
    cw = accW + padX;
    ch = accH + padY;
    break;
  }
  case UIWidgetType::Count:
    break;
  }

  w.contentW = cw;
  w.contentH = ch;
}

void UIContext::layoutWidget(UIWidget &w, const UIRect &parentRect,
                             const UIRect &parentClip, float scale) {
  if (!w.visible)
    return;
  w.resolvedScale = scale;
  const auto &s = w.resolved;
  const float padL = s.padding.left * scale;
  const float padT = s.padding.top * scale;
  const float padR = s.padding.right * scale;
  const float padB = s.padding.bottom * scale;
  const float gap = s.spacing * scale;

  UIRect inner{w.rect.x + padL, w.rect.y + padT,
               std::max(0.f, w.rect.w - padL - padR),
               std::max(0.f, w.rect.h - padT - padB)};

  if (w.type == UIWidgetType::Modal && !w.text.empty()) {
    float headerH = s.fontSize * 1.45f * scale + gap;
    inner.y += headerH;
    inner.h = std::max(0.f, inner.h - headerH);
  }

  w.clipRect = w.clip ? w.rect.intersect(parentClip) : parentClip;
  UIRect childClip = w.clip ? inner.intersect(w.clipRect) : w.clipRect;
  if (w.type == UIWidgetType::Scroll)
    childClip = w.rect.intersect(parentClip);

  auto kids = sortedChildren(w);
  if (kids.empty())
    return;

  auto resolveSize = [&](const UIWidget &c, float refW, float refH) -> glm::vec2 {
    float rw = c.width.kind == UILength::Auto
                   ? c.contentW
                   : c.width.resolve(refW, scale);
    float rh = c.height.kind == UILength::Auto
                   ? c.contentH
                   : c.height.resolve(refH, scale);
    if (c.minWidth > 0.f)
      rw = std::max(rw, c.minWidth * scale);
    if (c.minHeight > 0.f)
      rh = std::max(rh, c.minHeight * scale);
    if (c.maxWidth > 0.f)
      rw = std::min(rw, c.maxWidth * scale);
    if (c.maxHeight > 0.f)
      rh = std::min(rh, c.maxHeight * scale);
    return {rw, rh};
  };

  float scrollOffY = (w.type == UIWidgetType::Scroll) ? w.scrollY : 0.f;

  if (w.layout == UILayoutMode::None) {
    for (const auto &cid : kids) {
      auto &c = widgets_.at(cid);
      if (!c.visible)
        continue;
      const auto &a = c.anchor;
      float ax0 = inner.x + inner.w * a.minX;
      float ay0 = inner.y + inner.h * a.minY - scrollOffY;
      float ax1 = inner.x + inner.w * a.maxX;
      float ay1 = inner.y + inner.h * a.maxY - scrollOffY;
      glm::vec2 sz = resolveSize(c, inner.w, inner.h);
      float x0, y0, cw, ch;
      if (a.isStretchX()) {
        float ox = c.x.resolve(inner.w, scale);
        cw = std::max(0.f, (ax1 - ax0) - c.resolved.margin.hx() * scale -
                               std::abs(ox));
        x0 = ax0 + c.resolved.margin.left * scale + ox;
      } else {
        cw = sz.x;
        x0 = ax0 + c.x.resolve(inner.w, scale) - cw * c.pivot.x;
      }
      if (a.isStretchY()) {
        float oy = c.y.resolve(inner.h, scale);
        ch = std::max(0.f, (ay1 - ay0) - c.resolved.margin.vy() * scale -
                               std::abs(oy));
        y0 = ay0 + c.resolved.margin.top * scale + oy;
      } else {
        ch = sz.y;
        y0 = ay0 + c.y.resolve(inner.h, scale) - ch * c.pivot.y;
      }
      c.rect = {x0, y0, cw, ch};
      layoutWidget(c, inner, childClip, scale);
    }
  } else if (w.layout == UILayoutMode::Vertical ||
             w.layout == UILayoutMode::Horizontal) {
    bool isVert = (w.layout == UILayoutMode::Vertical);
    float totalMain = 0.f;
    int count = 0;
    for (const auto &cid : kids) {
      auto &c = widgets_.at(cid);
      if (!c.visible)
        continue;
      glm::vec2 sz = resolveSize(c, inner.w, inner.h);
      if (isVert)
        totalMain += sz.y + c.resolved.margin.vy() * scale;
      else
        totalMain += sz.x + c.resolved.margin.hx() * scale;
      if (count > 0)
        totalMain += gap;
      ++count;
    }
    if (w.type == UIWidgetType::Scroll) {
      w.maxScrollY = std::max(0.f, totalMain - inner.h);
      w.scrollY = std::clamp(w.scrollY, 0.f, w.maxScrollY);
      scrollOffY = w.scrollY;
    }

    float cursor = 0.f;
    if (isVert) {
      if (w.valign == UIAlign::Center)
        cursor = (inner.h - totalMain) * 0.5f;
      else if (w.valign == UIAlign::End)
        cursor = inner.h - totalMain;
    } else {
      if (w.align == UIAlign::Center)
        cursor = (inner.w - totalMain) * 0.5f;
      else if (w.align == UIAlign::End)
        cursor = inner.w - totalMain;
    }

    for (const auto &cid : kids) {
      auto &c = widgets_.at(cid);
      if (!c.visible)
        continue;
      glm::vec2 sz = resolveSize(c, inner.w, inner.h);
      float ml = c.resolved.margin.left * scale;
      float mt = c.resolved.margin.top * scale;
      float mr = c.resolved.margin.right * scale;
      float mb = c.resolved.margin.bottom * scale;
      if (isVert) {
        if (c.anchor.isStretchX() && c.width.isAuto())
          sz.x = std::max(0.f, inner.w - ml - mr);
        float cx = inner.x + ml;
        if (w.align == UIAlign::Center)
          cx = inner.x + (inner.w - sz.x) * 0.5f;
        else if (w.align == UIAlign::End)
          cx = inner.x + inner.w - sz.x - mr;
        c.rect = {cx, inner.y + cursor + mt - scrollOffY, sz.x, sz.y};
        cursor += mt + sz.y + mb + gap;
      } else {
        if (c.anchor.isStretchY() && c.height.isAuto())
          sz.y = std::max(0.f, inner.h - mt - mb);
        float cy = inner.y + mt;
        if (w.valign == UIAlign::Center)
          cy = inner.y + (inner.h - sz.y) * 0.5f;
        else if (w.valign == UIAlign::End)
          cy = inner.y + inner.h - sz.y - mb;
        c.rect = {inner.x + cursor + ml, cy - scrollOffY, sz.x, sz.y};
        cursor += ml + sz.x + mr + gap;
      }
      layoutWidget(c, inner, childClip, scale);
    }
  } else if (w.layout == UILayoutMode::Grid) {
    int cols = std::max(1, w.columns);
    float cw = w.cellWidth > 0.f
                   ? w.cellWidth * scale
                   : std::max(1.f, (inner.w - gap * (cols - 1)) / cols);
    int idx = 0;
    float maxY = 0.f;
    float rowY = 0.f;
    float curRowH = 0.f;
    for (const auto &cid : kids) {
      auto &c = widgets_.at(cid);
      if (!c.visible)
        continue;
      int col = idx % cols;
      if (col == 0 && idx > 0) {
        rowY += curRowH + gap;
        curRowH = 0.f;
      }
      glm::vec2 sz = resolveSize(c, cw, inner.h);
      float ch = w.cellHeight > 0.f ? w.cellHeight * scale : sz.y;
      if (c.width.isAuto() && c.anchor.isStretchX())
        sz.x = cw;
      else
        sz.x = std::min(sz.x, cw);
      float cx = inner.x + col * (cw + gap);
      c.rect = {cx, inner.y + rowY - scrollOffY, cw, ch};
      curRowH = std::max(curRowH, ch);
      maxY = std::max(maxY, rowY + curRowH);
      layoutWidget(c, inner, childClip, scale);
      ++idx;
    }
    if (w.type == UIWidgetType::Scroll) {
      w.maxScrollY = std::max(0.f, maxY - inner.h);
      w.scrollY = std::clamp(w.scrollY, 0.f, w.maxScrollY);
    }
  }
}

void UIContext::rebuildDrawOrder() {
  drawOrder_.clear();
  std::function<void(const std::string &)> visit = [&](const std::string &id) {
    auto it = widgets_.find(id);
    if (it == widgets_.end() || !it->second.visible)
      return;
    if (it->second.type == UIWidgetType::Modal && !it->second.modalOpen)
      return;
    drawOrder_.push_back(id);
    for (const auto &cid : sortedChildren(it->second))
      visit(cid);
  };
  for (const auto &rid : sortedRoots())
    visit(rid);
}

void UIContext::layout(float vx, float vy, float vw, float vh, float dpiScale) {
  vpX_ = vx;
  vpY_ = vy;
  vpW_ = std::max(1.f, vw);
  vpH_ = std::max(1.f, vh);
  dpiScale_ = dpiScale > 0.f ? dpiScale : 1.f;
  uiScale_ = std::max(0.1f, computeUIScale(vpW_, vpH_, activeTheme_, dpiScale_));
  virtualW_ = vpW_ / uiScale_;
  virtualH_ = vpH_ / uiScale_;

  UIRect vp{vpX_, vpY_, vpW_, vpH_};
  auto roots = sortedRoots();
  for (const auto &rid : roots) {
    auto &r = widgets_.at(rid);
    if (!r.visible)
      continue;
    if (r.type == UIWidgetType::Modal && !r.modalOpen)
      continue;
    measureWidget(r, vpW_, vpH_, uiScale_);

    const auto &a = r.anchor;
    float ax0 = vp.x + vp.w * a.minX;
    float ay0 = vp.y + vp.h * a.minY;
    float ax1 = vp.x + vp.w * a.maxX;
    float ay1 = vp.y + vp.h * a.maxY;
    float rw = r.width.kind == UILength::Auto
                   ? r.contentW
                   : r.width.resolve(vp.w, uiScale_);
    float rh = r.height.kind == UILength::Auto
                   ? r.contentH
                   : r.height.resolve(vp.h, uiScale_);
    if (r.minWidth > 0.f)
      rw = std::max(rw, r.minWidth * uiScale_);
    if (r.minHeight > 0.f)
      rh = std::max(rh, r.minHeight * uiScale_);
    if (r.maxWidth > 0.f)
      rw = std::min(rw, r.maxWidth * uiScale_);
    if (r.maxHeight > 0.f)
      rh = std::min(rh, r.maxHeight * uiScale_);

    float rx, ry;
    if (a.isStretchX()) {
      float ox = r.x.resolve(vp.w, uiScale_);
      rx = ax0 + r.resolved.margin.left * uiScale_ + ox;
      rw = std::max(0.f, (ax1 - ax0) - r.resolved.margin.hx() * uiScale_ -
                             std::abs(ox));
    } else {
      rx = ax0 + r.x.resolve(vp.w, uiScale_) - rw * r.pivot.x;
    }
    if (a.isStretchY()) {
      float oy = r.y.resolve(vp.h, uiScale_);
      ry = ay0 + r.resolved.margin.top * uiScale_ + oy;
      rh = std::max(0.f, (ay1 - ay0) - r.resolved.margin.vy() * uiScale_ -
                             std::abs(oy));
    } else {
      ry = ay0 + r.y.resolve(vp.h, uiScale_) - rh * r.pivot.y;
    }
    r.rect = {rx, ry, rw, rh};
    layoutWidget(r, vp, vp, uiScale_);
  }
  rebuildDrawOrder();
}

} // namespace fr
