#include "EnvironmentPanel.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"

namespace fr {
namespace ui = ImGui;

void drawEnvironmentPanel(Project &doc, Engine &engine, EditorPrefs &prefs,
                          bool playing, const std::string &gpuName,
                          const ThemePalette &pal, const EditorFonts &fonts,
                          const EnvironmentCallbacks &cb, bool *open) {
  if (!open || !*open)
    return;
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8.f, 8.f});
  if (!ui::Begin(PanelIds::Environment, open)) {
    ui::End();
    ui::PopStyleVar();
    return;
  }

  if (ui::BeginChild("##envscroll")) {
    ui::BeginDisabled(playing);
    bool dirty = false;

    sectionHeader("Пресет окружения", pal, fonts);
    ui::Spacing();
    ui::SetNextItemWidth(std::max(100.f, ui::GetContentRegionAvail().x - 32.f));
    if (ui::BeginCombo("##preset", doc.preset.c_str())) {
      for (const auto &pr : stylePresets()) {
        bool sel = (doc.preset == pr.name);
        if (ui::Selectable(pr.name.c_str(), sel) && cb.applyPreset) {
          cb.applyPreset(pr.name);
          dirty = true;
        }
        if (sel)
          ui::SetItemDefaultFocus();
      }
      if (cb.userPresets) {
        auto custom = cb.userPresets();
        if (!custom.empty()) {
          ui::Separator();
          for (const auto &file : custom) {
            auto label = utf(file.stem());
            bool sel = (doc.preset == label);
            if (ui::Selectable(label.c_str(), sel) && cb.applyPreset) {
              cb.applyPreset(label);
              dirty = true;
            }
          }
        }
      }
      ui::EndCombo();
    }
    ui::SameLine(0, 4);
    if (iconButton("savepr", Icon::Plus, ui::GetFrameHeight(),
                   toU32(pal.accent), false,
                   "Сохранить свой пресет в Presets/"))
      ui::OpenPopup("##savepreset");
    if (ui::BeginPopup("##savepreset")) {
      static char pname[96]{};
      ui::SetNextItemWidth(180.f);
      bool enter = ui::InputTextWithHint("##pname", "Имя пресета", pname,
                                         sizeof(pname),
                                         ImGuiInputTextFlags_EnterReturnsTrue);
      if ((ui::Button("Сохранить") || enter) && pname[0] && cb.savePreset) {
        cb.savePreset(pname);
        pname[0] = 0;
        ui::CloseCurrentPopup();
      }
      ui::EndPopup();
    }

    ui::Spacing();
    ui::Separator();
    ui::Spacing();

    if (ui::CollapsingHeader("Солнце и освещение",
                             ImGuiTreeNodeFlags_DefaultOpen)) {
      dirty |= propSlider("Азимут", doc.azimuth, -180.f, 180.f, "%.0f°", pal,
                          fonts, 36.f, nullptr, true);
      dirty |= propSlider("Высота", doc.elevation, 0.f, 90.f, "%.0f°", pal,
                          fonts, 45.f, nullptr, true);
      dirty |= propSlider("Сила света", doc.strength, 0.f, 15.f, "%.1f", pal,
                          fonts, 4.5f, nullptr, true);
      dirty |= propColor3("Цвет солнца", doc.env.sunColor);
      dirty |= propCheckbox("Тени солнца (CSM)", doc.shadows,
                            "Каскадные тени (texel snapping, GTX 1050 friendly)");
      if (doc.shadows) {
        int casc = std::clamp(doc.env.shadowCascades, 1, 3);
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Каскады");
        ui::SameLine(116.f);
        ui::SetNextItemWidth(-1.f);
        if (ui::SliderInt("##casc", &casc, 1, 3)) {
          doc.env.shadowCascades = casc;
          dirty = true;
        }
        static const int resVals[] = {512, 1024, 1536, 2048, 4096};
        static const char *resLabels[] = {"512", "1024", "1536", "2048", "4096"};
        int rIdx = 3;
        for (int i = 0; i < 5; ++i)
          if (doc.env.shadowResolution == resVals[i]) rIdx = i;
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Разрешение");
        ui::SameLine(116.f);
        ui::SetNextItemWidth(-1.f);
        if (ui::Combo("##sres", &rIdx, resLabels, 5)) {
          doc.env.shadowResolution = resVals[rIdx];
          dirty = true;
        }
      }
      dirty |= propSlider("IBL сила", doc.env.iblIntensity, 0.f, 3.f, "%.2f",
                          pal, fonts, 1.f, "Интенсивность процедурного IBL (0 = плоский ambient)", true);
      dirty |= propCheckbox("Контактный AO (GTAO)", doc.env.aoEnabled,
                            "Half-res GTAO поверх глубины (выкл = 0 ms GPU)");
      if (doc.env.aoEnabled) {
        dirty |= propSlider("AO сила", doc.env.aoIntensity, 0.f, 2.f, "%.2f",
                            pal, fonts, 0.75f, nullptr, true);
        dirty |= propSlider("AO радиус", doc.env.aoRadius, 0.1f, 3.f, "%.2f м",
                            pal, fonts, 0.6f, nullptr, true);
        dirty |= propSlider("AO контраст", doc.env.aoPower, 0.5f, 3.f, "%.2f",
                            pal, fonts, 1.25f, nullptr, true);
      }
      ui::EndDisabled();
      if (cb.giStatus) {
        ui::Spacing();
        const std::string status = cb.giStatus();
        ui::TextColored(pal.textMuted, "GI пробы: %s", status.c_str());
        ui::BeginDisabled(!playing || !cb.bakeGi);
        if (ui::Button("Перезапечь GI"))
          cb.bakeGi();
        ui::EndDisabled();
      }
      ui::BeginDisabled(playing);
    }

    if (ui::CollapsingHeader("Пол и сетка", ImGuiTreeNodeFlags_DefaultOpen)) {
      static const char *gNames[] = {"Чистая сетка", "Гладкий фон",
                                     "Зеркальный горизонт", "Точная сетка",
                                     "Без сетки"};
      int gs = int(doc.env.groundStyle);
      ui::AlignTextToFramePadding();
      ui::TextColored(pal.textMuted, "Стиль пола");
      ui::SameLine(116.f);
      ui::SetNextItemWidth(-1.f);
      if (ui::Combo("##groundstyle", &gs, gNames, 5)) {
        doc.env.groundStyle = GroundStyle(gs);
        dirty = true;
      }
      dirty |= propColor3("Цвет пола", doc.env.groundColor);
      dirty |= propSlider("Матовость", doc.env.groundRoughness, 0.05f, 1.f,
                          "%.2f", pal, fonts, 0.58f, nullptr, true);
      dirty |= propSlider("Отражение", doc.env.groundWetness, 0.f, 1.f, "%.2f",
                          pal, fonts, 0.35f, nullptr, true);
      dirty |= propSlider("Прозр. сетки", doc.env.gridOpacity, 0.f, 1.f, "%.2f",
                          pal, fonts, 0.45f, nullptr, true);
      dirty |= propCheckbox("Сетка в игре", doc.runtimeGrid);
    }

    if (ui::CollapsingHeader("Атмосфера и облака")) {
      dirty |= propColor3("Небо", doc.env.skyColor);
      dirty |= propColor3("Зенит", doc.env.zenithColor);
      dirty |= propColor3("Горизонт", doc.env.horizonColor);
      dirty |= propSlider("Резкость гор.", doc.env.horizonSharpness, 0.2f, 3.f,
                          "%.2f", pal, fonts);
      dirty |= propColor3("Цвет облак.", doc.env.cloudColor);
      dirty |= propSlider("Покрытие обл.", doc.env.cloudCoverage, 0.f, 1.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Подсветка", doc.env.cloudGlow, 0.f, 2.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Высота обл.", doc.env.cloudAltitude, 0.3f, 3.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Плотн. обл.", doc.env.cloudThickness, 0.2f, 2.5f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Ветер", doc.env.cloudSpeed, -0.15f, 0.15f, "%.3f",
                          pal, fonts);
      dirty |= propSlider("Напр. ветра", doc.env.cloudWindAngle, -180.f, 180.f,
                          "%.0f°", pal, fonts);
      dirty |= propSlider("Масштаб обл.", doc.env.cloudScale, 0.3f, 3.f, "%.2f",
                          pal, fonts);
      dirty |= propSlider("Солнце ×", doc.env.sunSize, 0.2f, 3.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Ореол солнца", doc.env.sunGlow, 0.f, 3.f, "%.2f",
                          pal, fonts);
      dirty |= propSlider("Горы", doc.env.mountains, 0.f, 2.5f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Деталь гор", doc.env.mountainDetail, 0.2f, 2.5f,
                          "%.2f", pal, fonts);
      dirty |= propColor3("Цвет гор", doc.env.mountainColor);
      dirty |= propSlider("Ambient", doc.env.skyAmbient, 0.f, 3.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Молнии", doc.env.lightningIntensity, 0.f, 2.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Метеоры", doc.env.shootingStars, 0.f, 2.f, "%.2f",
                          pal, fonts);
    }

    if (ui::CollapsingHeader("Космос и сияние")) {
      dirty |= propSlider("Звёзды", doc.env.starsDensity, 0.f, 1.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Яркость зв.", doc.env.starsBrightness, 0.f, 3.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Размер зв.", doc.env.starsSize, 0.3f, 3.f, "%.2f",
                          pal, fonts);
      dirty |= propSlider("Мерцание", doc.env.starsTwinkle, 0.f, 2.f, "%.2f",
                          pal, fonts);
      dirty |= propSlider("Млеч. путь", doc.env.milkyWayIntensity, 0.f, 2.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Туманность", doc.env.nebulaIntensity, 0.f, 2.f,
                          "%.2f", pal, fonts);
      if (doc.env.nebulaIntensity > 0.f) {
        dirty |= propColor3("Небула A", doc.env.nebulaColorA);
        dirty |= propColor3("Небула B", doc.env.nebulaColorB);
      }
      dirty |= propSlider("Сияние", doc.env.auroraIntensity, 0.f, 2.f, "%.2f",
                          pal, fonts);
      if (doc.env.auroraIntensity > 0.f) {
        dirty |= propSlider("Скор. сияния", doc.env.auroraSpeed, -1.f, 1.f,
                            "%.2f", pal, fonts);
        dirty |= propSlider("Выс. сияния", doc.env.auroraHeight, 0.25f, 2.f,
                            "%.2f", pal, fonts);
        dirty |= propSlider("Изгибы", doc.env.auroraFold, 0.2f, 2.5f, "%.2f",
                            pal, fonts);
        dirty |= propColor3("Низ сияния", doc.env.auroraColorA);
        dirty |= propColor3("Верх сияния", doc.env.auroraColorB);
      }
    }

    if (ui::CollapsingHeader("Второе светило / планета")) {
      dirty |= propCheckbox("Включено", doc.env.body2Enabled);
      if (doc.env.body2Enabled) {
        dirty |= propSlider("Азимут", doc.env.body2Azimuth, -180.f, 180.f,
                            "%.0f°", pal, fonts);
        dirty |= propSlider("Высота", doc.env.body2Elevation, -10.f, 88.f,
                            "%.0f°", pal, fonts);
        dirty |= propSlider("Размер", doc.env.body2Size, 0.1f, 6.f, "%.2f", pal,
                            fonts);
        dirty |= propSlider("Свечение", doc.env.body2Glow, 0.f, 3.f, "%.2f",
                            pal, fonts);
        dirty |= propSlider("Планета", doc.env.body2Crater, 0.f, 1.f, "%.2f",
                            pal, fonts, 0.f,
                            "0 = солнце/звезда, >0 = планета/луна с тенью");
        dirty |= propSlider("Кольца", doc.env.body2Ring, 0.f, 1.f, "%.2f", pal,
                            fonts);
        dirty |= propColor3("Цвет тела", doc.env.body2Color);
      }
    }

    if (ui::CollapsingHeader("Туман и дымка")) {
      dirty |= propColor3("Цвет тумана", doc.env.fogColor);
      dirty |= propSlider("Плотность", doc.env.fogDensity, 0.f, 0.06f, "%.4f",
                          pal, fonts);
      dirty |= propSlider("Плавный старт, м", doc.env.fogStart, 0.f, 120.f, "%.0f", pal,
                          fonts);
      dirty |= propSlider("Высота, м", doc.env.fogHeight, 2.f, 120.f, "%.0f",
                          pal, fonts);
    }

    if (ui::CollapsingHeader("Тонмаппинг и цвет")) {
      dirty |= propSlider("Экспозиция", doc.exposure, 0.1f, 4.f, "%.2f", pal,
                          fonts, 1.f, nullptr, true);
      static const char *tmNames[] = {"ACES", "AgX", "Filmic (SA)", "Reinhard",
                                      "Linear"};
      int tm = int(doc.env.toneMap);
      ui::AlignTextToFramePadding();
      ui::TextColored(pal.textMuted, "Tone Map");
      ui::SameLine(116.f);
      ui::SetNextItemWidth(-1.f);
      if (ui::Combo("##tonemap", &tm, tmNames, 5)) {
        doc.env.toneMap = ToneMap(tm);
        dirty = true;
      }
      dirty |= propSlider("Контраст", doc.env.contrast, 0.5f, 2.f, "%.2f", pal,
                          fonts, 1.f, nullptr, true);
      dirty |= propSlider("Насыщен.", doc.env.saturation, 0.f, 2.5f, "%.2f", pal,
                          fonts, 1.f, nullptr, true);
      dirty |= propSlider("Темпер.", doc.env.temperature, -1.f, 1.f, "%.2f",
                          pal, fonts, 0.f, nullptr, true);
      dirty |= propSlider("Оттенок", doc.env.tint, -1.f, 1.f, "%.2f", pal,
                          fonts, 0.f, nullptr, true);
      dirty |= propSlider("Гамма", doc.env.gamma, 0.5f, 2.f, "%.2f", pal, fonts,
                          1.f, nullptr, true);
      dirty |= propColor3("Тени (Lift)", doc.env.lift);
      dirty |= propColor3("Света (Gain)", doc.env.gain);
      dirty |= propColor3("Тон теней", doc.env.shadowTint);
      dirty |= propColor3("Тон светов", doc.env.highlightTint);
      dirty |= propSlider("Баланс", doc.env.splitBalance, -1.f, 1.f, "%.2f",
                          pal, fonts, 0.f, nullptr, true);
      dirty |= propSlider("Свечение ×", doc.env.emissiveBoost, 0.f, 4.f, "%.2f",
                          pal, fonts, 1.f, nullptr, true);
    }

    if (ui::CollapsingHeader("Bloom и эффекты")) {
      dirty |= propCheckbox("MSAA 4x", doc.env.msaa4x);
      dirty |= propCheckbox("FXAA", doc.env.fxaa);
      dirty |= propCheckbox("Bloom", doc.env.bloom);
      if (doc.env.bloom) {
        dirty |= propSlider("Порог", doc.env.bloomThreshold, 0.2f, 4.f, "%.2f",
                            pal, fonts);
        dirty |= propSlider("Сила", doc.env.bloomIntensity, 0.f, 1.5f, "%.2f",
                            pal, fonts);
        dirty |= propSlider("Рассеяние", doc.env.bloomScatter, 0.1f, 1.f,
                            "%.2f", pal, fonts);
      }
      dirty |= propSlider("Лучи (God)", doc.env.godRays, 0.f, 2.f, "%.2f", pal,
                          fonts);
      if (doc.env.godRays > 0.f)
        dirty |= propSlider("Длина луч.", doc.env.godRaysDecay, 0.8f, 0.99f,
                            "%.2f", pal, fonts);
      dirty |= propSlider("Виньетка", doc.env.vignette, 0.f, 1.f, "%.2f", pal,
                          fonts);
      if (doc.env.vignette > 0.f) {
        dirty |= propSlider("Мягкость", doc.env.vignetteSoftness, 0.3f, 2.5f,
                            "%.2f", pal, fonts);
        dirty |= propColor3("Цвет винь.", doc.env.vignetteColor);
      }
      dirty |= propSlider("Зерно", doc.env.grain, 0.f, 0.15f, "%.3f", pal,
                          fonts);
      dirty |= propSlider("Аберрация", doc.env.chromaticAberration, 0.f, 1.f,
                          "%.2f", pal, fonts);
      dirty |= propSlider("Резкость", doc.env.sharpen, 0.f, 1.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Сканлайны", doc.env.scanlines, 0.f, 1.f, "%.2f", pal,
                          fonts);
      dirty |= propSlider("Боке (DoF)", doc.env.dofBlur, 0.f, 2.f, "%.2f", pal,
                          fonts);
      if (doc.env.dofBlur > 0.f)
        dirty |= propSlider("Фокус, м", doc.env.dofFocus, 1.f, 200.f, "%.1f",
                            pal, fonts);
    }

    if (ui::CollapsingHeader("Оптика, Motion Blur и EV")) {
      dirty |= propSlider("Блики солн.", doc.env.lensFlare, 0.f, 2.f, "%.2f",
                          pal, fonts);
      if (doc.env.lensFlare > 0.f) {
        dirty |= propSlider("Ореолы", doc.env.lensGhosts, 0.f, 2.f, "%.2f", pal,
                            fonts);
        dirty |= propSlider("Анаморф.", doc.env.lensStreak, 0.f, 2.f, "%.2f",
                            pal, fonts);
      }
      dirty |= propSlider("Motion Blur", doc.env.motionBlur, 0.f, 2.f, "%.2f",
                          pal, fonts);
      if (doc.env.motionBlur > 0.f)
        dirty |= propSlider("Макс. смаз", doc.env.motionBlurMax, 0.005f, 0.1f,
                            "%.3f", pal, fonts);
      dirty |= propCheckbox("Адаптация глаз", doc.env.autoExposure,
                            "Автоматическая экспозиция (GPU log-luminance)");
      if (doc.env.autoExposure) {
        dirty |= propSlider("Средний сер.", doc.env.adaptKey, 0.05f, 0.6f,
                            "%.2f", pal, fonts);
        dirty |= propSlider("Мин. EV", doc.env.adaptMin, 0.1f, 2.f, "%.2f", pal,
                            fonts);
        dirty |= propSlider("Макс. EV", doc.env.adaptMax, 0.5f, 6.f, "%.2f",
                            pal, fonts);
        dirty |= propSlider("На свет", doc.env.adaptSpeedUp, 0.2f, 10.f,
                            "%.1f/с", pal, fonts);
        dirty |= propSlider("В темноту", doc.env.adaptSpeedDown, 0.2f, 10.f,
                            "%.1f/с", pal, fonts);
      }
    }

    if (dirty && cb.markDirty)
      cb.markDirty();

    ui::Spacing();
    ui::Separator();
    ui::Spacing();
    sectionHeader("Рендер / GPU", pal, fonts);
    if (fonts.monoSmall)
      ui::PushFont(fonts.monoSmall);
    ui::TextColored(pal.textDim, "Vulkan 1.3  /  %s",
                    engine.presentMode().c_str());
    ui::TextColored(pal.textDim, "%s", gpuName.c_str());
    if (fonts.monoSmall)
      ui::PopFont();
    (void)prefs;

    ui::EndDisabled();
  }
  ui::EndChild();

  ui::End();
  ui::PopStyleVar();
}

} // namespace fr
