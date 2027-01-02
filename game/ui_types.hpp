#pragma once
#include <array>
#include <cstdint>
#include <entt/entt.hpp>
#include <filesystem>
#include <glm/glm.hpp>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fr {
namespace fs = std::filesystem;

enum class UIWidgetType : uint8_t {
  Panel = 0,
  Text,
  RichText,
  Button,
  ImageButton,
  Image,
  Slider,
  Checkbox,
  Toggle,
  Dropdown,
  Radio,
  Input,
  Progress,
  Scroll,
  List,
  Tabs,
  Tooltip,
  Modal,
  Separator,
  Count
};

enum class UIState : uint8_t {
  Normal = 0,
  Hover,
  Pressed,
  Focused,
  Disabled,
  Selected,
  Count
};

enum class UILayoutMode : uint8_t { None = 0, Horizontal, Vertical, Grid };
enum class UIAlign : uint8_t { Start = 0, Center, End };
enum class UIScaleMode : uint8_t { Fit = 0, Width, Height, Expand, None };
enum class UIImageFit : uint8_t { Stretch = 0, Cover, Contain };
enum class UIIconPos : uint8_t { Left = 0, Right, Top, Bottom, Center };

struct UILength {
  enum Kind : uint8_t { Pixels = 0, Percent, Auto } kind = Auto;
  float value = 0.f;
  static UILength px(float v) { return {Pixels, v}; }
  static UILength pct(float v) { return {Percent, v}; }
  static UILength automatic() { return {Auto, 0.f}; }
  bool isAuto() const { return kind == Auto; }
  float resolve(float parentSize, float scale = 1.f) const {
    if (kind == Percent)
      return parentSize * (value * 0.01f);
    if (kind == Pixels)
      return value * scale;
    return 0.f;
  }
};

struct UIEdges {
  float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
  static UIEdges all(float v) { return {v, v, v, v}; }
  static UIEdges xy(float x, float y) { return {x, y, x, y}; }
  float hx() const { return left + right; }
  float vy() const { return top + bottom; }
};

struct UIRadius {
  float tl = 0.f, tr = 0.f, br = 0.f, bl = 0.f;
  static UIRadius all(float v) { return {v, v, v, v}; }
  float maxVal() const {
    return std::max(std::max(tl, tr), std::max(br, bl));
  }
  bool uniform() const { return tl == tr && tr == br && br == bl; }
};

struct UIAnchor {
  float minX = 0.f, minY = 0.f, maxX = 0.f, maxY = 0.f;
  bool isStretchX() const { return maxX - minX > 1e-4f; }
  bool isStretchY() const { return maxY - minY > 1e-4f; }
};

struct UIGradient {
  bool enabled = false;
  glm::vec4 from{0.f, 0.f, 0.f, 1.f};
  glm::vec4 to{0.f, 0.f, 0.f, 1.f};
  float angleDeg = 90.f; // 0 = left->right, 90 = top->bottom
};

struct UIShadow {
  bool enabled = false;
  float offsetX = 0.f, offsetY = 4.f;
  float blur = 10.f, spread = 0.f;
  glm::vec4 color{0.f, 0.f, 0.f, 0.45f};
};

struct UIGlow {
  bool enabled = false;
  float size = 8.f;
  float intensity = 1.f;
  glm::vec4 color{1.f, 0.5f, 0.2f, 0.5f};
};

