#include "ui_style.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace fr {
namespace {
std::string toLower(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s)
    out.push_back(char(std::tolower(c)));
  return out;
}
int hexDigit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F')
    return 10 + (c - 'A');
  return -1;
}
glm::vec4 lerpC(const glm::vec4 &a, const glm::vec4 &b, float t) {
  return a + (b - a) * t;
}
float lerpF(float a, float b, float t) { return a + (b - a) * t; }
} // namespace

void UIStyleProps::mergeFrom(const UIStyleProps &o) {
  auto m = [](auto &dst, const auto &src) {
    if (src.has_value())
      dst = src;
  };
  m(background, o.background);
  m(backgroundEnd, o.backgroundEnd);
  m(gradientAngle, o.gradientAngle);
  m(color, o.color);
  m(borderColor, o.borderColor);
  m(accent, o.accent);
  m(iconColor, o.iconColor);
  m(trackColor, o.trackColor);
  m(thumbColor, o.thumbColor);
  m(backdropColor, o.backdropColor);
  m(opacity, o.opacity);
  m(borderWidth, o.borderWidth);
  m(radius, o.radius);
  m(padding, o.padding);
  m(margin, o.margin);
  m(spacing, o.spacing);
  m(font, o.font);
  m(fontSize, o.fontSize);
  m(lineHeight, o.lineHeight);
  m(bold, o.bold);
  m(textAlign, o.textAlign);
  m(valign, o.valign);
  m(image, o.image);
  m(textureId, o.textureId);
  m(backgroundImage, o.backgroundImage);
  m(icon, o.icon);
  m(iconSize, o.iconSize);
  m(iconPos, o.iconPos);
  m(imageFit, o.imageFit);
  m(tint, o.tint);
  m(nineSlice, o.nineSlice);
  m(sliceScale, o.sliceScale);
  m(shadow, o.shadow);
  m(glow, o.glow);
  m(scale, o.scale);
  m(scaleX, o.scaleX);
  m(scaleY, o.scaleY);
  m(offsetX, o.offsetX);
  m(offsetY, o.offsetY);
  m(transition, o.transition);
  m(transitionEasing, o.transitionEasing);
  m(width, o.width);
  m(height, o.height);
  m(minWidth, o.minWidth);
  m(minHeight, o.minHeight);
  m(maxWidth, o.maxWidth);
  m(maxHeight, o.maxHeight);
  m(thumbSize, o.thumbSize);
  m(barHeight, o.barHeight);
  m(wrap, o.wrap);
  m(zIndex, o.zIndex);
}

