#include "Widgets.hpp"
#include <algorithm>
#include <cmath>

namespace fr {
namespace ui = ImGui;

void showTooltip(const char *text) {
  if (text && text[0] && ui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
    ui::BeginTooltip();
    ui::PushTextWrapPos(ui::GetFontSize() * 24.f);
    ui::TextUnformatted(text);
    ui::PopTextWrapPos();
    ui::EndTooltip();
  }
}

void sectionHeader(const char *label, const ThemePalette &pal,
                   const EditorFonts &fonts) {
  ImVec2 p = ui::GetCursorScreenPos();
  float fh = ui::GetTextLineHeight();
  ui::GetWindowDrawList()->AddRectFilled(
      {p.x, p.y + 2.f}, {p.x + 2.5f, p.y + fh - 1.f}, toU32(pal.accent), 1.5f);
  ui::SetCursorPosX(ui::GetCursorPosX() + 9.f);
  if (fonts.semibold)
    ui::PushFont(fonts.semibold);
  ui::TextUnformatted(label);
  if (fonts.semibold)
    ui::PopFont();
}

bool propSlider(const char *label, float &v, float lo, float hi,
                const char *fmt, const ThemePalette &pal,
                const EditorFonts &fonts, float defaultVal,
                const char *tooltip, bool hasDefault, float labelWidth) {
  bool changed = false;
  ui::PushID(label);
  ui::AlignTextToFramePadding();
  ui::TextColored(pal.textMuted, "%s", label);
  if (tooltip)
    showTooltip(tooltip);
  if (hasDefault && ui::IsItemHovered() &&
      ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    v = defaultVal;
    changed = true;
  }

  float avail = ui::GetContentRegionAvail().x;
  float lw = std::min(labelWidth, avail * 0.44f);
  ui::SameLine(lw);

  float numW = 62.f;
  float sliderW = std::max(36.f, ui::GetContentRegionAvail().x - numW - 6.f);

  ImVec2 p = ui::GetCursorScreenPos();
  float fh = ui::GetFrameHeight();
  auto *d = ui::GetWindowDrawList();

  ui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 10.f);
  ui::PushStyleColor(ImGuiCol_FrameBg, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_FrameBgHovered, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_FrameBgActive, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_SliderGrab, {0, 0, 0, 0});
  ui::PushStyleColor(ImGuiCol_SliderGrabActive, {0, 0, 0, 0});
  ui::SetNextItemWidth(sliderW);
  if (ui::SliderFloat("##trk", &v, lo, hi, "", ImGuiSliderFlags_NoInput))
    changed = true;
  bool hov = ui::IsItemHovered(), act = ui::IsItemActive();
  if (hasDefault && hov && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    v = defaultVal;
    changed = true;
  }
  ui::PopStyleColor(6);
  ui::PopStyleVar();

  float t = (hi > lo) ? std::clamp((v - lo) / (hi - lo), 0.f, 1.f) : 0.f;
  float cy = p.y + fh * 0.5f;
  float x0 = p.x + 2.f, x1 = p.x + sliderW - 2.f;
  float kx = x0 + (x1 - x0) * t;
  d->AddRectFilled({x0, cy - 1.5f}, {x1, cy + 1.5f}, toU32(pal.bgActive), 1.5f);
  d->AddRectFilled({x0, cy - 1.5f}, {kx, cy + 1.5f}, toU32(pal.accent), 1.5f);
  float kr = (hov || act) ? 5.5f : 4.2f;
  d->AddCircleFilled({kx, cy}, kr, toU32(act ? pal.accentHover : pal.accent),
                     12);
  if (hov || act)
    d->AddCircle({kx, cy}, kr + 2.f, toU32(pal.accentSoft), 12, 1.5f);

  ui::SameLine(0.f, 6.f);
  if (fonts.monoSmall)
    ui::PushFont(fonts.monoSmall);
  ui::SetNextItemWidth(-1.f);
  if (ui::DragFloat("##num", &v, (hi - lo) / 300.f, lo, hi, fmt,
                    ImGuiSliderFlags_AlwaysClamp))
    changed = true;
  if (fonts.monoSmall)
    ui::PopFont();
  ui::PopID();
  return changed;
}