struct UIStyleProps {
  std::optional<glm::vec4> background;
  std::optional<glm::vec4> backgroundEnd;
  std::optional<float> gradientAngle;
  std::optional<glm::vec4> color;
  std::optional<glm::vec4> borderColor;
  std::optional<glm::vec4> accent;
  std::optional<glm::vec4> iconColor;
  std::optional<glm::vec4> trackColor;
  std::optional<glm::vec4> thumbColor;
  std::optional<glm::vec4> backdropColor;
  std::optional<float> opacity;
  std::optional<float> borderWidth;
  std::optional<UIRadius> radius;
  std::optional<UIEdges> padding;
  std::optional<UIEdges> margin;
  std::optional<float> spacing;
  std::optional<std::string> font;
  std::optional<float> fontSize;
  std::optional<float> lineHeight;
  std::optional<bool> bold;
  std::optional<UIAlign> textAlign;
  std::optional<UIAlign> valign;
  std::optional<std::string> image;
  std::optional<uint64_t> textureId;
  std::optional<std::string> backgroundImage;
  std::optional<std::string> icon;
  std::optional<float> iconSize;
  std::optional<UIIconPos> iconPos;
  std::optional<UIImageFit> imageFit;
  std::optional<glm::vec4> tint;
  std::optional<UIEdges> nineSlice;
  std::optional<float> sliceScale;
  std::optional<UIShadow> shadow;
  std::optional<UIGlow> glow;
  std::optional<float> scale;
  std::optional<float> scaleX;
  std::optional<float> scaleY;
  std::optional<float> offsetX;
  std::optional<float> offsetY;
  std::optional<float> transition;
  std::optional<std::string> transitionEasing;
  std::optional<UILength> width;
  std::optional<UILength> height;
  std::optional<float> minWidth;
  std::optional<float> minHeight;
  std::optional<float> maxWidth;
  std::optional<float> maxHeight;
  std::optional<float> thumbSize;
  std::optional<float> barHeight;
  std::optional<bool> wrap;
  std::optional<int> zIndex;

  void mergeFrom(const UIStyleProps &o);
};

struct UIStyle {
  UIStyleProps base;
  std::array<UIStyleProps, size_t(UIState::Count)> states;

  void mergeFrom(const UIStyle &o) {
    base.mergeFrom(o.base);
    for (size_t i = 0; i < states.size(); ++i)
      states[i].mergeFrom(o.states[i]);
  }
};

struct UIResolvedStyle {
  glm::vec4 background{0.f, 0.f, 0.f, 0.f};
  UIGradient gradient{};
  glm::vec4 color{1.f, 1.f, 1.f, 1.f};
  glm::vec4 borderColor{1.f, 1.f, 1.f, 0.f};
  glm::vec4 accent{0.32f, 0.89f, 0.75f, 1.f};
  glm::vec4 iconColor{1.f, 1.f, 1.f, 1.f};
  glm::vec4 trackColor{0.15f, 0.17f, 0.21f, 1.f};
  glm::vec4 thumbColor{1.f, 1.f, 1.f, 1.f};
  glm::vec4 backdropColor{0.f, 0.f, 0.f, 0.58f};
  float opacity = 1.f;
  float borderWidth = 0.f;
  UIRadius radius{};
  UIEdges padding{};
  UIEdges margin{};
  float spacing = 8.f;
  std::string font;
  float fontSize = 18.f;
  float lineHeight = 1.25f;
  bool bold = false;
  UIAlign textAlign = UIAlign::Start;
  UIAlign valign = UIAlign::Center;
  std::string image;
  uint64_t textureId = 0;
  std::string backgroundImage;
  std::string icon;
  float iconSize = 0.f; // 0 = auto from fontSize/height
  UIIconPos iconPos = UIIconPos::Left;
  UIImageFit imageFit = UIImageFit::Stretch;
  glm::vec4 tint{1.f, 1.f, 1.f, 1.f};
  UIEdges nineSlice{};
  float sliceScale = 1.f;
  UIShadow shadow{};
  UIGlow glow{};
  float scale = 1.f;
  float scaleX = 1.f;
  float scaleY = 1.f;
  float offsetX = 0.f;
  float offsetY = 0.f;
  float transition = 0.12f;
  std::string transitionEasing = "out_cubic";
  float thumbSize = 0.f; // 0 = auto
  float barHeight = 0.f; // 0 = auto
  bool wrap = false;
  int zIndex = 0;

  void apply(const UIStyleProps &p);
  void lerpToward(const UIResolvedStyle &target, float t);
};

struct UITheme {
  std::string name = "default";
  UIStyle global;
  std::array<UIStyle, size_t(UIWidgetType::Count)> byType;
  float refWidth = 1280.f;
  float refHeight = 720.f;
  UIScaleMode scaleMode = UIScaleMode::Fit;
  float transition = 0.12f;
};