void UIResolvedStyle::apply(const UIStyleProps &p) {
  if (p.background)
    background = *p.background;
  if (p.backgroundEnd) {
    gradient.enabled = true;
    gradient.from = p.background ? *p.background : background;
    gradient.to = *p.backgroundEnd;
  } else if (p.background && gradient.enabled) {
    gradient.from = *p.background;
  }
  if (p.gradientAngle)
    gradient.angleDeg = *p.gradientAngle;
  if (p.color)
    color = *p.color;
  if (p.borderColor)
    borderColor = *p.borderColor;
  if (p.accent)
    accent = *p.accent;
  if (p.iconColor)
    iconColor = *p.iconColor;
  if (p.trackColor)
    trackColor = *p.trackColor;
  if (p.thumbColor)
    thumbColor = *p.thumbColor;
  if (p.backdropColor)
    backdropColor = *p.backdropColor;
  if (p.opacity)
    opacity = std::clamp(*p.opacity, 0.f, 1.f);
  if (p.borderWidth)
    borderWidth = std::max(0.f, *p.borderWidth);
  if (p.radius)
    radius = *p.radius;
  if (p.padding)
    padding = *p.padding;
  if (p.margin)
    margin = *p.margin;
  if (p.spacing)
    spacing = std::max(0.f, *p.spacing);
  if (p.font)
    font = *p.font;
  if (p.fontSize)
    fontSize = std::clamp(*p.fontSize, 6.f, 200.f);
  if (p.lineHeight)
    lineHeight = std::clamp(*p.lineHeight, 0.7f, 4.f);
  if (p.bold)
    bold = *p.bold;
  if (p.textAlign)
    textAlign = *p.textAlign;
  if (p.valign)
    valign = *p.valign;
  if (p.image)
    image = *p.image;
  if (p.textureId)
    textureId = *p.textureId;
  if (p.backgroundImage)
    backgroundImage = *p.backgroundImage;
  if (p.icon)
    icon = *p.icon;
  if (p.iconSize)
    iconSize = std::max(0.f, *p.iconSize);
  if (p.iconPos)
    iconPos = *p.iconPos;
  if (p.imageFit)
    imageFit = *p.imageFit;
  if (p.tint)
    tint = *p.tint;
  if (p.nineSlice)
    nineSlice = *p.nineSlice;
  if (p.sliceScale)
    sliceScale = std::max(0.1f, *p.sliceScale);
  if (p.shadow)
    shadow = *p.shadow;
  if (p.glow)
    glow = *p.glow;
  if (p.scale)
    scale = std::max(0.01f, *p.scale);
  if (p.scaleX)
    scaleX = std::max(0.01f, *p.scaleX);
  if (p.scaleY)
    scaleY = std::max(0.01f, *p.scaleY);
  if (p.offsetX)
    offsetX = *p.offsetX;
  if (p.offsetY)
    offsetY = *p.offsetY;
  if (p.transition)
    transition = std::max(0.f, *p.transition);
  if (p.transitionEasing)
    transitionEasing = *p.transitionEasing;
  if (p.thumbSize)
    thumbSize = std::max(0.f, *p.thumbSize);
  if (p.barHeight)
    barHeight = std::max(0.f, *p.barHeight);
  if (p.wrap)
    wrap = *p.wrap;
  if (p.zIndex)
    zIndex = *p.zIndex;
}

void UIResolvedStyle::lerpToward(const UIResolvedStyle &t, float a) {
  a = std::clamp(a, 0.f, 1.f);
  background = lerpC(background, t.background, a);
  if (t.gradient.enabled) {
    if (!gradient.enabled) {
      gradient.from = background;
      gradient.to = background;
      gradient.enabled = true;
    }
    gradient.from = lerpC(gradient.from, t.gradient.from, a);
    gradient.to = lerpC(gradient.to, t.gradient.to, a);
    gradient.angleDeg = lerpF(gradient.angleDeg, t.gradient.angleDeg, a);
  } else if (a >= 0.99f) {
    gradient.enabled = false;
  }
  color = lerpC(color, t.color, a);
  borderColor = lerpC(borderColor, t.borderColor, a);
  accent = lerpC(accent, t.accent, a);
  iconColor = lerpC(iconColor, t.iconColor, a);
  trackColor = lerpC(trackColor, t.trackColor, a);
  thumbColor = lerpC(thumbColor, t.thumbColor, a);
  backdropColor = lerpC(backdropColor, t.backdropColor, a);
  tint = lerpC(tint, t.tint, a);
  opacity = lerpF(opacity, t.opacity, a);
  borderWidth = lerpF(borderWidth, t.borderWidth, a);
  radius.tl = lerpF(radius.tl, t.radius.tl, a);
  radius.tr = lerpF(radius.tr, t.radius.tr, a);
  radius.br = lerpF(radius.br, t.radius.br, a);
  radius.bl = lerpF(radius.bl, t.radius.bl, a);
  scale = lerpF(scale, t.scale, a);
  scaleX = lerpF(scaleX, t.scaleX, a);
  scaleY = lerpF(scaleY, t.scaleY, a);
  offsetX = lerpF(offsetX, t.offsetX, a);
  offsetY = lerpF(offsetY, t.offsetY, a);
  fontSize = lerpF(fontSize, t.fontSize, a);
  shadow.enabled = t.shadow.enabled;
  shadow.offsetX = lerpF(shadow.offsetX, t.shadow.offsetX, a);
  shadow.offsetY = lerpF(shadow.offsetY, t.shadow.offsetY, a);
  shadow.blur = lerpF(shadow.blur, t.shadow.blur, a);
  shadow.spread = lerpF(shadow.spread, t.shadow.spread, a);
  shadow.color = lerpC(shadow.color, t.shadow.color, a);
  glow.enabled = t.glow.enabled;
  glow.size = lerpF(glow.size, t.glow.size, a);
  glow.intensity = lerpF(glow.intensity, t.glow.intensity, a);
  glow.color = lerpC(glow.color, t.glow.color, a);

  // Non-interpolated discrete properties snap immediately.
  padding = t.padding;
  margin = t.margin;
  spacing = t.spacing;
  font = t.font;
  lineHeight = t.lineHeight;
  bold = t.bold;
  textAlign = t.textAlign;
  valign = t.valign;
  image = t.image;
  backgroundImage = t.backgroundImage;
  icon = t.icon;
  iconSize = t.iconSize;
  iconPos = t.iconPos;
  imageFit = t.imageFit;
  nineSlice = t.nineSlice;
  sliceScale = t.sliceScale;
  transition = t.transition;
  transitionEasing = t.transitionEasing;
  thumbSize = t.thumbSize;
  barHeight = t.barHeight;
  wrap = t.wrap;
  zIndex = t.zIndex;
}

