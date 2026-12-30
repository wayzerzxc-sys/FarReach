#pragma once
#include "reflect_json.hpp"
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace fr::mcp {

namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr const char *kProtocolVersion = "2.0.0";
inline constexpr int kDefaultLimit = 50;
inline constexpr int kMaxLimit = 500;

struct McpError : std::runtime_error {
  std::string code;
  std::string field;
  std::string op;
  McpError(std::string c, std::string msg, std::string f = {},
           std::string o = {})
      : std::runtime_error(std::move(msg)), code(std::move(c)),
        field(std::move(f)), op(std::move(o)) {}
  Json toJson() const {
    Json j = {{"code", code}, {"message", what()}};
    if (!field.empty())
      j["field"] = field;
    if (!op.empty())
      j["op"] = op;
    return j;
  }
};

struct EventEntry {
  uint64_t cursor = 0;
  std::string type;
  Json data;
  double time = 0.0;
};

class EventLog {
public:
  uint64_t push(const std::string &type, Json data, double now = 0.0);
  Json since(uint64_t cursor, size_t limit = 100) const;
  uint64_t latestCursor() const { return nextCursor_ > 0 ? nextCursor_ - 1 : 0; }
  void clear();

private:
  std::deque<EventEntry> entries_;
  uint64_t nextCursor_ = 1;
  size_t maxEntries_ = 512;
};

// Utility helpers for JSON shaping & safety.
Json xyz(const glm::vec3 &v);
Json xyz(const glm::dvec3 &v);
glm::vec3 parseVec3(const Json &j, const char *field = "");
glm::dvec3 parseDVec3(const Json &j, const char *field = "");
Json projectFields(const Json &obj, const Json &fields);
Json paginateArray(const Json &items, const Json &req, int defaultLimit = kDefaultLimit);
bool isIrreversibleOp(std::string_view op);
std::string toLowerAscii(std::string s);
bool containsCaseInsensitive(std::string_view haystack, std::string_view needle);

// Strict project-root confinement helper.
fs::path resolveInsideProject(const fs::path &root, std::string_view relOrAbs,
                              bool mustExist = true, bool allowCreateParent = false);

// Resolve a JSON error from ReflectError.
[[noreturn]] void throwReflectError(const ReflectError &err,
                                    const std::string &op = {});

} // namespace fr::mcp
