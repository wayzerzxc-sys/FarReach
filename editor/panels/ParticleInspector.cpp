#include "ParticleInspector.hpp"
#include "InspectorPanel.hpp"
#include <cmath>
#include <fstream>
#include "reflect_json.hpp"
#include "../ui/Widgets.hpp"
#include <Particles.hpp>
#include <algorithm>
#include <cstring>

namespace fr {
namespace ui = ImGui;

namespace {
// Editor-local library. Store only the component, using the project serializer.
struct SavedEffects {
  std::map<std::string, ParticleEmitter> effects;
  char name[96]{};
  std::string error;
  fs::path dir = editorConfigDir() / "ParticlePresets";

  SavedEffects() { load(); }

  void load() {
    effects.clear();
    error.clear();
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
      error = "Не удалось открыть папку пресетов";
      return;
    }
    try {
      for (const auto &file : fs::directory_iterator(dir)) {
        if (file.path().extension() != ".json") continue;
        std::ifstream input(file.path());
        auto data = nlohmann::json::parse(input, nullptr, false);
        if (!data.is_object() || !data.contains("effect") || !data.contains("name") ||
            !data["name"].is_string()) continue;
        Object tmp;
        tmp.extensions = jsonToReflectMap(data.at("effect"));
        ParticleEmitter saved;
        if (readParticleEmitter(tmp, saved))
          effects.emplace(data.at("name").get<std::string>(), saved);
      }
    } catch (const std::exception &) {
      error = "Не удалось прочитать библиотеку полностью";
    }
  }

  void save(ParticleEmitter em, float objectY) {
    if (effects.contains(name)) {
      error = "Имя уже занято";
      return;
    }
    // Store ground height relative to the object so placement is portable.
    if (em.floorCollision) em.floorY -= objectY;
    Object tmp;
    writeParticleEmitter(tmp, em);
    nlohmann::json data = {{"name", name}, {"effect", reflectMapToJson(tmp.extensions)}};
    std::ofstream out(dir / (tmp.guid + ".json"));
    out << data.dump(2);
    out.close();
    if (!out) {
      error = "Не удалось сохранить эффект";
      return;
    }
    effects.emplace(name, em);
    name[0] = 0;
    error.clear();
  }
};
} // namespace

