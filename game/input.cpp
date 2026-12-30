#include <GLFW/glfw3.h>
#include <Game.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>

namespace fr {
namespace {
struct KeyEntry {
  const char *name;
  int glfwA;
  int glfwB; // optional second key (e.g. right shift/ctrl/alt)
};
constexpr KeyEntry kKeys[] = {
    {"a", GLFW_KEY_A, 0},
    {"b", GLFW_KEY_B, 0},
    {"c", GLFW_KEY_C, 0},
    {"d", GLFW_KEY_D, 0},
    {"e", GLFW_KEY_E, 0},
    {"f", GLFW_KEY_F, 0},
    {"g", GLFW_KEY_G, 0},
    {"h", GLFW_KEY_H, 0},
    {"i", GLFW_KEY_I, 0},
    {"j", GLFW_KEY_J, 0},
    {"k", GLFW_KEY_K, 0},
    {"l", GLFW_KEY_L, 0},
    {"m", GLFW_KEY_M, 0},
    {"n", GLFW_KEY_N, 0},
    {"o", GLFW_KEY_O, 0},
    {"p", GLFW_KEY_P, 0},
    {"q", GLFW_KEY_Q, 0},
    {"r", GLFW_KEY_R, 0},
    {"s", GLFW_KEY_S, 0},
    {"t", GLFW_KEY_T, 0},
    {"u", GLFW_KEY_U, 0},
    {"v", GLFW_KEY_V, 0},
    {"w", GLFW_KEY_W, 0},
    {"x", GLFW_KEY_X, 0},
    {"y", GLFW_KEY_Y, 0},
    {"z", GLFW_KEY_Z, 0},
    {"0", GLFW_KEY_0, GLFW_KEY_KP_0},
    {"1", GLFW_KEY_1, GLFW_KEY_KP_1},
    {"2", GLFW_KEY_2, GLFW_KEY_KP_2},
    {"3", GLFW_KEY_3, GLFW_KEY_KP_3},
    {"4", GLFW_KEY_4, GLFW_KEY_KP_4},
    {"5", GLFW_KEY_5, GLFW_KEY_KP_5},
    {"6", GLFW_KEY_6, GLFW_KEY_KP_6},
    {"7", GLFW_KEY_7, GLFW_KEY_KP_7},
    {"8", GLFW_KEY_8, GLFW_KEY_KP_8},
    {"9", GLFW_KEY_9, GLFW_KEY_KP_9},
    {"tab", GLFW_KEY_TAB, 0},
    {"ctrl", GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL},
    {"alt", GLFW_KEY_LEFT_ALT, GLFW_KEY_RIGHT_ALT},
    {"shift", GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT},
    {"space", GLFW_KEY_SPACE, 0},
    {"enter", GLFW_KEY_ENTER, GLFW_KEY_KP_ENTER},
    {"esc", GLFW_KEY_ESCAPE, 0},
    {"up", GLFW_KEY_UP, 0},
    {"down", GLFW_KEY_DOWN, 0},
    {"left", GLFW_KEY_LEFT, 0},
    {"right", GLFW_KEY_RIGHT, 0},
    {"backspace", GLFW_KEY_BACKSPACE, 0},
    {"f1", GLFW_KEY_F1, 0},
    {"f2", GLFW_KEY_F2, 0},
    {"f3", GLFW_KEY_F3, 0},
    {"f4", GLFW_KEY_F4, 0},
    {"f5", GLFW_KEY_F5, 0},
    {"f6", GLFW_KEY_F6, 0},
    {"f7", GLFW_KEY_F7, 0},
    {"f8", GLFW_KEY_F8, 0},
    {"f9", GLFW_KEY_F9, 0},
    {"f10", GLFW_KEY_F10, 0},
    {"f11", GLFW_KEY_F11, 0},
    {"f12", GLFW_KEY_F12, 0},
};
static_assert(std::size(kKeys) <= 64, "Key bitmask fits in uint64_t");
} // namespace

int keyBit(std::string_view name) {
  std::string lower;
  lower.reserve(name.size());
  for (unsigned char c : name)
    lower.push_back(char(std::tolower(c)));
  if (lower == "escape")
    lower = "esc";
  else if (lower == "return")
    lower = "enter";
  else if (lower == "control" || lower == "lctrl" || lower == "rctrl")
    lower = "ctrl";
  else if (lower == "lshift" || lower == "rshift")
    lower = "shift";
  else if (lower == "lalt" || lower == "ralt")
    lower = "alt";
  for (size_t i = 0; i < std::size(kKeys); ++i)
    if (lower == kKeys[i].name)
      return int(i);
  return -1;
}

void Input::title(Engine &e, const char *text) {
  glfwSetWindowTitle(static_cast<GLFWwindow *>(e.nativeWindow()), text);
}
Actions Input::poll(Engine &e, float dt, bool active, bool freeLook,
                     float sensitivity,
                     const std::map<std::string, std::string> *bindings,
                     std::optional<bool> cursorVisibleOverride,
                     std::optional<bool> cursorLockedOverride) {
  auto *w = static_cast<GLFWwindow *>(e.nativeWindow());
  Actions a;
  if (!active || !glfwGetWindowAttrib(w, GLFW_FOCUSED)) {
    if (tracking || cursorHidden) {
      glfwSetInputMode(w, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      if (glfwRawMouseMotionSupported())
        glfwSetInputMode(w, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
    }
    tracking = false;
    cursorHidden = false;
    held = false;
    prevKeys = 0;
    return a;
  }
  auto key = [&](int k) { return glfwGetKey(w, k) == GLFW_PRESS; };
  uint64_t mask = 0;
  for (size_t i = 0; i < std::size(kKeys); ++i) {
    bool down = key(kKeys[i].glfwA) || (kKeys[i].glfwB && key(kKeys[i].glfwB));
    if (down)
      mask |= (uint64_t(1) << i);
  }
  a.keysDown = mask;
  a.keysPressed = mask & ~prevKeys;
  if (a.keysPressed != 0) {
    for (size_t i = 0; i < std::size(kKeys); ++i) {
      if (a.keysPressed & (uint64_t(1) << i)) {
        a.lastKeyPressed = kKeys[i].name;
        break;
      }
    }
  }
  prevKeys = mask;

  auto actionDown = [&](const char *action, const char *defKey) -> bool {
    std::string kname = defKey;
    if (bindings) {
      if (auto it = bindings->find(action);
          it != bindings->end() && !it->second.empty())
        kname = it->second;
    }
    int bit = keyBit(kname);
    if (bit >= 0)
      return (mask & (uint64_t(1) << bit)) != 0;
    return false;
  };

  a.move = {float(actionDown("right", "d")) - float(actionDown("left", "a")),
            float(actionDown("forward", "w")) -
                float(actionDown("backward", "s"))};
  a.sprint = actionDown("sprint", "shift");
  a.fire = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
  bool down = actionDown("jump", "space");
  glm::dvec2 xy;
  glfwGetCursorPos(w, &xy.x, &xy.y);

  bool aiming = cursorLockedOverride.has_value()
                    ? *cursorLockedOverride
                    : (freeLook || glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS);
  bool hideCursor = cursorVisibleOverride.has_value()
                        ? !*cursorVisibleOverride
                        : aiming;
  int desiredMode = aiming ? GLFW_CURSOR_DISABLED
                           : (hideCursor ? GLFW_CURSOR_HIDDEN
                                         : GLFW_CURSOR_NORMAL);
  if (aiming != tracking || hideCursor != cursorHidden) {
    glfwSetInputMode(w, GLFW_CURSOR, desiredMode);
    if (glfwRawMouseMotionSupported())
      glfwSetInputMode(w, GLFW_RAW_MOUSE_MOTION,
                       aiming ? GLFW_TRUE : GLFW_FALSE);
    glfwGetCursorPos(w, &xy.x, &xy.y);
  }
  float sens = std::clamp(sensitivity, 0.05f, 10.f);
  if (aiming && tracking)
    a.look = glm::vec2(xy - last) * (0.16f * sens);
  tracking = aiming;
  cursorHidden = hideCursor;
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
      a.look += glm::vec2(axis(2), axis(3)) * dt * 130.f * sens;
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
