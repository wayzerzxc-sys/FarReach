#include "internal.hpp"
#include <GLFW/glfw3.h>
#include <chrono>
#include <ctime>
#include <random>
#include <string_view>
#include <thread>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

constexpr size_t kMaxClipboardBytes = 64 * 1024;
constexpr size_t kMaxDateFmtBytes = 128;
constexpr size_t kMaxDateOutBytes = 256;

const std::chrono::steady_clock::time_point kStartTime =
    std::chrono::steady_clock::now();

ScriptContext &sctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

bool safeLocalTime(std::time_t tt, std::tm &out) {
#ifdef _WIN32
  return localtime_s(&out, &tt) == 0;
#else
  return localtime_r(&tt, &out) != nullptr;
#endif
}

bool isSafeDateFormat(std::string_view fmt) {
  if (fmt.size() > kMaxDateFmtBytes)
    return false;
  for (size_t i = 0; i < fmt.size(); ++i) {
    if (fmt[i] != '%')
      continue;
    if (++i >= fmt.size())
      return false; // Trailing '%'
    char c = fmt[i];
#ifdef _WIN32
    if (c == '#') {
      if (++i >= fmt.size())
        return false;
      c = fmt[i];
    }
#endif
    switch (c) {
    case 'a': case 'A': case 'b': case 'B': case 'c': case 'd':
    case 'H': case 'I': case 'j': case 'm': case 'M': case 'p':
    case 'S': case 'U': case 'w': case 'W': case 'x': case 'X':
    case 'y': case 'Y': case 'Z': case '%': case 'e': case 'F':
    case 'T': case 'R': case 'D': case 'n': case 't': case 'u':
    case 'V': case 'G': case 'g':
      break;
    default:
      return false;
    }
  }
  return true;
}

int systemTime(lua_State *L) {
  using Clock = std::chrono::system_clock;
  const double sec =
      std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
  lua_pushnumber(L, sec);
  return 1;
}

int systemDate(lua_State *L) {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
  if (!safeLocalTime(now, local))
    return luaL_error(L, "system.date: localtime failed");

  if (lua_isnoneornil(L, 1)) {
    lua_createtable(L, 0, 9);
    auto setI = [&](const char *k, lua_Integer v) {
      lua_pushinteger(L, v);
      lua_setfield(L, -2, k);
    };
    setI("year", local.tm_year + 1900);
    setI("month", local.tm_mon + 1);
    setI("day", local.tm_mday);
    setI("hour", local.tm_hour);
    setI("min", local.tm_min);
    setI("sec", local.tm_sec);
    setI("wday", local.tm_wday + 1);
    setI("yday", local.tm_yday + 1);
    lua_pushboolean(L, local.tm_isdst > 0);
    lua_setfield(L, -2, "isdst");
    return 1;
  }

  size_t fmtLen = 0;
  const char *fmt = luaL_checklstring(L, 1, &fmtLen);
  std::string_view sv(fmt, fmtLen);
  if (!isSafeDateFormat(sv))
    return luaL_error(L, "system.date: invalid or unsupported format string");

  if (sv.empty()) {
    lua_pushliteral(L, "");
    return 1;
  }

  char buf[kMaxDateOutBytes + 1]{};
  const size_t n = std::strftime(buf, kMaxDateOutBytes, fmt, &local);
  if (n == 0) {
    // Empty output or exceeded 256-byte cap.
    lua_pushliteral(L, "");
    return 1;
  }
  lua_pushlstring(L, buf, n);
  return 1;
}

int systemUptime(lua_State *L) {
  const double sec =
      std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                    kStartTime)
          .count();
  lua_pushnumber(L, sec);
  return 1;
}

int systemPlatform(lua_State *L) {
#if defined(_WIN32)
  lua_pushliteral(L, "windows");
#elif defined(__APPLE__)
  lua_pushliteral(L, "macos");
#elif defined(__linux__)
  lua_pushliteral(L, "linux");
#else
  lua_pushliteral(L, "unknown");
#endif
  return 1;
}

int systemCpuCount(lua_State *L) {
  lua_pushinteger(L, lua_Integer(std::thread::hardware_concurrency()));
  return 1;
}

int systemScreenSize(lua_State *L) {
  const Engine *eng = sctx(L).shared.engine;
  uint32_t w = 0, h = 0;
  if (eng) {
    const auto ext = eng->extent();
    w = ext.first;
    h = ext.second;
  }
  lua_createtable(L, 0, 2);
  lua_pushinteger(L, lua_Integer(w));
  lua_setfield(L, -2, "width");
  lua_pushinteger(L, lua_Integer(h));
  lua_setfield(L, -2, "height");
  return 1;
}

int systemClipboardGet(lua_State *L) {
  const Engine *eng = sctx(L).shared.engine;
  if (!eng || !eng->nativeWindow()) {
    lua_pushliteral(L, "");
    return 1;
  }
  auto *win = static_cast<GLFWwindow *>(eng->nativeWindow());
  const char *text = glfwGetClipboardString(win);
  lua_pushstring(L, text ? text : "");
  return 1;
}

int systemClipboardSet(lua_State *L) {
  size_t len = 0;
  const char *text = luaL_checklstring(L, 1, &len);
  const Engine *eng = sctx(L).shared.engine;
  if (!eng || !eng->nativeWindow())
    return 0;
  auto *win = static_cast<GLFWwindow *>(eng->nativeWindow());
  if (len > kMaxClipboardBytes) {
    std::string capped(text, kMaxClipboardBytes);
    glfwSetClipboardString(win, capped.c_str());
  } else {
    glfwSetClipboardString(win, text);
  }
  return 0;
}

int systemRandomSeed(lua_State *L) {
  const uint64_t t = static_cast<uint64_t>(
      std::chrono::steady_clock::now().time_since_epoch().count());
  std::random_device rd;
  const uint64_t r = (uint64_t(rd()) << 32) ^ uint64_t(rd());
  const lua_Integer seed = static_cast<lua_Integer>((t ^ r) & 0x7fffffffffffffffULL);
  lua_pushinteger(L, seed);
  return 1;
}

} // namespace

void bindSystemApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg systemApi[] = {{"time", systemTime},
                          {"date", systemDate},
                          {"uptime", systemUptime},
                          {"platform", systemPlatform},
                          {"cpu_count", systemCpuCount},
                          {"screen_size", systemScreenSize},
                          {"clipboard_get", systemClipboardGet},
                          {"clipboard_set", systemClipboardSet},
                          {"random_seed", systemRandomSeed},
                          {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, systemApi, 1);
  lua_setglobal(L, "system");
}

} // namespace fr
