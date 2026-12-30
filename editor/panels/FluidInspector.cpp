#include "FluidInspector.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>

namespace fr {
namespace ui = ImGui;

void drawFluidInspector(Object &o, int idx, UndoHistory &undo,
                        const ThemePalette &pal, const EditorFonts &,
                        const FluidInspectorCallbacks &cb, double now) {
  FluidEmitter f{};
  if (!readFluidEmitter(o, f))
    return;

  if (!ui::CollapsingHeader("FluidEmitter (Жидкость)",
                            ImGuiTreeNodeFlags_DefaultOpen))
    return;

  ui::PushID("FluidEmitterInspector");
  Object before = o;
  bool changed = false;
  bool removeReq = false;

  if (ui::Checkbox("Включено##fe", &f.enabled))
    changed = true;
  ui::SameLine();
  if (ui::SmallButton("Удалить##fe"))
    removeReq = true;

  ui::SeparatorText("Режим и сопло");
  const char *modes[] = {"Stream (Струя)", "Spray (Распыл)", "Rain (Дождь)",
                         "Burst (Выброс)"};
  int modeIdx = std::clamp(f.mode, 0, 3);
  if (ui::Combo("Режим", &modeIdx, modes, 4)) {
    f.mode = modeIdx;
    changed = true;
  }
  changed |= ui::DragFloat("Расход (част/с)", &f.rate, 5.f, 0.f, 2000.f, "%.0f");
  changed |= ui::DragFloat("Скорость (м/с)", &f.speed, 0.1f, 0.f, 40.f, "%.2f");
  changed |= ui::SliderFloat("Разброс (град)", &f.spread, 0.f, 85.f, "%.1f");
  changed |= ui::DragFloat("Радиус сопла (м)", &f.radius, 0.01f, 0.005f, 10.f, "%.3f");
  changed |= ui::DragFloat3("Смещение сопла", &f.localOffset.x, 0.05f);
  changed |= ui::DragFloat3("Направление", &f.direction.x, 0.05f, -1.f, 1.f);

  ui::SeparatorText("Физика жидкости (PBF)");
  changed |= ui::DragFloat("Радиус капли (м)", &f.particleRadius, 0.005f, 0.02f, 0.35f, "%.3f");
  changed |= ui::DragFloat("Плотность (кг/м³)", &f.density, 25.f, 100.f, 4000.f, "%.0f");
  changed |= ui::SliderFloat("Вязкость", &f.viscosity, 0.f, 1.f, "%.2f");
  changed |= ui::DragFloat("Гравитация", &f.gravityScale, 0.05f, -2.f, 4.f, "%.2f");
  changed |= ui::DragFloat("Время жизни (с)", &f.lifetime, 0.2f, 0.2f, 60.f, "%.1f");
  if (ui::DragInt("Лимит частиц", &f.maxParticles, 10, 10, 4096)) {
    f.maxParticles = std::clamp(f.maxParticles, 10, 4096);
    changed = true;
  }

  ui::SeparatorText("Внешний вид и смешивание");
  changed |= ui::ColorEdit3("Цвет жидкости", &f.color.x);
  changed |= ui::SliderFloat("Прозрачность", &f.opacity, 0.f, 1.f, "%.2f");
  changed |= ui::SliderFloat("Сила окраски воды", &f.dyeStrength, 0.f, 2.f, "%.2f");
  changed |= ui::SliderFloat("Сила всплеска", &f.splashStrength, 0.f, 2.f, "%.2f");

  (void)pal;
  if (removeReq) {
    removeFluidEmitter(o);
    undo.recordModify(before, o, idx, "Remove FluidEmitter", "FluidEmitter", now);
    if (cb.markDirty)
      cb.markDirty();
  } else if (changed) {
    writeFluidEmitter(o, f);
    undo.recordModify(before, o, idx, "Edit FluidEmitter", "FluidEmitter", now);
    if (cb.markDirty)
      cb.markDirty();
  }
  ui::PopID();
}

} // namespace fr
