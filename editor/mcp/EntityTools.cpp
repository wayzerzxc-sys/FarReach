#include "EntityTools.hpp"
#include "ComponentRegistry.hpp"
#include "../tools/Picking.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace fr::mcp {
namespace {

ComponentTarget makeTarget(McpHost &host, const ResolvedEntity &re) {
  ComponentTarget t;
  t.projectDir = host.projectRoot();
  if (host.isPlaying() && host.liveGame()) {
    t.game = host.liveGame();
    t.registry = &t.game->mutableRegistry();
    t.entity = re.runtime;
  } else if (re.editIndex >= 0 && re.editIndex < int(host.doc().objects.size())) {
    t.object = &host.doc().objects[re.editIndex];
  }
  return t;
}

ComponentTarget makeConstTarget(const McpHost &host, const ResolvedEntity &re) {
  ComponentTarget t;
  t.projectDir = host.projectRoot();
  if (host.isPlaying() && host.liveGame()) {
    t.constRegistry = &host.liveGame()->registry();
    t.entity = re.runtime;
    t.game = const_cast<Game *>(host.liveGame());
  } else if (re.editIndex >= 0 && re.editIndex < int(host.doc().objects.size())) {
    t.constObject = &host.doc().objects[re.editIndex];
  }
  return t;
}

const ComponentDesc &requireComponentDesc(const Json &req) {
  std::string type;
  if (req.contains("type") && req.at("type").is_string())
    type = req.at("type").get<std::string>();
  else if (req.contains("component") && req.at("component").is_string())
    type = req.at("component").get<std::string>();
  else
    throw McpError("invalid_argument", "Missing component type", "type");
  const auto *desc = ReflectionRegistry::instance().findComponent(type);
  if (!desc)
    throw McpError("unknown_component", "Component not registered: " + type,
                   "type");
  return *desc;
}

bool entityHasComponent(const ComponentTarget &t, std::string_view compName) {
  const auto *desc = ReflectionRegistry::instance().findComponent(compName);
  return desc && desc->has && desc->has(t);
}

std::vector<std::string> listEntityComponents(const ComponentTarget &t) {
  std::vector<std::string> out;
  for (const auto *desc : ReflectionRegistry::instance().components()) {
    if (desc->has && desc->has(t))
      out.push_back(desc->name);
  }
  return out;
}

glm::dvec3 getEntityPos(const ComponentTarget &t) {
  if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
    if (auto *tr = r->try_get<Transform>(t.entity))
      return tr->position;
  }
  if (auto *o = t.readObject())
    return o->pos;
  return {};
}

struct EntityWorldAabb {
  glm::dvec3 center{};
  glm::vec3 halfExtents{0.5f};
};

EntityWorldAabb getEntityWorldBounds(const ComponentTarget &t,
                                     const PickModelCache *cache) {
  if (auto *r = t.readRegistry();
      r && t.entity != entt::null && r->valid(t.entity)) {
    auto *tr = r->try_get<Transform>(t.entity);
    const glm::dvec3 pos = tr ? tr->position : glm::dvec3{};
    const glm::vec3 angles = tr ? tr->angles : glm::vec3{};
    const glm::vec3 s = tr ? tr->scale : glm::vec3(1.f);
    const glm::quat rot(glm::radians(angles));
    if (cache) {
      if (auto *asset = r->try_get<AssetRef>(t.entity);
          asset && !asset->source.empty()) {
        if (auto model = cache->find(asset->source);
            model && model->hasBounds) {
          ObjectBounds ob;
          ob.rotation = rot;
          ob.halfExtents =
              glm::max(model->localHalfExtents() * glm::abs(s), glm::vec3(0.01f));
          ob.center = pos + glm::dvec3(rot * (model->localCenter() * s));
          return {ob.center, worldAabbHalfExtents(ob)};
        }
      }
    }
    if (auto *pb = r->try_get<PhysicsBody>(t.entity)) {
      if (pb->type == Body::Character) {
        auto *ch = r->try_get<Character>(t.entity);
        float w = ch ? ch->width : 0.35f;
        float h = ch ? ch->height : 1.8f;
        float sr = std::max(std::abs(s.x), std::abs(s.z));
        return {pos + glm::dvec3(0.0, double(h * 0.5f * std::abs(s.y)), 0.0),
                {w * sr, h * 0.5f * std::abs(s.y), w * sr}};
      }
      ObjectBounds ob{pos + glm::dvec3(rot * (pb->offset * s)), rot,
                      glm::max(pb->size * (0.5f * glm::abs(s)), glm::vec3(0.1f)),
                      false};
      return {ob.center, worldAabbHalfExtents(ob)};
    }
    return {pos, 0.5f * glm::abs(s)};
  }
  if (auto *o = t.readObject()) {
    const ObjectBounds ob = objectBounds(*o, cache);
    return {ob.center, worldAabbHalfExtents(ob)};
  }
  return {{}, glm::vec3(0.5f)};
}

void recordEditModify(McpHost &host, int idx, const Object &before,
                      const std::string &label) {
  if (idx < 0 || idx >= int(host.doc().objects.size()))
    return;
  host.undo().recordModify(before, host.doc().objects[idx], idx, label, "",
                           host.now());
  host.markDirty();
}

