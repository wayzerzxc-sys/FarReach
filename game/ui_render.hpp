#pragma once
#include "ui_context.hpp"
#include <Game.hpp>
#include <imgui.h>
#include <memory>

namespace fr {

class UIRenderer {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  UIRenderer();
  ~UIRenderer();

  void clear(Engine &engine);
  void releaseUnused(Engine &engine);
  void tickAndRender(Engine &engine, Game &game, ImDrawList *draw, float vx,
                     float vy, float vw, float vh, float unscaledDt,
                     ImFont *defaultFont, ImFont *defaultBold,
                     bool interactive);
};

} // namespace fr
