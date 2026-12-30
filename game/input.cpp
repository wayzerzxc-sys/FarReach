#include <GLFW/glfw3.h>
#include <Game.hpp>
namespace fr {
void Input::title(Engine &e, const char *text) {
  glfwSetWindowTitle(static_cast<GLFWwindow *>(e.nativeWindow()), text);
}
Actions Input::poll(Engine &e, float dt, bool active, bool freeLook) {
  auto *w = static_cast<GLFWwindow *>(e.nativeWindow());
  Actions a;
  if (!active || !glfwGetWindowAttrib(w, GLFW_FOCUSED)) {
    if (tracking)
      glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    tracking = false;
    held = false;
    return a;
  }
  auto key = [&](int k) { return glfwGetKey(w, k) == GLFW_PRESS; };
  a.move = {key(GLFW_KEY_D) - key(GLFW_KEY_A),
            key(GLFW_KEY_W) - key(GLFW_KEY_S)};
  a.sprint = key(GLFW_KEY_LEFT_SHIFT) || key(GLFW_KEY_RIGHT_SHIFT);
  a.fire = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
  bool down = key(GLFW_KEY_SPACE);
  glm::dvec2 xy;
  glfwGetCursorPos(w, &xy.x, &xy.y);
  bool aiming =
      freeLook || glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
  if (aiming != tracking) {
    glfwSetInputMode(w, GLFW_CURSOR,
                     aiming ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (glfwRawMouseMotionSupported())
      glfwSetInputMode(w, GLFW_RAW_MOUSE_MOTION,
                       aiming ? GLFW_TRUE : GLFW_FALSE);
    glfwGetCursorPos(w, &xy.x, &xy.y);
  }
  if (aiming && tracking)
    a.look = glm::vec2(xy - last) * .16f;
  tracking = aiming;
  last = xy;
  GLFWgamepadstate pad{};
  for (int id = 0; id <= GLFW_JOYSTICK_LAST; id++)
    if (glfwGetGamepadState(id, &pad)) {
      auto axis = [&](int i) {
        float x = pad.axes[i];
        return std::abs(x) < .16f
                   ? 0.f
                   : std::copysign((std::abs(x) - .16f) / .84f, x);
      };
      a.move += glm::vec2(axis(0), -axis(1));
      a.look += glm::vec2(axis(2), axis(3)) * dt * 130.f;
      down |= pad.buttons[GLFW_GAMEPAD_BUTTON_A] != 0;
      a.sprint |= pad.buttons[GLFW_GAMEPAD_BUTTON_LEFT_THUMB] != 0;
      a.fire |= pad.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > .1f;
      break;
    }
  if (glm::length(a.move) > 1)
    a.move = glm::normalize(a.move);
  a.jump = down && !held;
  held = down;
  return a;
}
} // namespace fr