std::optional<glm::vec4> parseColor(std::string_view raw) {
  std::string s = toLower(raw);
  // trim whitespace
  while (!s.empty() && std::isspace(unsigned(s.front())))
    s.erase(s.begin());
  while (!s.empty() && std::isspace(unsigned(s.back())))
    s.pop_back();
  if (s.empty())
    return std::nullopt;
  if (s[0] == '#') {
    std::string h = s.substr(1);
    auto byte = [&](size_t idx) -> int {
      int a = hexDigit(h[idx]), b = hexDigit(h[idx + 1]);
      return (a >= 0 && b >= 0) ? (a * 16 + b) : -1;
    };
    if (h.size() == 3 || h.size() == 4) {
      int r = hexDigit(h[0]), g = hexDigit(h[1]), b = hexDigit(h[2]);
      int a = h.size() == 4 ? hexDigit(h[3]) : 15;
      if (r < 0 || g < 0 || b < 0 || a < 0)
        return std::nullopt;
      return glm::vec4{r / 15.f, g / 15.f, b / 15.f, a / 15.f};
    }
    if (h.size() == 6 || h.size() == 8) {
      int r = byte(0), g = byte(2), b = byte(4);
      int a = h.size() == 8 ? byte(6) : 255;
      if (r < 0 || g < 0 || b < 0 || a < 0)
        return std::nullopt;
      return glm::vec4{r / 255.f, g / 255.f, b / 255.f, a / 255.f};
    }
    return std::nullopt;
  }
  static const std::unordered_map<std::string_view, glm::vec4> kNamed = {
      {"transparent", {0, 0, 0, 0}},
      {"none", {0, 0, 0, 0}},
      {"white", {1, 1, 1, 1}},
      {"black", {0, 0, 0, 1}},
      {"red", {0.9f, 0.2f, 0.2f, 1}},
      {"green", {0.2f, 0.85f, 0.35f, 1}},
      {"blue", {0.2f, 0.5f, 0.95f, 1}},
      {"yellow", {0.98f, 0.82f, 0.2f, 1}},
      {"orange", {1.f, 0.5f, 0.15f, 1}},
      {"purple", {0.62f, 0.3f, 0.9f, 1}},
      {"cyan", {0.2f, 0.88f, 0.9f, 1}},
      {"gray", {0.5f, 0.5f, 0.5f, 1}},
      {"grey", {0.5f, 0.5f, 0.5f, 1}},
  };
  if (auto it = kNamed.find(s); it != kNamed.end())
    return it->second;
  return std::nullopt;
}