void refreshObjectMeshIfNeeded(McpHost &host, Object &o,
                               const fs::path &oldSource) {
  if (o.source == oldSource)
    return;
  for (auto m : o.meshes)
    host.releaseMesh(m);
  o.meshes.clear();
  if (!o.source.empty()) {
    if (host.hasEngine()) {
      try {
        o.meshes = host.acquireAsset(o.source);
      } catch (const std::exception &e) {
        host.logMessage(std::string("Failed to load mesh: ") + e.what());
      }
    } else if (auto *pc = host.pickCache()) {
      pc->ensureLoaded(o.source);
    }
  }
}

void patchLegacyFields(Object &o, const Json &changes, const fs::path &base) {
  for (auto &[k, v] : changes.items()) {
    if (k == "name") o.name = v.get<std::string>();
    else if (k == "tag") o.tag = v.get<std::string>();
    else if (k == "parent") o.parentGuid = v.get<std::string>();
    else if (k == "position") o.pos = parseDVec3(v, "position");
    else if (k == "rotation") o.angles = parseVec3(v, "rotation");
    else if (k == "size") o.size = glm::max(parseVec3(v, "size"), glm::vec3(.02f));
    else if (k == "offset") o.offset = parseVec3(v, "offset");
    else if (k == "color") o.color = parseVec3(v, "color");
    else if (k == "scale") {
      if (v.is_number())
        o.scale = glm::max(glm::vec3(v.get<float>()), glm::vec3(.02f));
      else
        o.scale = glm::max(parseVec3(v, "scale"), glm::vec3(.02f));
    }
    else if (k == "mass") o.mass = std::max(.01f, v.get<float>());
    else if (k == "light") o.light = v.get<bool>();
    else if (k == "power") o.power = v.get<float>();
    else if (k == "spin") o.spin = v.get<float>();
    else if (k == "follow") o.follow = std::max(0.f, v.get<float>());
    else if (k == "enabled") o.enabled = v.get<bool>();
    else if (k == "trigger") o.trigger = v.get<bool>();
    else if (k == "params") o.parameters = v.get<std::map<std::string, double>>();
    else if (k == "script") {
      auto raw = v.get<std::string>();
      if (raw.empty()) {
        o.script.clear();
        continue;
      }
      auto path = resolveInsideProject(base, raw, true, false);
      if (path.extension() != ".lua")
        throw McpError("invalid_path", "Expected Lua file inside project", "script");
      o.script = path;
    } else if (k == "body") {
      int type = v.get<int>();
      if (type < 0 || type > 3)
        throw McpError("invalid_argument", "Bad body type (0..3)", "body");
      o.body = Body(type);
    } else if (k == "collider") {
      int shape = v.get<int>();
      if (shape < 0 || shape >= kColliderCount)
        throw McpError("invalid_argument", "Bad collider shape (0..7)", "collider");
      o.collider = Collider(shape);
    } else {
      throw McpError("unknown_field", "Unsupported field: " + k, k);
    }
  }
}

void notifySubsystems(McpHost &host, const std::vector<std::string> &subsystems,
                      const std::string &guid) {
  if (!subsystems.empty()) {
    host.events().push("component_changed",
                       {{"guid", guid}, {"subsystems", subsystems}},
                       host.now());
  }
}

void applyComponentPropsMap(McpHost &host, const ResolvedEntity &re,
                            const ComponentDesc &desc, const Json &propsJson,
                            bool isAdd, bool partial) {
  ComponentTarget t = makeTarget(host, re);
  ReflectMap props = jsonToReflectMap(propsJson);
  ReflectError err;
  if (!ReflectionRegistry::instance().validateComponentProps(
          desc, props, partial, t.isPlayMode(), err))
    throwReflectError(err, isAdd ? "component.add" : "component.set");
  Object before;
  if (!t.isPlayMode() && re.editIndex >= 0)
    before = host.doc().objects[re.editIndex];
  fs::path oldSource = before.source;
  std::vector<std::string> notify;
  bool ok = isAdd ? desc.add(t, props, notify, err)
                  : desc.set(t, props, notify, err);
  if (!ok)
    throwReflectError(err, isAdd ? "component.add" : "component.set");
  if (!t.isPlayMode() && re.editIndex >= 0) {
    if (desc.name == "AssetRef")
      refreshObjectMeshIfNeeded(host, host.doc().objects[re.editIndex], oldSource);
    recordEditModify(host, re.editIndex, before,
                     std::string("MCP: ") + (isAdd ? "add " : "set ") + desc.name);
  }
  notifySubsystems(host, notify, re.guid);
}

} // namespace

std::string makeRuntimeHandle(const Game &game, entt::entity e) {
  auto raw = entt::to_integral(e);
  return std::to_string(game.sessionId()) + ":" +
         std::to_string(entt::to_entity(raw)) + ":" +
         std::to_string(entt::to_version(raw));
}