bool propDragFloat(const char *label, float &v, float speed, float lo, float hi,
                   const char *fmt, const EditorFonts &fonts,
                   float defaultVal, const char *tooltip, bool hasDefault,
                   float labelWidth) {
  bool changed = false;
  ui::PushID(label);
  ui::AlignTextToFramePadding();
  ui::TextColored(ui::GetStyleColorVec4(ImGuiCol_TextDisabled), "%s", label);
  if (tooltip)
    showTooltip(tooltip);
  if (hasDefault && ui::IsItemHovered() &&
      ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    v = defaultVal;
    changed = true;
  }
  float lw = std::min(labelWidth, ui::GetContentRegionAvail().x * 0.44f);
  ui::SameLine(lw);
  if (fonts.monoSmall)
    ui::PushFont(fonts.monoSmall);
  ui::SetNextItemWidth(-1.f);
  ImGuiSliderFlags flags = hi > lo ? ImGuiSliderFlags_AlwaysClamp : 0;
  if (ui::DragFloat("##v", &v, speed, lo, hi, fmt, flags))
    changed = true;
  if (hasDefault && ui::IsItemHovered() &&
      ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    v = defaultVal;
    changed = true;
  }
  if (fonts.monoSmall)
    ui::PopFont();
  ui::PopID();
  return changed;
}

bool propColor3(const char *label, glm::vec3 &color, const char *tooltip,
                float labelWidth) {
  ui::PushID(label);
  ui::AlignTextToFramePadding();
  ui::TextColored(ui::GetStyleColorVec4(ImGuiCol_TextDisabled), "%s", label);
  if (tooltip)
    showTooltip(tooltip);
  float lw = std::min(labelWidth, ui::GetContentRegionAvail().x * 0.44f);
  ui::SameLine(lw);
  ui::SetNextItemWidth(-1.f);
  bool changed = ui::ColorEdit3(
      "##c", &color.x,
      ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB);
  ui::PopID();
  return changed;
}

bool propCheckbox(const char *label, bool &v, const char *tooltip,
                  float labelWidth) {
  ui::PushID(label);
  ui::AlignTextToFramePadding();
  ui::TextColored(ui::GetStyleColorVec4(ImGuiCol_TextDisabled), "%s", label);
  if (tooltip)
    showTooltip(tooltip);
  float lw = std::min(labelWidth, ui::GetContentRegionAvail().x * 0.44f);
  ui::SameLine(lw);
  bool changed = ui::Checkbox("##cb", &v);
  ui::PopID();
  return changed;
}

namespace {
template <typename Scalar>
bool axisRowImpl(const char *id, const char *label, Scalar *vals, float speed,
                 const Scalar *resetVals, const char *fmt,
                 const ThemePalette &pal, const EditorFonts &fonts,
                 float labelWidth, ImGuiDataType dtype, Scalar lo, Scalar hi,
                 bool clamped) {
  bool changed = false;
  ui::PushID(id);
  ui::AlignTextToFramePadding();
  ui::TextColored(pal.textMuted, "%s", label);
  if (ui::IsItemHovered() && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    for (int i = 0; i < 3; ++i)
      vals[i] = resetVals[i];
    changed = true;
  }
  showTooltip("Двойной клик по подписи или оси сбрасывает значение");

  float availTotal = ui::GetContentRegionAvail().x;
  float lw = std::min(labelWidth, availTotal * 0.34f);
  ui::SameLine(lw);

  float rem = ui::GetContentRegionAvail().x;
  float gap = 4.f;
  float pillW = 16.f;
  float compW = std::max(44.f, (rem - gap * 2.f) / 3.f);
  float dragW = std::max(26.f, compW - pillW);
  float fh = ui::GetFrameHeight();

  static constexpr const char *kAxisNames[3] = {"X", "Y", "Z"};
  const ImVec4 axisCols[3] = {pal.axisX, pal.axisY, pal.axisZ};
  ImGuiSliderFlags flags = clamped ? ImGuiSliderFlags_AlwaysClamp : 0;

  for (int i = 0; i < 3; ++i) {
    if (i > 0)
      ui::SameLine(0.f, gap);
    ui::PushID(i);

    ImVec2 p = ui::GetCursorScreenPos();
    // Axis color pill button (click or double-click resets this axis)
    ui::PushStyleColor(ImGuiCol_Button, axisCols[i]);
    ui::PushStyleColor(ImGuiCol_ButtonHovered,
                       {std::min(axisCols[i].x * 1.15f, 1.f),
                        std::min(axisCols[i].y * 1.15f, 1.f),
                        std::min(axisCols[i].z * 1.15f, 1.f), 1.f});
    ui::PushStyleColor(ImGuiCol_ButtonActive, axisCols[i]);
    ui::PushStyleColor(ImGuiCol_Border, {0, 0, 0, 0});
    ui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, 0});
    ui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.f);
    bool resetAxis = ui::Button(kAxisNames[i], {pillW, fh});
    ui::PopStyleVar(2);
    ui::PopStyleColor(4);
    if (resetAxis) {
      vals[i] = resetVals[i];
      changed = true;
    }
    if (ui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
      ui::SetTooltip("Сбросить %s", kAxisNames[i]);
    (void)p;

    ui::SameLine(0.f, 0.f);
    if (fonts.monoSmall)
      ui::PushFont(fonts.monoSmall);
    ui::SetNextItemWidth(dragW);
    if (ui::DragScalar("##val", dtype, &vals[i], speed,
                       clamped ? &lo : nullptr, clamped ? &hi : nullptr, fmt,
                       flags))
      changed = true;
    if (ui::IsItemHovered() &&
        ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      vals[i] = resetVals[i];
      changed = true;
    }
    if (fonts.monoSmall)
      ui::PopFont();
    ui::PopID();
  }
  ui::PopID();
  return changed;
}
} // namespace

