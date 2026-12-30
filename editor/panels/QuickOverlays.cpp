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
                       size_t importQueueSize, const ThemePalette &pal,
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
