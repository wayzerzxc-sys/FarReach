#include "hud_draw.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace fr {
namespace {
ImU32 toCol(const glm::vec4 &c, float alphaMul = 1.f) {
  auto ch = [](float v) {
    return uint32_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
  };
  return IM_COL32(ch(c.r), ch(c.g), ch(c.b), ch(c.a * alphaMul));
}
void textWithShadow(ImDrawList *d, ImFont *font, float size, ImVec2 pos,
                    ImU32 col, const char *text, float alpha = 1.f) {
  ImU32 shadow = IM_COL32(0, 0, 0, int(190 * std::clamp(alpha, 0.f, 1.f)));
  d->AddText(font, size, {pos.x + 1.f, pos.y + 1.5f}, shadow, text);
  d->AddText(font, size, pos, col, text);
}
} // namespace

void linearizeDrawData(ImDrawData *data) {
  if (!data)
    return;
  static const auto lut = []() {
    std::array<unsigned, 256> table{};
    for (int i = 0; i < 256; i++) {
      float x = i / 255.f;
      table[i] =
          unsigned(255 * (x <= .04045f ? x / 12.92f
                                       : std::pow((x + .055f) / 1.055f, 2.4f)) +
                   .5f);
    }
    return table;
  }();
  for (auto *list : data->CmdLists)
    for (auto &v : list->VtxBuffer) {
      auto c = v.col;
      v.col = (c & 0xff000000) | lut[c & 255] | (lut[(c >> 8) & 255] << 8) |
              (lut[(c >> 16) & 255] << 16);
    }
}