ResolvedEntity resolveEntity(McpHost &host, const Json &ref) {
  ResolvedEntity out;
  if (host.isPlaying() && host.liveGame()) {
    auto *g = host.liveGame();
    auto &r = g->registry();
    if (ref.is_string()) {
      std::string s = ref.get<std::string>();
      // Handle format: "<sessionId>:<index>:<version>"
      if (auto c1 = s.find(':'); c1 != std::string::npos) {
        auto c2 = s.find(':', c1 + 1);
        if (c2 != std::string::npos) {
          uint64_t sid = std::stoull(s.substr(0, c1));
          uint32_t idx = uint32_t(std::stoul(s.substr(c1 + 1, c2 - c1 - 1)));
          uint32_t ver = uint32_t(std::stoul(s.substr(c2 + 1)));
          if (sid != g->sessionId())
            throw McpError("stale_handle",
                           "Runtime entity handle belongs to a previous Play session",
                           "entity");
          auto cand = entt::entity((uint32_t(ver) << 20) | (idx & 0xFFFFFu));
          if (r.valid(cand) && !r.all_of<PendingDestroy>(cand)) {
            out.runtime = cand;
            if (auto *id = r.try_get<Identity>(cand))
              out.guid = id->guid;
            return out;
          }
          // Fallback: match exact index & version via registry view
          for (auto e : r.view<Identity>()) {
            auto raw = entt::to_integral(e);
            if (entt::to_entity(raw) == idx && entt::to_version(raw) == ver &&
                !r.all_of<PendingDestroy>(e)) {
              out.runtime = e;
              out.guid = r.get<Identity>(e).guid;
              return out;
            }
          }
          throw McpError("stale_handle", "Runtime entity handle is invalid or destroyed", "entity");
        }
      }
      // Otherwise treat as GUID
      auto e = g->findByGuid(s);
      if (e == entt::null)
        throw McpError("not_found", "Entity GUID not found in Play Mode: " + s, "entity");
      out.runtime = e;
      out.guid = s;
      return out;
    }
    if (ref.is_number_integer()) {
      int idx = ref.get<int>();
      int cur = 0;
      for (auto e : r.view<Identity>()) {
        if (r.all_of<PendingDestroy>(e))
          continue;
        if (cur == idx) {
          out.runtime = e;
          out.guid = r.get<Identity>(e).guid;
          return out;
        }
        ++cur;
      }
    }
    throw McpError("not_found", "Entity not found in Play Mode", "entity");
  }

  // Edit mode resolution
  const auto &objs = host.doc().objects;
  if (ref.is_string()) {
    std::string guid = ref.get<std::string>();
    for (int i = 0; i < int(objs.size()); ++i) {
      if (objs[i].guid == guid) {
        out.editIndex = i;
        out.guid = guid;
        return out;
      }
    }
    throw McpError("not_found", "Entity GUID not found: " + guid, "entity");
  }
  if (ref.is_number_integer()) {
    int idx = ref.get<int>();
    if (idx >= 0 && idx < int(objs.size())) {
      out.editIndex = idx;
      out.guid = objs[idx].guid;
      return out;
    }
    throw McpError("invalid_argument", "Entity index out of range", "entity");
  }
  throw McpError("invalid_argument", "Expected entity GUID string or index", "entity");
}

Json describeEntity(McpHost &host, const ResolvedEntity &re, bool detailed,
                    const Json &fields) {
  ComponentTarget t = makeConstTarget(host, re);
  Json j = Json::object();
  if (t.isPlayMode() && host.liveGame() && t.entity != entt::null) {
    auto &r = host.liveGame()->registry();
    auto *id = r.try_get<Identity>(t.entity);
    auto *tr = r.try_get<Transform>(t.entity);
    j["handle"] = makeRuntimeHandle(*host.liveGame(), t.entity);
    j["sessionId"] = host.liveGame()->sessionId();
    j["guid"] = id ? id->guid : re.guid;
    j["name"] = id ? id->name : "";
    j["tag"] = id ? id->tag : "";
    j["enabled"] = id ? id->enabled : true;
    j["position"] = xyz(tr ? tr->position : glm::dvec3{});
    j["rotation"] = xyz(tr ? tr->angles : glm::vec3{});
    j["scale"] = xyz(tr ? tr->scale : glm::vec3(1.f));
    if (auto *l = r.try_get<Light>(t.entity)) {
      j["light"] = true;
      j["power"] = l->power;
      j["color"] = xyz(l->color);
    }
    if (auto *pb = r.try_get<PhysicsBody>(t.entity)) {
      j["body"] = int(pb->type);
      j["trigger"] = pb->trigger;
    }
    if (auto *sc = r.try_get<Script>(t.entity))
      j["script"] = utf(sc->path);
    if (auto *a = r.try_get<AssetRef>(t.entity))
      j["model"] = utf(a->source);
  } else if (auto *o = t.readObject()) {
    j["id"] = re.editIndex;
    j["guid"] = o->guid;
    j["parent"] = o->parentGuid;
    j["name"] = o->name;
    j["tag"] = o->tag;
    j["enabled"] = o->enabled;
    j["position"] = xyz(o->pos);
    j["rotation"] = xyz(o->angles);
    j["scale"] = xyz(o->scale);
    if (o->light) {
      j["light"] = true;
      j["power"] = o->power;
      j["color"] = xyz(o->color);
    }
    if (o->body != Body::None) {
      j["body"] = int(o->body);
      j["collider"] = int(o->collider);
      j["trigger"] = o->trigger;
    }
    if (!o->script.empty())
      j["script"] = utf(o->script);
    if (!o->source.empty())
      j["model"] = utf(o->source);
  }

  j["components"] = listEntityComponents(t);
  if (detailed) {
    Json compData = Json::object();
    for (const auto *desc : ReflectionRegistry::instance().components()) {
      if (!desc->has || !desc->has(t) || !desc->get)
        continue;
      ReflectMap map;
      ReflectError err;
      if (desc->get(t, map, err))
        compData[desc->name] = reflectMapToJson(map);
    }
    j["componentData"] = std::move(compData);
    EntityWorldAabb wb = getEntityWorldBounds(t, host.pickCache());
    j["bounds"] = {{"center", xyz(wb.center)},
                   {"min", xyz(wb.center - glm::dvec3(wb.halfExtents))},
                   {"max", xyz(wb.center + glm::dvec3(wb.halfExtents))},
                   {"halfExtents", xyz(wb.halfExtents)}};
  }
  return projectFields(j, fields);
}

