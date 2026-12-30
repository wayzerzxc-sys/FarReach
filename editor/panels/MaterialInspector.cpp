#include "MaterialInspector.hpp"
#include "../ui/Icons.hpp"
#include "../ui/Widgets.hpp"
#include <algorithm>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#endif

namespace fr {
namespace ui = ImGui;
namespace {

std::string browseTextureFile() {
#ifdef _WIN32
  wchar_t path[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.lpstrFile = path;
  dialog.nMaxFile = 32768;
  dialog.lpstrFilter = L"Images (PNG/JPG/TGA/BMP)\0*.png;*.jpg;*.jpeg;*.tga;*.bmp\0All Files\0*.*\0\0";
  dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
  if (GetOpenFileNameW(&dialog))
    return utf(fs::path(path));
#endif
  return {};
}

bool isImageExt(const fs::path &p) {
  auto ext = utf(p.extension());
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" ||
         ext == ".bmp";
}

bool drawTextureSlot(const char *id, const char *label, std::string &path,
                     const ThemePalette &pal) {
  bool changed = false;
  ui::PushID(id);
  ui::AlignTextToFramePadding();
  ui::TextColored(pal.textMuted, "%s", label);
  ui::SameLine(108.f);
  std::string display = path.empty() ? "— (glTF по умолчанию)" : utf(fs::path(path).filename());
  float btnW = 52.f;
  ui::SetNextItemWidth(std::max(80.f, ui::GetContentRegionAvail().x - btnW));
  char buf[256]{};
  std::snprintf(buf, sizeof(buf), "%s", display.c_str());
  ui::InputText("##tex", buf, sizeof(buf), ImGuiInputTextFlags_ReadOnly);
  if (ui::IsItemHovered() && !path.empty())
    ui::SetTooltip("%s", path.c_str());
  // Accept drag-and-drop image paths from AssetBrowserPanel or external tools.
  if (ui::BeginDragDropTarget()) {
    if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("ASSET_PATH")) {
      std::string dropped(static_cast<const char *>(pl->Data),
                          pl->DataSize > 0 ? pl->DataSize - 1 : 0);
      if (isImageExt(fs::u8path(dropped))) {
        path = dropped;
        changed = true;
      }
    }
    if (const ImGuiPayload *pl = ui::AcceptDragDropPayload("FR_ASSET_PATH")) {
      std::string dropped(static_cast<const char *>(pl->Data),
                          pl->DataSize > 0 ? pl->DataSize - 1 : 0);
      if (isImageExt(fs::u8path(dropped))) {
        path = dropped;
        changed = true;
      }
    }
    ui::EndDragDropTarget();
  }
  ui::SameLine(0, 3);
  if (ui::Button("...", {24.f, ui::GetFrameHeight()})) {
    auto picked = browseTextureFile();
    if (!picked.empty()) {
      path = std::move(picked);
      changed = true;
    }
  }
  ui::SameLine(0, 2);
  if (ui::Button("X", {22.f, ui::GetFrameHeight()}) && !path.empty()) {
    path.clear();
    changed = true;
  }
  ui::PopID();
  return changed;
}

} // namespace

void drawMaterialInspector(Object &o, int idx, UndoHistory &undo,
                           const ThemePalette &pal, const EditorFonts &fonts,
                           const MaterialInspectorCallbacks &cb, double now) {
  MaterialOverride ov{};
  bool hasMat = readMaterialOverride(o, ov);
  if (!hasMat)
    return;

  auto card = beginComponentCard("material", "Материал (Override)",
                                 Icon::Mesh, &ov.enabled, true, false, true,
                                 pal, fonts);
  Object before = o;
  bool changed = (ov.enabled != [&] {
    MaterialOverride prev{};
    readMaterialOverride(before, prev);
    return prev.enabled;
  }());

  if (card.removeClicked) {
    removeMaterialOverride(o);
    undo.recordModify(before, o, idx, "Удалить MaterialOverride", "", now);
    if (cb.markDirty)
      cb.markDirty();
    if (card.open)
      endComponentCard();
    else
      ui::PopID();
    return;
  }
  if (card.resetClicked) {
    ov = MaterialOverride{};
    changed = true;
  }

  if (card.open) {
    ui::AlignTextToFramePadding();
    ui::TextColored(pal.textMuted, "Слот меша");
    ui::SameLine(108.f);
    ui::SetNextItemWidth(90.f);
    if (ui::DragInt("##slot", &ov.slot, 0.2f, -1, 64))
      changed = true;
    if (ui::IsItemHovered())
      ui::SetTooltip("-1 = применить ко всем подмешам объекта");

    auto optColor = [&](const char *id, const char *lbl, bool &flag,
                        glm::vec3 &col, bool hdr = false) {
      ui::PushID(id);
      if (ui::Checkbox("##on", &flag))
        changed = true;
      ui::SameLine();
      ui::TextColored(flag ? pal.text : pal.textMuted, "%s", lbl);
      ui::SameLine(132.f);
      ui::BeginDisabled(!flag);
      ImGuiColorEditFlags flags =
          ImGuiColorEditFlags_NoLabel |
          (hdr ? (ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float) : 0);
      if (ui::ColorEdit3("##c", &col.x, flags))
        changed = true;
      ui::EndDisabled();
      ui::PopID();
    };
    auto optFloat = [&](const char *id, const char *lbl, bool &flag,
                        float &val, float lo, float hi, float spd = 0.01f,
                        const char *fmt = "%.2f") {
      ui::PushID(id);
      if (ui::Checkbox("##on", &flag))
        changed = true;
      ui::SameLine();
      ui::TextColored(flag ? pal.text : pal.textMuted, "%s", lbl);
      ui::SameLine(132.f);
      ui::BeginDisabled(!flag);
      ui::SetNextItemWidth(ui::GetContentRegionAvail().x);
      if (ui::SliderFloat("##v", &val, lo, hi, fmt))
        changed = true;
      (void)spd;
      ui::EndDisabled();
      ui::PopID();
    };

    optColor("bc", "Цвет", ov.hasBaseColor, ov.baseColor, false);
    optFloat("op", "Непрозр.", ov.hasOpacity, ov.opacity, 0.f, 1.f);
    optFloat("mt", "Металл", ov.hasMetallic, ov.metallic, 0.f, 1.f);
    optFloat("rg", "Шероховатость", ov.hasRoughness, ov.roughness, 0.05f, 1.f);
    optColor("em", "Эмиссия", ov.hasEmission, ov.emission, true);
    optFloat("ns", "Нормали", ov.hasNormalScale, ov.normalScale, 0.f, 4.f);
    optFloat("ao", "AO сила", ov.hasOcclusionStrength, ov.occlusionStrength, 0.f,
             1.f);

    // Alpha Mode
    ui::PushID("am");
    if (ui::Checkbox("##on", &ov.hasAlphaMode))
      changed = true;
    ui::SameLine();
    ui::TextColored(ov.hasAlphaMode ? pal.text : pal.textMuted, "Alpha Mode");
    ui::SameLine(132.f);
    ui::BeginDisabled(!ov.hasAlphaMode);
    static const char *modes[] = {"Opaque", "Mask", "Blend"};
    int cur = std::clamp(int(ov.alphaMode), 0, 2);
    ui::SetNextItemWidth(ui::GetContentRegionAvail().x);
    if (ui::Combo("##m", &cur, modes, 3)) {
      ov.alphaMode = AlphaMode(cur);
      changed = true;
    }
    ui::EndDisabled();
    ui::PopID();

    if ((ov.hasAlphaMode && ov.alphaMode == AlphaMode::Mask) ||
        ov.hasAlphaCutoff) {
      optFloat("ac", "Alpha Cutoff", ov.hasAlphaCutoff, ov.alphaCutoff, 0.f,
               1.f);
    }

    // Double Sided
    ui::PushID("ds");
    if (ui::Checkbox("##on", &ov.hasDoubleSided))
      changed = true;
    ui::SameLine();
    ui::BeginDisabled(!ov.hasDoubleSided);
    if (ui::Checkbox("Двусторонний (doubleSided)", &ov.doubleSided))
      changed = true;
    ui::EndDisabled();
    ui::PopID();

    // UV Scale / Offset
    ui::PushID("uvs");
    if (ui::Checkbox("##on", &ov.hasUvScale))
      changed = true;
    ui::SameLine();
    ui::TextColored(ov.hasUvScale ? pal.text : pal.textMuted, "UV Tiling");
    ui::SameLine(132.f);
    ui::BeginDisabled(!ov.hasUvScale);
    ui::SetNextItemWidth(ui::GetContentRegionAvail().x);
    if (ui::DragFloat2("##v", &ov.uvScale.x, 0.02f, 0.01f, 100.f, "%.2f"))
      changed = true;
    ui::EndDisabled();
    ui::PopID();

    ui::PushID("uvo");
    if (ui::Checkbox("##on", &ov.hasUvOffset))
      changed = true;
    ui::SameLine();
    ui::TextColored(ov.hasUvOffset ? pal.text : pal.textMuted, "UV Offset");
    ui::SameLine(132.f);
    ui::BeginDisabled(!ov.hasUvOffset);
    ui::SetNextItemWidth(ui::GetContentRegionAvail().x);
    if (ui::DragFloat2("##v", &ov.uvOffset.x, 0.01f, -100.f, 100.f, "%.2f"))
      changed = true;
    ui::EndDisabled();
    ui::PopID();

    ui::Spacing();
    ui::Separator();
    ui::TextColored(pal.textMuted, "Текстуры (drag-and-drop PNG/JPG):");
    changed |= drawTextureSlot("t_alb", "Albedo", ov.albedoPath, pal);
    changed |= drawTextureSlot("t_nrm", "Normal", ov.normalPath, pal);
    changed |= drawTextureSlot("t_mr", "Metal/Rough", ov.metalRoughPath, pal);
    changed |= drawTextureSlot("t_ao", "Occlusion", ov.occlusionPath, pal);
    changed |= drawTextureSlot("t_em", "Emissive", ov.emissivePath, pal);

    ui::Spacing();
    ui::Separator();
    ui::TextColored(pal.textMuted, "Detail Normal (микро-нормали):");
    changed |=
        drawTextureSlot("t_dnrm", "Detail Normal", ov.detailNormalPath, pal);
    optFloat("dt", "Tiling", ov.hasDetailTiling, ov.detailTiling, 0.01f, 256.f,
             0.1f, "%.2f");
    optFloat("ds_str", "Strength", ov.hasDetailStrength, ov.detailStrength, 0.f,
             4.f);
    optFloat("df", "Fade Dist", ov.hasDetailFadeDistance, ov.detailFadeDistance,
             0.f, 500.f, 0.5f, "%.1f");
    optFloat("da", "Base Atten", ov.hasDetailNormalAttenuation,
             ov.detailNormalAttenuation, 0.f, 1.f);
    optFloat("dr", "Micro Rough", ov.hasDetailRoughness, ov.detailRoughness,
             0.f, 2.f);
    optFloat("d_alb", "Micro Albedo", ov.hasDetailAlbedo, ov.detailAlbedo, 0.f,
             2.f);
    optFloat("sss", "Skin SSS", ov.hasSss, ov.sss, 0.f, 1.f);
    if (!ov.slots.empty()) {
      ui::Spacing();
      ui::TextColored(pal.textMuted, "По слотам: %zu (см. MCP/JSON)",
                      ov.slots.size());
    }

    endComponentCard();
  } else {
    ui::PopID();
  }

  if (changed) {
    writeMaterialOverride(o, ov);
    undo.recordModify(before, o, idx, "Материал", "mat:" + o.guid, now);
    if (cb.markDirty)
      cb.markDirty();
  }
}

} // namespace fr
