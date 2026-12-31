#include "PreferencesPanel.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <Game.hpp>

namespace fr {
namespace ui = ImGui;

void drawPreferencesPanel(EditorPrefs &prefs, const ThemePalette &pal,
                          const EditorFonts &fonts,
                          const PreferencesCallbacks &cb) {
  if (!prefs.showPreferences)
    return;
  ui::SetNextWindowSize({560.f, 520.f}, ImGuiCond_FirstUseEver);
  if (!ui::Begin(PanelIds::Preferences, &prefs.showPreferences,
                 ImGuiWindowFlags_NoCollapse)) {
    ui::End();
    return;
  }

  bool changed = false;
  bool themeChanged = false;
  bool fontChanged = false;

  if (ui::BeginTabBar("##prefTabs")) {
    // ── Внешний вид ──
    if (ui::BeginTabItem("Внешний вид")) {
      ui::Spacing();
      sectionHeader("Акцентный цвет FarReach", pal, fonts);
      ui::Spacing();
      int cnt = 0;
      const AccentPreset *presets = accentPresets(cnt);
      for (int i = 0; i < cnt; ++i) {
        if (i > 0)
          ui::SameLine(0, 6);
        ImVec4 col{presets[i].color.r, presets[i].color.g, presets[i].color.b,
                   1.f};
        ui::PushID(i);
        if (ui::ColorButton("##ap", col, 0, {28.f, 22.f})) {
          prefs.accentColor = presets[i].color;
          themeChanged = changed = true;
        }
        showTooltip(presets[i].name);
        ui::PopID();
      }
      if (propColor3("Свой цвет", prefs.accentColor,
                     "Пользовательский акцентный цвет", 136.f))
        themeChanged = changed = true;

      ui::Spacing();
      ui::Separator();
      ui::Spacing();
      sectionHeader("Типографика и плотность", pal, fonts);
      ui::Spacing();
      if (propSlider("Масштаб UI", prefs.uiScale, 0.8f, 1.5f, "%.2fx", pal,
                     fonts, 1.f, "Глобальный масштаб интерфейса", true, 136.f))
        themeChanged = changed = true;
      if (propSlider("Шрифт UI", prefs.fontSize, 12.f, 20.f, "%.0f px", pal,
                     fonts, 15.f, nullptr, true, 136.f))
        fontChanged = changed = true;
      if (propSlider("Моноширинный", prefs.monoFontSize, 11.f, 18.f, "%.0f px",
                     pal, fonts, 13.5f, nullptr, true, 136.f))
        fontChanged = changed = true;
      if (propCheckbox("Компактные отступы", prefs.compactDensity,
                       "Меньше пустого пространства (удобно на 1600×900)", 136.f))
        themeChanged = changed = true;

      ui::Spacing();
      ui::Separator();
      ui::Spacing();
      if (ui::Button("Восстановить стандартную раскладку панелей"))
        if (cb.resetLayout)
          cb.resetLayout();
      ui::EndTabItem();
    }

    // ── Камера и вьюпорт ──
    if (ui::BeginTabItem("Камера и сцена")) {
      ui::Spacing();
      sectionHeader("Навигация", pal, fonts);
      ui::Spacing();
      changed |= propSlider("Скорость полёта", prefs.cameraSpeed, 1.f, 50.f,
                            "%.1f м/с", pal, fonts, 6.f, nullptr, true, 150.f);
      changed |= propSlider("Чувств. мыши", prefs.cameraSensitivity, 0.04f,
                            0.6f, "%.2f", pal, fonts, 0.16f, nullptr, true,
                            150.f);

      ui::Spacing();
      ui::Separator();
      ui::Spacing();
      sectionHeader("Сетка и помощники", pal, fonts);
      ui::Spacing();
      changed |= propCheckbox("Показывать сетку", prefs.showGrid, nullptr, 150.f);
      changed |= propCheckbox("Контур выделения", prefs.showBoundingBox, nullptr, 150.f);
      changed |= propCheckbox("Коллайдеры и триггеры", prefs.showColliders, nullptr, 150.f);
      changed |= propCheckbox("Иконки источников света", prefs.showLightGizmos, nullptr, 150.f);
      changed |= propCheckbox("Куб ориентации", prefs.showOrientationCube, nullptr, 150.f);
      changed |= propSlider("Шаг перемещения", prefs.snapMove, 0.05f, 10.f,
                            "%.2f м", pal, fonts, 0.5f, nullptr, true, 150.f);
      changed |= propSlider("Шаг поворота", prefs.snapRotate, 1.f, 90.f,
                            "%.0f°", pal, fonts, 15.f, nullptr, true, 150.f);
      changed |= propSlider("Шаг масштаба", prefs.snapScale, 0.01f, 2.f,
                            "%.2f", pal, fonts, 0.1f, nullptr, true, 150.f);
      ui::EndTabItem();
    }

    // ── Производительность и файлы ──
    if (ui::BeginTabItem("Система")) {
      ui::Spacing();
      sectionHeader("Производительность", pal, fonts);
      ui::Spacing();
      if (propCheckbox("VSync редактора", prefs.vsync, nullptr, 175.f)) {
        changed = true;
        if (cb.setVsync)
          cb.setVsync(prefs.vsync);
      }
      if (!prefs.vsync) {
        const auto lbl =
            prefs.fpsLimit ? std::to_string(prefs.fpsLimit) : std::string("Выкл.");
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Лимит FPS редактора");
        ui::SameLine(175.f);
        ui::SetNextItemWidth(120.f);
        if (ui::BeginCombo("##efps", lbl.c_str())) {
          for (int l : {60, 90, 120, 144, 180, 240, 360, 0}) {
            if (ui::Selectable(l ? std::to_string(l).c_str() : "Выкл.",
                               prefs.fpsLimit == l)) {
              prefs.fpsLimit = l;
              changed = true;
            }
          }
          ui::EndCombo();
        }
      }
      {
        const auto blbl = std::to_string(prefs.bgFpsLimit);
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Лимит FPS в фоне");
        ui::SameLine(175.f);
        ui::SetNextItemWidth(120.f);
        if (ui::BeginCombo("##bfps", blbl.c_str())) {
          for (int l : {10, 15, 20, 30, 60}) {
            if (ui::Selectable(std::to_string(l).c_str(),
                               prefs.bgFpsLimit == l)) {
              prefs.bgFpsLimit = l;
              changed = true;
            }
          }
          ui::EndCombo();
        }
      }

      ui::Spacing();
      ui::Separator();
      ui::Spacing();
      sectionHeader("Проекты и скрипты", pal, fonts);
      ui::Spacing();
      if (ui::SliderInt("Автосохранение, сек.", &prefs.autosaveInterval, 0, 600))
        changed = true;
      changed |= propCheckbox("Открывать последний проект",
                              prefs.restoreLastProject,
                              "Автоматически загружать последний проект при запуске",
                              175.f);
      changed |= propCheckbox(
          "Полный доступ Lua", prefs.allowUnsafeLua,
          "Снимает песочницу: открывает os, io, package, debug, load, dofile, "
          "loadfile и убирает лимит инструкций. Применяется с запуска Play (F5).",
          175.f);
      if (prefs.allowUnsafeLua) {
        if (fonts.small)
          ui::PushFont(fonts.small);
        ui::PushTextWrapPos(0.f);
        ui::TextColored(pal.warning,
                        "Внимание: песочница Lua отключена — скрипты могут "
                        "выполнять системные команды и читать/менять файлы.");
        ui::PopTextWrapPos();
        if (fonts.small)
          ui::PopFont();
      }

      char edBuf[512]{};
      snprintf(edBuf, sizeof(edBuf), "%s", prefs.externalEditor.c_str());
      ui::AlignTextToFramePadding();
      ui::TextColored(pal.textMuted, "Внешний редактор");
      ui::SameLine(175.f);
      ui::SetNextItemWidth(-1.f);
      if (ui::InputTextWithHint("##exted", "Авто (VS Code / Notepad++ / система)",
                                edBuf, sizeof(edBuf))) {
        prefs.externalEditor = edBuf;
        changed = true;
      }
      if (fonts.small)
        ui::PushFont(fonts.small);
      ui::TextColored(pal.textDim, "Файл настроек редактора: %s",
                      utf(editorPrefsPath()).c_str());
      if (fonts.small)
        ui::PopFont();
      ui::EndTabItem();
    }

    // ── Горячие клавиши ──
    if (ui::BeginTabItem("Клавиши")) {
      ui::Spacing();
      if (ui::BeginTable("##keys", 2,
                         ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ui::TableSetupColumn("Действие", ImGuiTableColumnFlags_WidthStretch);
        ui::TableSetupColumn("Комбинация", ImGuiTableColumnFlags_WidthFixed, 160.f);
        ui::TableHeadersRow();
        static constexpr const char *kBindings[][2] = {
            {"Полёт камеры", "ПКМ + WASD / QE + Shift"},
            {"Перемещение / Поворот / Масштаб", "W / E / R"},
            {"Фокус на выбранном объекте", "F"},
            {"Сбросить камеру", "Home"},
            {"Сетка сцены", "G"},
            {"Переименовать в иерархии", "F2"},
            {"Дублировать объект", "Ctrl + D"},
            {"Удалить объект", "Delete"},
            {"Отменить / Повторить", "Ctrl + Z / Ctrl + Y"},
            {"Сохранить / Сохранить как", "Ctrl + S / Ctrl + Shift + S"},
            {"Сборка игры", "Ctrl + B"},
            {"Запуск / Остановка Play Mode", "F5"},
            {"Поиск ресурсов", "Ctrl + P"},
            {"Палитра команд", "Ctrl + Shift + P"},
            {"Развернуть / свернуть вьюпорт", "Shift + Space"},
            {"Открыть консоль", "`"},
        };
        for (const auto &row : kBindings) {
          ui::TableNextRow();
          ui::TableSetColumnIndex(0);
          ui::TextUnformatted(row[0]);
          ui::TableSetColumnIndex(1);
          if (fonts.monoSmall)
            ui::PushFont(fonts.monoSmall);
          ui::TextColored(pal.accent, "%s", row[1]);
          if (fonts.monoSmall)
            ui::PopFont();
        }
        ui::EndTable();
      }
      ui::EndTabItem();
    }
    ui::EndTabBar();
  }

  if (themeChanged && cb.applyThemeAndScale)
    cb.applyThemeAndScale();
  if (fontChanged && cb.reloadFonts)
    cb.reloadFonts();
  if (changed && cb.savePrefs)
    cb.savePrefs();

  ui::End();
}

} // namespace fr