Json handleEntityCreate(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before creating editor entities");
  Object o;
  if (req.contains("guid") && req.at("guid").is_string())
    o.guid = req.at("guid").get<std::string>();
  o.name = req.value("name", std::string{"Entity"});
  o.tag = req.value("tag", std::string{});
  o.enabled = req.value("enabled", true);
  if (req.contains("parent")) {
    auto pr = resolveEntity(host, req.at("parent"));
    o.parentGuid = pr.guid;
  }
  if (req.contains("position")) o.pos = parseDVec3(req.at("position"), "position");
  if (req.contains("rotation")) o.angles = parseVec3(req.at("rotation"), "rotation");
  if (req.contains("scale")) {
    const auto &sv = req.at("scale");
    o.scale = sv.is_number() ? glm::max(glm::vec3(sv.get<float>()), glm::vec3(0.001f))
                             : glm::max(parseVec3(sv, "scale"), glm::vec3(0.001f));
  }
  if (req.contains("model") && req.at("model").is_string()) {
    auto raw = req.at("model").get<std::string>();
    if (!raw.empty()) {
      o.source = fs::absolute(fs::u8path(raw));
      if (!host.projectRoot().empty() && !fs::exists(o.source))
        o.source = host.projectRoot() / fs::u8path(raw);
      if (host.hasEngine()) {
        try {
          o.meshes = host.acquireAsset(o.source);
        } catch (...) {
          o.meshes.clear();
        }
      } else if (auto *pc = host.pickCache()) {
        pc->ensureLoaded(o.source);
      }
    }
  }
  int idx = host.createObject(std::move(o), true);
  ResolvedEntity re{idx, entt::null, host.doc().objects[idx].guid};

  // Optional inline component attachments on creation.
  if (req.contains("components") && req.at("components").is_object()) {
    for (auto &[compName, props] : req.at("components").items()) {
      const auto *desc = ReflectionRegistry::instance().findComponent(compName);
      if (!desc)
        throw McpError("unknown_component", "Component not registered: " + compName, compName);
      applyComponentPropsMap(host, re, *desc, props, true, true);
    }
  }
  host.events().push("entity_created", {{"guid", re.guid}, {"name", host.doc().objects[idx].name}}, host.now());
  return describeEntity(host, re, req.value("detailed", false),
                        req.value("fields", Json()));
}

Json handleEntityGet(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  return describeEntity(host, re, req.value("detailed", true),
                        req.value("fields", Json()));
}

Json handleEntityUpdate(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  if (host.isPlaying() && host.liveGame()) {
    auto &r = host.liveGame()->mutableRegistry();
    if (req.contains("name")) r.get_or_emplace<Identity>(re.runtime).name = req.at("name").get<std::string>();
    if (req.contains("tag")) r.get_or_emplace<Identity>(re.runtime).tag = req.at("tag").get<std::string>();
    if (req.contains("enabled")) r.get_or_emplace<Identity>(re.runtime).enabled = req.at("enabled").get<bool>();
    if (req.contains("position")) {
      r.get_or_emplace<Transform>(re.runtime).position = parseDVec3(req.at("position"), "position");
      host.liveGame()->markTeleport(re.runtime);
    }
    if (req.contains("rotation")) {
      r.get_or_emplace<Transform>(re.runtime).angles = parseVec3(req.at("rotation"), "rotation");
      host.liveGame()->markTeleport(re.runtime);
    }
    if (req.contains("scale")) {
      const auto &sv = req.at("scale");
      r.get_or_emplace<Transform>(re.runtime).scale =
          sv.is_number() ? glm::max(glm::vec3(sv.get<float>()), glm::vec3(0.001f))
                         : glm::max(parseVec3(sv, "scale"), glm::vec3(0.001f));
    }
    return describeEntity(host, re, req.value("detailed", false), req.value("fields", Json()));
  }
  Object before = host.doc().objects[re.editIndex];
  Object &o = host.doc().objects[re.editIndex];
  if (req.contains("name")) o.name = req.at("name").get<std::string>();
  if (req.contains("tag")) o.tag = req.at("tag").get<std::string>();
  if (req.contains("enabled")) o.enabled = req.at("enabled").get<bool>();
  if (req.contains("parent")) {
    auto raw = req.at("parent");
    if (raw.is_null() || (raw.is_string() && raw.get<std::string>().empty()))
      o.parentGuid.clear();
    else {
      auto pr = resolveEntity(host, raw);
      if (pr.guid == o.guid)
        throw McpError("invalid_hierarchy", "Entity cannot be its own parent", "parent");
      o.parentGuid = pr.guid;
    }
  }
  if (req.contains("position")) o.pos = parseDVec3(req.at("position"), "position");
  if (req.contains("relativeTo") && req.contains("offset")) {
    auto rel = resolveEntity(host, req.at("relativeTo"));
    o.pos = host.doc().objects[rel.editIndex].pos + parseDVec3(req.at("offset"), "offset");
  }
  if (req.contains("rotation")) o.angles = parseVec3(req.at("rotation"), "rotation");
  if (req.contains("scale")) {
    const auto &sv = req.at("scale");
    o.scale = sv.is_number() ? glm::max(glm::vec3(sv.get<float>()), glm::vec3(0.001f))
                             : glm::max(parseVec3(sv, "scale"), glm::vec3(0.001f));
  }
  if (req.contains("spin")) o.spin = req.at("spin").get<float>();
  if (req.contains("fields") && req.at("fields").is_object())
    patchLegacyFields(o, req.at("fields"), host.projectRoot());
  recordEditModify(host, re.editIndex, before, "MCP: update " + o.name);
  host.events().push("entity_updated", {{"guid", o.guid}}, host.now());
  return describeEntity(host, re, req.value("detailed", false), Json());
}