float evalEasing(std::string_view raw, float t) {
  t = std::clamp(t, 0.f, 1.f);
  if (raw.empty() || raw == "linear")
    return t;
  std::string n = toLower(raw);
  constexpr float pi = std::numbers::pi_v<float>;
  if (n == "linear")
    return t;
  if (n == "in_quad")
    return t * t;
  if (n == "out_quad")
    return 1.f - (1.f - t) * (1.f - t);
  if (n == "in_out_quad")
    return t < 0.5f ? 2.f * t * t : 1.f - std::pow(-2.f * t + 2.f, 2.f) * 0.5f;
  if (n == "in_cubic")
    return t * t * t;
  if (n == "out_cubic")
    return 1.f - std::pow(1.f - t, 3.f);
  if (n == "in_out_cubic")
    return t < 0.5f ? 4.f * t * t * t
                    : 1.f - std::pow(-2.f * t + 2.f, 3.f) * 0.5f;
  if (n == "in_sine")
    return 1.f - std::cos(t * pi * 0.5f);
  if (n == "out_sine")
    return std::sin(t * pi * 0.5f);
  if (n == "in_out_sine")
    return -(std::cos(pi * t) - 1.f) * 0.5f;
  if (n == "in_expo")
    return t == 0.f ? 0.f : std::pow(2.f, 10.f * t - 10.f);
  if (n == "out_expo")
    return t == 1.f ? 1.f : 1.f - std::pow(2.f, -10.f * t);
  if (n == "in_back") {
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.f;
    return c3 * t * t * t - c1 * t * t;
  }
  if (n == "out_back") {
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.f;
    return 1.f + c3 * std::pow(t - 1.f, 3.f) + c1 * std::pow(t - 1.f, 2.f);
  }
  if (n == "in_out_back") {
    constexpr float c1 = 1.70158f;
    constexpr float c2 = c1 * 1.525f;
    return t < 0.5f
               ? (std::pow(2.f * t, 2.f) * ((c2 + 1.f) * 2.f * t - c2)) * 0.5f
               : (std::pow(2.f * t - 2.f, 2.f) *
                      ((c2 + 1.f) * (t * 2.f - 2.f) + c2) +
                  2.f) *
                     0.5f;
  }
  if (n == "out_elastic") {
    if (t == 0.f || t == 1.f)
      return t;
    constexpr float c4 = (2.f * pi) / 3.f;
    return std::pow(2.f, -10.f * t) * std::sin((t * 10.f - 0.75f) * c4) + 1.f;
  }
  if (n == "out_bounce") {
    constexpr float n1 = 7.5625f, d1 = 2.75f;
    if (t < 1.f / d1)
      return n1 * t * t;
    if (t < 2.f / d1) {
      t -= 1.5f / d1;
      return n1 * t * t + 0.75f;
    }
    if (t < 2.5f / d1) {
      t -= 2.25f / d1;
      return n1 * t * t + 0.9375f;
    }
    t -= 2.625f / d1;
    return n1 * t * t + 0.984375f;
  }
  return t;
}

const char *widgetTypeName(UIWidgetType t) {
  static constexpr const char *kNames[] = {
      "panel", "text",     "rich_text", "button",   "image_button",
      "image", "slider",   "checkbox",  "toggle",   "dropdown",
      "radio", "input",    "progress",  "scroll",   "list",
      "tabs",  "tooltip",  "modal",     "separator"};
  static_assert(std::size(kNames) == size_t(UIWidgetType::Count));
  auto idx = size_t(t);
  return idx < size_t(UIWidgetType::Count) ? kNames[idx] : "panel";
}

std::optional<UIWidgetType> parseWidgetType(std::string_view s) {
  std::string l = toLower(s);
  for (size_t i = 0; i < size_t(UIWidgetType::Count); ++i)
    if (l == widgetTypeName(UIWidgetType(i)))
      return UIWidgetType(i);
  return std::nullopt;
}

const char *stateName(UIState s) {
  static constexpr const char *kNames[] = {"normal",  "hover",    "pressed",
                                           "focused", "disabled", "selected"};
  static_assert(std::size(kNames) == size_t(UIState::Count));
  auto idx = size_t(s);
  return idx < size_t(UIState::Count) ? kNames[idx] : "normal";
}

std::optional<UIState> parseState(std::string_view s) {
  std::string l = toLower(s);
  for (size_t i = 0; i < size_t(UIState::Count); ++i)
    if (l == stateName(UIState(i)))
      return UIState(i);
  if (l == "active")
    return UIState::Pressed;
  return std::nullopt;
}

