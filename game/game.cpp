#include "internal.hpp"
#include <algorithm>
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
const std::vector<StylePreset> &stylePresets() {
  static const std::vector<StylePreset> list = [] {
    std::vector<StylePreset> p;
    {
      Environment e;
      e.bloom = true;
      e.bloomThreshold = 1.25f;
      e.bloomIntensity = .14f;
      e.bloomScatter = .72f;
      e.lensFlare = .45f;
      e.lensGhosts = .6f;
      e.lensStreak = .5f;
      e.groundStyle = GroundStyle::Concrete;
      e.groundRoughness = .58f;
      e.groundWetness = .28f;
      e.gridOpacity = .42f;
      p.push_back({"Чистый день", -177, 14, 4.5f, 1.f, false, e});
    }
    {
      Environment e;
      e.skyColor = {.018f, .22f, .76f};
      e.zenithColor = {.008f, .085f, .48f};
      e.horizonColor = {.60f, .84f, 1.f};
      e.sunColor = {1.f, .93f, .82f};
      e.groundColor = {.09f, .16f, .24f};
      e.cloudCoverage = .56f;
      e.cloudSpeed = .025f;
      e.cloudScale = 1.05f;
      e.sunSize = 1.05f;
      e.sunGlow = 1.15f;
      e.mountains = 1.05f;
      e.skyAmbient = 1.1f;
      e.fogColor = {.64f, .84f, .99f};
      e.fogDensity = .0038f;
      e.fogHeight = 30.f;
      e.fogStart = 18.f;
      e.bloom = true;
      e.bloomThreshold = 1.1f;
      e.bloomIntensity = .20f;
      e.bloomScatter = .78f;
      e.toneMap = ToneMap::AgX;
      e.contrast = 1.08f;
      e.saturation = 1.24f;
      e.temperature = .07f;
      e.vignette = .16f;
      e.grain = .012f;
      e.sharpen = .18f;
      e.lensFlare = .95f;
      e.lensGhosts = 1.f;
      e.lensStreak = 1.25f;
      e.motionBlur = .65f;
      e.autoExposure = true;
      e.adaptKey = .22f;
      e.adaptMin = .55f;
      e.adaptMax = 2.2f;
      e.godRays = .65f;
      e.godRaysDecay = .94f;
      e.fxaa = true;
      e.shadowTint = {.94f, .99f, 1.04f};
      e.highlightTint = {1.04f, 1.00f, .94f};
      e.groundStyle = GroundStyle::WetAsphalt;
      e.groundColor = {.09f, .10f, .12f};
      e.groundRoughness = .62f;
      e.groundWetness = .55f;
      e.gridOpacity = .28f;
      p.push_back({"GTA 6", -165, 18, 5.2f, 1.0f, true, e});
    }
    {
      Environment e;
      e.skyColor = {.24f, .30f, .36f};
      e.zenithColor = {.11f, .17f, .28f};
      e.horizonColor = {1.f, .64f, .32f};
      e.sunColor = {1.f, .76f, .42f};
      e.groundColor = {.18f, .14f, .11f};
      e.cloudCoverage = .36f;
      e.cloudSpeed = .012f;
      e.cloudScale = .85f;
      e.sunSize = 1.35f;
      e.sunGlow = 1.65f;
      e.mountains = .9f;
      e.skyAmbient = .95f;
      e.fogColor = {.92f, .58f, .28f};
      e.fogDensity = .0105f;
      e.fogHeight = 18.f;
      e.fogStart = 8.f;
      e.bloom = true;
      e.bloomThreshold = .9f;
      e.bloomIntensity = .30f;
      e.bloomScatter = .80f;
      e.toneMap = ToneMap::Filmic;
      e.contrast = 1.15f;
      e.saturation = 1.28f;
      e.temperature = .26f;
      e.tint = .04f;
      e.vignette = .22f;
      e.grain = .028f;
      e.sharpen = .10f;
      e.lensFlare = 1.25f;
      e.lensGhosts = 1.3f;
      e.lensStreak = .85f;
      e.motionBlur = .5f;
      e.autoExposure = true;
      e.adaptKey = .24f;
      e.adaptMin = .6f;
      e.adaptMax = 1.9f;
      e.groundStyle = GroundStyle::Concrete;
      e.groundColor = {.17f, .15f, .12f};
      e.groundRoughness = .74f;
      e.groundWetness = .15f;
      e.gridOpacity = .35f;
      p.push_back({"GTA SA", -172, 11, 4.8f, 1.0f, true, e});
    }
    {
      Environment e;
      e.skyColor = {.22f, .06f, .34f};
      e.zenithColor = {.03f, .015f, .12f};
      e.horizonColor = {.92f, .26f, .40f};
      e.sunColor = {1.f, .54f, .26f};
      e.groundColor = {.09f, .05f, .14f};
      e.cloudCoverage = .46f;
      e.cloudSpeed = .02f;
      e.cloudScale = 1.15f;
      e.sunSize = 1.65f;
      e.sunGlow = 1.5f;
      e.mountains = 1.15f;
      e.skyAmbient = .85f;
      e.fogColor = {.68f, .24f, .42f};
      e.fogDensity = .0062f;
      e.fogHeight = 22.f;
      e.fogStart = 12.f;
      e.bloom = true;
      e.bloomThreshold = .95f;
      e.bloomIntensity = .34f;
      e.bloomScatter = .82f;
      e.toneMap = ToneMap::ACES;
      e.contrast = 1.14f;
      e.saturation = 1.28f;
      e.temperature = .10f;
      e.tint = .16f;
      e.vignette = .28f;
      e.grain = .018f;
      e.lensFlare = 1.35f;
      e.lensGhosts = 1.2f;
      e.lensStreak = 1.6f;
      e.motionBlur = .7f;
      e.autoExposure = true;
      e.adaptKey = .20f;
      e.adaptMin = .5f;
      e.adaptMax = 2.4f;
      e.groundStyle = GroundStyle::GlossyTile;
      e.groundColor = {.06f, .05f, .09f};
      e.groundRoughness = .24f;
      e.groundWetness = .75f;
      e.gridOpacity = .36f;
      p.push_back({"Vice Sunset", -180, 7, 4.6f, .88f, true, e});
    }
    {
      Environment e;
      e.skyColor = {.008f, .022f, .072f};
      e.zenithColor = {.002f, .004f, .022f};
      e.horizonColor = {.045f, .115f, .24f};
      e.sunColor = {.55f, .78f, 1.f};
      e.groundColor = {.015f, .022f, .042f};
      e.cloudCoverage = .62f;
      e.cloudSpeed = .03f;
      e.cloudScale = 1.25f;
      e.sunSize = .65f;
      e.sunGlow = .95f;
      e.mountains = 1.2f;
      e.skyAmbient = .45f;
      e.fogColor = {.038f, .085f, .19f};
      e.fogDensity = .015f;
      e.fogHeight = 20.f;
      e.fogStart = 6.f;
      e.bloom = true;
      e.bloomThreshold = .65f;
      e.bloomIntensity = .60f;
      e.bloomScatter = .86f;
      e.toneMap = ToneMap::AgX;
      e.contrast = 1.24f;
      e.saturation = 1.26f;
      e.temperature = -.22f;
      e.tint = .12f;
      e.vignette = .35f;
      e.grain = .025f;
      e.chromaticAberration = .18f;
      e.lensFlare = .85f;
      e.lensGhosts = .9f;
      e.lensStreak = 1.8f;
      e.motionBlur = .85f;
      e.autoExposure = true;
      e.adaptKey = .16f;
      e.adaptMin = .4f;
      e.adaptMax = 2.6f;
      e.godRays = .65f;
      e.godRaysDecay = .94f;
      e.fxaa = true;
      e.shadowTint = {.94f, .99f, 1.04f};
      e.highlightTint = {1.04f, 1.00f, .94f};
      e.groundStyle = GroundStyle::WetAsphalt;
      e.groundColor = {.04f, .05f, .07f};
      e.groundRoughness = .48f;
      e.groundWetness = .72f;
      e.gridOpacity = .24f;
      p.push_back({"Киберпанк", -155, 22, 1.0f, 1.0f, true, e});
    }
    {
      Environment e;
      e.skyColor = {.16f, .19f, .22f};
      e.zenithColor = {.09f, .11f, .14f};
      e.horizonColor = {.32f, .35f, .38f};
      e.sunColor = {.72f, .76f, .80f};
      e.groundColor = {.09f, .10f, .11f};
      e.cloudCoverage = .90f;
      e.cloudSpeed = .018f;
      e.cloudScale = 1.4f;
      e.sunSize = .8f;
      e.sunGlow = .35f;
      e.mountains = 1.1f;
      e.skyAmbient = .7f;
      e.fogColor = {.30f, .33f, .36f};
      e.fogDensity = .032f;
      e.fogHeight = 14.f;
      e.fogStart = 3.f;
      e.bloom = false;
      e.toneMap = ToneMap::ACES;
      e.contrast = 1.20f;
      e.saturation = .52f;
      e.temperature = -.18f;
      e.tint = -.10f;
      e.vignette = .45f;
      e.grain = .045f;
      e.motionBlur = .4f;
      e.autoExposure = true;
      e.adaptKey = .15f;
      e.adaptMin = .45f;
      e.adaptMax = 2.0f;
      e.godRays = .65f;
      e.godRaysDecay = .94f;
      e.fxaa = true;
      e.shadowTint = {.94f, .99f, 1.04f};
      e.highlightTint = {1.04f, 1.00f, .94f};
      e.groundStyle = GroundStyle::WetAsphalt;
      e.groundColor = {.07f, .08f, .085f};
      e.groundRoughness = .72f;
      e.groundWetness = .50f;
      e.gridOpacity = .22f;
      p.push_back({"Хоррор / Туман", -140, 28, 1.4f, .95f, false, e});
    }
    {
      Environment e;
      e.skyColor = {.06f, .30f, .70f};
      e.zenithColor = {.03f, .15f, .45f};
      e.horizonColor = {.72f, .78f, .62f};
      e.sunColor = {1.f, .90f, .68f};
      e.groundColor = {.15f, .17f, .16f};
      e.cloudCoverage = .32f;
      e.cloudSpeed = .0f;
      e.cloudScale = .75f;
      e.sunSize = 1.1f;
      e.sunGlow = .75f;
      e.mountains = .75f;
      e.skyAmbient = 1.f;
      e.fogColor = {.68f, .74f, .60f};
      e.fogDensity = .015f;
      e.fogHeight = 16.f;
      e.fogStart = 14.f;
      e.bloom = false;
      e.toneMap = ToneMap::Reinhard;
      e.contrast = 1.18f;
      e.saturation = 1.24f;
      e.temperature = .10f;
      e.vignette = .10f;
      e.grain = .035f;
      e.chromaticAberration = .08f;
      e.sharpen = .28f;
      e.lensFlare = .7f;
      e.lensGhosts = 1.4f;
      e.lensStreak = .3f;
      e.motionBlur = .45f;
      e.groundStyle = GroundStyle::ClassicGrid;
      e.groundColor = {.11f, .12f, .13f};
      e.groundRoughness = .82f;
      e.groundWetness = .08f;
      e.gridOpacity = .62f;
      p.push_back({"PS2 / Ретро", -160, 20, 4.2f, 1.0f, false, e});
    }
    // Pure data combinations using the exact same general sky layers:
    {
      Environment e;
      e.skyColor = {.004f, .012f, .036f};
      e.zenithColor = {.001f, .003f, .012f};
      e.horizonColor = {.025f, .095f, .14f};
      e.sunColor = {.62f, .86f, 1.f};
      e.groundColor = {.012f, .02f, .032f};
      e.groundStyle = GroundStyle::GlossyTile;
      e.groundRoughness = .16f;
      e.groundWetness = .9f;
      e.gridOpacity = .18f;
      e.cloudCoverage = .12f;
      e.sunSize = .55f;
      e.sunGlow = .65f;
      e.mountains = 1.35f;
      e.skyAmbient = .55f;
      e.starsDensity = .90f;
      e.starsBrightness = 1.9f;
      e.starsSize = .95f;
      e.starsTwinkle = 1.25f;
      e.milkyWayIntensity = 1.15f;
      e.shootingStars = 1.2f;
      e.nebulaIntensity = .62f;
      e.nebulaColorA = {.08f, .34f, .92f};
      e.nebulaColorB = {.55f, .14f, .88f};
      e.auroraIntensity = 1.25f;
      e.auroraSpeed = .20f;
      e.auroraHeight = 1.15f;
      e.auroraFold = 1.05f;
      e.auroraColorA = {.05f, 1.0f, .52f};
      e.auroraColorB = {.56f, .18f, 1.0f};
      e.fxaa = true;
      e.body2Enabled = true;
      e.body2Azimuth = -170.f;
      e.body2Elevation = 21.f;
      e.body2Size = 2.8f;
      e.body2Glow = .45f;
      e.body2Crater = .72f;
      e.body2Ring = .85f;
      e.body2Color = {.55f, .76f, .96f};
      e.fogColor = {.02f, .07f, .11f};
      e.fogDensity = .006f;
      e.bloom = true;
      e.bloomThreshold = .55f;
      e.bloomIntensity = .48f;
      e.bloomScatter = .84f;
      e.toneMap = ToneMap::AgX;
      e.contrast = 1.18f;
      e.saturation = 1.28f;
      e.vignette = .28f;
      e.grain = .016f;
      p.push_back({"Космос и сияние", -135, 16, .65f, 1.0f, false, e});
    }
    {
      Environment e;
      e.skyColor = {.38f, .24f, .14f};
      e.zenithColor = {.16f, .10f, .07f};
      e.horizonColor = {1.0f, .62f, .30f};
      e.sunColor = {1.0f, .82f, .52f};
      e.groundColor = {.22f, .15f, .09f};
      e.groundStyle = GroundStyle::Concrete;
      e.groundRoughness = .85f;
      e.groundWetness = .05f;
      e.gridOpacity = .22f;
      e.cloudCoverage = .20f;
      e.cloudColor = {1.0f, .86f, .68f};
      e.sunSize = 1.15f;
      e.sunGlow = 1.3f;
      e.mountains = .7f;
      e.body2Enabled = true;
      e.body2Azimuth = -164.f;
      e.body2Elevation = 18.f;
      e.body2Size = .72f;
      e.body2Glow = 1.15f;
      e.body2Crater = 0.f;
      e.body2Color = {1.0f, .44f, .22f};
      e.fogColor = {.92f, .56f, .28f};
      e.fogDensity = .011f;
      e.fogStart = 10.f;
      e.fogHeight = 20.f;
      e.bloom = true;
      e.bloomThreshold = .9f;
      e.bloomIntensity = .32f;
      e.lensFlare = 1.25f;
      e.lensGhosts = 1.3f;
      e.lensStreak = .75f;
      e.toneMap = ToneMap::Filmic;
      e.contrast = 1.12f;
      e.saturation = 1.18f;
      e.temperature = .22f;
      e.vignette = .18f;
      e.grain = .02f;
      p.push_back({"Два солнца (пустыня)", -176, 10, 4.9f, 1.0f, true, e});
    }
    {
      Environment e;
      e.skyColor = {.12f, .025f, .015f};
      e.zenithColor = {.035f, .006f, .008f};
      e.horizonColor = {.95f, .24f, .05f};
      e.sunColor = {1.0f, .38f, .12f};
      e.groundColor = {.06f, .02f, .015f};
      e.groundStyle = GroundStyle::GlossyTile;
      e.groundRoughness = .32f;
      e.groundWetness = .55f;
      e.gridOpacity = .18f;
      e.cloudCoverage = .78f;
      e.cloudSpeed = .035f;
      e.cloudScale = 1.25f;
      e.cloudColor = {.42f, .16f, .12f};
      e.cloudGlow = .75f;
      e.lightningIntensity = .65f;
      e.godRays = .85f;
      e.godRaysDecay = .95f;
      e.fxaa = true;
      e.mountainColor = {.12f, .04f, .03f};
      e.mountainDetail = 1.4f;
      e.sunSize = 1.45f;
      e.sunGlow = 1.8f;
      e.mountains = 1.45f;
      e.nebulaIntensity = .95f;
      e.nebulaColorA = {.95f, .18f, .04f};
      e.nebulaColorB = {.55f, .04f, .06f};
      e.starsDensity = .25f;
      e.starsBrightness = .8f;
      e.fogColor = {.62f, .14f, .04f};
      e.fogDensity = .018f;
      e.fogStart = 5.f;
      e.fogHeight = 16.f;
      e.bloom = true;
      e.bloomThreshold = .7f;
      e.bloomIntensity = .58f;
      e.bloomScatter = .88f;
      e.lensFlare = 1.1f;
      e.lensStreak = 1.4f;
      e.toneMap = ToneMap::AgX;
      e.contrast = 1.26f;
      e.saturation = 1.30f;
      e.temperature = .28f;
      e.vignette = .36f;
      e.grain = .032f;
      p.push_back({"Пепел и лава", -174, 9, 4.2f, .95f, true, e});
    }
    return p;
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
  Impl(std::vector<Object> data, Camera c, Logger log, fs::path storage)
      : world(buildScene(data)), view(c), physics(world),
        scripts(world, std::move(log), physics, std::move(storage)) {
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
           fs::path storage)
    : p(std::make_unique<Impl>(std::move(data), camera, std::move(logger),
                               std::move(storage))) {}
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