Json handleEntityDelete(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before deleting editor entities");
  auto re = resolveEntity(host, req.at("entity"));
  std::string guid = re.guid;
  bool deleteChildren = req.value("recursive", false);
  std::vector<std::string> removedGuids;
  if (deleteChildren) {
    std::vector<std::string> stack{guid};
    while (!stack.empty()) {
      auto cur = stack.back();
      stack.pop_back();
      removedGuids.push_back(cur);
      for (const auto &o : host.doc().objects)
        if (o.parentGuid == cur)
          stack.push_back(o.guid);
    }
    for (auto it = removedGuids.rbegin(); it != removedGuids.rend(); ++it) {
      for (int i = 0; i < int(host.doc().objects.size()); ++i) {
        if (host.doc().objects[i].guid == *it) {
          host.deleteObject(i, true);
          break;
        }
      }
    }
  } else {
    host.deleteObject(re.editIndex, true);
    removedGuids.push_back(guid);
  }
  host.events().push("entity_deleted", {{"guids", removedGuids}}, host.now());
  return {{"deleted", removedGuids}};
}

Json handleEntityDuplicate(McpHost &host, const Json &req) {
  if (host.isPlaying())
    throw McpError("wrong_mode", "Stop Play Mode before duplicating entities");
  auto re = resolveEntity(host, req.at("entity"));
  Object copy = host.doc().objects[re.editIndex];
  copy.guid = newGuid();
  copy.name = req.value("name", copy.name + " (Copy)");
  if (req.contains("offset"))
    copy.pos += parseDVec3(req.at("offset"), "offset");
  else
    copy.pos += glm::dvec3(0.5, 0.0, 0.5);
  copy.meshes.clear();
  if (!copy.source.empty() && host.hasEngine()) {
    try {
      copy.meshes = host.acquireAsset(copy.source);
    } catch (...) {
    }
  }
  int idx = host.createObject(std::move(copy), true);
  ResolvedEntity nre{idx, entt::null, host.doc().objects[idx].guid};
  return describeEntity(host, nre, req.value("detailed", false),
                        req.value("fields", Json()));
}

Json handleEntityFind(McpHost &host, const Json &req) {
  Json q = req;
  if (!q.contains("limit"))
    q["limit"] = 50;
  return handleEntityQuery(host, q);
}

Json handleEntityQuery(McpHost &host, const Json &req) {
  std::string nameFilter = req.value("name", std::string{});
  std::string tagFilter = req.value("tag", std::string{});
  std::string guidFilter = req.value("guid", std::string{});
  std::string parentFilter = req.value("parent", std::string{});
  std::vector<std::string> compFilters;
  if (req.contains("components") && req.at("components").is_array())
    for (const auto &c : req.at("components"))
      if (c.is_string())
        compFilters.push_back(c.get<std::string>());
  bool hasRadius = req.contains("center") && req.contains("radius");
  glm::dvec3 center = hasRadius ? parseDVec3(req.at("center"), "center") : glm::dvec3{};
  double radius = hasRadius ? req.at("radius").get<double>() : 0.0;
  bool detailed = req.value("detailed", false);
  Json fields = req.value("fields", Json());

  Json matches = Json::array();
  auto check = [&](const ResolvedEntity &re) {
    ComponentTarget t = makeConstTarget(host, re);
    std::string nm, tg, gd, pg;
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *id = r->try_get<Identity>(t.entity)) {
        nm = id->name; tg = id->tag; gd = id->guid;
      }
    } else if (auto *o = t.readObject()) {
      nm = o->name; tg = o->tag; gd = o->guid; pg = o->parentGuid;
    }
    if (!guidFilter.empty() && gd != guidFilter) return;
    if (!nameFilter.empty() && !containsCaseInsensitive(nm, nameFilter)) return;
    if (!tagFilter.empty() && tg != tagFilter) return;
    if (!parentFilter.empty() && pg != parentFilter) return;
    for (const auto &cf : compFilters)
      if (!entityHasComponent(t, cf)) return;
    if (hasRadius && glm::distance(getEntityPos(t), center) > radius) return;
    matches.push_back(describeEntity(host, re, detailed, fields));
  };

  if (host.isPlaying() && host.liveGame()) {
    auto &r = host.liveGame()->registry();
    for (auto e : r.view<Identity>()) {
      if (r.all_of<PendingDestroy>(e)) continue;
      check({-1, e, r.get<Identity>(e).guid});
    }
  } else {
    const auto &objs = host.doc().objects;
    for (int i = 0; i < int(objs.size()); ++i)
      check({i, entt::null, objs[i].guid});
  }
  Json page = paginateArray(matches, req);
  page["revision"] = host.undo().revision();
  return page;
}

