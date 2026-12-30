#include "Protocol.hpp"
#include <algorithm>
#include <cctype>

namespace fr::mcp {

uint64_t EventLog::push(const std::string &type, Json data, double now) {
  uint64_t c = nextCursor_++;
  entries_.push_back({c, type, std::move(data), now});
  while (entries_.size() > maxEntries_)
    entries_.pop_front();
  return c;
}

Json EventLog::since(uint64_t cursor, size_t limit) const {
  Json arr = Json::array();
  size_t count = 0;
  uint64_t last = cursor;
  for (const auto &e : entries_) {
    if (e.cursor <= cursor)
      continue;
    if (count >= limit)
      break;
    arr.push_back(
        {{"cursor", e.cursor}, {"type", e.type}, {"data", e.data}, {"time", e.time}});
    last = e.cursor;
    ++count;
  }
  return {{"events", std::move(arr)},
          {"cursor", last},
          {"latest", latestCursor()},
          {"hasMore", last < latestCursor()}};
}

void EventLog::clear() { entries_.clear(); }

Json xyz(const glm::vec3 &v) { return Json::array({v.x, v.y, v.z}); }
Json xyz(const glm::dvec3 &v) { return Json::array({v.x, v.y, v.z}); }

glm::vec3 parseVec3(const Json &j, const char *field) {
  if (!j.is_array() || j.size() != 3)
    throw McpError("invalid_argument", "Expected [x, y, z] array",
                   field ? field : "");
  return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()};
}

glm::dvec3 parseDVec3(const Json &j, const char *field) {
  if (!j.is_array() || j.size() != 3)
    throw McpError("invalid_argument", "Expected [x, y, z] array",
                   field ? field : "");
  return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

Json projectFields(const Json &obj, const Json &fields) {
  if (!obj.is_object() || !fields.is_array() || fields.empty())
    return obj;
  Json out = Json::object();
  for (const auto &f : fields) {
    if (!f.is_string())
      continue;
    auto key = f.get<std::string>();
    if (obj.contains(key))
      out[key] = obj.at(key);
  }
  return out;
}

Json paginateArray(const Json &items, const Json &req, int defaultLimit) {
  const int total = items.is_array() ? int(items.size()) : 0;
  int offset = std::max(0, req.value("offset", 0));
  int limit = std::clamp(req.value("limit", defaultLimit), 1, kMaxLimit);
  Json slice = Json::array();
  for (int i = offset; i < total && i < offset + limit; ++i)
    slice.push_back(items.at(i));
  return {{"items", std::move(slice)},
          {"total", total},
          {"offset", offset},
          {"limit", limit},
          {"hasMore", (offset + limit) < total}};
}

bool isIrreversibleOp(std::string_view op) {
  return op == "build" || op == "project.build" || op == "project.save" ||
         op == "project.save_as" || op == "project.new" ||
         op == "project.open" || op == "project.recover" ||
         op == "project.switch_scene" || op == "asset.import" ||
         op == "asset.mkdir" || op == "asset.move" || op == "asset.rename" ||
         op == "asset.reimport" || op == "script.create" ||
         op == "script.write" || op == "script.patch" ||
         op == "playback" || op == "runtime.input" || op == "runtime.step" ||
         op == "shot" || op == "viewport.screenshot";
}

std::string toLowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool containsCaseInsensitive(std::string_view haystack,
                             std::string_view needle) {
  if (needle.empty())
    return true;
  auto h = toLowerAscii(std::string(haystack));
  auto n = toLowerAscii(std::string(needle));
  return h.find(n) != std::string::npos;
}

fs::path resolveInsideProject(const fs::path &root, std::string_view relOrAbs,
                              bool mustExist, bool allowCreateParent) {
  if (root.empty())
    throw McpError("no_project", "No active project directory");
  if (relOrAbs.empty() || relOrAbs.find('\0') != std::string_view::npos)
    throw McpError("invalid_path", "Empty or invalid path");
  std::error_code ec;
  fs::path canonRoot = fs::weakly_canonical(root, ec);
  if (ec)
    throw McpError("invalid_path", "Project root is invalid");
  fs::path raw = fs::u8path(std::string(relOrAbs));
  fs::path candidate = raw.is_absolute() ? raw : (canonRoot / raw);
  fs::path canonCand = fs::weakly_canonical(candidate, ec);
  if (ec)
    throw McpError("invalid_path", "Cannot resolve path");
  auto rel = fs::relative(canonCand, canonRoot, ec);
  if (ec || rel.is_absolute() || (!rel.empty() && *rel.begin() == ".."))
    throw McpError("access_denied",
                   "Path escapes active project directory");
  if (mustExist && !fs::exists(canonCand, ec))
    throw McpError("not_found", "File or directory does not exist: " +
                                    std::string(relOrAbs));
  if (allowCreateParent && !canonCand.parent_path().empty()) {
    fs::create_directories(canonCand.parent_path(), ec);
    if (ec)
      throw McpError("io_error", "Failed to create parent directory");
  }
  return canonCand;
}

[[noreturn]] void throwReflectError(const ReflectError &err,
                                    const std::string &op) {
  throw McpError(err.code.empty() ? "invalid_argument" : err.code, err.message,
                 err.field, op);
}

} // namespace fr::mcp
