#include "WaterInspector.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>

namespace fr {
namespace ui = ImGui;

void drawWaterInspector(Object &o, int idx, UndoHistory &undo,
                        const ThemePalette &pal, const EditorFonts &,
                        const WaterInspectorCallbacks &cb, double now) {
  WaterSurface w{};
  if (!readWaterSurface(o, w))
    return;

  bool removeReq = false;
  if (!ui::CollapsingHeader("WaterSurface (Вода)",
                            ImGuiTreeNodeFlags_DefaultOpen))
    return;

  ui::PushID("WaterSurfaceInspector");
  Object before = o;
  bool changed = false;

  if (ui::Checkbox("Включено##ws", &w.enabled))
    changed = true;
  ui::SameLine();
  if (ui::SmallButton("Удалить##ws"))
    removeReq = true;

  ui::SeparatorText("Размер и волны (Gerstner)");
  if (ui::DragFloat2("Размер XZ (м)", &w.size.x, 0.5f, 0.5f, 500.f, "%.1f")) {
    w.size = glm::max(w.size, glm::vec2(0.5f));
    changed = true;
  }
  changed |= ui::DragFloat("Амплитуда волн", &w.waveAmplitude, 0.01f, 0.f, 4.f, "%.2f");
  changed |= ui::DragFloat("Длина волны", &w.waveLength, 0.2f, 0.25f, 100.f, "%.2f");
  changed |= ui::DragFloat("Скорость волн", &w.waveSpeed, 0.05f, -10.f, 10.f, "%.2f");
  changed |= ui::SliderFloat("Крутизна", &w.waveSteepness, 0.f, 0.95f, "%.2f");
  changed |= ui::DragFloat2("Направление ветра", &w.windDir.x, 0.05f, -1.f, 1.f, "%.2f");

  ui::SeparatorText("Цвет, глубина и пена");
  changed |= ui::ColorEdit3("Мелководье", &w.shallowColor.x);
  changed |= ui::ColorEdit3("Глубина", &w.deepColor.x);
  changed |= ui::DragFloat("Поглощение (Beer-Lambert)", &w.depthAbsorption, 0.05f, 0.02f, 10.f, "%.2f");
  changed |= ui::DragFloat("Дистанция пены", &w.foamDistance, 0.05f, 0.01f, 10.f, "%.2f");
  changed |= ui::SliderFloat("Сила пены", &w.foamStrength, 0.f, 2.f, "%.2f");

  ui::SeparatorText("Оптика");
  changed |= ui::SliderFloat("Преломление", &w.refractionStrength, 0.f, 0.25f, "%.3f");
  changed |= ui::SliderFloat("Отражение", &w.reflectivity, 0.f, 2.f, "%.2f");
  changed |= ui::SliderFloat("Шероховатость", &w.roughness, 0.02f, 1.f, "%.2f");

  ui::SeparatorText("Физика и течение");
  changed |= ui::DragFloat("Плавучесть", &w.buoyancy, 0.05f, 0.f, 10.f, "%.2f");
  changed |= ui::DragFloat("Сопротивление", &w.drag, 0.1f, 0.f, 20.f, "%.2f");
  changed |= ui::DragFloat2("Течение XZ", &w.flowDir.x, 0.05f, -1.f, 1.f, "%.2f");
  changed |= ui::DragFloat("Скорость течения", &w.flowSpeed, 0.1f, -20.f, 20.f, "%.2f");

  ui::SeparatorText("Интерактивная рябь");
  changed |= ui::Checkbox("Рябь от шагов и тел", &w.ripplesEnabled);
  if (w.ripplesEnabled) {
    changed |= ui::DragFloat("Радиус сетки (м)", &w.rippleRadius, 0.5f, 2.f, 120.f, "%.1f");
    changed |= ui::SliderFloat("Сила ряби", &w.rippleStrength, 0.f, 4.f, "%.2f");
  }
  changed |= ui::SliderFloat("Выцветание краски (1/с)", &w.dyeDecay, 0.f, 0.5f, "%.3f");

  (void)pal;
  if (removeReq) {
    removeWaterSurface(o);
    undo.recordModify(before, o, idx, "Remove WaterSurface", "WaterSurface", now);
    if (cb.markDirty)
      cb.markDirty();
  } else if (changed) {
    writeWaterSurface(o, w);
    undo.recordModify(before, o, idx, "Edit WaterSurface", "WaterSurface", now);
    if (cb.markDirty)
      cb.markDirty();
  }
  ui::PopID();
}

} // namespace fr