Json handleSpatialQuery(McpHost &host, const Json &req) {
  std::string op = req.value("action", std::string{"bounds"});
  if (op == "distance") {
    auto a = resolveEntity(host, req.at("a"));
    auto b = resolveEntity(host, req.at("b"));
    glm::dvec3 pa = getEntityPos(makeConstTarget(host, a));
    glm::dvec3 pb = getEntityPos(makeConstTarget(host, b));
    return {{"distance", glm::distance(pa, pb)},
            {"delta", xyz(pb - pa)},
            {"a", xyz(pa)},
            {"b", xyz(pb)}};
  }
  if (op == "bounds") {
    auto re = resolveEntity(host, req.at("entity"));
    auto t = makeConstTarget(host, re);
    EntityWorldAabb wb = getEntityWorldBounds(t, host.pickCache());
    return {{"guid", re.guid},
            {"center", xyz(wb.center)},
            {"halfExtents", xyz(wb.halfExtents)},
            {"min", xyz(wb.center - glm::dvec3(wb.halfExtents))},
            {"max", xyz(wb.center + glm::dvec3(wb.halfExtents))}};
  }
  if (op == "raycast") {
    glm::dvec3 orig = parseDVec3(req.at("origin"), "origin");
    glm::dvec3 dir = parseDVec3(req.at("direction"), "direction");
    double len = glm::length(dir);
    if (len < 1e-8)
      throw McpError("invalid_argument", "Zero ray direction", "direction");
    double maxDist = req.value("maxDistance", len == 1.0 ? 1000.0 : len);
    glm::dvec3 unitDir = dir / len;
    if (host.isPlaying() && host.liveGame()) {
      entt::entity ignore = entt::null;
      if (req.contains("ignore"))
        ignore = resolveEntity(host, req.at("ignore")).runtime;
      auto res = host.liveGame()->raycastFull(orig, glm::vec3(unitDir * maxDist), ignore);
      if (!res.hit)
        return {{"hit", false}};
      return {{"hit", true},
              {"distance", res.distance},
              {"point", xyz(res.point)},
              {"normal", xyz(res.normal)}};
    }
    // Edit-mode two-phase OBB + ray-mesh BVH raycast
    PickHit hit = raycastObjects(host.doc(), nullptr, {orig, unitDir}, maxDist,
                                 host.pickCache(), false);
    if (hit.objectIndex < 0 || hit.objectIndex >= int(host.doc().objects.size()))
      return {{"hit", false}};
    return {{"hit", true},
            {"guid", host.doc().objects[hit.objectIndex].guid},
            {"distance", hit.distance},
            {"point", xyz(hit.point)},
            {"normal", xyz(hit.normal)}};
  }
  if (op == "align" || op == "distribute" || op == "snap_to_surface" || op == "group") {
    if (host.isPlaying())
      throw McpError("wrong_mode", "Stop Play Mode for layout operations");
    if (op == "group") {
      std::string groupName = req.value("name", std::string{"Group"});
      Object gObj;
      gObj.name = groupName;
      int gIdx = host.createObject(std::move(gObj), true);
      std::string gGuid = host.doc().objects[gIdx].guid;
      if (req.contains("entities") && req.at("entities").is_array()) {
        for (const auto &er : req.at("entities")) {
          auto re = resolveEntity(host, er);
          if (re.editIndex == gIdx) continue;
          Object before = host.doc().objects[re.editIndex];
          host.doc().objects[re.editIndex].parentGuid = gGuid;
          recordEditModify(host, re.editIndex, before, "MCP: group");
        }
      }
      return {{"groupGuid", gGuid}, {"name", groupName}};
    }
    std::vector<int> indices;
    if (req.contains("entities") && req.at("entities").is_array()) {
      for (const auto &er : req.at("entities"))
        indices.push_back(resolveEntity(host, er).editIndex);
    }
    if (indices.empty())
      throw McpError("invalid_argument", "Provide non-empty entities array", "entities");
    int axis = req.value("axis", 0); // 0=x, 1=y, 2=z
    axis = std::clamp(axis, 0, 2);
    if (op == "align") {
      double targetVal = req.contains("value")
                             ? req.at("value").get<double>()
                             : host.doc().objects[indices[0]].pos[axis];
      for (int idx : indices) {
        Object before = host.doc().objects[idx];
        host.doc().objects[idx].pos[axis] = targetVal;
        recordEditModify(host, idx, before, "MCP: align");
      }
      return {{"aligned", indices.size()}, {"axis", axis}, {"value", targetVal}};
    }
    if (op == "distribute") {
      if (indices.size() < 2)
        return {{"distributed", indices.size()}};
      double minV = host.doc().objects[indices.front()].pos[axis];
      double maxV = host.doc().objects[indices.back()].pos[axis];
      if (req.contains("min")) minV = req.at("min").get<double>();
      if (req.contains("max")) maxV = req.at("max").get<double>();
      for (size_t i = 0; i < indices.size(); ++i) {
        double alpha = double(i) / double(indices.size() - 1);
        Object before = host.doc().objects[indices[i]];
        host.doc().objects[indices[i]].pos[axis] = minV + (maxV - minV) * alpha;
        recordEditModify(host, indices[i], before, "MCP: distribute");
      }
      return {{"distributed", indices.size()}, {"axis", axis}, {"min", minV}, {"max", maxV}};
    }
    if (op == "snap_to_surface") {
      double groundY = req.value("groundY", 0.0);
      for (int idx : indices) {
        Object before = host.doc().objects[idx];
        auto &o = host.doc().objects[idx];
        const ObjectBounds b = objectBounds(o, host.pickCache());
        const float halfY = worldAabbHalfExtents(b).y;
        const double bottomY = b.center.y - double(halfY);
        o.pos.y += groundY - bottomY;
        recordEditModify(host, idx, before, "MCP: snap");
      }
      return {{"snapped", indices.size()}, {"groundY", groundY}};
    }
  }
  throw McpError("unknown_action", "Unknown spatial action: " + op);
}

