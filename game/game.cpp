#include "internal.hpp"
#include <algorithm>
#include <windows.h>
namespace fr {
glm::quat orientation(float yaw, float pitch) {
  return glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) *
         glm::angleAxis(glm::radians(pitch), glm::vec3(1, 0, 0));
}
void sunlight(Lighting &l, float az, float el, float strength, bool shadows,
              glm::vec3 sunColor) {
  float a = glm::radians(az), e = glm::radians(el);
  l.sun = strength * sunColor;
  l.toSun = {sin(a) * cos(e), sin(e), cos(a) * cos(e)};
  l.shadowRadius = shadows ? 45 : 0;
}
namespace {
fs::path presetsDirectory() {
  wchar_t exe[32768]{};
  GetModuleFileNameW(nullptr, exe, 32768);
  fs::path dir = fs::path(exe).parent_path();
  for (auto candidate : {dir / "presets", dir / ".." / "presets",
                         fs::current_path() / "presets"}) {
    std::error_code ec;
    if (fs::is_directory(candidate, ec))
      return candidate;
  }
  return {};
}
} // namespace
const std::vector<StylePreset> &stylePresets() {
  static const std::vector<StylePreset> list = [] {
    auto loaded = loadStylePresets(presetsDirectory());
    if (!loaded.empty())
      return loaded;
    Environment e;
    e.bloom = true;
    e.bloomThreshold = 1.25f;
    e.bloomIntensity = .14f;
    e.bloomScatter = .72f;
    loaded.push_back({"Чистый день", -177, 14, 4.5f, 1.f, false, e});
    return loaded;
  }();
  return list;
}
const StylePreset *findStylePreset(const std::string &name) {
  for (auto &p : stylePresets())
    if (name == p.name)
      return &p;
  return nullptr;
}
entt::entity spawnObject(entt::registry &reg, const Object &o) {
  auto e = reg.create();
  reg.emplace<Identity>(e, Identity{o.name, o.tag, o.guid, o.enabled});
  reg.emplace<Transform>(e, Transform{o.pos, o.angles, o.scale, o.spin});
  if (!o.source.empty() || !o.meshes.empty())
    reg.emplace<AssetRef>(e, AssetRef{o.source, o.meshes});
  if (o.light)
    reg.emplace<Light>(e, Light{o.color, o.power, o.radius});
  if (o.body != Body::None)
    reg.emplace<PhysicsBody>(
        e, PhysicsBody{o.body, o.size, o.offset, o.mass, o.trigger});
  if (o.body == Body::Character)
    reg.emplace<Character>(
        e, Character{o.speed, o.jump, o.height, o.width, o.follow});
  if (!o.script.empty() || !o.parameters.empty())
    reg.emplace<Script>(e, Script{o.script, o.parameters});
  return e;
}
Object exportObject(const entt::registry &reg, entt::entity e) {
  Object o;
  if (auto *id = reg.try_get<Identity>(e)) {
    o.name = id->name;
    o.tag = id->tag;
    o.guid = id->guid;
    o.enabled = id->enabled;
  }
  if (auto *tr = reg.try_get<Transform>(e)) {
    o.pos = tr->position;
    o.angles = tr->angles;
    o.scale = tr->scale;
    o.spin = tr->spin;
  }
  if (auto *asset = reg.try_get<AssetRef>(e)) {
    o.source = asset->source;
    o.meshes = asset->meshes;
  }
  if (auto *light = reg.try_get<Light>(e)) {
    o.light = true;
    o.color = light->color;
    o.power = light->power;
    o.radius = light->radius;
  }
  if (auto *body = reg.try_get<PhysicsBody>(e)) {
    o.body = body->type;
    o.size = body->size;
    o.offset = body->offset;
    o.mass = body->mass;
    o.trigger = body->trigger;
  }
  if (auto *ch = reg.try_get<Character>(e)) {
    o.speed = ch->speed;
    o.jump = ch->jump;
    o.height = ch->height;
    o.width = ch->width;
    o.follow = ch->follow;
  }
  if (auto *sc = reg.try_get<Script>(e)) {
    o.script = sc->path;
    o.parameters = sc->parameters;
  }
  return o;
}
void populateScene(Scene &scene, const std::vector<Object> &objects) {
  scene.entities.clear();
  for (auto &o : objects)
    spawnObject(scene.entities, o);
}
std::vector<Object> exportScene(const Scene &scene) {
  std::vector<Object> out;
  auto view = scene.entities.view<Identity>();
  out.reserve(view.size());
  for (auto e : view)
    if (!scene.entities.all_of<PendingDestroy>(e))
      out.push_back(exportObject(scene.entities, e));
  return out;
}
void submitWorld(Engine &engine, const Scene &scene, Lighting &lighting,
                 std::vector<Draw> &draws) {
  lighting.points.clear();
  draws.clear();
  auto view = scene.entities.view<Identity, Transform>();
  for (auto e : view) {
    if (scene.entities.all_of<PendingDestroy>(e))
      continue;
    auto &id = view.get<Identity>(e);
    if (!id.enabled)
      continue;
    if (auto *ch = scene.entities.try_get<Character>(e); ch && ch->follow == 0)
      continue;
    auto &tr = view.get<Transform>(e);
    if (auto *light = scene.entities.try_get<Light>(e);
        light && lighting.points.size() < 16)
      lighting.points.push_back(
          {tr.position, light->color * light->power, light->radius});
    if (auto *asset = scene.entities.try_get<AssetRef>(e)) {
      glm::quat rot(glm::radians(tr.angles));
      for (auto mesh : asset->meshes)
        draws.push_back({mesh, tr.position, rot, tr.scale});
    }
  }
  engine.setLighting(lighting);
}
void submitWorld(Engine &engine, const std::vector<Object> &objects,
                 Lighting &lighting, std::vector<Draw> &draws) {
  lighting.points.clear();
  draws.clear();
  for (auto &o : objects)
    if (o.enabled) {
      if (o.body == Body::Character && o.follow == 0)
        continue;
      if (o.light && lighting.points.size() < 16)
        lighting.points.push_back({o.pos, o.color * o.power, o.radius});
      for (auto mesh : o.meshes)
        draws.push_back(
            {mesh, o.pos, glm::quat(glm::radians(o.angles)), o.scale});
    }
  engine.setLighting(lighting);
}
struct Game::Impl {
  Scene world;
  Camera view;
  Physics physics;
  Scripts scripts;
  float accumulated = 0, yaw, pitch;
  bool pendingJump = false;
  entt::entity player = entt::null;
  glm::dvec3 previous{};

