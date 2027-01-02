#include "InspectorPanel.hpp"
#include "MaterialInspector.hpp"
#include "WaterInspector.hpp"
#include "FluidInspector.hpp"
#include "ParticleInspector.hpp"
#include "VehicleInspector.hpp"
#include "../ui/Dockspace.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <Reflection.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace fr {
namespace ui = ImGui;
namespace {

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool matchSearch(const std::string &queryLow, const char *label) {
  if (queryLow.empty())
    return true;
  return lowerStr(label).find(queryLow) != std::string::npos;
}

} // namespace

void drawInspectorPanel(InspectorState &state, Project &doc,
                        SelectionState &sel, UndoHistory &undo, bool playing,
                        const Game *liveGame, const EditorPrefs &prefs,
                        const ThemePalette &pal, const EditorFonts &fonts,
                        const InspectorCallbacks &cb, bool *open, double now,
                        int *selectedIkIndex) {
  if (!open || !*open)
    return;
  ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8.f, 8.f});
  if (!ui::Begin(PanelIds::Inspector, open)) {
    ui::End();
    ui::PopStyleVar();
    return;
  }

  int idx = sel.inspectorIndex(doc.objects);

  // Header toolbar: Pin + Property search
  bool pinned = sel.inspectorPinned;
  if (iconButton("pin", Icon::Pin, 23.f,
                 toU32(pinned ? pal.accent : pal.textMuted), pinned,
                 pinned ? "Открепить инспектор"
                        : "Закрепить инспектор на текущем объекте")) {
    if (!pinned && idx >= 0 && idx < int(doc.objects.size())) {
      sel.inspectorPinned = true;
      sel.pinnedGuid = doc.objects[idx].guid;
    } else {
      sel.inspectorPinned = false;
      sel.pinnedGuid.clear();
    }
  }
  ui::SameLine(0, 6);
  searchBox("##psearch", state.propSearch, sizeof(state.propSearch),
            "Поиск свойств...", pal);
  ui::Separator();

  if (idx < 0 || idx >= int(doc.objects.size())) {
    ImVec2 avail = ui::GetContentRegionAvail();
    ImVec2 p = ui::GetCursorScreenPos();
    ImVec2 c{p.x + avail.x * 0.5f,
             p.y + std::clamp(avail.y * 0.35f, 44.f, 120.f)};
    ui::GetWindowDrawList()->AddCircleFilled(c, 24.f, toU32(pal.bgSurface));
    drawIcon(ui::GetWindowDrawList(), Icon::Cube, c, 24.f, toU32(pal.textDim),
             1.4f);
    const char *msg = "Выберите объект в иерархии";
    ImVec2 ts = ui::CalcTextSize(msg);
    ui::SetCursorScreenPos({c.x - ts.x * 0.5f, c.y + 32.f});
    ui::TextColored(pal.textMuted, "%s", msg);
    if (fonts.small)
      ui::PushFont(fonts.small);
    const char *sub = "Настройки неба и света — во вкладке «Окружение»";
    ImVec2 s2 = ui::CalcTextSize(sub);
    ui::SetCursorScreenPos({c.x - s2.x * 0.5f, c.y + 52.f});
    ui::TextColored(pal.textDim, "%s", sub);
    if (fonts.small)
      ui::PopFont();
    ui::End();
    ui::PopStyleVar();
    return;
  }

  Object &o = doc.objects[idx];
  std::string q = lowerStr(state.propSearch);
  bool locked = sel.isLocked(o.guid);

  // Track edits cleanly for Undo/Redo using snapshot diff on commit.
  auto trackImmediate = [&](const std::string &label, auto &&fn) {
    Object before = o;
    fn();
    undo.recordModify(before, o, idx, label, "", now);
    if (cb.markDirty)
      cb.markDirty();
  };
  auto trackInteractive = [&](const char *mergeTag, const char *label) {
    if (ui::IsItemActivated())
      undo.beginEdit(std::string(mergeTag) + ":" + o.guid, label, doc, {idx});
    if (ui::IsItemDeactivatedAfterEdit()) {
      undo.endEdit(doc, now);
      if (cb.markDirty)
        cb.markDirty();
    }
  };

  if (ui::BeginChild("##inspscroll")) {
    // Allow dropping a .lua script anywhere inside Inspector
    if (!playing && !locked && ui::BeginDragDropTarget()) {
      if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_SCRIPT")) {
        fs::path sp = fs::u8path(static_cast<const char *>(pl->Data));
        trackImmediate("Назначение скрипта", [&] { o.script = sp; });
      }
      ui::EndDragDropTarget();
    }

    ui::BeginDisabled(playing || locked);

    // ── Object Identity Header ──
    ui::PushID(o.guid.c_str());
    bool en = o.enabled;
    if (ui::Checkbox("##objen", &en))
      trackImmediate("Активность объекта", [&] { o.enabled = en; });
    showTooltip("Включить/выключить объект в игре");
    ui::SameLine(0, 6);

    char nameBuf[256]{};
    snprintf(nameBuf, sizeof(nameBuf), "%s", o.name.c_str());
    ui::SetNextItemWidth(std::max(80.f, ui::GetContentRegionAvail().x - 56.f));
    if (ui::InputText("##objname", nameBuf, sizeof(nameBuf)))
      o.name = nameBuf;
    trackInteractive("name", "Переименование");

    ui::SameLine(0, 4);
    if (iconButton("foc", Icon::Focus, ui::GetFrameHeight(), toU32(pal.accent),
                   false, "Фокус камеры на объекте (F)"))
      if (cb.focusObject)
        cb.focusObject(idx);
    ui::SameLine(0, 2);
    if (iconButton("del", Icon::Trash, ui::GetFrameHeight(), toU32(pal.danger),
                   false, "Удалить объект (Delete)"))
      if (cb.deleteSelected)
        cb.deleteSelected();

    // Tag & Status Badges
    ui::AlignTextToFramePadding();
    ui::TextColored(pal.textMuted, "Тег");
    ui::SameLine(46.f);
    char tagBuf[100]{};
    snprintf(tagBuf, sizeof(tagBuf), "%s", o.tag.c_str());
    ui::SetNextItemWidth(locked ? std::max(90.f, ui::GetContentRegionAvail().x - 58.f) : -1.f);
    if (ui::InputTextWithHint("##tag", "Без тега", tagBuf, sizeof(tagBuf)))
      o.tag = tagBuf;
    trackInteractive("tag", "Изменение тега");
    if (locked) {
      ui::SameLine(0, 6);
      badge("LOCK", {pal.warning.x, pal.warning.y, pal.warning.z, 0.2f},
            pal.warning, fonts);
    }

    // Live runtime telemetry when in Play Mode
    if (playing && liveGame) {
      entt::entity live = liveGame->findByGuid(o.guid);
      if (live != entt::null &&
          liveGame->scene().entities.all_of<Transform>(live)) {
        const auto &tr = liveGame->scene().entities.get<Transform>(live);
        if (fonts.monoSmall)
          ui::PushFont(fonts.monoSmall);
        ui::TextColored(pal.accent, "Live: %.2f, %.2f, %.2f", tr.position.x,
                        tr.position.y, tr.position.z);
        if (o.body == Body::Character) {
          ui::SameLine(0, 10);
          badge(liveGame->grounded(live) ? "НА ЗЕМЛЕ" : "В ВОЗДУХЕ",
                pal.accentSoft, pal.accent, fonts);
        }
        if (fonts.monoSmall)
          ui::PopFont();
      }
    }

    ui::Spacing();
    ui::Separator();
    ui::Spacing();

    // ── Transform Component Card ──
    if (matchSearch(q, "трансформация transform позиция поворот масштаб вращение position rotation scale spin")) {
      bool canPasteTr = (state.clipboard.kind == ComponentClipboard::Kind::Transform);
      auto card = beginComponentCard("transform", "Трансформация",
                                     Icon::Transform, nullptr, false,
                                     canPasteTr, true, pal, fonts);
      if (card.resetClicked) {
        trackImmediate("Сброс трансформации", [&] {
          o.pos = {};
          o.angles = {};
          o.scale = glm::vec3(1.f);
          o.spin = 0.f;
        });
      }
      if (card.copyClicked)
        state.clipboard = {ComponentClipboard::Kind::Transform, o};
      if (card.pasteClicked && canPasteTr) {
        trackImmediate("Вставка трансформации", [&] {
          o.pos = state.clipboard.data.pos;
          o.angles = state.clipboard.data.angles;
          o.scale = state.clipboard.data.scale;
          o.spin = state.clipboard.data.spin;
        });
      }
      if (card.open) {
        if (dvec3Row("pos", "Позиция", o.pos, 0.025f, {0, 0, 0}, "%.2f", pal,
                     fonts, 84.f))
          {}
        trackInteractive("pos", "Позиция");

        if (vec3Row("rot", "Поворот", o.angles, 0.3f, {0, 0, 0}, "%.1f°", pal,
                    fonts, 84.f))
          {}
        trackInteractive("rot", "Поворот");

        // Scale (non-uniform vec3 with optional linked proportional scaling)
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Масштаб");
        ui::SameLine(84.f);
        if (iconButton("scllink", Icon::Link, ui::GetFrameHeight(),
                       state.linkedScale ? toU32(pal.accent) : toU32(pal.textMuted),
                       state.linkedScale,
                       state.linkedScale ? "Связанный масштаб (вкл) — пропорционально"
                                         : "Независимый масштаб по осям X / Y / Z")) {
          state.linkedScale = !state.linkedScale;
        }
        ui::SameLine(0, 4);
        {
          const glm::vec3 prevScale = o.scale;
          const float availW = std::max(90.f, ui::GetContentRegionAvail().x - 26.f);
          const float gap = 3.f;
          const float cellW = std::max(28.f, (availW - gap * 2.f) / 3.f);
          const char *axisLbl[3] = {"X", "Y", "Z"};
          const char *axisId[3] = {"##sx", "##sy", "##sz"};
          const ImVec4 axisCol[3] = {pal.axisX, pal.axisY, pal.axisZ};
          if (fonts.monoSmall)
            ui::PushFont(fonts.monoSmall);
          int changedAxis = -1;
          for (int k = 0; k < 3; ++k) {
            if (k > 0)
              ui::SameLine(0, gap);
            const ImVec2 p = ui::GetCursorScreenPos();
            const float h = ui::GetFrameHeight();
            ui::GetWindowDrawList()->AddRectFilled(
                {p.x, p.y}, {p.x + 15.f, p.y + h}, toU32(axisCol[k], 0.85f),
                3.f, ImDrawFlags_RoundCornersLeft);
            ImVec2 ts = ui::CalcTextSize(axisLbl[k]);
            ui::GetWindowDrawList()->AddText(
                {p.x + (15.f - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f},
                IM_COL32(14, 18, 24, 255), axisLbl[k]);
            ui::SetCursorScreenPos({p.x + 15.f, p.y});
            ui::SetNextItemWidth(std::max(14.f, cellW - 15.f));
            if (ui::DragFloat(axisId[k], &o.scale[k], 0.01f, 0.001f, 10000.f,
                              "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
              changedAxis = k;
            }
            if (ui::IsItemHovered() &&
                ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
              trackImmediate("Сброс масштаба", [&] {
                if (state.linkedScale)
                  o.scale = glm::vec3(1.f);
                else
                  o.scale[k] = 1.f;
              });
            }
            trackInteractive("scale", "Масштаб");
          }
          if (changedAxis >= 0 && state.linkedScale) {
            float oldV = std::max(0.0001f, prevScale[changedAxis]);
            float ratio = o.scale[changedAxis] / oldV;
            for (int k = 0; k < 3; ++k)
              if (k != changedAxis)
                o.scale[k] = std::clamp(prevScale[k] * ratio, 0.001f, 10000.f);
          }
          if (fonts.monoSmall)
            ui::PopFont();
        }
        ui::SameLine(0, 4);
        if (iconButton("rscl", Icon::Reset, ui::GetFrameHeight(),
                       toU32(pal.textMuted), false, "Сбросить масштаб до (1, 1, 1)"))
          trackImmediate("Сброс масштаба", [&] { o.scale = glm::vec3(1.f); });

        propSlider("Вращение", o.spin, -180.f, 180.f, "%.0f°/с", pal, fonts,
                   0.f, "Постоянное вращение вокруг оси Y (°/с)", true, 84.f);
        trackInteractive("spin", "Вращение");

        endComponentCard();
      } else {
        ui::PopID();
      }
    }

    // ── Mesh / Model Component Card ──
    if ((!o.source.empty() || !o.meshes.empty()) &&
        matchSearch(q, "меш модель mesh model glb gltf")) {
      auto card = beginComponentCard("mesh", "Модель (glTF)", Icon::Mesh,
                                     nullptr, false, false, true, pal, fonts);
      if (card.open) {
        ui::TextColored(pal.textMuted, "Файл");
        ui::SameLine(72.f);
        ui::TextWrapped("%s", utf(o.source.filename()).c_str());
        showTooltip(utf(o.source).c_str());
        ui::TextColored(pal.textMuted, "Мешей");
        ui::SameLine(72.f);
        if (fonts.monoSmall)
          ui::PushFont(fonts.monoSmall);
        ui::Text("%zu", o.meshes.size());
        if (fonts.monoSmall)
          ui::PopFont();
        endComponentCard();
      } else {
        ui::PopID();
      }
    }

    if (cb.rig && matchSearch(q, "анимация скелет animation clip")) {
      const Rig *rig = nullptr;
      for (auto mesh : o.meshes)
        if ((rig = cb.rig(mesh)))
          break;
      if (rig && !rig->clips.empty()) {
        auto card = beginComponentCard("animation", "Анимация", Icon::Mesh,
                                       nullptr, false, false, true, pal, fonts);
        if (card.open) {
          auto &a = o.animation;
          auto &name = a.current.clip;
          ui::SetNextItemWidth(-1);
          if (ui::BeginCombo("##clip",
                             name.empty() ? "Исходная поза" : name.c_str())) {
            auto select = [&](const std::string &key) {
              if (ui::Selectable(key.empty() ? "Исходная поза" : key.c_str(),
                                 name == key))
                trackImmediate("Сменить анимацию",
                               [&] { a.play(key, a.current.loop, 0); });
            };
            select({});
            for (auto &clip : rig->clips)
              select(clip.name);
            ui::EndCombo();
          }
          bool loop = a.current.loop;
          if (ui::Checkbox("Зациклить", &loop))
            trackImmediate("Цикл анимации", [&] { a.current.loop = loop; });
          propSlider("Скорость", a.speed, 0.f, 4.f, "%.2fx", pal, fonts, 1.f,
                     "Скорость анимации", true, 84.f);
          trackInteractive("animSpeed", "Скорость анимации");
          auto &preview = state.preview;
          if (state.previewOwner != o.guid || preview.current.clip != name) {
            state.previewOwner = o.guid;
            preview = a;
            preview.paused = true;
          }
          preview.speed = a.speed;
          preview.current.loop = a.current.loop;
          for (auto &clip : rig->clips) {
            if (clip.name != name || clip.length <= 0)
              continue;
            float time = float(
                preview.current.loop ? std::fmod(preview.current.time, clip.length)
                               : std::min<double>(preview.current.time, clip.length));
            ui::SetNextItemWidth(-1);
            if (ui::SliderFloat("##timeline", &time, 0.f, clip.length, "%.2f с",
                                ImGuiSliderFlags_AlwaysClamp)) {
              preview.paused = true;
              preview.current.time = preview.current.loop && time == clip.length
                                   ? std::nextafter(time, 0.f)
                                   : time;
            }
            showTooltip("Перемотка предпросмотра");
          }
          if (!name.empty()) {
            if (ui::Button(preview.paused ? "Предпросмотр" : "Пауза"))
              preview.paused = !preview.paused;
            ui::SameLine();
            if (ui::Button("С начала")) {
              preview.current.time = 0;
              preview.paused = false;
            }
          }
          ui::Spacing();
          int dummyIk = -1;
          int &gizmoIk = selectedIkIndex ? *selectedIkIndex : dummyIk;
          drawAnimationConfigInspector(state.animState, o, idx, rig, undo, pal,
                                       fonts, cb.markDirty, now, gizmoIk);
          endComponentCard();
        } else
          ui::PopID();
      }
    }

    // ── Point Light Component Card ──
    if (o.light && matchSearch(q, "свет освещение light мощность радиус цвет power radius color")) {
      bool canPaste = (state.clipboard.kind == ComponentClipboard::Kind::Light);
      auto card = beginComponentCard("light", "Точечный свет", Icon::Light,
                                     &o.light, true, canPaste, true, pal, fonts);
      if (card.toggled) {
        Object before = o;
        before.light = !o.light;
        undo.recordModify(before, o, idx, "Переключение света", "", now);
        if (cb.markDirty)
          cb.markDirty();
      }
      if (card.resetClicked) {
        trackImmediate("Сброс света", [&] {
          o.color = {1.f, 0.85f, 0.66f};
          o.power = 10.f;
          o.radius = 12.f;
        });
      }
      if (card.copyClicked)
        state.clipboard = {ComponentClipboard::Kind::Light, o};
      if (card.pasteClicked && canPaste) {
        trackImmediate("Вставка света", [&] {
          o.color = state.clipboard.data.color;
          o.power = state.clipboard.data.power;
          o.radius = state.clipboard.data.radius;
        });
      }
      if (card.removeClicked) {
        trackImmediate("Удаление света", [&] { o.light = false; });
      }
      if (card.open) {
        {
          static const char *ltypes[] = {"Point", "Spot"};
          int lt = std::clamp(int(o.lightType), 0, 1);
          ui::AlignTextToFramePadding();
          ui::TextColored(pal.textMuted, "Тип");
          ui::SameLine(86.f);
          ui::SetNextItemWidth(ui::GetContentRegionAvail().x);
          if (ui::Combo("##ltype", &lt, ltypes, 2)) {
            trackImmediate("Тип света", [&] { o.lightType = LightType(lt); });
          }
        }
        propColor3("Цвет", o.color, "Цвет источника света", 86.f);
        trackInteractive("lcol", "Цвет света");
        propSlider("Мощность", o.power, 0.f, 200.f, "%.1f", pal, fonts, 10.f,
                   "Интенсивность света", true, 86.f);
        trackInteractive("lpow", "Мощность света");
        propSlider("Радиус", o.radius, 0.5f, 100.f, "%.1f м", pal, fonts, 12.f,
                   "Дальность затухания света в метрах", true, 86.f);
        trackInteractive("lrad", "Радиус света");
        if (o.lightType == LightType::Spot) {
          propSlider("Внутр. угол", o.innerCone, 1.f, 85.f, "%.0f°", pal, fonts,
                     25.f, "Внутренний угол конуса Spot Light", true, 86.f);
          trackInteractive("licone", "Внутренний угол Spot");
          propSlider("Внешн. угол", o.outerCone, 2.f, 89.f, "%.0f°", pal, fonts,
                     40.f, "Внешний угол конуса Spot Light", true, 86.f);
          trackInteractive("locone", "Внешний угол Spot");
          if (o.outerCone < o.innerCone + 0.5f)
            o.outerCone = std::min(89.f, o.innerCone + 0.5f);
        }
        if (ui::Checkbox("Тени (Shadow Map)", &o.castShadows))
          trackImmediate("Тени источника света", [] {});
        endComponentCard();
      } else {
        ui::PopID();
      }
    }

    // ── Physics / Collider / Character Component Card ──
    if (o.body != Body::None &&
        matchSearch(q, "физика коллайдер триггер персонаж physics collider rigidbody character mass trigger size offset")) {
      bool isChar = (o.body == Body::Character);
      Icon ic = isChar ? Icon::Character
                       : (o.trigger ? Icon::Trigger : Icon::Physics);
      const char *title = isChar ? "Character Controller"
                                 : (o.body == Body::Dynamic ? "Rigidbody"
                                                            : "Static Collider");
      bool canPaste = isChar
                          ? (state.clipboard.kind == ComponentClipboard::Kind::Character)
                          : (state.clipboard.kind == ComponentClipboard::Kind::Physics);
      auto card = beginComponentCard("physics", title, ic, nullptr, true,
                                     canPaste, true, pal, fonts);
      if (card.resetClicked) {
        trackImmediate("Сброс физики", [&] {
          o.size = {1, 1, 1};
          o.offset = {0, 0, 0};
          o.mass = 1.f;
          o.trigger = false;
          o.collider = Collider::Box;
          o.compoundShapes.clear();
          o.speed = 5.f;
          o.jump = 5.f;
          o.height = 1.8f;
          o.width = 0.35f;
          o.follow = 4.f;
        });
      }
      if (card.copyClicked)
        state.clipboard = {isChar ? ComponentClipboard::Kind::Character
                                  : ComponentClipboard::Kind::Physics,
                           o};
      if (card.pasteClicked && canPaste) {
        trackImmediate("Вставка физики", [&] {
          if (isChar) {
            o.width = state.clipboard.data.width;
            o.height = state.clipboard.data.height;
            o.speed = state.clipboard.data.speed;
            o.jump = state.clipboard.data.jump;
            o.follow = state.clipboard.data.follow;
          } else {
            o.size = state.clipboard.data.size;
            o.offset = state.clipboard.data.offset;
            o.mass = state.clipboard.data.mass;
            o.trigger = state.clipboard.data.trigger;
            o.collider = state.clipboard.data.collider;
            o.compoundShapes = state.clipboard.data.compoundShapes;
          }
        });
      }
      if (card.removeClicked) {
        trackImmediate("Удаление физики", [&] { o.body = Body::None; });
      }
      if (card.open) {
        int kind = int(o.body);
        ui::AlignTextToFramePadding();
        ui::TextColored(pal.textMuted, "Тип");
        ui::SameLine(86.f);
        ui::SetNextItemWidth(-1.f);
        if (ui::Combo("##bkind", &kind,
                      "Нет\0Static Collider\0Rigidbody\0Character "
                      "Controller\0")) {
          trackImmediate("Тип физического тела", [&] { o.body = Body(kind); });
        }

        if (o.body == Body::Character) {
          propDragFloat("Радиус", o.width, 0.01f, 0.05f, 5.f, "%.2f м", fonts,
                        0.35f, "Радиус капсулы персонажа", true, 108.f);
          trackInteractive("cw", "Радиус персонажа");
          o.height = std::max(o.height, 2.f * o.width + 0.01f);
          propDragFloat("Высота", o.height, 0.02f, 2.f * o.width + 0.01f, 20.f,
                        "%.2f м", fonts, 1.8f, "Полная высота капсулы", true,
                        108.f);
          trackInteractive("ch", "Высота персонажа");
          propSlider("Скорость", o.speed, 0.f, 50.f, "%.1f м/с", pal, fonts,
                     5.f, nullptr, true, 108.f);
          trackInteractive("cs", "Скорость персонажа");
          propSlider("Прыжок", o.jump, 0.f, 30.f, "%.1f м/с", pal, fonts, 5.f,
                     nullptr, true, 108.f);
          trackInteractive("cj", "Прыжок персонажа");
          bool fps = (o.follow == 0.f);
          if (propCheckbox("От 1-го лица", fps, "Камера внутри головы", 108.f))
            trackImmediate("Режим камеры",
                           [&] { o.follow = fps ? 0.f : 4.f; });
          if (!fps) {
            propSlider("Дист. камеры", o.follow, 0.5f, 20.f, "%.1f м", pal,
                       fonts, 4.f, nullptr, true, 108.f);
            trackInteractive("cf", "Дистанция камеры");
          }
        } else if (o.body != Body::None) {
          int shape = int(o.collider);
          ui::AlignTextToFramePadding();
          ui::TextColored(pal.textMuted, "Форма");
          ui::SameLine(86.f);
          ui::SetNextItemWidth(-1.f);
          if (ui::Combo(
                  "##cshape", &shape,
                  "Box\0Mesh\0HeightField\0Sphere\0Capsule\0Cylinder\0ConvexHull\0Compound\0"))
            trackImmediate("Форма коллайдера",
                           [&] { o.collider = Collider(shape); });

          if (o.body == Body::Dynamic && isStaticOnlyCollider(o.collider)) {
            badge("Mesh/HeightField — только для Static",
                  {pal.danger.x, pal.danger.y, pal.danger.z, 0.22f}, pal.danger,
                  fonts);
          } else if (o.collider == Collider::Mesh ||
                     o.collider == Collider::HeightField) {
            ui::TextWrapped(
                "Используется модель glTF. Для HeightField нужна квадратная сетка XZ.");
          } else if (o.collider == Collider::ConvexHull) {
            ui::TextWrapped(
                "Выпуклая оболочка строится по вершинам модели glTF.");
          }

          if (o.collider == Collider::Box) {
            vec3Row("bsize", "Размер", o.size, 0.025f, {1, 1, 1}, "%.2f", pal,
                    fonts, 84.f, 0.01f, 10000.f);
            trackInteractive("bsize", "Размер коллайдера");
          } else if (o.collider == Collider::Sphere) {
            propDragFloat("Диаметр", o.size.x, 0.025f, 0.01f, 10000.f, "%.2f м",
                          fonts, 1.f, "Диаметр сферы", true, 108.f);
            trackInteractive("bsize_d", "Диаметр сферы");
          } else if (o.collider == Collider::Capsule ||
                     o.collider == Collider::Cylinder) {
            propDragFloat("Диаметр", o.size.x, 0.025f, 0.01f, 10000.f, "%.2f м",
                          fonts, 1.f, "Диаметр основания", true, 108.f);
            trackInteractive("bsize_d", "Диаметр коллайдера");
            propDragFloat("Высота", o.size.y, 0.025f, 0.01f, 10000.f, "%.2f м",
                          fonts, 1.f, "Полная высота", true, 108.f);
            trackInteractive("bsize_h", "Высота коллайдера");
            if (o.collider == Collider::Capsule && o.size.y < o.size.x)
              ui::TextColored(pal.textMuted,
                              "Высота <= диаметра: форма станет сферой.");
          } else if (o.collider == Collider::Compound) {
            static constexpr Collider kPartShapes[4] = {
                Collider::Box, Collider::Sphere, Collider::Capsule,
                Collider::Cylinder};
            if (o.compoundShapes.empty())
              ui::TextColored(pal.textMuted,
                              "Добавьте хотя бы одну часть коллайдера.");
            int removeIdx = -1;
            for (int pi = 0; pi < int(o.compoundShapes.size()); ++pi) {
              auto &part = o.compoundShapes[pi];
              ui::PushID(pi);
              ui::Separator();
              int pIdx = 0;
              for (int k = 0; k < 4; ++k)
                if (kPartShapes[k] == part.shape)
                  pIdx = k;
              ui::SetNextItemWidth(std::max(80.f, ui::GetContentRegionAvail().x - 30.f));
              if (ui::Combo("##pshape", &pIdx,
                            "Box\0Sphere\0Capsule\0Cylinder\0"))
                trackImmediate("Форма части Compound",
                               [&] { part.shape = kPartShapes[pIdx]; });
              ui::SameLine(0, 4);
              if (iconButton("rmpart", Icon::Close, ui::GetFrameHeight(),
                             toU32(pal.textMuted), false, "Удалить часть"))
                removeIdx = pi;
              if (part.shape == Collider::Box) {
                vec3Row("psize", "Размер", part.size, 0.025f, {1, 1, 1}, "%.2f",
                        pal, fonts, 84.f, 0.01f, 10000.f);
                trackInteractive("psize", "Размер части Compound");
              } else if (part.shape == Collider::Sphere) {
                propDragFloat("Диаметр", part.size.x, 0.025f, 0.01f, 10000.f,
                              "%.2f м", fonts, 1.f, "Диаметр сферы", true,
                              108.f);
                trackInteractive("psize_d", "Диаметр части Compound");
              } else {
                propDragFloat("Диаметр", part.size.x, 0.025f, 0.01f, 10000.f,
                              "%.2f м", fonts, 1.f, "Диаметр", true, 108.f);
                trackInteractive("psize_d", "Диаметр части Compound");
                propDragFloat("Высота", part.size.y, 0.025f, 0.01f, 10000.f,
                              "%.2f м", fonts, 1.f, "Полная высота", true,
                              108.f);
                trackInteractive("psize_h", "Высота части Compound");
              }
              vec3Row("poff", "Смещение", part.offset, 0.025f, {0, 0, 0}, "%.2f",
                      pal, fonts, 84.f);
              trackInteractive("poff", "Смещение части Compound");
              vec3Row("prot", "Поворот", part.rotation, 0.5f, {0, 0, 0}, "%.1f",
                      pal, fonts, 84.f);
              trackInteractive("prot", "Поворот части Compound");
              ui::PopID();
            }
            if (removeIdx >= 0) {
              Object before = o;
              o.compoundShapes.erase(o.compoundShapes.begin() + removeIdx);
              undo.recordModify(before, o, idx, "Удаление части Compound", "",
                                now);
              if (cb.markDirty)
                cb.markDirty();
            }
            if (ui::Button("+ Добавить часть", {-1.f, 0.f})) {
              trackImmediate("Добавление части Compound",
                             [&] { o.compoundShapes.emplace_back(); });
            }
          }
          vec3Row("boff", "Смещение", o.offset, 0.025f, {0, 0, 0}, "%.2f", pal,
                  fonts, 84.f);
          trackInteractive("boff", "Смещение коллайдера");
          if (o.body == Body::Dynamic) {
            propDragFloat("Масса", o.mass, 0.1f, 0.01f, 100000.f, "%.2f кг",
                          fonts, 1.f, "Масса динамического тела", true, 108.f);
            trackInteractive("mass", "Масса");
          }
          bool trig = o.trigger;
          if (propCheckbox("Триггер", trig,
                           "Проходит сквозь объекты, генерирует события", 108.f))
            trackImmediate("Триггер", [&] { o.trigger = trig; });
        }
        endComponentCard();
      } else {
        ui::PopID();
      }
    }

    // ── Lua Script Component Card ──
    if (!o.script.empty() && matchSearch(q, "lua скрипт script hot reload параметры")) {
      bool canPaste = (state.clipboard.kind == ComponentClipboard::Kind::Script);
      bool hasErr = cb.hasLuaError && cb.hasLuaError(o.script);
      auto card = beginComponentCard("lua", "Lua Script", Icon::Script, nullptr,
                                     true, canPaste, true, pal, fonts);
      if (card.resetClicked) {
        trackImmediate("Сброс параметров Lua",
                       [&] { o.parameters.clear(); });
      }
      if (card.copyClicked)
        state.clipboard = {ComponentClipboard::Kind::Script, o};
      if (card.pasteClicked && canPaste) {
        trackImmediate("Вставка Lua", [&] {
          o.script = state.clipboard.data.script;
          o.parameters = state.clipboard.data.parameters;
        });
      }
      if (card.removeClicked) {
        trackImmediate("Снятие Lua-скрипта", [&] { o.script.clear(); });
      }
      if (card.open) {
        ui::TextColored(pal.textMuted, "Файл");
        ui::SameLine(62.f);
        if (fonts.monoSmall)
          ui::PushFont(fonts.monoSmall);
        ui::TextColored(hasErr ? pal.danger : pal.accent, "%s",
                        utf(o.script.filename()).c_str());
        if (fonts.monoSmall)
          ui::PopFont();
        showTooltip(utf(o.script).c_str());

        if (hasErr) {
          badge("Ошибка Lua — см. консоль",
                {pal.danger.x, pal.danger.y, pal.danger.z, 0.22f}, pal.danger,
                fonts);
        } else {
          badge("Hot Reload активен", pal.accentSoft, pal.accent, fonts);
        }

        ui::Spacing();
        if (ui::Button("Открыть в редакторе"))
          if (cb.openFileAtLine)
            cb.openFileAtLine(o.script, 1);
        ui::SameLine(0, 4);
        if (ui::Button("Заменить"))
          if (cb.pickScript)
            cb.pickScript(idx, false);
        ui::SameLine(0, 4);
        if (iconButton("hr", Icon::Refresh, ui::GetFrameHeight(),
                       toU32(pal.accent), false, "Принудительно перечитать"))
          if (cb.reloadScript)
            cb.reloadScript(o.script);

        ui::Spacing();
        ui::Separator();
        ui::Spacing();
        ui::TextColored(pal.textMuted, "Параметры скрипта");
        for (auto it = o.parameters.begin(); it != o.parameters.end();) {
          ui::PushID(it->first.c_str());
          ui::AlignTextToFramePadding();
          ui::TextUnformatted(it->first.c_str());
          ui::SameLine(std::min(120.f, ui::GetContentRegionAvail().x * 0.48f));
          if (fonts.monoSmall)
            ui::PushFont(fonts.monoSmall);
          ui::SetNextItemWidth(std::max(50.f, ui::GetContentRegionAvail().x - 26.f));
          ui::InputDouble("##pval", &it->second, 0, 0, "%.4f");
          trackInteractive("luaparam", "Параметр Lua");
          if (fonts.monoSmall)
            ui::PopFont();
          ui::SameLine(0, 4);
          bool erase = iconButton("rmp", Icon::Close, ui::GetFrameHeight(),
                                  toU32(pal.textMuted), false,
                                  "Удалить параметр");
          ui::PopID();
          if (erase) {
            Object before = o;
            it = o.parameters.erase(it);
            undo.recordModify(before, o, idx, "Удаление параметра Lua", "", now);
            if (cb.markDirty)
              cb.markDirty();
          } else {
            ++it;
          }
        }
        ui::SetNextItemWidth(std::max(80.f, ui::GetContentRegionAvail().x - 30.f));
        ui::InputTextWithHint("##newpkey", "Новый параметр...",
                              state.newParamKey, sizeof(state.newParamKey));
        ui::SameLine(0, 4);
        if (iconButton("addp", Icon::Plus, ui::GetFrameHeight(),
                       toU32(pal.accent), false, "Добавить параметр") &&
            state.newParamKey[0]) {
          trackImmediate("Добавление параметра Lua",
                         [&] { o.parameters.try_emplace(state.newParamKey, 0.0); });
          state.newParamKey[0] = 0;
        }
        endComponentCard();
      } else {
        ui::PopID();
      }
    }

    // ── Add Component Button + Searchable Popup ──
    ui::Spacing();
    if (ui::Button("+  Добавить компонент", {-1.f, 28.f})) {
      state.addCompSearch[0] = 0;
      ui::OpenPopup("##addcomp");
    }
    ui::SetNextWindowSize({240.f, 0.f});
    if (ui::BeginPopup("##addcomp")) {
      searchBox("##acfind", state.addCompSearch, sizeof(state.addCompSearch),
                "Найти компонент...", pal);
      ui::Separator();
      std::string acq = lowerStr(state.addCompSearch);
      auto item = [&](Icon ic, const char *label, const ImVec4 &col,
                      auto &&onClick) {
        if (!acq.empty() && lowerStr(label).find(acq) == std::string::npos)
          return;
        ImVec2 p = ui::GetCursorScreenPos();
        if (ui::Selectable((std::string("     ") + label).c_str()))
          onClick();
        drawIcon(ui::GetWindowDrawList(), ic, {p.x + 9.f, p.y + 9.f}, 13.f,
                 toU32(col), 1.3f);
      };
      item(Icon::Physics, "Box Collider", {0.46f, 0.82f, 0.56f, 1.f}, [&] {
        trackImmediate("Добавление Box Collider", [&] { o.body = Body::Static; o.collider = Collider::Box; });
      });
      item(Icon::Physics, "Rigidbody", {0.46f, 0.82f, 0.56f, 1.f}, [&] {
        trackImmediate("Добавление Rigidbody", [&] { o.body = Body::Dynamic; });
      });
      item(Icon::Character, "Character Controller", {0.42f, 0.86f, 0.62f, 1.f},
           [&] {
             trackImmediate("Добавление Character Controller",
                            [&] { o.body = Body::Character; });
           });
      item(Icon::Mesh, "Material Override", {0.72f, 0.56f, 0.96f, 1.f}, [&] {
        trackImmediate("Добавление MaterialOverride", [&] {
          MaterialOverride ov{};
          writeMaterialOverride(o, ov);
        });
      });
      item(Icon::Mesh, "Decal (Проекция)", {0.34f, 0.86f, 0.72f, 1.f}, [&] {
        trackImmediate("Добавление Decal", [&] {
          Decal dec{};
          writeDecal(o, dec);
        });
      });
      item(Icon::Mesh, "WaterSurface (Вода)", {0.22f, 0.72f, 0.96f, 1.f}, [&] {
        trackImmediate("Добавление WaterSurface", [&] {
          WaterSurface ws{};
          writeWaterSurface(o, ws);
        });
      });
      item(Icon::Mesh, "FluidEmitter (Жидкость)", {0.28f, 0.84f, 0.92f, 1.f}, [&] {
        trackImmediate("Добавление FluidEmitter", [&] {
          FluidEmitter fe{};
          writeFluidEmitter(o, fe);
        });
      });
      item(Icon::Light, "ParticleEmitter (Частицы)", {1.0f, 0.62f, 0.24f, 1.f}, [&] {
        trackImmediate("Добавление ParticleEmitter", [&] {
          ParticleEmitter pe{};
          writeParticleEmitter(o, pe);
        });
      });
      item(Icon::Physics, "Vehicle (Транспорт)", {0.98f, 0.52f, 0.28f, 1.f}, [&] {
        trackImmediate("Добавление Vehicle", [&] {
          Vehicle veh{};
          writeVehicle(o, veh);
        });
      });
      item(Icon::Light, "Point Light", {0.98f, 0.80f, 0.34f, 1.f}, [&] {
        trackImmediate("Добавление света", [&] { o.light = true; });
      });
      ui::Separator();
      item(Icon::Script, "Lua Script (выбрать...)", {0.44f, 0.68f, 0.96f, 1.f},
           [&] {
             if (cb.pickScript)
               cb.pickScript(idx, false);
           });
      item(Icon::Script, "Новый Lua Script...", {0.44f, 0.68f, 0.96f, 1.f},
           [&] {
             if (cb.pickScript)
               cb.pickScript(idx, true);
           });
      ui::EndPopup();
    }

    if (matchSearch(q, "материал material цвет albedo roughness metallic alpha blend mask uv текстура")) {
      drawMaterialInspector(o, idx, undo, pal, fonts, {cb.markDirty}, now);
    }
    if (matchSearch(q, "вода water волны gerstner пена foam рябь ripple плавучесть buoyancy")) {
      drawWaterInspector(o, idx, undo, pal, fonts, {cb.markDirty}, now);
    }
    if (matchSearch(q, "жидкость fluid pbf sph струя поток stream spray rain burst dye краска")) {
      drawFluidInspector(o, idx, undo, pal, fonts, {cb.markDirty}, now);
    }
    if (matchSearch(q, "частицы particle огонь fire дым smoke взрыв explosion искры sparks дождь rain снег snow ливень drizzle туман mist листья leaves брызги вода water пыль dust magic магия конфетти confetti пузырьки bubbles тепло марево heat haze")) {
      drawParticleInspector(state, o, idx, undo, pal, fonts, {cb.markDirty}, now);
    }
    if (matchSearch(q, "машина транспорт авто vehicle car колесо wheel подвеска suspension двигатель engine руль steer дрифт drift")) {
      drawVehicleInspector(o, idx, undo, playing, liveGame, pal, fonts,
                           {cb.markDirty}, now);
    }

    // Dynamic components registered via ReflectionRegistry (single source of truth with MCP).
    for (const auto *desc : ReflectionRegistry::instance().components()) {
      if (desc->name == "MaterialOverride" || desc->name == "WaterSurface" ||
          desc->name == "FluidEmitter" || desc->name == "ParticleEmitter" ||
          desc->name == "Vehicle")
        continue;
      if (!desc->onExport && !hasExtensionMap(o, desc->name))
        continue;
      if (!hasExtensionMap(o, desc->name))
        continue;
      bool removeComp = false;
      if (ui::CollapsingHeader(desc->name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        ui::PushID(desc->name.c_str());
        if (!desc->description.empty())
          ui::TextDisabled("%s", desc->description.c_str());
        ReflectMap map;
        if (readExtensionMap(o, desc->name, map)) {
          bool changed = false;
          Object before = o;
          for (const auto &f : desc->fields) {
            auto it = map.find(f.name);
            ReflectValue val = (it != map.end()) ? it->second : f.defaultValue;
            ui::BeginDisabled(f.readOnly);
            if (f.type == FieldType::Bool) {
              bool b = val.asBool();
              if (ui::Checkbox(f.name.c_str(), &b)) {
                map[f.name] = b;
                changed = true;
              }
            } else if (f.type == FieldType::Int) {
              int iv = int(val.asInt());
              if (ui::DragInt(f.name.c_str(), &iv)) {
                map[f.name] = int64_t(iv);
                changed = true;
              }
            } else if (f.type == FieldType::Float || f.type == FieldType::Double) {
              float fv = float(val.asDouble());
              float lo = f.hasMin ? float(f.min) : -1e6f;
              float hi = f.hasMax ? float(f.max) : 1e6f;
              float spd = f.step > 0 ? float(f.step) : 0.1f;
              if (ui::DragFloat(f.name.c_str(), &fv, spd, lo, hi)) {
                map[f.name] = f.type == FieldType::Float ? ReflectValue(fv)
                                                         : ReflectValue(double(fv));
                changed = true;
              }
            } else if (f.type == FieldType::String || f.type == FieldType::Asset ||
                       f.type == FieldType::Entity) {
              char buf[256]{};
              snprintf(buf, sizeof(buf), "%s", val.asString().c_str());
              if (ui::InputText(f.name.c_str(), buf, sizeof(buf))) {
                map[f.name] = ReflectValue(std::string(buf), f.type);
                changed = true;
              }
            } else if (f.type == FieldType::Vec3 || f.type == FieldType::Color) {
              glm::vec3 v{};
              if (auto *pv = std::get_if<glm::vec3>(&val.data)) v = *pv;
              bool ed = f.type == FieldType::Color
                            ? ui::ColorEdit3(f.name.c_str(), &v.x)
                            : ui::DragFloat3(f.name.c_str(), &v.x, 0.1f);
              if (ed) {
                map[f.name] = f.type == FieldType::Color ? ReflectValue::makeColor(v)
                                                         : ReflectValue(v);
                changed = true;
              }
            } else if (f.type == FieldType::Enum && !f.enumValues.empty()) {
              int cur = int(val.asInt());
              const char *preview = "";
              for (const auto &opt : f.enumValues)
                if (opt.value == cur) preview = opt.label.empty() ? opt.name.c_str() : opt.label.c_str();
              if (ui::BeginCombo(f.name.c_str(), preview)) {
                for (const auto &opt : f.enumValues) {
                  bool selOpt = (opt.value == cur);
                  if (ui::Selectable(opt.label.empty() ? opt.name.c_str() : opt.label.c_str(), selOpt)) {
                    map[f.name] = ReflectValue::makeEnum(opt.value);
                    changed = true;
                  }
                }
                ui::EndCombo();
              }
            }
            ui::EndDisabled();
          }
          if (changed) {
            writeExtensionMap(o, desc->name, map);
            undo.recordModify(before, o, idx, "Edit " + desc->name, desc->name, now);
            if (cb.markDirty) cb.markDirty();
          }
        }
        if (ui::SmallButton("Удалить компонент"))
          removeComp = true;
        ui::PopID();
      }
      if (removeComp) {
        trackImmediate("Remove " + desc->name, [&] { removeExtensionMap(o, desc->name); });
      }
    }

    // Object GUID footer (compact monospace)
    ui::Spacing();
    ui::Separator();
    if (fonts.monoSmall)
      ui::PushFont(fonts.monoSmall);
    ui::TextColored(pal.textDim, "GUID: %s", o.guid.c_str());
    if (fonts.monoSmall)
      ui::PopFont();

    ui::PopID();
    ui::EndDisabled();
  }
  ui::EndChild();

  ui::End();
  ui::PopStyleVar();
}

} // namespace fr
