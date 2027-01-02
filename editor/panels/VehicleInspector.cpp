#include "VehicleInspector.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fr {
namespace ui = ImGui;

void drawVehicleInspector(Object &o, int idx, UndoHistory &undo, bool playing,
                          const Game *liveGame, const ThemePalette &pal,
                          const EditorFonts &fonts,
                          const VehicleInspectorCallbacks &cb, double now) {
  Vehicle v{};
  if (!readVehicle(o, v))
    return;

  bool removeReq = false;
  if (!ui::CollapsingHeader("Vehicle (Транспорт)",
                            ImGuiTreeNodeFlags_DefaultOpen))
    return;

  ui::PushID("VehicleInspector");

  if (playing && liveGame) {
    entt::entity live = liveGame->findByGuid(o.guid);
    if (live != entt::null) {
      VehicleTelemetry tel = liveGame->vehicleTelemetry(live);
      if (tel.active) {
        ui::EndDisabled();
        if (fonts.monoSmall)
          ui::PushFont(fonts.monoSmall);
        const char *gearStr = tel.gear < 0 ? "R" : (tel.gear == 0 ? "N" : nullptr);
        char gearBuf[8]{};
        if (!gearStr) {
          std::snprintf(gearBuf, sizeof(gearBuf), "%d", tel.gear);
          gearStr = gearBuf;
        }
        ui::TextColored(pal.accent, "%.1f км/ч  |  КПП: %s  |  Колёс: %d/%zu",
                        tel.speedKmh, gearStr, tel.groundedWheels,
                        tel.wheels.size());
        float rpmFrac = std::clamp(
            (tel.rpm - v.minRpm) / std::max(100.f, v.maxRpm - v.minRpm), 0.f, 1.f);
        char rpmLbl[32]{};
        std::snprintf(rpmLbl, sizeof(rpmLbl), "%.0f RPM", tel.rpm);
        ui::ProgressBar(rpmFrac, {-1.f, 16.f}, rpmLbl);
        if (fonts.monoSmall)
          ui::PopFont();
        ui::Separator();
        ui::BeginDisabled(true);
      }
    }
  }

  Object before = o;
  bool changed = false;

  if (ui::Checkbox("Включено##veh", &v.enabled))
    changed = true;
  ui::SameLine();
  if (ui::SmallButton("Удалить##veh"))
    removeReq = true;

  ui::SeparatorText("Управление и камера");
  changed |= ui::Checkbox("Управление игроком (WASD + Space)", &v.playerControlled);
  if (v.playerControlled) {
    changed |= ui::Checkbox("Автокамера преследования", &v.autoCamera);
    if (v.autoCamera) {
      changed |= ui::DragFloat("Дистанция камеры", &v.cameraDistance, 0.1f, 0.5f, 50.f, "%.1f м");
      changed |= ui::DragFloat("Высота камеры", &v.cameraHeight, 0.05f, 0.1f, 25.f, "%.2f м");
    }
  }

  ui::SeparatorText("Корпус и физика");
  if (ui::DragFloat3("Размер корпуса (м)", &v.chassisSize.x, 0.02f, 0.05f, 30.f, "%.2f")) {
    v.chassisSize = glm::max(v.chassisSize, glm::vec3(0.05f));
    changed = true;
  }
  changed |= ui::DragFloat3("Смещение корпуса (м)", &v.chassisOffset.x, 0.02f, -10.f, 10.f, "%.2f");
  changed |= ui::DragFloat3("Центр масс COM (м)", &v.centerOfMassOffset.x, 0.02f, -5.f, 5.f, "%.2f");
  changed |= ui::DragFloat("Масса (кг)", &v.mass, 2.f, 1.f, 100000.f, "%.1f");
  {
    ui::AlignTextToFramePadding();
    ui::TextColored(pal.textMuted, "Ось вперёд");
    ui::SameLine();
    auto fwdBtn = [&](const char *lbl, glm::vec3 dir) {
      bool active = glm::dot(glm::normalize(v.forward), dir) > 0.9f;
      if (active)
        ui::PushStyleColor(ImGuiCol_Button, pal.accentSoft);
      if (ui::SmallButton(lbl)) {
        bool flipZ = (v.forward.z * dir.z < -0.5f);
        v.forward = dir;
        if (flipZ) {
          for (auto &w : v.wheels)
            w.position.z = -w.position.z;
          v.centerOfMassOffset.z = -v.centerOfMassOffset.z;
        }
        changed = true;
      }
      if (active)
        ui::PopStyleColor();
    };
    fwdBtn("+Z", {0.f, 0.f, 1.f});
    ui::SameLine(0, 4);
    fwdBtn("-Z", {0.f, 0.f, -1.f});
    ui::SameLine(0, 4);
    fwdBtn("+X", {1.f, 0.f, 0.f});
    ui::SameLine(0, 4);
    fwdBtn("-X", {-1.f, 0.f, 0.f});
  }
  changed |= ui::SliderFloat("Стабилизация крена", &v.maxPitchRollAngle, 2.f, 180.f, "%.0f°");
  changed |= ui::DragFloat("Линейн. демпфер", &v.linearDamping, 0.01f, 0.f, 10.f, "%.3f");
  changed |= ui::DragFloat("Угловой демпфер", &v.angularDamping, 0.01f, 0.f, 10.f, "%.3f");

  ui::SeparatorText("Двигатель и трансмиссия");
  changed |= ui::DragFloat("Момент (Н·м)", &v.maxTorque, 5.f, 1.f, 20000.f, "%.0f");
  changed |= ui::DragFloat("Мин. RPM", &v.minRpm, 50.f, 100.f, 5000.f, "%.0f");
  changed |= ui::DragFloat("Макс. RPM", &v.maxRpm, 100.f, 500.f, 25000.f, "%.0f");
  if (v.maxRpm <= v.minRpm + 100.f)
    v.maxRpm = v.minRpm + 500.f;
  changed |= ui::Checkbox("Автоматическая КПП", &v.automaticTransmission);
  if (v.automaticTransmission) {
    changed |= ui::DragFloat("Перекл. вверх RPM", &v.shiftUpRpm, 100.f, 300.f, 24000.f, "%.0f");
    changed |= ui::DragFloat("Перекл. вниз RPM", &v.shiftDownRpm, 100.f, 100.f, 20000.f, "%.0f");
  }
  changed |= ui::DragFloat("Главная пара", &v.differentialRatio, 0.05f, 0.1f, 25.f, "%.2f");

  ui::SeparatorText("Тормоза, руль и стабилизация");
  changed |= ui::DragFloat("Тормоз (Н·м)", &v.maxBrakeTorque, 25.f, 0.f, 50000.f, "%.0f");
  changed |= ui::DragFloat("Ручник (Н·м)", &v.maxHandBrakeTorque, 25.f, 0.f, 50000.f, "%.0f");
  changed |= ui::DragFloat("Anti-Roll (Н/м)", &v.antiRollStiffness, 50.f, 0.f, 50000.f, "%.0f");
  changed |= ui::SliderFloat("Скорость руля", &v.steeringSpeed, 0.5f, 30.f, "%.1f");
  changed |= ui::SliderFloat("Руль на скорости", &v.steeringHighSpeedFactor, 0.05f, 1.f, "%.2f");
  changed |= ui::DragFloat("Поворот на месте (Н·м)", &v.yawTorque, 5.f, 0.f, 50000.f, "%.0f");

  ui::SeparatorText("Колёса (1–16)");
  if (v.wheels.size() < 16 && ui::SmallButton("+ Добавить колесо")) {
    VehicleWheel nw = v.wheels.empty() ? VehicleWheel{} : v.wheels.back();
    v.wheels.push_back(nw);
    changed = true;
  }

  int eraseWheel = -1;
  for (size_t i = 0; i < v.wheels.size(); ++i) {
    auto &w = v.wheels[i];
    ui::PushID(int(i));
    char hdr[64]{};
    std::snprintf(hdr, sizeof(hdr), "Колесо #%zu (%.2f, %.2f, %.2f)###wh%zu",
                  i + 1, w.position.x, w.position.y, w.position.z, i);
    if (ui::TreeNode(hdr)) {
      changed |= ui::DragFloat3("Точка крепления", &w.position.x, 0.02f, -15.f, 15.f, "%.2f");
      changed |= ui::DragFloat("Радиус (м)", &w.radius, 0.01f, 0.03f, 5.f, "%.2f");
      changed |= ui::DragFloat("Ширина (м)", &w.width, 0.01f, 0.01f, 3.f, "%.2f");
      changed |= ui::DragFloat("Подвеска Min", &w.suspensionMin, 0.01f, 0.005f, 3.f, "%.3f");
      changed |= ui::DragFloat("Подвеска Max", &w.suspensionMax, 0.01f, 0.01f, 4.f, "%.3f");
      if (w.suspensionMax <= w.suspensionMin + 0.005f)
        w.suspensionMax = w.suspensionMin + 0.02f;
      changed |= ui::DragFloat("Жёсткость (Гц)", &w.suspensionFrequency, 0.05f, 0.2f, 20.f, "%.2f");
      changed |= ui::DragFloat("Демпфирование", &w.suspensionDamping, 0.02f, 0.05f, 4.f, "%.2f");
      changed |= ui::SliderFloat("Угол поворота", &w.maxSteerAngle, 0.f, 80.f, "%.0f°");
      changed |= ui::Checkbox("Ведущее", &w.driven);
      ui::SameLine(0, 12);
      changed |= ui::Checkbox("Ручник", &w.handBrake);
      changed |= ui::DragFloat("Сцепление прод.", &w.frictionLongitudinal, 0.02f, 0.05f, 5.f, "%.2f");
      changed |= ui::DragFloat("Сцепление попер.", &w.frictionLateral, 0.02f, 0.05f, 5.f, "%.2f");
      char visBuf[128]{};
      std::snprintf(visBuf, sizeof(visBuf), "%s", w.visualEntity.c_str());
      if (ui::InputTextWithHint("Меш колеса", "Имя или GUID объекта", visBuf, sizeof(visBuf))) {
        w.visualEntity = visBuf;
        changed = true;
      }
      changed |= ui::DragFloat3("Поворот меша (°)", &w.visualRotationOffset.x, 1.f, -180.f, 180.f, "%.0f");
      if (v.wheels.size() > 1 && ui::SmallButton("Удалить колесо"))
        eraseWheel = int(i);
      ui::TreePop();
    }
    ui::PopID();
  }
  if (eraseWheel >= 0 && eraseWheel < int(v.wheels.size())) {
    v.wheels.erase(v.wheels.begin() + eraseWheel);
    changed = true;
  }

  if (removeReq) {
    removeVehicle(o);
    undo.recordModify(before, o, idx, "Remove Vehicle", "Vehicle", now);
    if (cb.markDirty)
      cb.markDirty();
  } else if (changed) {
    writeVehicle(o, v);
    undo.recordModify(before, o, idx, "Edit Vehicle", "Vehicle", now);
    if (cb.markDirty)
      cb.markDirty();
  }
  ui::PopID();
}

} // namespace fr