UIAnchor parseAnchorPreset(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "top_left" || s == "tl")
    return {0, 0, 0, 0};
  if (s == "top_center" || s == "top" || s == "tc")
    return {0.5f, 0, 0.5f, 0};
  if (s == "top_right" || s == "tr")
    return {1, 0, 1, 0};
  if (s == "middle_left" || s == "left" || s == "ml")
    return {0, 0.5f, 0, 0.5f};
  if (s == "center" || s == "middle" || s == "mc")
    return {0.5f, 0.5f, 0.5f, 0.5f};
  if (s == "middle_right" || s == "right" || s == "mr")
    return {1, 0.5f, 1, 0.5f};
  if (s == "bottom_left" || s == "bl")
    return {0, 1, 0, 1};
  if (s == "bottom_center" || s == "bottom" || s == "bc")
    return {0.5f, 1, 0.5f, 1};
  if (s == "bottom_right" || s == "br")
    return {1, 1, 1, 1};
  if (s == "stretch" || s == "fill")
    return {0, 0, 1, 1};
  if (s == "stretch_x" || s == "stretch_top")
    return {0, 0, 1, 0};
  if (s == "stretch_bottom")
    return {0, 1, 1, 1};
  if (s == "stretch_y" || s == "stretch_left")
    return {0, 0, 0, 1};
  if (s == "stretch_right")
    return {1, 0, 1, 1};
  return {0, 0, 0, 0};
}

std::optional<UIAlign> parseAlign(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "left" || s == "top" || s == "start")
    return UIAlign::Start;
  if (s == "center" || s == "middle")
    return UIAlign::Center;
  if (s == "right" || s == "bottom" || s == "end")
    return UIAlign::End;
  return std::nullopt;
}

std::optional<UILayoutMode> parseLayoutMode(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "none" || s == "free" || s == "absolute")
    return UILayoutMode::None;
  if (s == "horizontal" || s == "row" || s == "hbox")
    return UILayoutMode::Horizontal;
  if (s == "vertical" || s == "column" || s == "col" || s == "vbox")
    return UILayoutMode::Vertical;
  if (s == "grid")
    return UILayoutMode::Grid;
  return std::nullopt;
}

std::optional<UIScaleMode> parseScaleMode(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "fit")
    return UIScaleMode::Fit;
  if (s == "width" || s == "match_width")
    return UIScaleMode::Width;
  if (s == "height" || s == "match_height")
    return UIScaleMode::Height;
  if (s == "expand" || s == "cover")
    return UIScaleMode::Expand;
  if (s == "none" || s == "constant" || s == "pixel")
    return UIScaleMode::None;
  return std::nullopt;
}

std::optional<UIImageFit> parseImageFit(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "stretch" || s == "fill")
    return UIImageFit::Stretch;
  if (s == "cover")
    return UIImageFit::Cover;
  if (s == "contain" || s == "fit")
    return UIImageFit::Contain;
  return std::nullopt;
}

std::optional<UIIconPos> parseIconPos(std::string_view raw) {
  std::string s = toLower(raw);
  if (s == "left")
    return UIIconPos::Left;
  if (s == "right")
    return UIIconPos::Right;
  if (s == "top")
    return UIIconPos::Top;
  if (s == "bottom")
    return UIIconPos::Bottom;
  if (s == "center")
    return UIIconPos::Center;
  return std::nullopt;
}

