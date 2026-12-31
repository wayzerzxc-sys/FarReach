#include "ParticleInspector.hpp"
#include "../ui/Widgets.hpp"
#include <Particles.hpp>
#include <algorithm>
#include <cstring>

namespace fr {
namespace ui = ImGui;

void drawParticleInspector(Object &o, int idx, UndoHistory &undo,
                           const ThemePalette &pal, const EditorFonts &,
                           const ParticleInspectorCallbacks &cb, double now) {
  ParticleEmitter em{};
  if (!readParticleEmitter(o, em))
    return;

  if (!ui::CollapsingHeader("ParticleEmitter (Частицы)",
                            ImGuiTreeNodeFlags_DefaultOpen))
    return;

  ui::PushID("ParticleEmitterInspector");
  Object before = o;
  bool changed = false;
  bool removeReq = false;

  if (ui::Checkbox("Включено##pe", &em.enabled))
    changed = true;
  ui::SameLine();
  if (ui::SmallButton("Удалить##pe"))
    removeReq = true;
  if (cb.liveCount) {
    ui::SameLine();
    ui::TextColored(pal.textMuted, "  Активно: %u", cb.liveCount());
  }

  // Action buttons
  if (cb.onBurst && ui::SmallButton("Burst (Выброс)"))
    cb.onBurst();
  if (cb.onClear) {
    ui::SameLine();
    if (ui::SmallButton("Clear (Очистить)"))
      cb.onClear();
  }

  // 1-click realistic presets
  ui::SeparatorText("Пресеты");
  auto presets = particlePresets();
  int col = 0;
  for (const auto &pr : presets) {
    if (col > 0)
      ui::SameLine();
    if (ui::SmallButton(pr.label)) {
      applyParticlePreset(em, pr.id);
      changed = true;
    }
    col = (col + 1) % 3;
  }

  if (ui::TreeNodeEx("Режим и форма", ImGuiTreeNodeFlags_DefaultOpen)) {
    changed |= ui::Checkbox("Play on Awake", &em.playOnAwake);
    ui::SameLine();
    changed |= ui::Checkbox("Loop", &em.loop);
    ui::SameLine();
    changed |= ui::Checkbox("Prewarm", &em.prewarm);
    changed |= ui::Checkbox("World Space", &em.worldSpace);
    changed |= ui::DragFloat("Длительность (с)", &em.duration, 0.1f, 0.f, 3600.f, "%.2f");
    if (ui::DragInt("Макс. частиц", &em.maxParticles, 16, 1, 16384)) {
      em.maxParticles = std::clamp(em.maxParticles, 1, 16384);
      changed = true;
    }
    const char *shapes[] = {"Point", "Sphere", "Box", "Cone", "Circle",
                            "MeshSurface (Поверхность меша)"};
    int sIdx = std::clamp(int(em.shape), 0, 5);
    if (ui::Combo("Форма", &sIdx, shapes, 6)) {
      em.shape = ParticleShape(sIdx);
      changed = true;
    }
    changed |= ui::DragFloat3("Размер формы", &em.shapeSize.x, 0.05f, 0.f, 100.f);
    changed |= ui::DragFloat3("Смещение", &em.localOffset.x, 0.05f);
    changed |= ui::DragFloat3("Направление", &em.direction.x, 0.05f, -1.f, 1.f);
    if (em.shape == ParticleShape::MeshSurface) {
      ui::Indent(12.f);
      const char *filters[] = {"Всё (All)", "Листва (AlphaMask)",
                               "Ветки/Ствол (Opaque)"};
      int fIdx = std::clamp(em.surfaceFilter, 0, 2);
      if (ui::Combo("Фильтр поверхности", &fIdx, filters, 3)) {
        em.surfaceFilter = fIdx;
        changed = true;
      }
      char tgtBuf[256]{};
      std::snprintf(tgtBuf, sizeof(tgtBuf), "%s", em.targetEntity.c_str());
      if (ui::InputTextWithHint("Цель (GUID/Имя)", "пусто = авто", tgtBuf,
                                sizeof(tgtBuf))) {
        em.targetEntity = tgtBuf;
        changed = true;
      }
      changed |= ui::DragFloat("Отступ по нормали (м)", &em.surfaceOffset, 0.005f, -1.f, 2.f, "%.3f");
      changed |= ui::Checkbox("Скорость по нормали", &em.inheritSurfaceNormal);
      changed |= ui::DragFloat("Распространение огня (м/с)", &em.ignitionSpreadSpeed, 0.05f, 0.f, 50.f, "%.2f");
      if (em.ignitionSpreadSpeed > 0.f)
        changed |= ui::DragFloat("Нач. радиус огня (м)", &em.ignitionRadius, 0.05f, 0.f, 100.f, "%.2f");
      ui::TextDisabled("Размер формы задаёт коробку отбора треугольников (работает и на общих сценах .glb)");
      ui::Unindent(12.f);
    } else {
      changed |= ui::Checkbox("Только с края/оболочки", &em.emitFromEdge);
    }
    ui::TreePop();
  }

  if (ui::TreeNodeEx("Спавн", ImGuiTreeNodeFlags_DefaultOpen)) {
    changed |= ui::DragFloat("Скорость (част/с)", &em.rate, 1.f, 0.f, 10000.f, "%.1f");
    if (ui::DragInt("Burst (кол-во)", &em.burstCount, 1, 0, 4096)) {
      em.burstCount = std::clamp(em.burstCount, 0, 4096);
      changed = true;
    }
    changed |= ui::DragFloat("Интервал Burst (с)", &em.burstInterval, 0.05f, 0.f, 300.f, "%.2f");
    changed |= ui::DragFloat("Задержка старта (с)", &em.delay, 0.05f, 0.f, 300.f, "%.2f");
    changed |= ui::DragFloat2("Время жизни (мин/макс)", &em.lifetimeMin, 0.05f, 0.02f, 120.f, "%.2f");
    ui::TreePop();
  }

  if (ui::TreeNodeEx("Физика и ветер")) {
    changed |= ui::DragFloat2("Скорость (мин/макс)", &em.speedMin, 0.1f, 0.f, 200.f, "%.2f");
    changed |= ui::SliderFloat("Разброс (град)", &em.spread, 0.f, 180.f, "%.1f");
    changed |= ui::DragFloat("Гравитация", &em.gravityScale, 0.05f, -10.f, 10.f, "%.2f");
    changed |= ui::DragFloat("Сопротивление (drag)", &em.drag, 0.05f, 0.f, 30.f, "%.2f");
    changed |= ui::DragFloat3("Ветер", &em.wind.x, 0.1f);
    changed |= ui::DragFloat("Турбулентность (сила)", &em.turbulenceStrength, 0.05f, 0.f, 50.f, "%.2f");
    changed |= ui::DragFloat("Турбулентность (частота)", &em.turbulenceFreq, 0.05f, 0.05f, 20.f, "%.2f");
    changed |= ui::DragFloat("Турбулентность (скорость)", &em.turbulenceSpeed, 0.05f, -20.f, 20.f, "%.2f");
    changed |= ui::DragFloat("Радиальная сила", &em.radialForce, 0.1f, -100.f, 100.f, "%.2f");
    ui::TreePop();
  }

  if (ui::TreeNodeEx("Коллизии")) {
    changed |= ui::Checkbox("Пол (floorY)", &em.floorCollision);
    if (em.floorCollision)
      changed |= ui::DragFloat("Уровень пола Y", &em.floorY, 0.05f);
    changed |= ui::SliderFloat("Отскок", &em.bounce, 0.f, 1.f, "%.2f");
    changed |= ui::SliderFloat("Трение", &em.friction, 0.f, 1.f, "%.2f");
    changed |= ui::Checkbox("Удалять при ударе", &em.killOnHit);
    changed |= ui::Checkbox("Коллизии мира (Jolt)", &em.worldCollision);
    ui::TreePop();
  }

  if (ui::TreeNodeEx("Цвет / Размер / Вращение", ImGuiTreeNodeFlags_DefaultOpen)) {
    changed |= ui::ColorEdit3("Цвет начало", &em.colorStart.x);
    changed |= ui::ColorEdit3("Цвет середина", &em.colorMid.x);
    changed |= ui::ColorEdit3("Цвет конец", &em.colorEnd.x);
    changed |= ui::SliderFloat("Точка середины цвета", &em.colorMidTime, 0.01f, 0.99f, "%.2f");
    changed |= ui::SliderFloat("Прозрачность (alpha)", &em.alpha, 0.f, 1.f, "%.2f");
    changed |= ui::SliderFloat("Fade In", &em.fadeIn, 0.f, 1.f, "%.2f");
    changed |= ui::SliderFloat("Fade Out", &em.fadeOut, 0.f, 1.f, "%.2f");
    changed |= ui::DragFloat("Размер начало", &em.sizeStart, 0.02f, 0.001f, 100.f, "%.3f");
    changed |= ui::DragFloat("Размер середина", &em.sizeMid, 0.02f, 0.001f, 100.f, "%.3f");
    changed |= ui::DragFloat("Размер конец", &em.sizeEnd, 0.02f, 0.001f, 100.f, "%.3f");
    changed |= ui::SliderFloat("Точка середины размера", &em.sizeMidTime, 0.01f, 0.99f, "%.2f");
    changed |= ui::DragFloat2("Угол старта (град)", &em.rotStartMin, 1.f, -3600.f, 3600.f, "%.0f");
    changed |= ui::DragFloat2("Скорость вращ. (град/с)", &em.rotSpeedMin, 1.f, -3600.f, 3600.f, "%.0f");
    ui::TreePop();
  }

  if (ui::TreeNodeEx("Рендер", ImGuiTreeNodeFlags_DefaultOpen)) {
    const char *blends[] = {"Alpha", "Additive (HDR Bloom)", "Distort (Рефракция)"};
    int bIdx = std::clamp(int(em.blendMode), 0, 2);
    if (ui::Combo("Смешивание", &bIdx, blends, 3)) {
      em.blendMode = ParticleBlend(bIdx);
      changed = true;
    }
    const char *aligns[] = {"Billboard", "Stretched (По скорости)", "Horizontal (XZ)"};
    int aIdx = std::clamp(int(em.alignMode), 0, 2);
    if (ui::Combo("Ориентация", &aIdx, aligns, 3)) {
      em.alignMode = ParticleAlign(aIdx);
      changed = true;
    }
    const char *procs[] = {"SoftCircle", "Smoke", "Spark", "Ring", "Flame", "Drop", "HeatNoise"};
    int pIdx = std::clamp(int(em.proceduralTex), 0, 6);
    if (ui::Combo("Процедурная форма", &pIdx, procs, 7)) {
      em.proceduralTex = ParticleProcedural(pIdx);
      changed = true;
    }
    char texBuf[260]{};
    std::snprintf(texBuf, sizeof(texBuf), "%s", em.texture.c_str());
    if (ui::InputTextWithHint("Текстура (опц.)", "пусто = процедурная", texBuf, sizeof(texBuf))) {
      em.texture = texBuf;
      changed = true;
    }
    if (ui::DragInt2("Flipbook (cols/rows)", &em.flipbookCols, 1, 1, 64)) {
      em.flipbookCols = std::clamp(em.flipbookCols, 1, 64);
      em.flipbookRows = std::clamp(em.flipbookRows, 1, 64);
      changed = true;
    }
    changed |= ui::DragFloat("Мягкие частицы (м)", &em.softness, 0.02f, 0.f, 20.f, "%.2f");
    changed |= ui::SliderFloat("Освещение (Alpha)", &em.receiveLighting, 0.f, 1.f, "%.2f");
    changed |= ui::DragFloat("Растяжение (Stretched)", &em.stretchFactor, 0.02f, 0.f, 20.f, "%.2f");
    changed |= ui::DragFloat("HDR яркость (Bloom)", &em.hdrIntensity, 0.1f, 0.f, 50.f, "%.2f");
    changed |= ui::SliderFloat("Сила искажения (Distort)", &em.distortionStrength, 0.f, 0.25f, "%.3f");
    ui::TreePop();
  }

  if (removeReq) {
    removeParticleEmitter(o);
    undo.recordModify(before, o, idx, "Remove ParticleEmitter", "ParticleEmitter", now);
    if (cb.markDirty)
      cb.markDirty();
  } else if (changed) {
    writeParticleEmitter(o, em);
    undo.recordModify(before, o, idx, "Edit ParticleEmitter", "ParticleEmitter", now);
    if (cb.markDirty)
      cb.markDirty();
  }
  ui::PopID();
}

} // namespace fr