  static Scene buildScene(const std::vector<Object> &data) {
    Scene s;
    populateScene(s, data);
    return s;
  }
  Impl(std::vector<Object> data, Camera c, Logger log, fs::path storage,
       bool hotReload)
      : world(buildScene(data)), view(c), physics(world),
        scripts(world, std::move(log), physics, std::move(storage), hotReload) {
    auto chView = world.entities.view<Identity, Transform, Character>();
    for (auto e : chView) {
      if (chView.get<Identity>(e).enabled) {
        player = e;
        previous = chView.get<Transform>(e).position;
        break;
      }
    }
    auto f = c.rotation * glm::vec3(0, 0, -1);
    yaw = glm::degrees(atan2(-f.x, -f.z));
    pitch = glm::degrees(asin(std::clamp(f.y, -1.f, 1.f)));
  }
  void reap() {
    std::vector<entt::entity> dead;
    for (auto e : world.entities.view<PendingDestroy>())
      dead.push_back(e);
    for (auto e : dead) {
      scripts.detach(e);
      physics.remove(e);
      if (e == player)
        player = entt::null;
      world.entities.destroy(e);
    }
  }
  void advance(float dt, Actions a) {
    constexpr float step = 1.f / 60;
    dt = std::clamp(dt, 0.f, .1f);
    if (player != entt::null && world.entities.valid(player))
      ensureMotion(world.entities, player).scriptedLook = false;
    scripts.update(dt, a);
    if (player != entt::null && world.entities.valid(player)) {
      auto &pm = ensureMotion(world.entities, player);
      if (pm.scriptedLook)
        a.look = pm.look;
    }
    yaw = std::remainder(yaw - a.look.x, 360.f);
    pitch = std::clamp(pitch - a.look.y, -89.f, 89.f);
    view.rotation = orientation(yaw, pitch);
    pendingJump |= a.jump;

    accumulated += dt;
    while (accumulated >= step) {
      a.jump = pendingJump;
      pendingJump = false;
      if (player != entt::null && world.entities.valid(player))
        ensureMotion(world.entities, player).scriptedMove = false;
      scripts.fixed(step, a);
      for (auto e : world.entities.view<Identity, Transform>()) {
        if (world.entities.all_of<PendingDestroy>(e))
          continue;
        auto &id = world.entities.get<Identity>(e);
        if (!id.enabled)
          continue;
        auto *pb = world.entities.try_get<PhysicsBody>(e);
        if (!pb || pb->type == Body::None)
          world.entities.get<Transform>(e).angles.y +=
              step * world.entities.get<Transform>(e).spin;
      }
      if (player != entt::null && world.entities.valid(player))
        previous = world.entities.get<Transform>(player).position;
      physics.step(step, world, a, yaw);
      reap();
      accumulated -= step;
    }
    reap();
    if (player != entt::null && world.entities.valid(player)) {
      auto &tr = world.entities.get<Transform>(player);
      auto &ch = world.entities.get<Character>(player);
      auto feet = tr.position;
      if (ch.follow == 0 && glm::distance(previous, tr.position) < 1.0)
        feet = glm::mix(previous, tr.position, double(accumulated / step));
      double eyes = double(ch.follow == 0 ? .91f : .85f) * ch.height * tr.scale;
      view.position = feet + glm::dvec3(0, eyes, 0) +
                      glm::dvec3(view.rotation * glm::vec3(0, 0, ch.follow));
    }
  }
};
Game::Game(std::vector<Object> data, Camera camera, Logger logger,
           fs::path storage, bool hotReload)
    : p(std::make_unique<Impl>(std::move(data), camera, std::move(logger),
                               std::move(storage), hotReload)) {}
Game::~Game() = default;
bool Game::firstPerson() const {
  return p->player != entt::null && p->world.entities.valid(p->player) &&
         p->world.entities.get<Character>(p->player).follow == 0;
}
void Game::tick(float dt, const Actions &a) { p->advance(dt, a); }
const Scene &Game::scene() const { return p->world; }
const Camera &Game::camera() const { return p->view; }
entt::entity Game::playerEntity() const { return p->player; }
entt::entity Game::findByGuid(const std::string &guid) const {
  auto view = p->world.entities.view<Identity>();
  for (auto e : view)
    if (!p->world.entities.all_of<PendingDestroy>(e) &&
        view.get<Identity>(e).guid == guid)
      return e;
  return entt::null;
}
bool Game::grounded(entt::entity e) const {
  if (!p->world.entities.valid(e))
    return false;
  auto *m = p->world.entities.try_get<Motion>(e);
  return m && m->grounded;
}
} // namespace fr