struct UIRect {
  float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
  float right() const { return x + w; }
  float bottom() const { return y + h; }
  bool contains(float px, float py) const {
    return px >= x && px <= x + w && py >= y && py <= y + h;
  }
  UIRect intersect(const UIRect &o) const {
    float x0 = std::max(x, o.x);
    float y0 = std::max(y, o.y);
    float x1 = std::min(x + w, o.x + o.w);
    float y1 = std::min(y + h, o.y + o.h);
    if (x1 <= x0 || y1 <= y0)
      return {x0, y0, 0.f, 0.f};
    return {x0, y0, x1 - x0, y1 - y0};
  }
};

enum class UIAnimProp : uint8_t {
  Opacity = 0,
  OffsetX,
  OffsetY,
  Scale,
  ScaleX,
  ScaleY,
  X,
  Y,
  Width,
  Height,
  Radius,
  BorderWidth,
  FontSize,
  Value,
  Background,
  Color,
  BorderColor,
  GlowSize,
};

struct UIAnimation {
  std::string widgetId;
  UIAnimProp prop = UIAnimProp::Opacity;
  bool isColor = false;
  float fromF = 0.f, toF = 0.f;
  glm::vec4 fromC{}, toC{};
  float elapsed = 0.f;
  float delay = 0.f;
  float duration = 0.25f;
  std::string easing = "out_cubic";
  bool started = false;
  bool done = false;
  entt::entity owner = entt::null;
  uint64_t ownerEpoch = 0;
  uint64_t onCompleteCb = 0;
};

struct UIEvent {
  entt::entity owner = entt::null;
  uint64_t ownerEpoch = 0;
  uint64_t callbackId = 0;
  std::string widgetId;
  std::string name;
  enum class ArgKind : uint8_t {
    None = 0,
    Number,
    Bool,
    String,
    Drop,
    Key
  } kind = ArgKind::None;
  double num = 0.0;
  bool flag = false;
  std::string str;
  std::string str2;
};

struct UIInputFrame {
  float vx = 0.f, vy = 0.f, vw = 1280.f, vh = 720.f;
  float dpiScale = 1.f;
  float mouseX = -10000.f, mouseY = -10000.f;
  bool mouseDown = false, mouseClicked = false, mouseReleased = false;
  bool rightClicked = false;
  float mouseWheel = 0.f;
  std::vector<uint32_t> typedChars;
  bool keyBackspace = false, keyDelete = false, keyEnter = false;
  bool keyEscape = false, keyTab = false;
  bool keyLeft = false, keyRight = false, keyUp = false, keyDown = false;
  bool keyHome = false, keyEnd = false;
  bool keyShift = false, keyCtrl = false, keyAlt = false;
  bool padUp = false, padDown = false, padLeft = false, padRight = false;
  bool padSubmit = false, padCancel = false, padPrevTab = false,
       padNextTab = false;
  std::string lastKeyName;
  bool interactive = true;
};

struct UIWidget {
  std::string id;
  std::string parentId;
  std::vector<std::string> children;
  UIWidgetType type = UIWidgetType::Panel;
  entt::entity owner = entt::null;
  uint64_t ownerEpoch = 0;
  uint64_t order = 0;

  // Visibility & interactivity
  bool visible = true;
  bool enabled = true;
  bool focusable = false;
  bool blocksInput = false;
  bool blocksInputExplicit = false;
  bool clip = false;
  bool showCursor = false;
  bool showCursorExplicit = false;

  // Positioning & layout
  UIAnchor anchor{0.f, 0.f, 0.f, 0.f};
  glm::vec2 pivot{0.f, 0.f};
  UILength x = UILength::px(0.f);
  UILength y = UILength::px(0.f);
  UILength width = UILength::automatic();
  UILength height = UILength::automatic();
  float minWidth = 0.f, minHeight = 0.f;
  float maxWidth = 0.f, maxHeight = 0.f;
  UILayoutMode layout = UILayoutMode::None;
  UIAlign align = UIAlign::Start;
  UIAlign valign = UIAlign::Start;
  int columns = 1;
  float cellWidth = 0.f, cellHeight = 0.f;
  int zIndex = 0;

  // Styling
  std::vector<std::string> styleNames;
  UIStyle inlineStyle;
  UIResolvedStyle resolved;
  UIResolvedStyle display;
  bool displayInitialized = false;

