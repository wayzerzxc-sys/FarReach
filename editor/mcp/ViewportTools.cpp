#include "ViewportTools.hpp"
#include "EntityTools.hpp"
#include "../tools/Picking.hpp"
#include <algorithm>

namespace fr::mcp {
namespace {

ViewportRect toVpRect(const McpHost &host) {
  auto r = host.viewportRect();
  return {r[0], r[1], std::max(4.f, r[2]), std::max(4.f, r[3])};
}

} // namespace

Json handleCamera(McpHost &host, const Json &req) {
  std::string action = req.value("action", std::string{"get"});
  auto &d = host.doc();
  if (action == "get") {
    return {{"position", xyz(d.camera.position)},
            {"yaw", d.yaw},
            {"pitch", d.pitch},
            {"fov", d.camera.verticalFov}};
  }
  if (action == "set") {
    if (req.contains("position")) d.camera.position = parseDVec3(req.at("position"), "position");
    if (req.contains("yaw")) d.yaw = req.at("yaw").get<float>();
    if (req.contains("pitch")) d.pitch = std::clamp(req.at("pitch").get<float>(), -89.f, 89.f);
    if (req.contains("fov")) d.camera.verticalFov = std::clamp(req.at("fov").get<float>(), 20.f, 120.f);
    d.camera.rotation = orientation(d.yaw, d.pitch);
    return {{"position", xyz(d.camera.position)}, {"yaw", d.yaw}, {"pitch", d.pitch}, {"fov", d.camera.verticalFov}};
  }
  if (action == "preset") {
    std::string view = toLowerAscii(req.at("view").get<std::string>());
    glm::dvec3 target{};
    if (req.contains("entity")) {
      auto re = resolveEntity(host, req.at("entity"));
      if (re.editIndex >= 0) target = d.objects[re.editIndex].pos;
    } else if (req.contains("target")) {
      target = parseDVec3(req.at("target"), "target");
    }
    double dist = req.value("distance", 10.0);
    if (view == "top") { d.yaw = 0.f; d.pitch = -89.f; }
    else if (view == "bottom") { d.yaw = 0.f; d.pitch = 89.f; }
    else if (view == "front") { d.yaw = 0.f; d.pitch = 0.f; }
    else if (view == "back") { d.yaw = 180.f; d.pitch = 0.f; }
    else if (view == "left") { d.yaw = -90.f; d.pitch = 0.f; }
    else if (view == "right") { d.yaw = 90.f; d.pitch = 0.f; }
    else if (view == "perspective") { d.yaw = 32.f; d.pitch = -20.f; }
    else throw McpError("invalid_argument", "Unknown camera view preset: " + view, "view");
    d.camera.rotation = orientation(d.yaw, d.pitch);
    d.camera.position = target - glm::dvec3(d.camera.rotation * glm::vec3(0, 0, -float(dist)));
    return {{"view", view}, {"position", xyz(d.camera.position)}, {"yaw", d.yaw}, {"pitch", d.pitch}};
  }
  if (action == "focus") {
    auto re = resolveEntity(host, req.at("entity"));
    if (re.editIndex >= 0) host.focusObject(re.editIndex);
    return {{"focused", re.guid}};
  }
  throw McpError("unknown_action", "Unknown camera action: " + action);
}

Json handleViewportQuery(McpHost &host, const Json &req) {
  std::string action = req.value("action", std::string{"visible"});
  ViewportRect vp = toVpRect(host);
  const Camera &cam = host.doc().camera;

  if (action == "world_to_screen") {
    glm::dvec3 wp = parseDVec3(req.at("position"), "position");
    ImVec2 sp{}; float depth = 0.f;
    bool vis = projectPoint(cam, vp, wp, sp, &depth);
    return {{"visible", vis}, {"screen", {sp.x, sp.y}}, {"depth", depth},
            {"viewport", {vp.x, vp.y, vp.w, vp.h}}};
  }
  if (action == "screen_to_world") {
    float sx = req.at("x").get<float>();
    float sy = req.at("y").get<float>();
    Ray ray = screenToRay(cam, vp, {sx, sy});
    return {{"origin", xyz(ray.origin)}, {"direction", xyz(ray.dir)}};
  }
  if (action == "pick") {
    float sx = req.at("x").get<float>();
    float sy = req.at("y").get<float>();
    int idx = pickObject(host.doc(), host.selection(), cam, vp, {sx, sy},
                         host.pickCache());
    if (idx < 0 || idx >= int(host.doc().objects.size()))
      return {{"hit", false}};
    return {{"hit", true}, {"id", idx}, {"guid", host.doc().objects[idx].guid},
            {"name", host.doc().objects[idx].name}};
  }
  if (action == "visible" || action == "screen_bounds") {
    Json arr = Json::array();
    const PickModelCache *cache = host.pickCache();
    for (int i = 0; i < int(host.doc().objects.size()); ++i) {
      const auto &o = host.doc().objects[i];
      if (!o.enabled) continue;
      const ObjectBounds b = objectBounds(o, cache);
      ImVec2 center{}; float depth = 0.f;
      if (!projectPoint(cam, vp, b.center, center, &depth)) continue;
      if (action == "visible") {
        if (center.x < vp.x || center.x > vp.x + vp.w || center.y < vp.y || center.y > vp.y + vp.h)
          continue;
        arr.push_back({{"id", i}, {"guid", o.guid}, {"name", o.name}, {"depth", depth},
                       {"screen", {center.x, center.y}}});
      } else {
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        int projCount = 0;
        for (int sx : {-1, 1})
          for (int sy : {-1, 1})
            for (int sz : {-1, 1}) {
              ImVec2 sp{};
              glm::dvec3 corner =
                  b.center +
                  glm::dvec3(b.rotation *
                             glm::vec3(b.halfExtents.x * sx,
                                       b.halfExtents.y * sy,
                                       b.halfExtents.z * sz));
              if (projectPoint(cam, vp, corner, sp)) {
                minX = std::min(minX, sp.x); maxX = std::max(maxX, sp.x);
                minY = std::min(minY, sp.y); maxY = std::max(maxY, sp.y);
                ++projCount;
              }
            }
        if (projCount > 0 && maxX >= vp.x && minX <= vp.x + vp.w &&
            maxY >= vp.y && minY <= vp.y + vp.h)
          arr.push_back({{"guid", o.guid}, {"name", o.name},
                         {"min", {minX, minY}}, {"max", {maxX, maxY}}});
      }
    }
    return paginateArray(arr, req, 100);
  }
  throw McpError("unknown_action", "Unknown viewport action: " + action);
}

Json handleDebugOverlays(McpHost &host, const Json &req) {
  auto &p = host.prefs();
  if (req.contains("set") && req.at("set").is_object()) {
    const auto &s = req.at("set");
    if (s.contains("showGrid")) p.showGrid = s.at("showGrid").get<bool>();
    if (s.contains("showBoundingBox")) p.showBoundingBox = s.at("showBoundingBox").get<bool>();
    if (s.contains("showColliders")) p.showColliders = s.at("showColliders").get<bool>();
    if (s.contains("showLightGizmos")) p.showLightGizmos = s.at("showLightGizmos").get<bool>();
    if (s.contains("showLights")) p.showLightGizmos = s.at("showLights").get<bool>();
    if (s.contains("showSkeleton")) p.showSkeleton = s.at("showSkeleton").get<bool>();
    if (s.contains("showBoneNames")) p.showBoneNames = s.at("showBoneNames").get<bool>();
    if (s.contains("showIKTargets")) p.showIKTargets = s.at("showIKTargets").get<bool>();
    if (s.contains("showFootRays")) p.showFootRays = s.at("showFootRays").get<bool>();
    if (s.contains("showRootMotionPath")) p.showRootMotionPath = s.at("showRootMotionPath").get<bool>();
  }
  return {{"showGrid", p.showGrid},
          {"showBoundingBox", p.showBoundingBox},
          {"showColliders", p.showColliders},
          {"showLightGizmos", p.showLightGizmos},
          {"showSkeleton", p.showSkeleton},
          {"showBoneNames", p.showBoneNames},
          {"showIKTargets", p.showIKTargets},
          {"showFootRays", p.showFootRays},
          {"showRootMotionPath", p.showRootMotionPath}};
}

} // namespace fr::mcp