UIStyle defaultWidgetStyle(UIWidgetType type) {
  UIStyle s;
  auto &b = s.base;
  b.color = glm::vec4{0.93f, 0.95f, 0.97f, 1.f};
  b.accent = glm::vec4{0.32f, 0.89f, 0.75f, 1.f};
  b.fontSize = 18.f;
  b.opacity = 1.f;
  b.padding = UIEdges::all(0.f);
  b.margin = UIEdges::all(0.f);
  b.spacing = 8.f;
  b.borderWidth = 0.f;
  b.radius = UIRadius::all(0.f);
  b.background = glm::vec4{0.f, 0.f, 0.f, 0.f};
  b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.14f};
  b.transition = 0.12f;

  auto &dis = s.states[size_t(UIState::Disabled)];
  dis.opacity = 0.45f;

  switch (type) {
  case UIWidgetType::Panel:
    b.background = glm::vec4{0.08f, 0.10f, 0.14f, 0.82f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.10f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(8.f);
    b.padding = UIEdges::all(12.f);
    break;
  case UIWidgetType::Text:
  case UIWidgetType::RichText:
    b.background = glm::vec4{0, 0, 0, 0};
    b.textAlign = UIAlign::Start;
    b.valign = UIAlign::Start;
    break;
  case UIWidgetType::Button:
    b.background = glm::vec4{0.14f, 0.17f, 0.22f, 0.95f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.16f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::xy(18.f, 10.f);
    b.textAlign = UIAlign::Center;
    b.valign = UIAlign::Center;
    s.states[size_t(UIState::Hover)].background =
        glm::vec4{0.20f, 0.24f, 0.30f, 1.f};
    s.states[size_t(UIState::Pressed)].background =
        glm::vec4{0.32f, 0.89f, 0.75f, 1.f};
    s.states[size_t(UIState::Pressed)].color =
        glm::vec4{0.06f, 0.08f, 0.10f, 1.f};
    s.states[size_t(UIState::Focused)].borderColor =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.95f};
    s.states[size_t(UIState::Focused)].borderWidth = 2.f;
    break;
  case UIWidgetType::ImageButton:
    b.background = glm::vec4{0, 0, 0, 0};
    b.padding = UIEdges::all(4.f);
    b.radius = UIRadius::all(6.f);
    b.tint = glm::vec4{1.f, 1.f, 1.f, 1.f};
    s.states[size_t(UIState::Hover)].tint = glm::vec4{1.f, 1.f, 1.f, 1.f};
    s.states[size_t(UIState::Hover)].background = glm::vec4{1, 1, 1, 0.12f};
    s.states[size_t(UIState::Pressed)].background = glm::vec4{1, 1, 1, 0.22f};
    s.states[size_t(UIState::Pressed)].scale = 0.96f;
    break;
  case UIWidgetType::Image:
    b.background = glm::vec4{0, 0, 0, 0};
    b.tint = glm::vec4{1, 1, 1, 1};
    break;
  case UIWidgetType::Slider:
    b.trackColor = glm::vec4{0.16f, 0.19f, 0.24f, 1.f};
    b.thumbColor = glm::vec4{0.96f, 0.97f, 0.99f, 1.f};
    b.radius = UIRadius::all(4.f);
    b.padding = UIEdges::xy(6.f, 4.f);
    s.states[size_t(UIState::Hover)].thumbColor =
        glm::vec4{1.f, 1.f, 1.f, 1.f};
    s.states[size_t(UIState::Focused)].borderColor =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.9f};
    break;
  case UIWidgetType::Checkbox:
  case UIWidgetType::Toggle:
  case UIWidgetType::Radio:
    b.background = glm::vec4{0.15f, 0.18f, 0.23f, 1.f};
    b.trackColor = glm::vec4{0.18f, 0.21f, 0.27f, 1.f};
    b.thumbColor = glm::vec4{0.96f, 0.97f, 0.99f, 1.f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.25f};
    b.borderWidth = 1.5f;
    b.radius = UIRadius::all(type == UIWidgetType::Radio ? 12.f : 4.f);
    b.padding = UIEdges::xy(4.f, 4.f);
    s.states[size_t(UIState::Hover)].borderColor =
        glm::vec4{1.f, 1.f, 1.f, 0.55f};
    s.states[size_t(UIState::Focused)].borderColor =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.95f};
    break;
  case UIWidgetType::Dropdown:
    b.background = glm::vec4{0.13f, 0.16f, 0.21f, 0.96f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.18f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::xy(12.f, 8.f);
    s.states[size_t(UIState::Hover)].background =
        glm::vec4{0.18f, 0.22f, 0.28f, 1.f};
    s.states[size_t(UIState::Focused)].borderColor =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.95f};
    break;
  case UIWidgetType::Input:
    b.background = glm::vec4{0.09f, 0.11f, 0.15f, 0.95f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.20f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::xy(12.f, 8.f);
    s.states[size_t(UIState::Hover)].borderColor =
        glm::vec4{1.f, 1.f, 1.f, 0.35f};
    s.states[size_t(UIState::Focused)].borderColor =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.95f};
    s.states[size_t(UIState::Focused)].borderWidth = 1.5f;
    break;
  case UIWidgetType::Progress:
    b.background = glm::vec4{0.12f, 0.15f, 0.20f, 0.90f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.12f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    break;
  case UIWidgetType::Scroll:
    b.background = glm::vec4{0.06f, 0.08f, 0.11f, 0.45f};
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::all(8.f);
    b.trackColor = glm::vec4{1.f, 1.f, 1.f, 0.08f};
    b.thumbColor = glm::vec4{1.f, 1.f, 1.f, 0.35f};
    break;
  case UIWidgetType::List:
    b.background = glm::vec4{0.09f, 0.11f, 0.15f, 0.85f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.12f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::all(4.f);
    b.spacing = 2.f;
    s.states[size_t(UIState::Selected)].background =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.25f};
    break;
  case UIWidgetType::Tabs:
    b.background = glm::vec4{0.11f, 0.13f, 0.18f, 0.90f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.10f};
    b.borderWidth = 0.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::xy(14.f, 8.f);
    b.spacing = 4.f;
    s.states[size_t(UIState::Hover)].background =
        glm::vec4{0.18f, 0.21f, 0.27f, 0.95f};
    s.states[size_t(UIState::Selected)].background =
        glm::vec4{0.32f, 0.89f, 0.75f, 0.22f};
    s.states[size_t(UIState::Selected)].color = glm::vec4{1.f, 1.f, 1.f, 1.f};
    break;
  case UIWidgetType::Tooltip:
    b.background = glm::vec4{0.06f, 0.08f, 0.12f, 0.95f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.20f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(6.f);
    b.padding = UIEdges::xy(10.f, 6.f);
    b.fontSize = 14.f;
    b.shadow = UIShadow{true, 0.f, 4.f, 12.f, 0.f, {0, 0, 0, 0.55f}};
    break;
  case UIWidgetType::Modal:
    b.background = glm::vec4{0.09f, 0.11f, 0.16f, 0.97f};
    b.borderColor = glm::vec4{1.f, 1.f, 1.f, 0.14f};
    b.borderWidth = 1.f;
    b.radius = UIRadius::all(12.f);
    b.padding = UIEdges::all(22.f);
    b.spacing = 12.f;
    b.backdropColor = glm::vec4{0.f, 0.f, 0.f, 0.60f};
    b.shadow = UIShadow{true, 0.f, 10.f, 28.f, 0.f, {0, 0, 0, 0.62f}};
    break;
  case UIWidgetType::Separator:
    b.background = glm::vec4{1.f, 1.f, 1.f, 0.16f};
    b.margin = UIEdges::xy(0.f, 4.f);
    break;
  case UIWidgetType::Count:
    break;
  }
  return s;
}