  // Widget state
  UIState state = UIState::Normal;
  bool hovered = false;
  bool pressed = false;
  bool focused = false;
  bool selected = false;
  bool indeterminate = false;

  // Widget data
  std::string text;
  std::string placeholder;
  std::string tooltipText;
  std::string tooltipFor;
  std::string group; // for radio groups
  std::string label;
  float value = 0.f;
  float minValue = 0.f, maxValue = 1.f, step = 0.f;
  bool checked = false;
  bool password = false;
  bool readOnly = false;
  int maxLength = 256;
  size_t caret = 0;
  std::vector<std::string> items;
  int selectedIndex = 0; // 0-based internally; Lua uses 1-based!
  bool dropdownOpen = false;
  float scrollX = 0.f, scrollY = 0.f;
  float contentW = 0.f, contentH = 0.f;
  float maxScrollY = 0.f;
  bool modalOpen = true;
  bool closeOnEsc = true;
  bool closeOnBackdrop = false;
  bool showCloseButton = true;
  bool showValue = false;
  std::string valueFormat = "%.0f";
  bool draggable = false;
  bool droppable = false;
  std::string dragPayload;
  bool horizontal = true; // for separator
  bool interactive = true;
  float animOffsetX = 0.f, animOffsetY = 0.f;
  float animScaleX = 1.f, animScaleY = 1.f;
  float animOpacity = 1.f;
  bool hasAnimBg = false;
  glm::vec4 animBg{};
  bool hasAnimColor = false;
  glm::vec4 animColor{};
  bool hasAnimBorder = false;
  glm::vec4 animBorder{};
  bool hasAnimRadius = false;
  float animRadius = 0.f;
  bool hasAnimBorderW = false;
  float animBorderW = 0.f;
  bool hasAnimFontSize = false;
  float animFontSize = 0.f;
  bool hasAnimGlowSize = false;
  float animGlowSize = 0.f;

  // Computed layout output (screen pixels)
  UIRect rect{};
  UIRect clipRect{};
  float resolvedScale = 1.f;

  // Callbacks stored in owner script VM by callbackId
  std::map<std::string, uint64_t> callbacks;
  uint64_t createdOrder = 0;
  bool isLegacy = false;
};

struct AsyncLoadStatus {
  bool loading = false;
  float progress = 0.f;
  std::string status;
  std::string error;
  std::string path;
};

struct GameSettings {
  int width = 1280, height = 720;
  int windowMode = 0; // 0 = windowed, 1 = borderless, 2 = fullscreen
  bool vsync = true;
  int fpsLimit = 0;
  float volume = 1.f;
  float sensitivity = 1.f;
  float fov = 65.f;
  bool shadows = false;
  float exposure = 1.f;
  bool bloom = true;
  float bloomIntensity = 0.14f;
  bool fxaa = false;
  float motionBlur = 0.f;
  bool autoExposure = false;
  int toneMap = 0;
  float vignette = 0.f;
  float grain = 0.f;
  float chromaticAberration = 0.f;
  float sharpen = 0.f;
  float dofBlur = 0.f;
  float godRays = 0.f;
  float lensFlare = 0.f;
  float contrast = 1.f;
  float saturation = 1.f;
  float gamma = 1.f;
  std::map<std::string, std::string> bindings;
  std::map<std::string, std::string> customStrings;
  std::map<std::string, double> customNumbers;
  std::map<std::string, bool> customBools;
  bool dirty = false;
};

std::optional<glm::vec4> parseColor(std::string_view s);
float evalEasing(std::string_view name, float t);
const char *widgetTypeName(UIWidgetType t);
std::optional<UIWidgetType> parseWidgetType(std::string_view s);
const char *stateName(UIState s);
std::optional<UIState> parseState(std::string_view s);
UIAnchor parseAnchorPreset(std::string_view s);
std::optional<UIAlign> parseAlign(std::string_view s);
std::optional<UILayoutMode> parseLayoutMode(std::string_view s);
std::optional<UIScaleMode> parseScaleMode(std::string_view s);
std::optional<UIImageFit> parseImageFit(std::string_view s);
std::optional<UIIconPos> parseIconPos(std::string_view s);

} // namespace fr
