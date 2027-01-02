#include "QuickOverlays.hpp"
#include "../ui/Icons.hpp"
#include <algorithm>
#include <cctype>

namespace fr {
namespace ui = ImGui;
namespace {
std::string lowStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}
} // namespace

void QuickOverlaysState::openAssetFinder() {
  showAssetFinder = true;
  assetQuery[0] = 0;
  focusAssetInput = true;
}

void QuickOverlaysState::openCommandPalette() {
  showCommandPalette = true;
  cmdQuery[0] = 0;
  focusCmdInput = true;
}

void QuickOverlaysState::pushToast(const std::string &text,
                                   ToastMessage::Level level, double now,
                                   double duration) {
  toasts.push_back({text, level, now + duration});
  if (toasts.size() > 5)
    toasts.pop_front();
}

void drawQuickOverlays(QuickOverlaysState &state,
                       const std::vector<fs::path> &allAssets,
                       const std::vector<PaletteAction> &actions,
                       const std::function<void(const fs::path &)> &onOpenAsset,
                       size_t importQueueSize,
                       const ProjectLoadOverlay &projectLoad,
                       const ThemePalette &pal,
                       const EditorFonts &fonts, double now) {
  // ── Ctrl+P Asset Finder ──
  if (state.showAssetFinder) {
    const ImGuiViewport *vp = ui::GetMainViewport();
    ui::SetNextWindowPos({vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 88.f},
                         ImGuiCond_Always, {0.5f, 0.f});
    ui::SetNextWindowSize({520.f, 340.f});
    if (ui::Begin("Поиск ресурсов###AssetFinder", &state.showAssetFinder,
                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                      ImGuiWindowFlags_NoDocking)) {
      if (state.focusAssetInput) {
        ui::SetKeyboardFocusHere();
        state.focusAssetInput = false;
      }
      searchBox("##afq", state.assetQuery, sizeof(state.assetQuery),
                "Введите имя файла (GLB, Lua, PNG, проект)...", pal);
      if (ui::IsKeyPressed(ImGuiKey_Escape))
        state.showAssetFinder = false;
      ui::Separator();
      std::string q = lowStr(state.assetQuery);
      if (ui::BeginChild("##aflist")) {
        int shown = 0;
        for (const auto &p : allAssets) {
          std::string name = utf(p.filename());
          if (!q.empty() && lowStr(name).find(q) == std::string::npos &&
              lowStr(utf(p)).find(q) == std::string::npos)
            continue;
          if (ui::Selectable((name + "##" + utf(p)).c_str())) {
            if (onOpenAsset)
              onOpenAsset(p);
            state.showAssetFinder = false;
          }
          if (fonts.small)
            ui::PushFont(fonts.small);
          ui::SameLine();
          ui::TextColored(pal.textDim, "%s", utf(p.parent_path().filename()).c_str());
          if (fonts.small)
            ui::PopFont();
          if (++shown >= 80)
            break;
        }
        if (shown == 0)
          ui::TextColored(pal.textMuted, "Ничего не найдено");
      }
      ui::EndChild();
    }
    ui::End();
  }

  // ── Ctrl+Shift+P Command Palette ──
  if (state.showCommandPalette) {
    const ImGuiViewport *vp = ui::GetMainViewport();
    ui::SetNextWindowPos({vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 88.f},
                         ImGuiCond_Always, {0.5f, 0.f});
    ui::SetNextWindowSize({520.f, 340.f});
    if (ui::Begin("Палитра команд###CmdPalette", &state.showCommandPalette,
                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                      ImGuiWindowFlags_NoDocking)) {
      if (state.focusCmdInput) {
        ui::SetKeyboardFocusHere();
        state.focusCmdInput = false;
      }
      searchBox("##cpq", state.cmdQuery, sizeof(state.cmdQuery),
                "Найти команду редактора...", pal);
      if (ui::IsKeyPressed(ImGuiKey_Escape))
        state.showCommandPalette = false;
      ui::Separator();
      std::string q = lowStr(state.cmdQuery);
      if (ui::BeginChild("##cplist")) {
        for (const auto &a : actions) {
          if (!q.empty() && lowStr(a.label).find(q) == std::string::npos)
            continue;
          if (ui::Selectable(a.label.c_str())) {
            state.showCommandPalette = false;
            if (a.run)
              a.run();
          }
          if (!a.shortcut.empty()) {
            float sw = ui::CalcTextSize(a.shortcut.c_str()).x;
            ui::SameLine(std::max(ui::GetCursorPosX() + 10.f,
                                  ui::GetWindowContentRegionMax().x - sw - 8.f));
            if (fonts.monoSmall)
              ui::PushFont(fonts.monoSmall);
            ui::TextColored(pal.textDim, "%s", a.shortcut.c_str());
            if (fonts.monoSmall)
              ui::PopFont();
          }
        }
      }
      ui::EndChild();
    }
    ui::End();
  }

  // ── Toast notifications & Import progress (bottom-right) ──
  while (!state.toasts.empty() && state.toasts.front().expireAt <= now)
    state.toasts.pop_front();

  auto *fg = ui::GetForegroundDrawList();
  const ImGuiViewport *vp = ui::GetMainViewport();
  float baseY = vp->Pos.y + vp->Size.y - 36.f;
  float rightX = vp->Pos.x + vp->Size.x - 16.f;

  if (projectLoad.active) {
    const float padX = 14.f;
    const float padY = 12.f;
    const float bw = 340.f;
    const float bh = 78.f;
    const float rounding = 7.f;
    ImVec2 a{rightX - bw, baseY - bh};
    ImVec2 b{rightX, baseY};

    // Soft drop shadow + card base matching native editor popups/toasts.
    fg->AddRectFilled({a.x, a.y + 3.f}, {b.x, b.y + 4.f},
                      IM_COL32(0, 0, 0, 95), rounding + 1.f);

    ui::SetNextWindowPos(a, ImGuiCond_Always);
    ui::SetNextWindowSize({bw, bh}, ImGuiCond_Always);
    ui::SetNextWindowViewport(vp->ID);
    ui::PushStyleColor(ImGuiCol_WindowBg,
                       {pal.bgPopup.x, pal.bgPopup.y, pal.bgPopup.z, 0.98f});
    ui::PushStyleColor(ImGuiCol_Border,
                       {pal.borderLight.x, pal.borderLight.y, pal.borderLight.z, 0.85f});
    ui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
    ui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoDocking |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    if (ui::Begin("##ProjectLoadProgress", nullptr, flags)) {
      auto *dl = ui::GetWindowDrawList();
      // Left mint accent bar like native editor toasts.
      dl->AddRectFilled({a.x, a.y + 8.f}, {a.x + 3.f, b.y - 8.f},
                        toU32(pal.accent), 2.f);

      // Animated arc spinner.
      const ImVec2 spinCenter{a.x + padX + 8.f, a.y + padY + 9.f};
      const float spinR = 6.5f;
      dl->AddCircle(spinCenter, spinR, toU32(pal.bgActive), 20, 1.8f);
      const float startA = float(now) * 5.2f;
      dl->PathArcTo(spinCenter, spinR, startA, startA + 1.9f, 16);
      dl->PathStroke(toU32(pal.accent), 0, 2.0f);

      // Cancel ghost button on the right, dynamically sized.
      const char *cancelLabel = "Отмена";
      if (fonts.small)
        ui::PushFont(fonts.small);
      const ImVec2 cancelTs = ui::CalcTextSize(cancelLabel);
      const float btnW = cancelTs.x + 18.f;
      const float btnH = 22.f;
      const ImVec2 btnPos{bw - padX - btnW, padY - 2.f};
      ui::SetCursorPos(btnPos);
      ui::PushStyleColor(ImGuiCol_Button,
                         {pal.bgSurface.x, pal.bgSurface.y, pal.bgSurface.z, 0.9f});
      ui::PushStyleColor(ImGuiCol_ButtonHovered,
                         {pal.danger.x, pal.danger.y, pal.danger.z, 0.22f});
      ui::PushStyleColor(ImGuiCol_ButtonActive,
                         {pal.danger.x, pal.danger.y, pal.danger.z, 0.36f});
      ui::PushStyleColor(ImGuiCol_Border,
                         {pal.borderLight.x, pal.borderLight.y, pal.borderLight.z, 0.7f});
      ui::PushStyleColor(ImGuiCol_Text, pal.textMuted);
      ui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
      ui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
      ui::PushStyleVar(ImGuiStyleVar_FramePadding, {0.f, 0.f});
      const bool cancelClicked = ui::Button(cancelLabel, {btnW, btnH});
      ui::PopStyleVar(3);
      ui::PopStyleColor(5);
      if (fonts.small)
        ui::PopFont();
      if (cancelClicked && projectLoad.onCancel)
        projectLoad.onCancel();

      // Header title (clipped so long names never collide with Cancel).
      const float titleX = a.x + padX + 22.f;
      const float titleMaxX = a.x + btnPos.x - 10.f;
      if (fonts.semibold)
        ui::PushFont(fonts.semibold);
      std::string header = "Открытие · " + projectLoad.title;
      dl->PushClipRect({titleX, a.y + padY - 2.f},
                       {titleMaxX, a.y + padY + 22.f}, true);
      dl->AddText({titleX, a.y + padY}, toU32(pal.text), header.c_str());
      dl->PopClipRect();
      if (fonts.semibold)
        ui::PopFont();

      // Detail row: current asset on the left (clipped), count/pct on right.
      const float detailY = a.y + padY + 26.f;
      const std::string detailText =
          projectLoad.detail.empty() ? "Чтение проекта..." : projectLoad.detail;
      std::string rightMeta;
      if (!projectLoad.indeterminate && projectLoad.total > 0) {
        const int pct =
            int(std::round(std::clamp(projectLoad.fraction, 0.f, 1.f) * 100.f));
        rightMeta = std::to_string(projectLoad.completed) + "/" +
                    std::to_string(projectLoad.total) + "  " +
                    std::to_string(pct) + "%";
      }

      ImFont *metaFont = fonts.monoSmall ? fonts.monoSmall : fonts.small;
      float rightMetaW = 0.f;
      if (!rightMeta.empty()) {
        if (metaFont)
          ui::PushFont(metaFont);
        const ImVec2 mts = ui::CalcTextSize(rightMeta.c_str());
        rightMetaW = mts.x;
        dl->AddText({b.x - padX - mts.x, detailY}, toU32(pal.accent),
                    rightMeta.c_str());
        if (metaFont)
          ui::PopFont();
      }

      const float detailMaxX =
          b.x - padX - (rightMetaW > 0.f ? rightMetaW + 10.f : 0.f);
      if (fonts.small)
        ui::PushFont(fonts.small);
      dl->PushClipRect({a.x + padX, detailY - 2.f},
                       {detailMaxX, detailY + 18.f}, true);
      dl->AddText({a.x + padX, detailY}, toU32(pal.textDim), detailText.c_str());
      dl->PopClipRect();
      if (fonts.small)
        ui::PopFont();

      // Sleek 5px rounded progress track with smooth sweep for indeterminate.
      const ImVec2 p0{a.x + padX, b.y - padY - 5.f};
      const ImVec2 p1{b.x - padX, b.y - padY};
      const float trackW = p1.x - p0.x;
      dl->AddRectFilled(p0, p1, toU32(pal.bgActive), 2.5f);
      if (projectLoad.indeterminate) {
        const float segW = trackW * 0.34f;
        const float phase = std::fmod(float(now) * 0.85f, 1.f);
        const float segX = p0.x - segW + (trackW + segW) * phase;
        dl->PushClipRect(p0, p1, true);
        dl->AddRectFilled({segX, p0.y}, {segX + segW, p1.y},
                          toU32(pal.accent), 2.5f);
        dl->PopClipRect();
      } else {
        const float frac = std::clamp(projectLoad.fraction, 0.f, 1.f);
        if (frac > 0.f) {
          const float fillW = std::max(5.f, trackW * frac);
          dl->AddRectFilled(p0, {std::min(p1.x, p0.x + fillW), p1.y},
                            toU32(pal.accent), 2.5f);
        }
      }
    }
    ui::End();
    ui::PopStyleVar(3);
    ui::PopStyleColor(2);
    baseY -= bh + 10.f;
  }

  if (importQueueSize > 0) {
    float bw = 240.f, bh = 34.f;
    ImVec2 a{rightX - bw, baseY - bh};
    ImVec2 b{rightX, baseY};
    fg->AddRectFilled(a, b, toU32(pal.bgPopup, 0.96f), 5.f);
    fg->AddRect(a, b, toU32(pal.accent, 0.7f), 5.f, 0, 1.f);
    char lbl[64];
    snprintf(lbl, sizeof(lbl), "Импорт моделей: %zu...", importQueueSize);
    fg->AddText({a.x + 12.f, a.y + 6.f}, toU32(pal.text), lbl);
    float pulse = 0.5f + 0.5f * std::sin(float(now) * 5.f);
    fg->AddRectFilled({a.x + 12.f, b.y - 7.f}, {b.x - 12.f, b.y - 4.f},
                      toU32(pal.bgActive), 2.f);
    float barW = (bw - 24.f) * 0.45f;
    float barX = a.x + 12.f + ((bw - 24.f) - barW) * pulse;
    fg->AddRectFilled({barX, b.y - 7.f}, {barX + barW, b.y - 4.f},
                      toU32(pal.accent), 2.f);
    baseY -= bh + 8.f;
  }

  for (auto it = state.toasts.rbegin(); it != state.toasts.rend(); ++it) {
    ImVec4 col = pal.info;
    Icon ic = Icon::Info;
    if (it->level == ToastMessage::Level::Success) {
      col = pal.success;
      ic = Icon::Check;
    } else if (it->level == ToastMessage::Level::Warning) {
      col = pal.warning;
      ic = Icon::Warning;
    } else if (it->level == ToastMessage::Level::Error) {
      col = pal.danger;
      ic = Icon::Error;
    }
    ImVec2 ts = ui::CalcTextSize(it->text.c_str());
    float tw = std::clamp(ts.x + 42.f, 160.f, 440.f);
    float th = 30.f;
    ImVec2 a{rightX - tw, baseY - th};
    ImVec2 b{rightX, baseY};
    fg->AddRectFilled(a, b, toU32(pal.bgPopup, 0.96f), 5.f);
    fg->AddRect(a, b, toU32(col, 0.6f), 5.f, 0, 1.f);
    fg->AddRectFilled({a.x, a.y + 4.f}, {a.x + 3.f, b.y - 4.f}, toU32(col), 2.f);
    drawIcon(fg, ic, {a.x + 17.f, (a.y + b.y) * 0.5f}, 14.f, toU32(col), 1.4f);
    fg->PushClipRect({a.x + 28.f, a.y}, {b.x - 8.f, b.y}, true);
    fg->AddText({a.x + 30.f, a.y + (th - ts.y) * 0.5f}, toU32(pal.text),
                it->text.c_str());
    fg->PopClipRect();
    baseY -= th + 6.f;
  }
}

} // namespace fr
