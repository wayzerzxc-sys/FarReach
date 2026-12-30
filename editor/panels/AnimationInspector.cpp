#include "AnimationInspector.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>
#include <cstdio>

namespace fr {
namespace ui = ImGui;

namespace {

bool boneCombo(const char *label, std::string &value, const Rig *rig,
               const char *emptyLabel = "(Авто / не задано)") {
  bool changed = false;
  ui::SetNextItemWidth(-1.f);
  const char *preview = value.empty() ? emptyLabel : value.c_str();
  if (ui::BeginCombo(label, preview)) {
    if (ui::Selectable(emptyLabel, value.empty())) {
      value.clear();
      changed = true;
    }
    if (rig) {
      for (const auto &n : rig->nodes) {
        if (n.name.empty())
          continue;
        bool sel = (value == n.name);
        if (ui::Selectable(n.name.c_str(), sel)) {
          value = n.name;
          changed = true;
        }
        if (sel)
          ui::SetItemDefaultFocus();
      }
    }
    ui::EndCombo();
  }
  return changed;
}

const char *ikTypeName(IKChainType t) {
  switch (t) {
  case IKChainType::TwoBone:
    return "Two-Bone IK";
  case IKChainType::Fabrik:
    return "FABRIK";
  case IKChainType::LookAt:
    return "Look-At IK";
  case IKChainType::Hand:
    return "Hand IK";
  }
  return "IK";
}

} // namespace

void drawAnimationConfigInspector(
    AnimationInspectorState &st, Object &o, int objIdx, const Rig *rig,
    UndoHistory &undo, const ThemePalette &pal, const EditorFonts &fonts,
    const std::function<void()> &markDirty, double now, int &outGizmoIkIndex) {
  auto &ac = o.animConfig;
  auto commit = [&](const std::string &label, auto &&fn) {
    Object before = o;
    fn();
    undo.recordModify(before, o, objIdx, label, "", now);
    if (markDirty)
      markDirty();
  };

  // ── 1. Root Motion ──
  if (ui::CollapsingHeader("Root Motion")) {
    ui::PushID("rm");
    bool en = ac.rootMotion.enabled;
    if (ui::Checkbox("Включить Root Motion", &en))
      commit("Root Motion включение", [&] {
        ac.rootMotion.enabled = en;
        if (en && ac.rootMotion.mode == RootMotionMode::Disabled)
          ac.rootMotion.mode = (o.body == Body::Character)
                                   ? RootMotionMode::ApplyToCharacter
                                   : RootMotionMode::ApplyToTransform;
      });
    int mode = int(ac.rootMotion.mode);
    static const char *kModes =
        "Выключен (Disabled)\0Только извлечение (Lua)\0К Transform\0Через Jolt Character\0";
    if (ui::Combo("Режим", &mode, kModes))
      commit("Режим Root Motion",
             [&] { ac.rootMotion.mode = RootMotionMode(mode); });

    ui::TextColored(pal.textMuted, "Корневая кость");
    std::string b = ac.rootMotion.boneName;
    if (boneCombo("##rmbone", b, rig, "(Автоопределение)"))
      commit("Корневая кость", [&] { ac.rootMotion.boneName = b; });

    bool ex = ac.rootMotion.extractX, ey = ac.rootMotion.extractY,
         ez = ac.rootMotion.extractZ, er = ac.rootMotion.extractRotation;
    if (ui::Checkbox("X", &ex))
      commit("Root Motion X", [&] { ac.rootMotion.extractX = ex; });
    ui::SameLine();
    if (ui::Checkbox("Y", &ey))
      commit("Root Motion Y", [&] { ac.rootMotion.extractY = ey; });
    ui::SameLine();
    if (ui::Checkbox("Z", &ez))
      commit("Root Motion Z", [&] { ac.rootMotion.extractZ = ez; });
    ui::SameLine();
    if (ui::Checkbox("Поворот", &er))
      commit("Root Motion поворот", [&] { ac.rootMotion.extractRotation = er; });

    float w = ac.rootMotion.weight;
    if (ui::SliderFloat("Вес", &w, 0.f, 1.f, "%.2f"))
      ac.rootMotion.weight = w;
    if (ui::IsItemDeactivatedAfterEdit() && markDirty)
      markDirty();
    ui::PopID();
  }

  // ── 2. Humanoid Bone Mapping ──
  if (ui::CollapsingHeader("Humanoid Bone Mapping")) {
    ui::PushID("bm");
    if (rig && ui::Button("Автосопоставление костей"))
      commit("Автосопоставление костей",
             [&] { ac.boneMapping.autoMap(*rig, true); });
    ui::Spacing();
    for (int i = 0; i < int(HumanoidBone::Count); ++i) {
      auto hb = HumanoidBone(i);
      ui::PushID(i);
      ui::AlignTextToFramePadding();
      ui::TextColored(pal.textMuted, "%s", humanoidBoneLabel(hb));
      ui::SameLine(118.f);
      std::string cur = ac.boneMapping.get(hb);
      if (boneCombo("##bmap", cur, rig, "—"))
        commit("Назначение кости", [&] { ac.boneMapping.set(hb, cur); });
      ui::PopID();
    }
    ui::PopID();
  }

  // ── 3. IK Constraints ──
  if (ui::CollapsingHeader("Inverse Kinematics (IK)")) {
    ui::PushID("ik");
    auto addChain = [&](IKChainType type, const char *defId) {
      commit("Добавление IK", [&] {
        IKConstraintDesc d;
        d.type = type;
        d.id = std::string(defId) + "_" +
               std::to_string(ac.ikConstraints.size() + 1);
        d.targetPos = o.pos + glm::dvec3(0.0, 1.2, 0.4);
        if (type == IKChainType::LookAt && rig) {
          int neck = ac.boneMapping.resolve(*rig, HumanoidBone::Neck);
          int head = ac.boneMapping.resolve(*rig, HumanoidBone::Head);
          if (neck >= 0)
            d.bones.push_back(rig->nodes[size_t(neck)].name);
          if (head >= 0)
            d.bones.push_back(rig->nodes[size_t(head)].name);
        } else if ((type == IKChainType::TwoBone || type == IKChainType::Hand) &&
                   rig) {
          int r = ac.boneMapping.resolve(*rig, HumanoidBone::RightUpperArm);
          int m = ac.boneMapping.resolve(*rig, HumanoidBone::RightLowerArm);
          int t = ac.boneMapping.resolve(*rig, HumanoidBone::RightHand);
          if (r >= 0)
            d.rootBone = rig->nodes[size_t(r)].name;
          if (m >= 0)
            d.midBone = rig->nodes[size_t(m)].name;
          if (t >= 0)
            d.tipBone = rig->nodes[size_t(t)].name;
        }
        ac.ikConstraints.push_back(std::move(d));
        st.selectedIkIndex = int(ac.ikConstraints.size()) - 1;
        outGizmoIkIndex = st.selectedIkIndex;
      });
    };

    if (ui::Button("+ Two-Bone"))
      addChain(IKChainType::TwoBone, "two_bone");
    ui::SameLine(0, 4);
    if (ui::Button("+ Hand"))
      addChain(IKChainType::Hand, "hand");
    ui::SameLine(0, 4);
    if (ui::Button("+ FABRIK"))
      addChain(IKChainType::Fabrik, "fabrik");
    ui::SameLine(0, 4);
    if (ui::Button("+ Look-At"))
      addChain(IKChainType::LookAt, "look_at");

    int removeIdx = -1;
    for (int i = 0; i < int(ac.ikConstraints.size()); ++i) {
      auto &c = ac.ikConstraints[size_t(i)];
      ui::PushID(i);
      ui::Separator();
      bool en = c.enabled;
      if (ui::Checkbox("##iken", &en))
        commit("IK активность", [&] { c.enabled = en; });
      ui::SameLine();
      bool isGizmo = (outGizmoIkIndex == i);
      std::string header =
          c.id + "  [" + ikTypeName(c.type) + (isGizmo ? " · Gizmo]" : "]");
      bool open = ui::TreeNodeEx(header.c_str(),
                                 ImGuiTreeNodeFlags_DefaultOpen |
                                     ImGuiTreeNodeFlags_SpanAvailWidth);
      if (open) {
        char idBuf[96]{};
        snprintf(idBuf, sizeof(idBuf), "%s", c.id.c_str());
        if (ui::InputText("ID", idBuf, sizeof(idBuf)))
          c.id = idBuf;
        if (ui::IsItemDeactivatedAfterEdit() && markDirty)
          markDirty();

        ui::SliderFloat("Вес", &c.weight, 0.f, 1.f, "%.2f");
        if (ui::IsItemDeactivatedAfterEdit() && markDirty)
          markDirty();
        ui::DragFloat("Сглаживание", &c.smoothSpeed, 0.25f, 0.f, 60.f, "%.1f");
        if (ui::IsItemDeactivatedAfterEdit() && markDirty)
          markDirty();

        int sp = int(c.space);
        if (ui::Combo("Координаты", &sp, "Мировые (World)\0Локальные (Local)\0"))
          commit("Пространство IK", [&] { c.space = IKSpace(sp); });

        double tpos[3] = {c.targetPos.x, c.targetPos.y, c.targetPos.z};
        if (ui::DragScalarN("Цель", ImGuiDataType_Double, tpos, 3, 0.02f, nullptr,
                            nullptr, "%.2f")) {
          c.targetPos = {tpos[0], tpos[1], tpos[2]};
        }
        if (ui::IsItemDeactivatedAfterEdit() && markDirty)
          markDirty();

        if (ui::SmallButton(isGizmo ? "Скрыть Gizmo цели" : "Двигать цель Gizmo")) {
          st.selectedIkIndex = isGizmo ? -1 : i;
          outGizmoIkIndex = st.selectedIkIndex;
        }
        ui::SameLine();
        if (ui::SmallButton("Удалить"))
          removeIdx = i;

        if (c.type == IKChainType::TwoBone || c.type == IKChainType::Hand) {
          std::string rb = c.rootBone, mb = c.midBone, tb = c.tipBone;
          if (boneCombo("Root кость", rb, rig, "—"))
            commit("IK Root", [&] { c.rootBone = rb; });
          if (boneCombo("Mid кость", mb, rig, "—"))
            commit("IK Mid", [&] { c.midBone = mb; });
          if (boneCombo("Tip кость", tb, rig, "—"))
            commit("IK Tip", [&] { c.tipBone = tb; });
          ui::DragFloat3("Pole вектор", &c.poleVector.x, 0.02f, -10.f, 10.f, "%.2f");
          ui::Checkbox("Растягивание", &c.allowStretch);
          if (c.allowStretch)
            ui::DragFloat("Макс. растяж.", &c.maxStretch, 0.01f, 1.f, 2.f, "%.2f");
          ui::Checkbox("Поворот цели", &c.useTargetRotation);
          if (c.useTargetRotation)
            ui::DragFloat3("Углы цели", &c.targetRotDeg.x, 0.5f, -180.f, 180.f, "%.1f°");
        } else if (c.type == IKChainType::Fabrik) {
          ui::DragFloat("Точность", &c.tolerance, 0.001f, 0.0005f, 0.2f, "%.4f");
          ui::DragInt("Итерации", &c.maxIterations, 1.f, 1, 64);
          if (ui::SmallButton("+ Кость в цепочку"))
            commit("Добавить кость FABRIK", [&] { c.bones.emplace_back(); });
          for (int bi = 0; bi < int(c.bones.size()); ++bi) {
            ui::PushID(bi);
            std::string bn = c.bones[size_t(bi)];
            if (boneCombo("Кость", bn, rig, "—"))
              commit("Кость FABRIK", [&] { c.bones[size_t(bi)] = bn; });
            ui::PopID();
          }
        } else if (c.type == IKChainType::LookAt) {
          ui::SliderFloat("Макс. Yaw", &c.maxYawDeg, 0.f, 180.f, "%.0f°");
          ui::SliderFloat("Макс. Pitch", &c.maxPitchDeg, 0.f, 89.f, "%.0f°");
          ui::DragFloat3("Ось вперёд", &c.localForward.x, 0.05f, -1.f, 1.f, "%.2f");
          ui::DragFloat3("Ось вверх", &c.localUp.x, 0.05f, -1.f, 1.f, "%.2f");
          if (ui::SmallButton("+ Кость взгляда"))
            commit("Добавить кость Look-At", [&] { c.bones.emplace_back(); });
          for (int bi = 0; bi < int(c.bones.size()); ++bi) {
            ui::PushID(bi);
            std::string bn = c.bones[size_t(bi)];
            if (boneCombo("Кость", bn, rig, "—"))
              commit("Кость Look-At", [&] { c.bones[size_t(bi)] = bn; });
            ui::PopID();
          }
        }
        ui::TreePop();
      }
      ui::PopID();
    }
    if (removeIdx >= 0) {
      commit("Удаление IK", [&] {
        ac.ikConstraints.erase(ac.ikConstraints.begin() + removeIdx);
        if (outGizmoIkIndex == removeIdx)
          outGizmoIkIndex = -1;
        else if (outGizmoIkIndex > removeIdx)
          --outGizmoIkIndex;
      });
    }
    ui::PopID();
  }

  // ── 4. Foot Placement IK ──
  if (ui::CollapsingHeader("Foot Placement IK")) {
    ui::PushID("fp");
    auto &fp = ac.footPlacement;
    bool en = fp.enabled;
    if (ui::Checkbox("Включить Foot Placement", &en))
      commit("Foot Placement включение", [&] { fp.enabled = en; });
    std::string pel = fp.pelvisBone;
    if (boneCombo("Таз (Pelvis)", pel, rig, "(Из Bone Mapping)"))
      commit("Foot Placement Pelvis", [&] { fp.pelvisBone = pel; });
    ui::SliderFloat("Вес", &fp.weight, 0.f, 1.f, "%.2f");
    ui::DragFloat("Длина луча", &fp.rayLength, 0.02f, 0.1f, 5.f, "%.2f м");
    ui::DragFloat("Смещение стопы", &fp.footOffset, 0.005f, -0.5f, 0.5f, "%.3f м");
    ui::DragFloat("Сглаживание", &fp.smoothing, 0.25f, 0.f, 40.f, "%.1f");
    ui::DragFloat("Макс. опуск. таза", &fp.maxPelvisDrop, 0.01f, 0.f, 1.5f, "%.2f м");
    ui::Checkbox("Foot Locking", &fp.footLocking);
    if (fp.footLocking)
      ui::DragFloat("Дист. срыва", &fp.lockBreakDistance, 0.01f, 0.05f, 2.f, "%.2f м");
    if (ui::IsItemDeactivatedAfterEdit() && markDirty)
      markDirty();
    ui::PopID();
  }

  // ── 5. Sockets ──
  if (ui::CollapsingHeader("Сокеты (Sockets)")) {
    ui::PushID("sock");
    ui::InputTextWithHint("##newsock", "Имя сокета...", st.newSocketName,
                          sizeof(st.newSocketName));
    ui::SameLine();
    if (ui::Button("Добавить") && st.newSocketName[0]) {
      commit("Добавить сокет", [&] {
        SocketConfig s;
        s.name = st.newSocketName;
        if (rig && !rig->nodes.empty())
          s.boneName = rig->nodes.front().name;
        ac.sockets.push_back(std::move(s));
        st.newSocketName[0] = 0;
      });
    }
    int rmSock = -1;
    for (int i = 0; i < int(ac.sockets.size()); ++i) {
      auto &s = ac.sockets[size_t(i)];
      ui::PushID(i);
      ui::Separator();
      ui::TextColored(pal.accent, "%s", s.name.c_str());
      ui::SameLine();
      if (ui::SmallButton("Удалить"))
        rmSock = i;
      std::string bn = s.boneName;
      if (boneCombo("Кость", bn, rig, "—"))
        commit("Кость сокета", [&] { s.boneName = bn; });
      ui::DragFloat3("Смещение", &s.localOffset.x, 0.01f, -10.f, 10.f, "%.3f");
      ui::DragFloat3("Поворот", &s.localRotationDeg.x, 0.5f, -180.f, 180.f, "%.1f°");
      ui::PopID();
    }
    if (rmSock >= 0)
      commit("Удалить сокет",
             [&] { ac.sockets.erase(ac.sockets.begin() + rmSock); });
    ui::PopID();
  }

  // ── 6. Animation Events ──
  if (ui::CollapsingHeader("События анимаций")) {
    ui::PushID("ev");
    ui::InputTextWithHint("##newev", "Имя события...", st.newEventName,
                          sizeof(st.newEventName));
    ui::DragFloat("Время (с)", &st.newEventTime, 0.01f, 0.f, 60.f, "%.2f");
    if (ui::Button("Добавить событие") && st.newEventName[0]) {
      commit("Добавить событие анимации", [&] {
        ac.events.push_back(
            {o.animation.current.clip, st.newEventTime, st.newEventName, {}});
        st.newEventName[0] = 0;
      });
    }
    int rmEv = -1;
    for (int i = 0; i < int(ac.events.size()); ++i) {
      auto &ev = ac.events[size_t(i)];
      ui::PushID(i);
      ui::Text("%s @ %.2fs [%s]", ev.name.c_str(), ev.time, ev.clip.c_str());
      ui::SameLine();
      if (ui::SmallButton("X"))
        rmEv = i;
      ui::PopID();
    }
    if (rmEv >= 0)
      commit("Удалить событие",
             [&] { ac.events.erase(ac.events.begin() + rmEv); });
    ui::PopID();
  }
  (void)fonts;
}

} // namespace fr