Json handleSelection(McpHost &host, const Json &req) {
  std::string op = req.value("action", std::string{"get"});
  auto &sel = host.selection();
  if (op == "get") {
    Json guids = Json::array();
    for (const auto &g : sel.selectedGuids)
      guids.push_back(g);
    return {{"primary", sel.primary}, {"guids", std::move(guids)}};
  }
  if (op == "clear") {
    sel.clear();
    return {{"selected", Json::array()}};
  }
  if (op == "set") {
    sel.clear();
    if (req.contains("entities") && req.at("entities").is_array()) {
      for (const auto &er : req.at("entities")) {
        auto re = resolveEntity(host, er);
        if (re.editIndex >= 0) {
          sel.selectedGuids.insert(re.guid);
          sel.primary = re.editIndex;
        }
      }
    } else if (req.contains("entity")) {
      auto re = resolveEntity(host, req.at("entity"));
      if (re.editIndex >= 0)
        host.selectObject(re.editIndex);
    }
    return {{"primary", sel.primary}, {"count", sel.selectedGuids.size()}};
  }
  if (op == "focus") {
    auto re = resolveEntity(host, req.at("entity"));
    if (re.editIndex >= 0)
      host.focusObject(re.editIndex);
    return {{"focused", re.guid}};
  }
  throw McpError("unknown_action", "Unknown selection action: " + op);
}

// ---------- Universal Component Tools ----------

Json handleComponentsList(McpHost &host, const Json &req) {
  if (req.contains("entity") && !req.at("entity").is_null()) {
    auto re = resolveEntity(host, req.at("entity"));
    auto t = makeConstTarget(host, re);
    Json arr = Json::array();
    for (const auto *desc : ReflectionRegistry::instance().components()) {
      if (desc->has && desc->has(t))
        arr.push_back(componentDescToJson(*desc, req.value("detailed", false)));
    }
    return {{"entity", re.guid}, {"components", std::move(arr)}};
  }
  bool detailed = req.value("detailed", false);
  Json arr = Json::array();
  for (const auto *desc : ReflectionRegistry::instance().components())
    arr.push_back(componentDescToJson(*desc, detailed));
  return {{"components", std::move(arr)},
          {"schemaHash", std::to_string(ReflectionRegistry::instance().schemaVersionHash())}};
}

Json handleComponentAdd(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  Json props = req.value("properties", Json::object());
  applyComponentPropsMap(host, re, desc, props, true, true);
  ReflectMap cur;
  ReflectError err;
  auto ct = makeConstTarget(host, re);
  if (desc.get && desc.get(ct, cur, err))
    return {{"entity", re.guid}, {"component", desc.name}, {"properties", reflectMapToJson(cur)}};
  return {{"entity", re.guid}, {"component", desc.name}};
}

Json handleComponentGet(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  auto t = makeConstTarget(host, re);
  if (!desc.has || !desc.has(t))
    throw McpError("not_found", "Entity does not have component: " + desc.name, desc.name);
  ReflectMap out;
  ReflectError err;
  if (!desc.get || !desc.get(t, out, err))
    throwReflectError(err, "component.get");
  Json props = projectFields(reflectMapToJson(out), req.value("fields", Json()));
  return {{"entity", re.guid}, {"component", desc.name}, {"properties", std::move(props)}};
}

Json handleComponentSet(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  Json props = req.value("properties", Json::object());
  applyComponentPropsMap(host, re, desc, props, false, true);
  ReflectMap cur;
  ReflectError err;
  auto ct = makeConstTarget(host, re);
  if (desc.get && desc.get(ct, cur, err))
    return {{"entity", re.guid}, {"component", desc.name}, {"properties", reflectMapToJson(cur)}};
  return {{"entity", re.guid}, {"component", desc.name}};
}