bool vec3Row(const char *id, const char *label, glm::vec3 &v, float speed,
             const glm::vec3 &resetVal, const char *fmt,
             const ThemePalette &pal, const EditorFonts &fonts,
             float labelWidth, float minVal, float maxVal) {
  return axisRowImpl<float>(id, label, &v.x, speed, &resetVal.x, fmt, pal,
                            fonts, labelWidth, ImGuiDataType_Float, minVal,
                            maxVal, maxVal > minVal);
}

bool dvec3Row(const char *id, const char *label, glm::dvec3 &v, float speed,
              const glm::dvec3 &resetVal, const char *fmt,
              const ThemePalette &pal, const EditorFonts &fonts,
              float labelWidth) {
  return axisRowImpl<double>(id, label, &v.x, speed, &resetVal.x, fmt, pal,
                             fonts, labelWidth, ImGuiDataType_Double, 0.0, 0.0,
                             false);
}

ComponentCardResult beginComponentCard(const char *id, const char *title,
                                       Icon icon, bool *enabled,
                                       bool removable, bool canPaste,
                                       bool defaultOpen,
                                       const ThemePalette &pal,
                                       const EditorFonts &fonts) {
  ComponentCardResult res{};
  ui::PushID(id);

  // Subtle card header background
  ui::PushStyleColor(ImGuiCol_Header, pal.bgSurface);
  ui::PushStyleColor(ImGuiCol_HeaderHovered, pal.bgHover);
  ui::PushStyleColor(ImGuiCol_HeaderActive, pal.bgActive);

  ImVec2 startPos = ui::GetCursorScreenPos();
  float availW = ui::GetContentRegionAvail().x;
  float headerH = 26.f;

  // Draw collapsible bar cleanly
  ImGuiTreeNodeFlags flags =
      ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth |
      ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding;
  if (defaultOpen)
    flags |= ImGuiTreeNodeFlags_DefaultOpen;

  ui::PushStyleVar(ImGuiStyleVar_FramePadding, {4.f, 4.f});
  ui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
  if (fonts.semibold)
    ui::PushFont(fonts.semibold);

  // Reserve leading space for icon + optional checkbox
  std::string paddedTitle = "       ";
  if (enabled)
    paddedTitle += "      ";
  paddedTitle += title;

  res.open = ui::TreeNodeEx("##hdr", flags, "%s", paddedTitle.c_str());

  if (fonts.semibold)
    ui::PopFont();
  ui::PopStyleVar(2);
  ui::PopStyleColor(3);

  ImVec2 rectMin = ui::GetItemRectMin();
  ImVec2 rectMax = ui::GetItemRectMax();
  headerH = rectMax.y - rectMin.y;
  auto *dl = ui::GetWindowDrawList();

  // Accent left stripe on open component card
  if (res.open) {
    dl->AddRectFilled({rectMin.x, rectMin.y + 3.f},
                      {rectMin.x + 2.5f, rectMax.y - 3.f},
                      toU32(pal.accent), 1.f);
  }

  // Right-click context menu on header
  if (ui::BeginPopupContextItem("##ctx")) {
    if (ui::MenuItem("Сбросить компонент"))
      res.resetClicked = true;
    if (ui::MenuItem("Копировать компонент"))
      res.copyClicked = true;
    if (ui::MenuItem("Вставить компонент", nullptr, false, canPaste))
      res.pasteClicked = true;
    if (removable) {
      ui::Separator();
      if (ui::MenuItem("Удалить компонент"))
        res.removeClicked = true;
    }
    ui::EndPopup();
  }

  // Draw icon inside header with clean breathing room after disclosure triangle
  float iconX = rectMin.x + 31.f;
  float cy = (rectMin.y + rectMax.y) * 0.5f;
  drawIcon(dl, icon, {iconX, cy}, 14.f,
           (enabled && !*enabled) ? toU32(pal.textDim) : toU32(pal.accent),
           1.35f);

  // Optional inline enable checkbox
  if (enabled) {
    ImVec2 backup = ui::GetCursorScreenPos();
    ui::SetCursorScreenPos({iconX + 11.f, rectMin.y + (headerH - 18.f) * 0.5f});
    ui::PushStyleVar(ImGuiStyleVar_FramePadding, {1.f, 1.f});
    if (ui::Checkbox("##en", enabled))
      res.toggled = true;
    ui::PopStyleVar();
    ui::SetCursorScreenPos(backup);
  }

  // Context menu "..." button on right edge
  {
    ImVec2 backup = ui::GetCursorScreenPos();
    float btnSz = headerH - 4.f;
    ui::SetCursorScreenPos(
        {rectMax.x - btnSz - 2.f, rectMin.y + 2.f});
    if (iconButton("##more", Icon::More, btnSz, toU32(pal.textMuted), false,
                   "Действия с компонентом"))
      ui::OpenPopup("##ctx");
    ui::SetCursorScreenPos(backup);
  }

  (void)startPos;
  (void)availW;

  if (res.open) {
    ui::Indent(6.f);
    ui::Spacing();
  }
  return res;
}

