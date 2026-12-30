#include "editor.hpp"
#include "hud_draw.hpp"
#include <glm/gtc/type_ptr.hpp>
namespace fr {
namespace ui = ImGui;
namespace {
constexpr ImVec4 mint{.32f, .89f, .75f, 1}, muted{.56f, .62f, .70f, 1};
constexpr ImU32 accent = IM_COL32(82, 226, 191, 255);
void hint(const char *text) {
  if (ui::IsItemHovered())
    ui::SetTooltip("%s", text);
}
void cube(ImDrawList *d, ImVec2 c, float r, ImU32 color) {
  ImVec2 points[6];
  for (int i = 0; i < 6; i++) {
    float a = i * 1.04719755f;
    points[i] = {c.x + r * sinf(a), c.y - r * cosf(a)};
    if (i % 2)
      d->AddLine(c, points[i], color, 1.6f);
  }
  d->AddPolyline(points, 6, color, ImDrawFlags_Closed, 1.6f);
}
void section(const char *label) {
  auto p = ui::GetCursorScreenPos();
  ui::GetWindowDrawList()->AddRectFilled({p.x, p.y + 2}, {p.x + 3, p.y + 15},
                                         accent, 2);
  ui::SetCursorPosX(ui::GetCursorPosX() + 11);
  ui::TextUnformatted(label);
}
bool tab(const char *label, bool active) {
  ui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ui::PushStyleColor(ImGuiCol_Text, active ? mint : muted);
  bool clicked = ui::Button(label);
  ui::PopStyleColor(2);
  if (active) {
    auto a = ui::GetItemRectMin(), b = ui::GetItemRectMax();
    ui::GetWindowDrawList()->AddRectFilled({a.x, b.y + 5}, {b.x, b.y + 7}, accent, 1);
  }
  return clicked;
}
void slider(const char *name, float &v, float lo, float hi, const char *fmt) {
  ui::PushID(name);
  ui::AlignTextToFramePadding();
  ui::TextUnformatted(name);
  ui::SameLine(98);
  auto p = ui::GetCursorScreenPos();
  float width = ui::GetContentRegionAvail().x - 71;
  auto *d = ui::GetWindowDrawList();
  ui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 10);
  for (auto color : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
                     ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive})
    ui::PushStyleColor(color, ImVec4(0, 0, 0, 0));
  ui::SetNextItemWidth(width);
  ui::SliderFloat("##track", &v, lo, hi, "", ImGuiSliderFlags_NoInput);
  ui::PopStyleColor(5);
  ui::PopStyleVar();
  float y = p.y + ui::GetFrameHeight() * .5f;
  float x = p.x + 7 + (width - 14) * std::clamp((v - lo) / (hi - lo), 0.f, 1.f);
  d->AddRectFilled({p.x, y - 2}, {p.x + width, y + 2}, IM_COL32(57, 65, 77, 255), 2);
  d->AddRectFilled({p.x, y - 2}, {x, y + 2}, accent, 2);
  d->AddCircleFilled({x, y}, ui::IsItemHovered() || ui::IsItemActive() ? 6 : 5, accent);
  ui::SameLine();
  ui::SetNextItemWidth(-1);
  ui::DragFloat("##value", &v, (hi - lo) / 300.f, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
  ui::PopID();
}
} // namespace
void Editor::panel(const char *id, float x, float y, float w, float h) {
  ui::SetNextWindowPos({x, y});
  ui::SetNextWindowSize({w, h});
  ui::Begin(id, nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoBringToFrontOnFocus);
  ui::GetWindowDrawList()->AddRect({x, y}, {x + w, y + h},
                                   ui::GetColorU32(ImGuiCol_Border));
}
void Editor::title(const char *text) {
  ui::PushFont(bold);
  ui::TextUnformatted(text);
  ui::PopFont();
}
void Editor::header() {
  float w = ui::GetIO().DisplaySize.x;
  panel("##header", 0, 0, w, top);
  auto *d = ui::GetWindowDrawList();
  d->AddTriangleFilled({14, 39}, {28, 13}, {34, 24}, accent);
  d->AddQuadFilled({25, 39}, {36, 21}, {44, 36}, {40, 39},
                   IM_COL32(51, 161, 150, 255));
  ui::SetCursorPos({45, 12});
  ui::PushFont(bold);
  ui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  if (ui::Button("FarReach   /   Hub"))
    openHub = true;
  ui::PopStyleColor();
  ui::PopFont();
  d->AddLine({185, 15}, {185, 39}, IM_COL32(56, 62, 74, 255));
  ui::SetCursorPos({201, 12});
  ui::BeginDisabled(playState.active);
  if (ui::Button("Импорт...", {102, 29}))
    browse();
  ui::SameLine();
  ui::BeginDisabled(!assets.queue.empty());
  if (ui::Button("Сохранить"))
    save();
  hint("Сохранить проект .frproj");
  ui::EndDisabled();
  ui::EndDisabled();
  ui::SetCursorPos({w * .5f - 62, 12});
  ui::PushStyleColor(ImGuiCol_Button, playState.active ? ImVec4(1, .49, .49, 1) : mint);
  ui::PushStyleColor(ImGuiCol_ButtonHovered, playState.active ? ImVec4(1, .6, .6, 1)
                                                     : ImVec4(.47, .96, .84, 1));
  ui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(.3, .72, .64, 1));
  constexpr ImU32 ink = IM_COL32(12, 30, 35, 255);
  ui::PushStyleColor(ImGuiCol_Text, ink);
  ui::PushFont(bold);
  if (ui::Button(playState.active ? "     Стоп   F5" : "     Пуск   F5", {124, 31}))
    play(!playState.active);
  ui::PopFont();
  ui::PopStyleColor(4);
  float x = w * .5f - 43;
  if (playState.active)
    d->AddRectFilled({x, 22}, {x + 10, 32}, ink, 1);
  else
    d->AddTriangleFilled({x, 21}, {x, 34}, {x + 10, 27}, ink);
  ui::SetCursorPos({w * .5f + 74, 13});
  if (playState.active) {
    if (ui::Button(playState.paused ? "Продолжить" : "Пауза"))
      playState.paused = !playState.paused;
    if (playState.paused) {
      ui::SameLine();
      if (ui::Button("Шаг"))
        playState.singleFrame = true;
    }
  } else {
    ui::BeginDisabled(!assets.queue.empty());
    if (ui::Button("Сборка"))
      build();
    hint("Экспорт игры для Windows x64");
    ui::EndDisabled();
  }
  ui::SetCursorPos({w - 231, 13});
  if (ui::Button("Камера   Home"))
    home();
  ui::SameLine();
  if (tab("Сетка  G", grid))
    grid = !grid;
  ui::End();
}
void Editor::outliner() {
  auto size = ui::GetIO().DisplaySize;
  panel("##scene", 0, top, left, size.y - top - bottom);
  title("Иерархия");
  ui::SameLine();
  ui::TextColored(muted, "%zu", doc.objects.size());
  ui::SetNextItemWidth(-1);
  ui::InputTextWithHint("##find", "Поиск объектов", filter, sizeof(filter));
  ui::BeginDisabled(playState.active);
  if (ui::Button("+ Объект", {(left - 38) * .5f, 28}))
    command("new");
  ui::SameLine();
  if (ui::Button("+ Свет", {-1, 28}))
    command("light");
  ui::EndDisabled();
  ui::Separator();
  ui::TextColored(muted, "СЦЕНА");
  ui::BeginChild("tree");
  if (doc.objects.empty()) {
    auto p = ui::GetCursorScreenPos();
    float width = ui::GetContentRegionAvail().x;
    float y = std::clamp(ui::GetContentRegionAvail().y * .32f, 27.f, 105.f);
    auto *d = ui::GetWindowDrawList();
    ImVec2 center{p.x + width * .5f, p.y + y};
    d->AddCircleFilled(center, 26, IM_COL32(31, 51, 53, 255));
    cube(d, center, 15, accent);
    ui::SetCursorPosY(y + 36);
    auto centerText = [width](const char *text, ImVec4 color) {
      ui::SetCursorPosX((width - ui::CalcTextSize(text).x) * .5f);
      ui::TextColored(color, "%s", text);
    };
    centerText("Сцена пуста", ui::GetStyleColorVec4(ImGuiCol_Text));
    ui::PushFont(small);
    centerText("Добавьте объект или", muted);
    centerText("перетащите GLB / glTF", muted);
    ui::PopFont();
  }
  for (int i = 0; i < int(doc.objects.size()); ++i) {
    auto &o = doc.objects[i];
    if (!o.name.contains(filter))
      continue;
    ui::PushID(i);
    if (ui::Selectable((std::to_string(i) + "    " + o.name).c_str(),
                       selected == i, 0, {0, 24}))
      selected = i;
    ui::PopID();
  }
  ui::EndChild();
  ui::End();
}
void Editor::inspector() {
  auto size = ui::GetIO().DisplaySize;
  panel("##inspector", size.x - right, top, right, size.y - top - 30);
  title("Инспектор");
  ui::Separator();
  ui::BeginChild("properties");
  ui::BeginDisabled(playState.active);
  if (selected >= 0) {
    auto &o = doc.objects[selected];
    entt::entity live = playState.active ? playState.game->findByGuid(o.guid) : entt::null;
    char name[256]{};
    snprintf(name, sizeof(name), "%s", o.name.c_str());
    ui::SetNextItemWidth(-1);
    if (ui::InputText("##name", name, sizeof(name)))
      o.name = name;
    ui::Checkbox("Активен", &o.enabled);
    ui::SameLine();
    if (ui::Button("К объекту"))
      doc.camera.position =
          o.pos - glm::dvec3(doc.camera.rotation * glm::vec3(0, 0, 5));
    if (playState.active && live != entt::null) {
      auto &tr = playState.game->scene().entities.get<Transform>(live);
      ui::Text("XYZ %.2f %.2f %.2f", tr.position.x, tr.position.y,
               tr.position.z);
      if (o.body == Body::Character)
        ui::TextUnformatted(playState.game->grounded(live) ? "На земле" : "В воздухе");
    }
    components(o);
    ui::PushFont(bold);
    section("Трансформация");
    ui::PopFont();
    ui::TextDisabled("Позиция    X / Y / Z");
    ui::SetNextItemWidth(-1);
    ui::DragScalarN("##pos", ImGuiDataType_Double, &o.pos.x, 3, .025f, nullptr,
                    nullptr, "%.2f");
    ui::TextDisabled("Поворот    X / Y / Z");
    ui::SetNextItemWidth(-1);
    ui::DragFloat3("##angle", &o.angles.x, .3f, 0, 0, "%.1f");
    ui::SetNextItemWidth(108);
    ui::DragFloat("Масштаб", &o.scale, .01f, .001f, 10000, "%.3f",
                  ImGuiSliderFlags_AlwaysClamp);
    slider("Вращение", o.spin, -180, 180, "%.0f°/с");
    ui::TextDisabled("Мешей: %zu", o.meshes.size());
    ui::Checkbox("Источник света", &o.light);
    if (o.light) {
      ui::SetNextItemWidth(-1);
      ui::ColorEdit3("##color", &o.color.x);
      slider("Мощность", o.power, 0, 200, "%.1f");
      slider("Радиус", o.radius, 1, 100, "%.0f м");
    }
    if (ui::Button("Удалить"))
      remove();
    ui::SameLine();
    if (ui::Button("Закрыть"))
      selected = -1;
    ui::Separator();
  }
  ui::Dummy({0, 1});
  ui::PushFont(bold);
  section("Камера");
  ui::PopFont();
  slider("Угол обзора", doc.camera.verticalFov, 30, 110, "%.0f°");
  slider("Скорость", speed, 1, 40, "%.1f м/с");
  ui::Spacing();
  ui::Separator();
  ui::Spacing();
  ui::PushFont(bold);
  section("Стиль и графика");
  ui::PopFont();
  ui::SetNextItemWidth(-46);
  if (ui::BeginCombo("##preset", doc.preset.c_str())) {
    for (auto &pr : stylePresets()) {
      bool sel = doc.preset == pr.name;
      if (ui::Selectable(pr.name.c_str(), sel))
        applyPreset(pr.name);
      if (sel)
        ui::SetItemDefaultFocus();
    }
    auto custom = userPresets();
    if (!custom.empty()) {
      ui::Separator();
      for (auto &file : custom) {
        auto label = utf(file.stem());
        bool sel = doc.preset == label;
        if (ui::Selectable(label.c_str(), sel))
          applyPreset(label);
      }
    }
    ui::EndCombo();
  }
  ui::SameLine();
  if (ui::Button("+"))
    ui::OpenPopup("savepreset");
  hint("Сохранить свой пресет неба/графики в Presets/");
  if (ui::BeginPopup("savepreset")) {
    static char pname[96]{};
    ui::SetNextItemWidth(180);
    bool enter = ui::InputTextWithHint("##pname", "Имя пресета", pname,
                                       sizeof(pname),
                                       ImGuiInputTextFlags_EnterReturnsTrue);
    if ((ui::Button("Сохранить") || enter) && pname[0]) {
      try {
        savePreset(pname);
        pname[0] = 0;
        ui::CloseCurrentPopup();
      } catch (const std::exception &e) {
        message(e.what());
      }
    }
    ui::EndPopup();
  }
  ui::Spacing();
  if (ui::CollapsingHeader("Освещение", ImGuiTreeNodeFlags_DefaultOpen)) {
    slider("Азимут", doc.azimuth, -180, 180, "%.0f°");
    slider("Высота", doc.elevation, 0, 90, "%.0f°");
    slider("Сила света", doc.strength, 0, 15, "%.1f");
    ui::ColorEdit3("Солнце", &doc.env.sunColor.x, ImGuiColorEditFlags_NoInputs);
    ui::SameLine();
    ui::Checkbox("Тени", &doc.shadows);
    hint("Карта теней 1536 × 1536, радиус 45 м");
  }
  if (ui::CollapsingHeader("Пол и сетка", ImGuiTreeNodeFlags_DefaultOpen)) {
    static const char *gNames[] = {"Чистая сетка", "Гладкий фон",
                                   "Зеркальный горизонт", "Точная сетка",
                                   "Без сетки"};
    int gs = int(doc.env.groundStyle);
    ui::SetNextItemWidth(-1);
    if (ui::Combo("##groundstyle", &gs, gNames, 5))
      doc.env.groundStyle = GroundStyle(gs);
    ui::ColorEdit3("Цвет", &doc.env.groundColor.x);
    slider("Матовость", doc.env.groundRoughness, .05f, 1.f, "%.2f");
    slider("Отражение", doc.env.groundWetness, 0.f, 1.f, "%.2f");
    slider("Сетка", doc.env.gridOpacity, 0.f, 1.f, "%.2f");
  }
  if (ui::CollapsingHeader("Атмосфера и облака")) {
    ui::ColorEdit3("Небо", &doc.env.skyColor.x);
    ui::ColorEdit3("Зенит", &doc.env.zenithColor.x);
    ui::ColorEdit3("Горизонт", &doc.env.horizonColor.x);
    slider("Резкость гор.", doc.env.horizonSharpness, .2f, 3.f, "%.2f");
    ui::ColorEdit3("Цвет облак.", &doc.env.cloudColor.x);
    slider("Облака", doc.env.cloudCoverage, 0, 1, "%.2f");
    slider("Подсветка", doc.env.cloudGlow, 0, 2.f, "%.2f");
    slider("Высота обл.", doc.env.cloudAltitude, .3f, 3.f, "%.2f");
    slider("Плотн. обл.", doc.env.cloudThickness, .2f, 2.5f, "%.2f");
    slider("Ветер", doc.env.cloudSpeed, -.15f, .15f, "%.3f");
    slider("Направл. в.", doc.env.cloudWindAngle, -180, 180, "%.0f°");
    slider("Масштаб об.", doc.env.cloudScale, .3f, 3.f, "%.2f");
    slider("Солнце ×", doc.env.sunSize, .2f, 3.f, "%.2f");
    slider("Ореол", doc.env.sunGlow, 0, 3.f, "%.2f");
    slider("Горы", doc.env.mountains, 0, 2.5f, "%.2f");
    slider("Деталь гор", doc.env.mountainDetail, .2f, 2.5f, "%.2f");
    ui::ColorEdit3("Цвет гор", &doc.env.mountainColor.x);
    slider("Ambient", doc.env.skyAmbient, 0, 3.f, "%.2f");
    slider("Молнии", doc.env.lightningIntensity, 0, 2.f, "%.2f");
    slider("Метеоры", doc.env.shootingStars, 0, 2.f, "%.2f");
  }
  if (ui::CollapsingHeader("Космос и сияние")) {
    slider("Звёзды", doc.env.starsDensity, 0, 1.f, "%.2f");
    slider("Яркость зв.", doc.env.starsBrightness, 0, 3.f, "%.2f");
    slider("Размер зв.", doc.env.starsSize, .3f, 3.f, "%.2f");
    slider("Мерцание", doc.env.starsTwinkle, 0, 2.f, "%.2f");
    slider("Млеч. путь", doc.env.milkyWayIntensity, 0, 2.f, "%.2f");
    slider("Туманность", doc.env.nebulaIntensity, 0, 2.f, "%.2f");
    if (doc.env.nebulaIntensity > 0.f) {
      ui::ColorEdit3("Небула A", &doc.env.nebulaColorA.x);
      ui::ColorEdit3("Небула B", &doc.env.nebulaColorB.x);
    }
    slider("Сияние", doc.env.auroraIntensity, 0, 2.f, "%.2f");
    if (doc.env.auroraIntensity > 0.f) {
      slider("Скорость", doc.env.auroraSpeed, -1.f, 1.f, "%.2f");
      slider("Высота", doc.env.auroraHeight, .25f, 2.f, "%.2f");
      slider("Изгибы", doc.env.auroraFold, .2f, 2.5f, "%.2f");
      ui::ColorEdit3("Низ сияния", &doc.env.auroraColorA.x);
      ui::ColorEdit3("Верх сияния", &doc.env.auroraColorB.x);
    }
  }
  if (ui::CollapsingHeader("Второе светило / планета")) {
    ui::Checkbox("Включено", &doc.env.body2Enabled);
    if (doc.env.body2Enabled) {
      slider("Азимут##b2", doc.env.body2Azimuth, -180, 180, "%.0f°");
      slider("Высота##b2", doc.env.body2Elevation, -10, 88, "%.0f°");
      slider("Размер##b2", doc.env.body2Size, .1f, 6.f, "%.2f");
      slider("Свечение##b2", doc.env.body2Glow, 0, 3.f, "%.2f");
      slider("Планета", doc.env.body2Crater, 0, 1.f, "%.2f");
      hint("0 = второе солнце/звезда, >0 = планета/луна с тенью");
      slider("Кольца", doc.env.body2Ring, 0, 1.f, "%.2f");
      ui::ColorEdit3("Цвет тела", &doc.env.body2Color.x);
    }
  }
  if (ui::CollapsingHeader("Туман и дымка")) {
    ui::ColorEdit3("Цвет тумана", &doc.env.fogColor.x);
    slider("Плотность", doc.env.fogDensity, 0, .06f, "%.4f");
    slider("Старт, м", doc.env.fogStart, 0, 120, "%.0f");
    slider("Высота, м", doc.env.fogHeight, 2, 120, "%.0f");
  }
  if (ui::CollapsingHeader("Тонмаппинг и цвет")) {
    slider("Экспозиция", doc.exposure, .1f, 4, "%.2f");
    static const char *tmNames[] = {"ACES", "AgX", "Filmic (SA)", "Reinhard",
                                    "Linear"};
    int tm = int(doc.env.toneMap);
    ui::SetNextItemWidth(-1);
    if (ui::Combo("##tonemap", &tm, tmNames, 5))
      doc.env.toneMap = ToneMap(tm);
    slider("Контраст", doc.env.contrast, .5f, 2.f, "%.2f");
    slider("Насыщен.", doc.env.saturation, 0, 2.5f, "%.2f");
    slider("Темпер.", doc.env.temperature, -1, 1, "%.2f");
    slider("Оттенок", doc.env.tint, -1, 1, "%.2f");
    slider("Гамма", doc.env.gamma, .5f, 2.f, "%.2f");
    ui::ColorEdit3("Тени (Lift)", &doc.env.lift.x);
    ui::ColorEdit3("Света (Gain)", &doc.env.gain.x);
    ui::ColorEdit3("Тон теней", &doc.env.shadowTint.x);
    ui::ColorEdit3("Тон светов", &doc.env.highlightTint.x);
    slider("Баланс", doc.env.splitBalance, -1.f, 1.f, "%.2f");
    slider("Свечение ×", doc.env.emissiveBoost, 0.f, 4.f, "%.2f");
  }
  if (ui::CollapsingHeader("Bloom и эффекты")) {
    ui::Checkbox("FXAA сглаживание", &doc.env.fxaa);
    ui::Checkbox("Bloom", &doc.env.bloom);
    if (doc.env.bloom) {
      slider("Порог", doc.env.bloomThreshold, .2f, 4.f, "%.2f");
      slider("Сила", doc.env.bloomIntensity, 0, 1.5f, "%.2f");
      slider("Рассеяние", doc.env.bloomScatter, .1f, 1.f, "%.2f");
    }
    slider("Лучи (God)", doc.env.godRays, 0, 2.f, "%.2f");
    if (doc.env.godRays > 0.f)
      slider("Длина луч.", doc.env.godRaysDecay, .8f, .99f, "%.2f");
    slider("Виньетка", doc.env.vignette, 0, 1, "%.2f");
    if (doc.env.vignette > 0.f) {
      slider("Мягкость", doc.env.vignetteSoftness, .3f, 2.5f, "%.2f");
      ui::ColorEdit3("Цвет винь.", &doc.env.vignetteColor.x);
    }
    slider("Зерно", doc.env.grain, 0, .15f, "%.3f");
    slider("Аберрация", doc.env.chromaticAberration, 0, 1, "%.2f");
    slider("Резкость", doc.env.sharpen, 0, 1, "%.2f");
    slider("Сканлайны", doc.env.scanlines, 0, 1, "%.2f");
    slider("Боке (DoF)", doc.env.dofBlur, 0, 2.f, "%.2f");
    if (doc.env.dofBlur > 0.f)
      slider("Фокус, м", doc.env.dofFocus, 1.f, 200.f, "%.1f");
  }
  if (ui::CollapsingHeader("Оптика, Motion Blur и EV")) {
    slider("Блики солн.", doc.env.lensFlare, 0, 2.f, "%.2f");
    if (doc.env.lensFlare > 0.f) {
      slider("Ореолы", doc.env.lensGhosts, 0, 2.f, "%.2f");
      slider("Анаморф.", doc.env.lensStreak, 0, 2.f, "%.2f");
    }
    slider("Motion Blur", doc.env.motionBlur, 0, 2.f, "%.2f");
    if (doc.env.motionBlur > 0.f)
      slider("Макс. смаз", doc.env.motionBlurMax, .005f, .1f, "%.3f");
    ui::Checkbox("Адаптация глаз (Auto-EV)", &doc.env.autoExposure);
    if (doc.env.autoExposure) {
      slider("Средний сер.", doc.env.adaptKey, .05f, .6f, "%.2f");
      slider("Мин. EV", doc.env.adaptMin, .1f, 2.f, "%.2f");
      slider("Макс. EV", doc.env.adaptMax, .5f, 6.f, "%.2f");
      slider("На свет", doc.env.adaptSpeedUp, .2f, 10.f, "%.1f/с");
      slider("В темноту", doc.env.adaptSpeedDown, .2f, 10.f, "%.1f/с");
    }
  }
  ui::Spacing();
  ui::Separator();
  ui::Spacing();
  ui::PushFont(bold);
  section("Графика");
  ui::PopFont();
  ui::Checkbox("Сетка в игре", &doc.runtimeGrid);
  bool sync = engine.vsync();
  if (ui::Checkbox("Вертикальная синхр.", &sync))
    engine.setVsync(sync);
  if (!sync) {
    const auto label = fpsLimit ? std::to_string(fpsLimit) : std::string("Выкл.");
    ui::SetNextItemWidth(108);
    if (ui::BeginCombo("Лимит FPS", label.c_str())) {
      for (int limit : {60, 90, 120, 144, 180, 240, 360, 500, 0})
        if (ui::Selectable(limit ? std::to_string(limit).c_str() : "Выкл.",
                           fpsLimit == limit))
          fpsLimit = limit;
      ui::EndCombo();
    }
  }
  ui::PushFont(small);
  ui::TextDisabled("Vulkan 1.3    /    %s", engine.presentMode().c_str());
  ui::TextDisabled("%s", gpu.c_str());
  ui::PopFont();
  ui::EndDisabled();
  ui::EndChild();
  ui::End();
}
void Editor::browser() {
  auto size = ui::GetIO().DisplaySize;
  float width = size.x - right;
  panel("##assets", 0, size.y - bottom, width, bottom - 30);
  if (tab("Ресурсы", assetsTab))
    assetsTab = true;
  ui::SameLine();
  if (tab("Консоль", !assetsTab)) {
    assetsTab = false;
    focusInput = true;
  }
  if (assetsTab) {
    ui::SameLine();
    ui::TextDisabled("  /   Assets");
    ui::SameLine(width - 115);
    if (ui::Button("Обновить"))
      refresh();
    ui::Separator();
    ui::BeginChild("files");
    ui::BeginDisabled(playState.active);
    if (assets.files.empty()) {
      auto p = ui::GetCursorScreenPos();
      auto avail = ui::GetContentRegionAvail();
      auto *d = ui::GetWindowDrawList();
      ImVec2 end{p.x + avail.x, p.y + avail.y};
      d->AddRectFilled(p, end, IM_COL32(28, 33, 41, 255), 8);
      d->AddRect(p, end, IM_COL32(48, 56, 66, 255), 8);
      float x = p.x + avail.x * .5f - 224, y = p.y + avail.y * .5f;
      d->AddLine({x, y + 5}, {x, y - 10}, accent, 2);
      d->AddLine({x - 6, y - 4}, {x, y - 10}, accent, 2);
      d->AddLine({x + 6, y - 4}, {x, y - 10}, accent, 2);
      d->AddLine({x - 10, y + 10}, {x + 10, y + 10}, accent, 2);
      d->AddText(normal, 17, {x + 24, y - 10}, IM_COL32(191, 201, 215, 255),
                 "Перетащите сюда GLB или glTF");
      ui::SetCursorScreenPos({x + 280, y - 17});
      if (ui::Button("Импорт модели", {162, 34}))
        browse();
    } else
      for (int i = 0; i < int(assets.files.size()); ++i) {
        ui::PushID(i);
        if (ui::Selectable(utf(assets.files[i].filename()).c_str()))
          import(assets.files[i]);
        hint(utf(assets.files[i]).c_str());
        ui::PopID();
      }
    ui::EndDisabled();
    ui::EndChild();
  } else {
    ui::SameLine();
    if (ui::Button("help"))
      command("help");
    ui::SameLine();
    if (ui::Button("Очистить"))
      log.clear();
    ui::BeginChild("messages", {0, -37});
    ui::PushFont(small);
    bool follow = ui::GetScrollY() >= ui::GetScrollMaxY() - 2;
    for (auto &line : log)
      ui::TextUnformatted(line.c_str());
    if (follow)
      ui::SetScrollHereY(1);
    ui::PopFont();
    ui::EndChild();
    if (focusInput) {
      ui::SetKeyboardFocusHere();
      focusInput = false;
    }
    ui::SetNextItemWidth(-1);
    if (ui::InputTextWithHint("##command", ">  Команда...   (help)", input,
                              sizeof(input),
                              ImGuiInputTextFlags_EnterReturnsTrue)) {
      command(input);
      input[0] = 0;
      focusInput = true;
    }
  }
  ui::End();
}
void Editor::hud() {
  auto size = ui::GetIO().DisplaySize;
  auto *d = ui::GetBackgroundDrawList();
  if (playState.active && playState.game) {
    bool interactive = !ui::GetIO().WantTextInput && !playState.paused;
    float vw = size.x - left - right;
    float vh = size.y - top - bottom;
    drawGameHud(*playState.game, d, left, top, vw, vh, normal, bold,
                interactive);
    playState.uiRenderer.tickAndRender(engine, *playState.game, d, left, top,
                                       vw, vh, ui::GetIO().DeltaTime, normal,
                                       bold, interactive);
  }
  float x = left + 16, y = top + 14;
  d->AddRectFilled({x, y}, {x + 154, y + 27}, IM_COL32(18, 23, 30, 220), 5);
  d->AddCircleFilled({x + 13, y + 14}, 3, accent);
  d->AddText(small, 15, {x + 24, y + 4}, IM_COL32_WHITE,
             playState.active ? "Симуляция" : "Перспектива   /   3D");
  float cx = size.x - right - 61, cy = top + 65;
  auto inv = glm::conjugate(doc.camera.rotation);
  for (int i = 0; i < 3; i++) {
    glm::vec3 axis(0);
    axis[i] = 1;
    auto dir = inv * axis;
    ImVec2 end(cx + 34 * dir.x, cy - 34 * dir.y);
    ImU32 colors[] = {IM_COL32(255, 111, 101, 255),
                      IM_COL32(100, 224, 153, 255),
                      IM_COL32(105, 166, 255, 255)};
    d->AddLine({cx, cy}, end, colors[i], 2);
    d->AddCircleFilled(end, 9, colors[i]);
    d->AddText(small, 15, {end.x - 4, end.y - 9}, IM_COL32(10, 17, 26, 255),
               i == 0   ? "X"
               : i == 1 ? "Y"
                        : "Z");
  }
  d->AddCircleFilled({cx, cy}, 4, IM_COL32_WHITE);
  float base = size.y - bottom;
  d->AddRectFilled({x, base - 40}, {x + (playState.active ? 446.f : 414.f), base - 11},
                   IM_COL32(18, 23, 30, 200), 6);
  d->AddText(
      small, 15, {x + 10, base - 34}, IM_COL32(212, 221, 231, 255),
      playState.active
          ? "ПКМ   обзор    /    WASD   ходьба    /    Пробел   прыжок    /    "
            "Shift   бег"
          : "ПКМ   обзор     /     WASD   полёт     /     Q E   высота     /  "
            "   Shift   ускорение");
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12, 5});
  panel("##status", 0, size.y - 30, size.x, 30);
  ui::PushFont(small);
  ui::TextColored(mint, "%.0f FPS", ui::GetIO().Framerate);
  ui::SameLine();
  ui::Text("   Кадр  %.2f ms      GPU  %.2f ms      VRAM  %s      Видно  %u     "
           " Вызовы  %u",
           1000.f / ui::GetIO().Framerate, gpuMs, ram.c_str(), stats.visible, stats.indirectCalls);
  hint("Кадр - среднее время между кадрами. VRAM - использование и бюджет "
       "Vulkan.");
  ui::SameLine(size.x - 228);
  if (!assets.queue.empty())
    ui::TextColored(mint, "Загрузка: %zu", assets.queue.size());
  else
    ui::TextDisabled("XYZ  %.1f   %.1f   %.1f", doc.camera.position.x,
                     doc.camera.position.y, doc.camera.position.z);
  ui::PopFont();
  ui::End();
  ui::PopStyleVar();
}
void Editor::panels() {
  auto &io = ui::GetIO();
  left = io.DisplaySize.x < 1200 ? 198 : 230;
  right = io.DisplaySize.x < 1200 ? 252 : 285;
  bottom = std::clamp(io.DisplaySize.y * .245f, 181.f, 264.f);
  if (!io.WantTextInput) {
    if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_S, false) && !playState.active &&
        assets.queue.empty())
      save();
    if (io.KeyCtrl && ui::IsKeyPressed(ImGuiKey_B, false) && !playState.active &&
        assets.queue.empty())
      build();
    if (ui::IsKeyPressed(ImGuiKey_F5, false))
      play(!playState.active);
    if (ui::IsKeyPressed(ImGuiKey_Escape, false)) {
      if (playState.active) {
        bool uiConsumesEsc =
            playState.game &&
            (playState.game->ui().hasActiveModal() ||
             playState.game->ui().wantsTextInput() ||
             !playState.game->ui().openDropdownId().empty() ||
             playState.game->isPaused());
        if (!uiConsumesEsc)
          play(false);
      } else {
        selected = -1;
      }
    }
    if (ui::IsKeyPressed(ImGuiKey_Home, false))
      home();
    if (ui::IsKeyPressed(ImGuiKey_Delete, false))
      remove();
    if (ui::IsKeyPressed(ImGuiKey_G, false))
      grid = !grid;
    if (ui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
      assetsTab = false;
      focusInput = true;
    }
  }
  header();
  outliner();
  inspector();
  browser();
  hud();

}
} // namespace fr

