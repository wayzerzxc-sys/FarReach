#include "reflect_json.hpp"
#include "world_runtime.hpp"
#include <unordered_set>

namespace fr {
namespace {
using Json = nlohmann::json;
using Index = std::unordered_map<std::string, const Object *>;
Index indexBase(const std::vector<Object> &objects) {
  Index result;
  for (auto &o : objects)
    if (o.guid.empty() || !result.emplace(o.guid, &o).second)
      throw std::runtime_error("Missing or duplicate world GUID: " + o.guid);
  return result;
}
bool belongs(const entt::registry &reg, entt::entity e,
             const std::string &key) {
  auto *m = reg.try_get<WorldMember>(e);
  return m ? m->scope == key : key.empty();
}
template <typename V> Json xyz(V v) { return {v.x, v.y, v.z}; }
template <typename V> void readVec(const Json &j, const char *name, V &v) {
  if (!j.contains(name))
    return;
  auto &a = j.at(name);
  if (!a.is_array() || a.size() != 3)
    throw std::runtime_error("Expected vector");
  for (int i = 0; i < 3; ++i) {
    v[i] = a[i].get<typename V::value_type>();
    if (!std::isfinite(v[i]))
      throw std::runtime_error("Invalid vector");
  }
}
// Only fields that differ from authored defaults go on disk. A clone's
// script and mesh always come from its trusted source GUID, never a save path.
Json difference(const Object &a, const Object &b) {
  Json j = Json::object();
  if (a.name != b.name)
    j["name"] = a.name;
  if (a.tag != b.tag)
    j["tag"] = a.tag;
  if (a.enabled != b.enabled)
    j["enabled"] = a.enabled;
  if (a.pos != b.pos)
    j["position"] = xyz(a.pos);
  if (a.angles != b.angles)
    j["angles"] = xyz(a.angles);
  if (a.scale != b.scale)
    j["scale"] = xyz(a.scale);
  if (a.spin != b.spin)
    j["spin"] = a.spin;
  if (a.light != b.light)
    j["light"] = a.light;
  if (a.light && a.color != b.color)
    j["color"] = xyz(a.color);
  if (a.light && a.power != b.power)
    j["power"] = a.power;
  if (a.body != b.body)
    j["body"] = int(a.body);
  if (a.body != Body::None) {
    if (a.collider != b.collider)
      j["collider"] = int(a.collider);
    if (a.size != b.size)
      j["size"] = xyz(a.size);
    if (a.offset != b.offset)
      j["offset"] = xyz(a.offset);
    if (a.mass != b.mass)
      j["mass"] = a.mass;
    if (a.trigger != b.trigger)
      j["trigger"] = a.trigger;
  }
  for (const auto *d : ReflectionRegistry::instance().components()) {
    if (!d->persistable || !d->onSpawn || !d->onExport)
      continue;
    auto value = [&](const Object &o) -> Json {
      auto it = o.extensions.find(d->name);
      return it == o.extensions.end() ? Json(nullptr)
                                      : reflectToJson(it->second);
    };
    auto now = value(a);
    if (now != value(b))
      j["components"][d->name] = {{"version", d->schemaVersion},
                                  {"value", std::move(now)}};
  }
  return j;
}
void patch(Object &o, const Json &j) {
  if (!j.is_object())
    throw std::runtime_error("Invalid world delta");
  o.name = j.value("name", o.name);
  o.tag = j.value("tag", o.tag);
  o.enabled = j.value("enabled", o.enabled);
  readVec(j, "position", o.pos);
  readVec(j, "angles", o.angles);
  readVec(j, "scale", o.scale);
  o.spin = j.value("spin", o.spin);
  o.light = j.value("light", o.light);
  readVec(j, "color", o.color);
  o.power = j.value("power", o.power);
  int body = j.value("body", int(o.body)),
      collider = j.value("collider", int(o.collider));
  readVec(j, "size", o.size);
  readVec(j, "offset", o.offset);
  o.mass = j.value("mass", o.mass);
  o.trigger = j.value("trigger", o.trigger);
  if (body < 0 || body > int(Body::Character) || collider < 0 ||
      collider >= kColliderCount ||
      glm::any(glm::lessThanEqual(o.scale, glm::vec3(0))) ||
      !std::isfinite(o.spin) || !std::isfinite(o.power) ||
      (body && (!std::isfinite(o.mass) || o.mass <= 0)) ||
      (body == int(Body::Dynamic) && isStaticOnlyCollider(Collider(collider))))
    throw std::runtime_error("Invalid world transform or physics parameters");
  o.body = Body(body);
  o.collider = Collider(collider);
  if (!j.contains("components"))
    return;
  for (auto &[name, entry] : j.at("components").items()) {
    auto *d = ReflectionRegistry::instance().findComponent(name);
    if (!d || !d->persistable || !d->onSpawn || !d->onExport)
      continue;
    if (entry.at("version") != d->schemaVersion)
      throw std::runtime_error("Component schema changed: " + name);
    auto &v = entry.at("value");
    if (v.is_null())
      o.extensions.erase(name);
    else
      o.extensions[name] = jsonToReflect(v);
  }
}
} // namespace

WorldRuntime::Json WorldRuntime::capture(const std::string &key) const {
  auto base = indexBase(resident.at(key));
  const auto &reg = scene.entities;
  Json changes = Json::object(), deleted = Json::array();
  std::unordered_set<std::string> seen;
  const Object blank;
  for (auto e : reg.view<Identity, Transform>(entt::exclude<PendingDestroy>)) {
    if (!belongs(reg, e, key))
      continue;
    auto a = exportObject(reg, e);
    if (a.guid.empty() || !seen.insert(a.guid).second)
      throw std::runtime_error("Invalid live world GUID: " + a.guid);
    bool spawned = !base.contains(a.guid);
    auto *member = reg.try_get<WorldMember>(e);
    std::string prefab = spawned && member ? member->prefab : "";
    const auto &b = spawned ? (base.contains(prefab) ? *base.at(prefab) : blank)
                            : *base.at(a.guid);
    auto j = difference(a, b);
    if (spawned) {
      j["spawn"] = base.contains(prefab) ? prefab : "";
      if (!a.script.empty() && base.contains(prefab))
        j["script"] = true;
    }
    auto motion = physics.snapshot(reg, e);
    if (motion.sleeping)
      j["sleep"] = true;
    if (motion.linear != glm::vec3{})
      j["velocity"] = xyz(motion.linear);
    if (motion.angular != glm::vec3{})
      j["angular"] = xyz(motion.angular);
    ReflectMap state;
    if (scripts.readState(e, state, true))
      j["state"] = reflectMapToJson(state);
    if (!j.empty())
      changes[a.guid] = std::move(j);
  }
  for (auto &[guid, o] : base)
    if (!seen.contains(guid))
      deleted.push_back(guid);
  return {{"objects", std::move(changes)}, {"deleted", std::move(deleted)}};
}
WorldRuntime::Json WorldRuntime::snapshot() const {
  auto result = dormant;
  for (auto &[key, base] : resident)
    result[key] = capture(key);
  return result;
}
WorldRuntime::Plan WorldRuntime::prepare(const std::string &key,
                                         const Baseline &base,
                                         const Json &delta) const {
  auto byId = indexBase(base);
  const Json empty = Json::object();
  const auto &changes = delta.contains("objects") ? delta.at("objects") : empty;
  if (!changes.is_object() || !delta.is_object())
    throw std::runtime_error("Invalid world scope");
  std::unordered_set<std::string> deleted;
  if (delta.contains("deleted")) {
    if (!delta.at("deleted").is_array())
      throw std::runtime_error("Invalid tombstones");
    for (auto &id : delta.at("deleted"))
      deleted.insert(id.get<std::string>());
  }
  Plan result;
  auto add = [&](Object o, const Json &j, std::string prefab) {
    patch(o, j);
    Record r;
    r.object = std::move(o);
    r.prefab = std::move(prefab);
    readVec(j, "velocity", r.motion.linear);
    readVec(j, "angular", r.motion.angular);
    r.motion.sleeping = j.value("sleep", false);
    if (!r.object.script.empty() &&
        (j.contains("state") || resident.contains(key))) {
      if (j.contains("state") && !j.at("state").is_object())
        throw std::runtime_error("Invalid script state");
      r.state =
          j.contains("state") ? jsonToReflectMap(j.at("state")) : ReflectMap{};
    }
    result.push_back(std::move(r));
  };
  for (auto &o : base) {
    if (deleted.contains(o.guid))
      continue;
    add(o, changes.contains(o.guid) ? changes.at(o.guid) : empty, {});
  }
  for (auto &[id, j] : changes.items()) {
    if (!j.contains("spawn"))
      continue;
    auto prefab = j.at("spawn").get<std::string>();
    if (id.empty() || byId.contains(id) || deleted.contains(id))
      throw std::runtime_error("Conflicting spawn GUID in " + key);
    Object o = prefab.empty() ? Object{} : *byId.at(prefab);
    o.guid = id;
    if (!j.value("script", false))
      o.script.clear();
    if (o.body == Body::Character)
      o.follow = 4;
    add(std::move(o), j, prefab);
  }
  return result;
}

void WorldRuntime::apply(const std::string &key, const Plan &plan) {
  auto &reg = scene.entities;
  // A direct C++ load can occur between tagging and the next fixed step.
  reap();
  std::unordered_map<std::string, entt::entity> current;
  std::unordered_set<std::string> keep;
  for (auto &r : plan)
    keep.insert(r.object.guid);
  for (auto e : reg.view<Identity>()) {
    if (!belongs(reg, e, key))
      continue;
    auto &id = reg.get<Identity>(e);
    if (!keep.contains(id.guid))
      reg.get_or_emplace<PendingDestroy>(e);
    else
      current.emplace(id.guid, e);
  }
  reap();
  for (auto &r : plan) {
    auto &o = r.object;
    entt::entity e;
    if (auto it = current.find(o.guid); it != current.end()) {
      e = it->second;
      reg.replace<Identity>(e, Identity{o.name, o.tag, o.guid, o.enabled});
      reg.replace<Transform>(e, Transform{o.pos, o.angles, o.scale, o.spin});
      if (o.light)
        reg.emplace_or_replace<Light>(e, o.color, o.power, o.radius,
                                      o.lightType, o.innerCone, o.outerCone,
                                      o.castShadows);
      else
        reg.remove<Light>(e);
      if (o.body != Body::None)
        reg.emplace_or_replace<PhysicsBody>(e, o.body, o.size, o.offset, o.mass,
                                            o.trigger, o.collider,
                                            o.compoundShapes);
      else
        reg.remove<PhysicsBody>(e);
      if (o.body == Body::Character)
        reg.emplace_or_replace<Character>(e, o.speed, o.jump, o.height, o.width,
                                          o.follow);
      else
        reg.remove<Character>(e);
      for (auto *d : ReflectionRegistry::instance().components()) {
        if (!d->persistable || !d->onSpawn || !d->onExport)
          continue;
        if (auto ext = o.extensions.find(d->name); ext != o.extensions.end())
          d->onSpawn(ext->second, reg, e);
        else if (d->remove) {
          ComponentTarget t;
          t.registry = &reg;
          t.entity = e;
          std::vector<std::string> notify;
          ReflectError err;
          if (!d->has || d->has(t))
            d->remove(t, notify, err);
        }
      }
    } else {
      e = spawnObject(reg, o);
      if (!key.empty() || !r.prefab.empty())
        reg.emplace<WorldMember>(e, key, r.prefab);
    }
    physics.restore(reg, e, r.motion);
    if (r.state)
      scripts.restoreState(e, *r.state);
  }
}
void WorldRuntime::restore(const Json &scopes) {
  if (!scopes.is_object() || !scopes.contains(""))
    throw std::runtime_error("Missing primary world");
  std::map<std::string, Plan> plans;
  std::unordered_set<std::string> ids;
  for (auto &[key, base] : resident) {
    auto &plan = plans[key];
    plan = prepare(key, base,
                   scopes.contains(key) ? scopes.at(key) : Json::object());
    for (auto &r : plan)
      if (!ids.insert(r.object.guid).second)
        throw std::runtime_error("Duplicate world GUID: " + r.object.guid);
  }
  if (ids.size() > 32768)
    throw std::runtime_error("Runtime object limit");
  for (auto &[key, plan] : plans)
    apply(key, plan);
  physics.flushNavTiles();
  dormant = scopes;
  for (auto &[key, base] : resident)
    dormant.erase(key);
  scripts.attachPending();
}
bool WorldRuntime::save(std::string_view slot) {
  if (shared.storage.empty() || !isValidSlotKey(slot))
    return false;
  try {
    Json data = {{"version", 1}, {"scopes", snapshot()}};
    if (auto *id = scene.entities.try_get<Identity>(shared.activePlayer)) {
      data["player"] = id->guid;
      if (auto *member =
              scene.entities.try_get<WorldMember>(shared.activePlayer))
        data["playerScope"] = member->scope;
    } else if (!pendingPlayer.empty()) {
      data["player"] = pendingPlayer;
      data["playerScope"] = pendingScope;
    }
    std::string error;
    if (!writeSlot(shared.storage / "world", slot, data.dump(),
                   kDefaultMaxBackups, &error))
      throw std::runtime_error(error);
    return true;
  } catch (const std::exception &ex) {
    if (shared.log)
      shared.log(std::string("World save: ") + ex.what());
    return false;
  }
}
bool WorldRuntime::load(std::string_view slot) {
  if (shared.storage.empty() || !isValidSlotKey(slot))
    return false;
  try {
    SlotReadResult result;
    if (!readSlot(shared.storage / "world", slot, kDefaultMaxBackups,
                  &result) ||
        !result.found)
      return false;
    auto data = Json::parse(result.data);
    if (data.at("version") != 1)
      throw std::runtime_error("Unknown world save version");
    auto player = data.value("player", std::string{});
    auto scope = data.value("playerScope", std::string{});
    auto before = snapshot();
    try {
      restore(data.at("scopes"));
    } catch (...) {
      restore(before);
      throw;
    }
    shared.activePlayer = entt::null;
    for (auto e : scene.entities.view<Identity, Character>())
      if (scene.entities.get<Identity>(e).guid == player)
        shared.activePlayer = e;
    pendingPlayer.clear();
    pendingScope.clear();
    if (shared.activePlayer == entt::null && !player.empty() &&
        !scope.empty() && !resident.contains(scope)) {
      pendingPlayer = player;
      pendingScope = scope;
    }
    shared.playerChanged = true;
    if (result.recovered && shared.log)
      shared.log("World recovered from backup");
    return true;
  } catch (const std::exception &ex) {
    if (shared.log)
      shared.log(std::string("World load: ") + ex.what());
    return false;
  }
}
} // namespace fr