Json handleComponentRemove(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  ComponentTarget t = makeTarget(host, re);
  Object before;
  if (!t.isPlayMode() && re.editIndex >= 0)
    before = host.doc().objects[re.editIndex];
  fs::path oldSource = before.source;
  std::vector<std::string> notify;
  ReflectError err;
  if (!desc.remove || !desc.remove(t, notify, err))
    throwReflectError(err, "component.remove");
  if (!t.isPlayMode() && re.editIndex >= 0) {
    if (desc.name == "AssetRef")
      refreshObjectMeshIfNeeded(host, host.doc().objects[re.editIndex], oldSource);
    recordEditModify(host, re.editIndex, before, "MCP: remove " + desc.name);
  }
  notifySubsystems(host, notify, re.guid);
  return {{"entity", re.guid}, {"removed", desc.name}};
}

Json handleComponentReset(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  ComponentTarget t = makeTarget(host, re);
  Object before;
  if (!t.isPlayMode() && re.editIndex >= 0)
    before = host.doc().objects[re.editIndex];
  std::vector<std::string> notify;
  ReflectError err;
  if (!desc.reset || !desc.reset(t, notify, err))
    throwReflectError(err, "component.reset");
  if (!t.isPlayMode() && re.editIndex >= 0)
    recordEditModify(host, re.editIndex, before, "MCP: reset " + desc.name);
  notifySubsystems(host, notify, re.guid);
  return {{"entity", re.guid}, {"reset", desc.name}};
}

Json handleComponentCopy(McpHost &host, const Json &req) {
  auto src = resolveEntity(host, req.at("source"));
  auto dst = resolveEntity(host, req.at("target"));
  const auto &desc = requireComponentDesc(req);
  ReflectMap data;
  ReflectError err;
  auto st = makeConstTarget(host, src);
  if (!desc.has || !desc.has(st) || !desc.get(st, data, err))
    throw McpError("not_found", "Source entity missing component: " + desc.name, desc.name);
  // Omit read-only fields so validation succeeds cleanly on target.
  for (const auto &f : desc.fields)
    if (f.readOnly)
      data.erase(f.name);
  applyComponentPropsMap(host, dst, desc, reflectMapToJson(data), true, true);
  return {{"source", src.guid}, {"target", dst.guid}, {"component", desc.name}};
}

Json handleComponentInvoke(McpHost &host, const Json &req) {
  auto re = resolveEntity(host, req.at("entity"));
  const auto &desc = requireComponentDesc(req);
  std::string actionName = req.at("action").get<std::string>();
  const auto *act = desc.findAction(actionName);
  if (!act || !act->handler)
    throw McpError("unknown_action",
                   "Action '" + actionName + "' not found on component '" + desc.name + "'",
                   "action");
  ComponentTarget t = makeTarget(host, re);
  if (t.isPlayMode() && !act->playMode)
    throw McpError("wrong_mode", "Action not available in Play Mode: " + actionName);
  if (!t.isPlayMode() && !act->editMode)
    throw McpError("wrong_mode", "Action not available in Edit Mode: " + actionName);
  Object before;
  if (!t.isPlayMode() && act->undoable && re.editIndex >= 0)
    before = host.doc().objects[re.editIndex];
  ActionContext ctx;
  ctx.target = t;
  ReflectMap args = jsonToReflectMap(req.value("arguments", Json::object()));
  ReflectValue outVal;
  ReflectError err;
  if (!act->handler(ctx, args, outVal, err))
    throwReflectError(err, "component.invoke");
  if (!t.isPlayMode() && act->undoable && re.editIndex >= 0)
    recordEditModify(host, re.editIndex, before, "MCP: " + desc.name + "." + actionName);
  notifySubsystems(host, ctx.notifications, re.guid);
  return {{"entity", re.guid},
          {"component", desc.name},
          {"action", actionName},
          {"result", reflectToJson(outVal)}};
}

Json handleLegacyObjectEdit(McpHost &host, const Json &req) {
  if (host.isPlaying() || host.pendingImports() > 0)
    throw McpError("busy", "Stop Play and wait for pending assets");
  auto action = req.at("action").get<std::string>();
  int id = req.value("id", -1);
  bool create = action == "create";
  if (!create && (id < 0 || id >= int(host.doc().objects.size())))
    throw McpError("invalid_argument", "Invalid object ID", "id");
  if (action == "delete") {
    host.deleteObject(id, true);
    return "removed";
  }
  Object before = create ? Object{} : host.doc().objects[id];
  Object o = before;
  patchLegacyFields(o, req.value("fields", Json::object()),
                    host.projectRoot().empty() ? fs::current_path() : host.projectRoot());
  if (create)
    id = host.createObject(std::move(o), true);
  else {
    host.doc().objects[id] = std::move(o);
    recordEditModify(host, id, before, "MCP: изменение");
    host.selectObject(id);
  }
  ResolvedEntity re{id, entt::null, host.doc().objects[id].guid};
  return describeEntity(host, re, false, Json());
}

} // namespace fr::mcp