void endComponentCard() {
  ui::Spacing();
  ui::Unindent(6.f);
  ui::TreePop();
  ui::PopID();
  ui::Spacing();
}

void badge(const char *text, const ImVec4 &bg, const ImVec4 &fg,
           const EditorFonts &fonts) {
  if (fonts.small)
    ui::PushFont(fonts.small);
  ImVec2 sz = ui::CalcTextSize(text);
  ImVec2 p = ui::GetCursorScreenPos();
  float px = 6.f, py = 2.f;
  ImVec2 b{p.x + sz.x + px * 2.f, p.y + sz.y + py * 2.f};
  ui::GetWindowDrawList()->AddRectFilled(p, b, toU32(bg), 4.f);
  ui::GetWindowDrawList()->AddText({p.x + px, p.y + py}, toU32(fg), text);
  ui::Dummy({sz.x + px * 2.f, sz.y + py * 2.f});
  if (fonts.small)
    ui::PopFont();
}

bool searchBox(const char *id, char *buf, size_t bufSize, const char *hint,
               const ThemePalette &pal, float fixedWidth) {
  bool changed = false;
  ui::PushID(id);
  float avail = fixedWidth > 0.f ? fixedWidth : ui::GetContentRegionAvail().x;
  bool hasText = buf[0] != 0;
  ImVec2 p = ui::GetCursorScreenPos();
  float fh = ui::GetFrameHeight();
  ui::PushStyleVar(ImGuiStyleVar_FramePadding,
                   {22.f, ui::GetStyle().FramePadding.y});
  ui::SetNextItemWidth(hasText ? std::max(40.f, avail - fh - 2.f) : avail);
  if (ui::InputTextWithHint("##s", hint, buf, bufSize))
    changed = true;
  ui::PopStyleVar();
  drawIcon(ui::GetWindowDrawList(), Icon::Search, {p.x + 11.f, p.y + fh * 0.5f},
           13.f, toU32(pal.textDim), 1.35f);
  if (hasText) {
    ui::SameLine(0.f, 2.f);
    if (iconButton("##clr", Icon::Close, fh, toU32(pal.textMuted), false,
                   "Очистить поиск")) {
      buf[0] = 0;
      changed = true;
    }
  }
  ui::PopID();
  return changed;
}

} // namespace fr