void drawParticleInspector(InspectorState &state, Object &o, int idx, UndoHistory &undo,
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

  ui::Checkbox("Предпросмотр", &state.particlePreview);
  ui::SameLine();
  if (ui::SmallButton("Повторить")) {
    state.particlePreview = true;
    ++state.particleRevision;
  }
  if (!em.texture.empty() || em.shape == ParticleShape::MeshSurface)
    ui::TextWrapped("Текстуры и частицы на меше видны в Play.");
  else if (em.worldCollision)
    ui::TextWrapped("Столкновения с геометрией работают в Play.");
  ui::SeparatorText("Готовые эффекты");
  ui::SetNextItemWidth(-1.f);
  ui::InputTextWithHint("##fxSearch", "Поиск эффекта / rain, снег...",
                        state.particleSearch, sizeof(state.particleSearch));
  auto fold = [](std::string text) {
    for (size_t i = 0; i < text.size(); ++i) {
      unsigned char c = text[i];
      if (c >= 'A' && c <= 'Z') text[i] += 'a' - 'A';
      if (c != 0xd0 || i + 1 >= text.size()) continue;
      unsigned char next = text[i + 1];
      if (next >= 0x90 && next <= 0xaf) {
        if (next >= 0xa0) text[i] = char(0xd1);
        text[i + 1] = char(next >= 0xa0 ? next - 32 : next + 32);
      } else if (next == 0x81) {
        text[i] = char(0xd1);
        text[i + 1] = char(0x91);
      }
    }
    return text;
  };
  const auto query = fold(state.particleSearch);
  int hits = 0;
  if (!query.empty() || ui::BeginTabBar("##effects")) {
    std::string_view category;
    bool open = false;
    for (const auto &pr : particlePresets()) {
      if (query.empty() && category != pr.category) {
        if (open) ui::EndTabItem();
        category = pr.category;
        open = ui::BeginTabItem(pr.category);
      }
      if (query.empty() ? !open : fold(std::string(pr.label) + " " + pr.id).find(query) == std::string::npos)
        continue;
      if (hits && ui::GetItemRectMax().x + ui::GetStyle().ItemSpacing.x +
          ui::CalcTextSize(pr.label).x + 2 * ui::GetStyle().FramePadding.x <
          ui::GetWindowPos().x + ui::GetWindowContentRegionMax().x)
        ui::SameLine();
      if (ui::Button(pr.label)) {
        applyParticlePreset(em, pr.id);
        if (em.floorCollision) em.floorY = float(o.pos.y);
        state.particlePreview = true;
        changed = true;
      }
      if (ui::IsItemHovered()) ui::SetTooltip("%s", pr.id);
      ++hits;
    }
    if (open) ui::EndTabItem();
    if (!query.empty() && !hits) ui::TextDisabled("Нет совпадений");
    if (query.empty()) ui::EndTabBar();
  }
  if (ui::TreeNode("Мои эффекты")) {
    static SavedEffects library;
    ui::SetNextItemWidth(-1.f);
    ui::InputTextWithHint("##saveName", "Название эффекта", library.name, sizeof(library.name));
    ui::BeginDisabled(!library.name[0]);
    if (ui::SmallButton("Сохранить как новый")) library.save(em, float(o.pos.y));
    ui::EndDisabled();
    ui::SameLine();
    if (ui::SmallButton("Обновить")) library.load();
    if (!library.error.empty()) ui::TextWrapped("%s", library.error.c_str());
    for (const auto &[name, saved] : library.effects) {
      ui::PushID(name.c_str());
      if (ui::Selectable(name.c_str())) {
        em = saved;
        if (em.floorCollision) em.floorY += float(o.pos.y);
        state.particlePreview = true;
        changed = true;
      }
      ui::PopID();
    }
    ui::TreePop();
  }
  if (ui::SmallButton("Копировать эффект")) {
    state.copiedEmitter = em;
    if (em.floorCollision) state.copiedEmitter.floorY -= float(o.pos.y);
    state.hasCopiedEmitter = true;
  }
  if (state.hasCopiedEmitter) {
    ui::SameLine();
    if (ui::SmallButton("Вставить")) {
      em = state.copiedEmitter;
      if (em.floorCollision) em.floorY += float(o.pos.y);
      changed = true;
    }
  }
  ui::SeparatorText("Быстрая настройка");
  if (em.rate > 0.f) {
    if (ui::SliderFloat("Плотность", &em.rate, 1.f, 10000.f, "%.0f / с",
                        ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
      int budget = int(std::ceil(em.rate * em.lifetimeMax)) + em.burstCount;
      em.maxParticles = std::clamp(std::max(em.maxParticles, budget), 1, 16384);
      changed = true;
    }
  } else if (ui::DragInt("Количество", &em.burstCount, 1.f, 1, 4096, "%d", ImGuiSliderFlags_AlwaysClamp)) {
    em.maxParticles = std::max(em.maxParticles, em.burstCount);
    changed = true;
  }
  float peak = std::max({em.sizeStart, em.sizeMid, em.sizeEnd, 0.001f});
  float size = peak;
  if (ui::SliderFloat("Размер", &size, 0.001f, 100.f, "%.3f м",
                      ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
    em.sizeStart *= size / peak;
    em.sizeMid *= size / peak;
    em.sizeEnd *= size / peak;
    changed = true;
  }
  float speed = em.speedMax;
  if (ui::DragFloat("Скорость", &speed, 0.05f, 0.01f, 200.f, "%.2f м/с", ImGuiSliderFlags_AlwaysClamp)) {
    em.speedMin = em.speedMax > 0.f ? speed * em.speedMin / em.speedMax : speed;
    em.speedMax = speed;
    changed = true;
  }
  if (em.shape == ParticleShape::Box || em.shape == ParticleShape::Circle) {
    float width = std::max(em.shapeSize.x, em.shapeSize.z);
    float area = width;
    if (ui::DragFloat("Охват", &area, 0.05f, 0.01f, 100.f, "%.2f м", ImGuiSliderFlags_AlwaysClamp)) {
      em.shapeSize.x = width > 0.f ? em.shapeSize.x * area / width : area;
      em.shapeSize.z = width > 0.f ? em.shapeSize.z * area / width : area;
      changed = true;
    }
    changed |= ui::DragFloat("Высота", &em.localOffset.y, 0.05f, -100.f, 100.f, "%.2f м");
  }
  changed |= ui::DragFloat("Ветер X", &em.wind.x, 0.05f, -50.f, 50.f, "%.2f");
  changed |= ui::SliderFloat("Непрозрачность", &em.alpha, 0.f, 1.f);
  if (em.blendMode == ParticleBlend::Distort)
    changed |= ui::SliderFloat("Искажение", &em.distortionStrength, 0.f, 0.25f);
  else {
    changed |= ui::SliderFloat("Яркость", &em.hdrIntensity, 0.f, 12.f);
    glm::vec3 color = em.colorMid;
    if (ui::ColorEdit3("Общий цвет", &color.x, ImGuiColorEditFlags_NoInputs)) {
      em.colorStart = em.colorMid = em.colorEnd = color;
      changed = true;
    }
  }
  ui::SeparatorText("Подробно");
  if (ui::TreeNodeEx("Режим и форма")) {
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

  if (ui::TreeNodeEx("Спавн")) {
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

  if (ui::TreeNodeEx("Цвет / Размер / Вращение")) {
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

  if (ui::TreeNodeEx("Рендер")) {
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
    const char *procs[] = {"SoftCircle", "Smoke", "Spark", "Ring", "Flame", "Drop", "HeatNoise",
                           "Rain", "Snow", "Leaf", "Bubble", "Star", "Confetti"};
    int pIdx = std::clamp(int(em.proceduralTex), 0, 12);
    if (ui::Combo("Процедурная форма", &pIdx, procs, 13)) {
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
    ++state.particleRevision;
    writeParticleEmitter(o, em);
    undo.recordModify(before, o, idx, "Edit ParticleEmitter", "ParticleEmitter", now);
    if (cb.markDirty)
      cb.markDirty();
  }
  ui::PopID();
}

} // namespace fr
