#pragma once
#include <Game.hpp>
#include <imgui.h>

namespace fr {
void linearizeDrawData(ImDrawData *data);
void drawGameHud(Game &game, ImDrawList *draw, float vx, float vy, float vw,
                 float vh, ImFont *font, ImFont *bold, bool interactive);
} // namespace fr