UITheme defaultUITheme() {
  UITheme t;
  t.name = "default";
  t.refWidth = 1280.f;
  t.refHeight = 720.f;
  t.scaleMode = UIScaleMode::Fit;
  t.transition = 0.12f;
  t.global.base.accent = glm::vec4{0.32f, 0.89f, 0.75f, 1.f};
  t.global.base.color = glm::vec4{0.93f, 0.95f, 0.97f, 1.f};
  t.global.base.fontSize = 18.f;
  t.global.base.transition = 0.12f;
  return t;
}

UIResolvedStyle resolveWidgetStyle(
    const UIWidget &w, const UITheme &theme,
    const std::unordered_map<std::string, UIStyle> &namedStyles,
    UIState state) {
  // Exact cascade priority:
  // 1. Base default style for widget type
  // 2. Project theme (global -> widget type)
  // 3. Named style(s)
  // 4. Individual widget inline params
  // 5. Current state override (merged across layers in same order!)
  UIStyle combined = defaultWidgetStyle(w.type);
  combined.mergeFrom(theme.global);
  combined.mergeFrom(theme.byType[size_t(w.type)]);
  for (const auto &sn : w.styleNames) {
    if (auto it = namedStyles.find(sn); it != namedStyles.end())
      combined.mergeFrom(it->second);
  }
  combined.mergeFrom(w.inlineStyle);

  UIResolvedStyle out;
  out.apply(combined.base);
  // Apply state override for normal state first if any, then active state.
  if (state != UIState::Normal) {
    // If disabled, don't lose explicit normal overrides; apply disabled on top.
    out.apply(combined.states[size_t(UIState::Normal)]);
  }
  out.apply(combined.states[size_t(state)]);
  return out;
}

} // namespace fr