void drawGameHud(Game &game, ImDrawList *d, float vx, float vy, float vw,
                 float vh, ImFont *font, ImFont *bold, bool interactive) {
  if (!d || vw <= 1.f || vh <= 1.f)
    return;
  if (!font)
    font = ImGui::GetFont();
  if (!bold)
    bold = font;
  const auto &h = game.hud();
  d->PushClipRect({vx, vy}, {vx + vw, vy + vh}, true);
  const float cx = vx + vw * 0.5f;
  const float cy = vy + vh * 0.5f;

  // 1. Crosshair
  if (h.crosshair.enabled && !h.choice.active) {
    float sz = std::max(1.f, h.crosshair.size);
    float gap = std::max(0.f, h.crosshair.gap);
    ImU32 col = toCol(h.crosshair.color);
    ImU32 sh = IM_COL32(0, 0, 0, int(170 * std::clamp(h.crosshair.color.a, 0.f, 1.f)));
    auto line = [&](ImVec2 a, ImVec2 b) {
      d->AddLine(a, b, sh, 3.6f);
      d->AddLine(a, b, col, 1.8f);
    };
    line({cx - gap - sz, cy}, {cx - gap, cy});
    line({cx + gap, cy}, {cx + gap + sz, cy});
    line({cx, cy - gap - sz}, {cx, cy - gap});
    line({cx, cy + gap}, {cx, cy + gap + sz});
  }

  // 2. Custom bars
  for (const auto &[_, b] : h.bars) {
    if (b.w <= 0.f || b.h <= 0.f)
      continue;
    float bx = vx + b.x * vw;
    float by = vy + b.y * vh;
    float bw = b.w * vw;
    float bh = b.h * vh;
    float val = std::clamp(b.value, 0.f, 1.f);
    float rnd = std::min(bh * 0.35f, 6.f);
    d->AddRectFilled({bx, by}, {bx + bw, by + bh},
                     IM_COL32(14, 18, 24, int(195 * b.color.a)), rnd);
    if (val > 0.f)
      d->AddRectFilled({bx, by}, {bx + bw * val, by + bh}, toCol(b.color), rnd);
    d->AddRect({bx, by}, {bx + bw, by + bh},
               IM_COL32(255, 255, 255, int(65 * b.color.a)), rnd, 0, 1.f);
  }

  // 3. Custom texts
  for (const auto &[_, t] : h.texts) {
    if (t.text.empty())
      continue;
    float tx = vx + t.x * vw;
    float ty = vy + t.y * vh;
    float fsz = std::clamp(t.size, 8.f, 96.f);
    textWithShadow(d, font, fsz, {tx, ty}, toCol(t.color), t.text.c_str(),
                   t.color.a);
  }

  // 4. Interaction prompt
  if (!h.prompt.empty() && !h.choice.active) {
    float fsz = std::clamp(vh * 0.025f, 15.f, 22.f);
    ImVec2 sz = font->CalcTextSizeA(fsz, vw * 0.8f, 0.f, h.prompt.c_str());
    float padX = 16.f, padY = 8.f;
    float py = vy + vh * 0.72f - sz.y * 0.5f;
    ImVec2 a{cx - sz.x * 0.5f - padX, py - padY};
    ImVec2 b{cx + sz.x * 0.5f + padX, py + sz.y + padY};
    d->AddRectFilled(a, b, IM_COL32(15, 20, 27, 210), 8.f);
    d->AddRect(a, b, IM_COL32(82, 226, 191, 140), 8.f, 0, 1.2f);
    textWithShadow(d, font, fsz, {cx - sz.x * 0.5f, py},
                   IM_COL32(240, 246, 250, 255), h.prompt.c_str());
  }

  // 5. Subtitle
  if (!h.subtitle.text.empty()) {
    float alpha = 1.f;
    if (h.subtitle.duration > 0.f && h.subtitle.remaining < 0.5f)
      alpha = std::clamp(h.subtitle.remaining / 0.5f, 0.f, 1.f);
    if (alpha > 0.01f) {
      float fsz = std::clamp(vh * 0.026f, 16.f, 24.f);
      float spkSz = fsz * 0.84f;
      float wrapW = vw * 0.68f;
      ImVec2 tSz =
          font->CalcTextSizeA(fsz, wrapW, wrapW, h.subtitle.text.c_str());
      ImVec2 sSz{0, 0};
      bool hasSpeaker = !h.subtitle.speaker.empty();
      if (hasSpeaker)
        sSz = bold->CalcTextSizeA(spkSz, wrapW, 0.f, h.subtitle.speaker.c_str());
      float boxW = std::max(tSz.x, sSz.x) + 34.f;
      float boxH = tSz.y + (hasSpeaker ? sSz.y + 4.f : 0.f) + 20.f;
      float by = vy + vh * 0.90f - boxH;
      ImVec2 a{cx - boxW * 0.5f, by};
      ImVec2 b{cx + boxW * 0.5f, by + boxH};
      d->AddRectFilled(a, b, IM_COL32(10, 14, 20, int(205 * alpha)), 8.f);
      float ty = by + 10.f;
      if (hasSpeaker) {
        d->AddText(bold, spkSz, {cx - sSz.x * 0.5f, ty},
                   IM_COL32(82, 226, 191, int(255 * alpha)),
                   h.subtitle.speaker.c_str());
        ty += sSz.y + 4.f;
      }
      ImU32 col = IM_COL32(244, 247, 250, int(255 * alpha));
      d->AddText(font, fsz, {cx - tSz.x * 0.5f, ty}, col,
                 h.subtitle.text.c_str(), nullptr, wrapW);
    }
  }

  // 6. Interactive choice menu
  if (h.choice.active && !h.choice.options.empty()) {
    auto &io = ImGui::GetIO();
    float titleSz = std::clamp(vh * 0.028f, 17.f, 25.f);
    float optSz = std::clamp(vh * 0.024f, 15.f, 21.f);
    float cardW = std::clamp(vw * 0.44f, 280.f, 560.f);
    float rowH = optSz + 18.f;
    float headerH = h.choice.title.empty() ? 16.f : titleSz + 28.f;
    float totalH =
        headerH + float(h.choice.options.size()) * (rowH + 8.f) + 12.f;
    float x0 = cx - cardW * 0.5f;
    float y0 = cy - totalH * 0.5f;
    d->AddRectFilled({x0, y0}, {x0 + cardW, y0 + totalH},
                     IM_COL32(16, 20, 27, 232), 10.f);
    d->AddRect({x0, y0}, {x0 + cardW, y0 + totalH},
               IM_COL32(82, 226, 191, 130), 10.f, 0, 1.4f);
    float y = y0 + 16.f;
    if (!h.choice.title.empty()) {
      d->AddText(bold, titleSz, {x0 + 20.f, y}, IM_COL32(242, 246, 250, 255),
                 h.choice.title.c_str());
      y += titleSz + 12.f;
    }
    int clicked = 0;
    for (int i = 0; i < int(h.choice.options.size()); ++i) {
      ImVec2 ra{x0 + 16.f, y};
      ImVec2 rb{x0 + cardW - 16.f, y + rowH};
      bool hovered = interactive && io.MousePos.x >= ra.x &&
                     io.MousePos.x <= rb.x && io.MousePos.y >= ra.y &&
                     io.MousePos.y <= rb.y;
      bool activeRow = hovered || i == h.choice.highlighted;
      d->AddRectFilled(ra, rb,
                       activeRow ? IM_COL32(34, 78, 74, 240)
                                 : IM_COL32(28, 34, 44, 220),
                       6.f);
      if (activeRow)
        d->AddRect(ra, rb, IM_COL32(82, 226, 191, 210), 6.f, 0, 1.2f);
      std::string line =
          std::to_string(i + 1) + ".  " + h.choice.options[size_t(i)];
      d->AddText(font, optSz, {ra.x + 14.f, ra.y + 9.f},
                 activeRow ? IM_COL32(255, 255, 255, 255)
                           : IM_COL32(215, 224, 232, 255),
                 line.c_str());
      if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        clicked = i + 1;
      y += rowH + 8.f;
    }
    if (clicked > 0)
      game.selectChoice(clicked);
  }

  d->PopClipRect();
}
} // namespace fr
