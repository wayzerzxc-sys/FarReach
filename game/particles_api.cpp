#include "internal.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &pctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

entt::entity checkEntity(lua_State *L, int arg) {
  auto &reg = pctx(L).scene.entities;
  auto raw = luaL_checkinteger(L, arg);
  if (raw < 0 || raw > std::numeric_limits<uint32_t>::max())
    luaL_error(L, "Unknown object");
  auto e = static_cast<entt::entity>(static_cast<uint32_t>(raw));
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
      !reg.all_of<Identity, Transform>(e))
    luaL_error(L, "Unknown object");
  return e;
}

uint64_t ownerKey(entt::entity e) {
  return uint64_t(entt::to_integral(e)) + 0xD6E8FEB86659FD93ULL;
}

ParticleSimState &ensureParticleState(entt::registry &reg) {
  return reg.ctx().contains<ParticleSimState>()
             ? reg.ctx().get<ParticleSimState>()
             : reg.ctx().emplace<ParticleSimState>();
}

std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool readVec3(lua_State *L, int idx, glm::vec3 &dst) {
  if (!lua_istable(L, idx))
    return false;
  idx = lua_absindex(L, idx);
  lua_rawgeti(L, idx, 1);
  lua_rawgeti(L, idx, 2);
  lua_rawgeti(L, idx, 3);
  bool ok = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
  if (ok) {
    dst = {float(lua_tonumber(L, -3)), float(lua_tonumber(L, -2)),
           float(lua_tonumber(L, -1))};
  }
  lua_pop(L, 3);
  return ok;
}

bool readDVec3(lua_State *L, int idx, glm::dvec3 &dst) {
  if (!lua_istable(L, idx))
    return false;
  idx = lua_absindex(L, idx);
  lua_rawgeti(L, idx, 1);
  lua_rawgeti(L, idx, 2);
  lua_rawgeti(L, idx, 3);
  bool ok = lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1);
  if (ok) {
    dst = {lua_tonumber(L, -3), lua_tonumber(L, -2), lua_tonumber(L, -1)};
  }
  lua_pop(L, 3);
  return ok;
}

void optVec3(lua_State *L, int tbl, const char *k1, const char *k2,
             glm::vec3 &dst) {
  lua_getfield(L, tbl, k1);
  if (!readVec3(L, -1, dst) && k2) {
    lua_pop(L, 1);
    lua_getfield(L, tbl, k2);
    readVec3(L, -1, dst);
  }
  lua_pop(L, 1);
}

void optFloat(lua_State *L, int tbl, const char *k1, const char *k2, float &dst,
              float lo, float hi) {
  lua_getfield(L, tbl, k1);
  if (lua_isnumber(L, -1)) {
    dst = std::clamp(float(lua_tonumber(L, -1)), lo, hi);
    lua_pop(L, 1);
    return;
  }
  lua_pop(L, 1);
  if (k2) {
    lua_getfield(L, tbl, k2);
    if (lua_isnumber(L, -1))
      dst = std::clamp(float(lua_tonumber(L, -1)), lo, hi);
    lua_pop(L, 1);
  }
}

void optInt(lua_State *L, int tbl, const char *k1, const char *k2, int &dst,
            int lo, int hi) {
  lua_getfield(L, tbl, k1);
  if (lua_isinteger(L, -1)) {
    dst = std::clamp(int(lua_tointeger(L, -1)), lo, hi);
    lua_pop(L, 1);
    return;
  }
  lua_pop(L, 1);
  if (k2) {
    lua_getfield(L, tbl, k2);
    if (lua_isinteger(L, -1))
      dst = std::clamp(int(lua_tointeger(L, -1)), lo, hi);
    lua_pop(L, 1);
  }
}

void optBool(lua_State *L, int tbl, const char *k1, const char *k2, bool &dst) {
  lua_getfield(L, tbl, k1);
  if (lua_isboolean(L, -1)) {
    dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
    return;
  }
  lua_pop(L, 1);
  if (k2) {
    lua_getfield(L, tbl, k2);
    if (lua_isboolean(L, -1))
      dst = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);
  }
}

void optString(lua_State *L, int tbl, const char *key, std::string &dst) {
  lua_getfield(L, tbl, key);
  if (lua_isstring(L, -1))
    dst = lua_tostring(L, -1);
  lua_pop(L, 1);
}

ParticleShape parseShape(lua_State *L, int idx, ParticleShape def) {
  if (lua_isinteger(L, idx))
    return ParticleShape(std::clamp(int(lua_tointeger(L, idx)), 0, 5));
  if (lua_isstring(L, idx)) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "point") return ParticleShape::Point;
    if (s == "sphere") return ParticleShape::Sphere;
    if (s == "box") return ParticleShape::Box;
    if (s == "cone") return ParticleShape::Cone;
    if (s == "circle") return ParticleShape::Circle;
    if (s == "mesh_surface" || s == "meshsurface" || s == "mesh" || s == "surface")
      return ParticleShape::MeshSurface;
  }
  return def;
}

ParticleBlend parseBlend(lua_State *L, int idx, ParticleBlend def) {
  if (lua_isinteger(L, idx))
    return ParticleBlend(std::clamp(int(lua_tointeger(L, idx)), 0, 2));
  if (lua_isstring(L, idx)) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "alpha") return ParticleBlend::Alpha;
    if (s == "additive" || s == "add") return ParticleBlend::Additive;
    if (s == "distort" || s == "distortion" || s == "refract")
      return ParticleBlend::Distort;
  }
  return def;
}

ParticleAlign parseAlign(lua_State *L, int idx, ParticleAlign def) {
  if (lua_isinteger(L, idx))
    return ParticleAlign(std::clamp(int(lua_tointeger(L, idx)), 0, 2));
  if (lua_isstring(L, idx)) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "billboard") return ParticleAlign::Billboard;
    if (s == "stretched" || s == "stretch" || s == "velocity")
      return ParticleAlign::Stretched;
    if (s == "horizontal" || s == "flat" || s == "ground")
      return ParticleAlign::Horizontal;
  }
  return def;
}

ParticleProcedural parseProcedural(lua_State *L, int idx,
                                   ParticleProcedural def) {
  if (lua_isinteger(L, idx))
    return ParticleProcedural(std::clamp(int(lua_tointeger(L, idx)), 0, 12));
  if (lua_isstring(L, idx)) {
    std::string s = lowerStr(lua_tostring(L, idx));
    if (s == "soft_circle" || s == "softcircle" || s == "circle" || s == "glow")
      return ParticleProcedural::SoftCircle;
    if (s == "smoke" || s == "puff") return ParticleProcedural::Smoke;
    if (s == "spark" || s == "streak") return ParticleProcedural::Spark;
    if (s == "ring" || s == "shockwave" || s == "ripple")
      return ParticleProcedural::Ring;
    if (s == "flame" || s == "fire") return ParticleProcedural::Flame;
    if (s == "rain") return ParticleProcedural::Rain;
    if (s == "snow") return ParticleProcedural::Snow;
    if (s == "leaf") return ParticleProcedural::Leaf;
    if (s == "bubble") return ParticleProcedural::Bubble;
    if (s == "star") return ParticleProcedural::Star;
    if (s == "confetti") return ParticleProcedural::Confetti;
    if (s == "drop" || s == "droplet")
      return ParticleProcedural::Drop;
    if (s == "heat_noise" || s == "heatnoise" || s == "heat" || s == "noise")
      return ParticleProcedural::HeatNoise;
  }
  return def;
}

int particlesConfig(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  auto &em = reg.get_or_emplace<ParticleEmitter>(e);
  if (lua_istable(L, 2)) {
    optBool(L, 2, "enabled", nullptr, em.enabled);
    optBool(L, 2, "play_on_awake", "playOnAwake", em.playOnAwake);
    optBool(L, 2, "loop", nullptr, em.loop);
    optBool(L, 2, "prewarm", nullptr, em.prewarm);
    optBool(L, 2, "world_space", "worldSpace", em.worldSpace);
    optFloat(L, 2, "duration", nullptr, em.duration, 0.f, 3600.f);
    optInt(L, 2, "max_particles", "maxParticles", em.maxParticles, 1, 16384);

    lua_getfield(L, 2, "shape");
    if (!lua_isnil(L, -1)) em.shape = parseShape(L, -1, em.shape);
    lua_pop(L, 1);
    optVec3(L, 2, "shape_size", "shapeSize", em.shapeSize);
    optVec3(L, 2, "offset", "localOffset", em.localOffset);
    optVec3(L, 2, "direction", nullptr, em.direction);
    optBool(L, 2, "emit_from_edge", "emitFromEdge", em.emitFromEdge);

    optFloat(L, 2, "rate", nullptr, em.rate, 0.f, 10000.f);
    optInt(L, 2, "burst_count", "burstCount", em.burstCount, 0, 4096);
    optFloat(L, 2, "burst_interval", "burstInterval", em.burstInterval, 0.f, 300.f);
    optFloat(L, 2, "delay", nullptr, em.delay, 0.f, 300.f);

    optFloat(L, 2, "speed_min", "speedMin", em.speedMin, 0.f, 200.f);
    optFloat(L, 2, "speed_max", "speedMax", em.speedMax, 0.f, 200.f);
    optFloat(L, 2, "spread", nullptr, em.spread, 0.f, 180.f);
    optFloat(L, 2, "gravity_scale", "gravityScale", em.gravityScale, -10.f, 10.f);
    optFloat(L, 2, "drag", nullptr, em.drag, 0.f, 30.f);
    optVec3(L, 2, "wind", nullptr, em.wind);
    optFloat(L, 2, "turbulence_strength", "turbulenceStrength", em.turbulenceStrength, 0.f, 50.f);
    optFloat(L, 2, "turbulence_freq", "turbulenceFreq", em.turbulenceFreq, 0.05f, 20.f);
    optFloat(L, 2, "turbulence_speed", "turbulenceSpeed", em.turbulenceSpeed, -20.f, 20.f);
    optFloat(L, 2, "radial_force", "radialForce", em.radialForce, -100.f, 100.f);

    optBool(L, 2, "floor_collision", "floorCollision", em.floorCollision);
    optFloat(L, 2, "floor_y", "floorY", em.floorY, -10000.f, 10000.f);
    optFloat(L, 2, "bounce", nullptr, em.bounce, 0.f, 1.f);
    optFloat(L, 2, "friction", nullptr, em.friction, 0.f, 1.f);
    optBool(L, 2, "kill_on_hit", "killOnHit", em.killOnHit);
    optBool(L, 2, "world_collision", "worldCollision", em.worldCollision);

    lua_getfield(L, 2, "blend");
    if (!lua_isnil(L, -1)) em.blendMode = parseBlend(L, -1, em.blendMode);
    lua_pop(L, 1);
    lua_getfield(L, 2, "blendMode");
    if (!lua_isnil(L, -1)) em.blendMode = parseBlend(L, -1, em.blendMode);
    lua_pop(L, 1);

    lua_getfield(L, 2, "align");
    if (!lua_isnil(L, -1)) em.alignMode = parseAlign(L, -1, em.alignMode);
    lua_pop(L, 1);
    lua_getfield(L, 2, "alignMode");
    if (!lua_isnil(L, -1)) em.alignMode = parseAlign(L, -1, em.alignMode);
    lua_pop(L, 1);

    lua_getfield(L, 2, "procedural");
    if (!lua_isnil(L, -1)) em.proceduralTex = parseProcedural(L, -1, em.proceduralTex);
    lua_pop(L, 1);
    lua_getfield(L, 2, "proceduralTex");
    if (!lua_isnil(L, -1)) em.proceduralTex = parseProcedural(L, -1, em.proceduralTex);
    lua_pop(L, 1);

    optString(L, 2, "texture", em.texture);
    optInt(L, 2, "flipbook_cols", "flipbookCols", em.flipbookCols, 1, 64);
    optInt(L, 2, "flipbook_rows", "flipbookRows", em.flipbookRows, 1, 64);
    optFloat(L, 2, "softness", nullptr, em.softness, 0.f, 20.f);
    optFloat(L, 2, "receive_lighting", "receiveLighting", em.receiveLighting, 0.f, 1.f);
    optFloat(L, 2, "stretch_factor", "stretchFactor", em.stretchFactor, 0.f, 20.f);
    optFloat(L, 2, "hdr_intensity", "hdrIntensity", em.hdrIntensity, 0.f, 50.f);
    optFloat(L, 2, "distortion_strength", "distortionStrength", em.distortionStrength, 0.f, 0.25f);

    optVec3(L, 2, "color_start", "colorStart", em.colorStart);
    optVec3(L, 2, "color_mid", "colorMid", em.colorMid);
    optVec3(L, 2, "color_end", "colorEnd", em.colorEnd);
    optFloat(L, 2, "color_mid_time", "colorMidTime", em.colorMidTime, 0.01f, 0.99f);
    optFloat(L, 2, "alpha", nullptr, em.alpha, 0.f, 1.f);
    optFloat(L, 2, "fade_in", "fadeIn", em.fadeIn, 0.f, 1.f);
    optFloat(L, 2, "fade_out", "fadeOut", em.fadeOut, 0.f, 1.f);
    optFloat(L, 2, "size_start", "sizeStart", em.sizeStart, 0.001f, 100.f);
    optFloat(L, 2, "size_mid", "sizeMid", em.sizeMid, 0.001f, 100.f);
    optFloat(L, 2, "size_end", "sizeEnd", em.sizeEnd, 0.001f, 100.f);
    optFloat(L, 2, "size_mid_time", "sizeMidTime", em.sizeMidTime, 0.01f, 0.99f);
    optFloat(L, 2, "rot_start_min", "rotStartMin", em.rotStartMin, -3600.f, 3600.f);
    optFloat(L, 2, "rot_start_max", "rotStartMax", em.rotStartMax, -3600.f, 3600.f);
    optFloat(L, 2, "rot_speed_min", "rotSpeedMin", em.rotSpeedMin, -3600.f, 3600.f);
    optFloat(L, 2, "rot_speed_max", "rotSpeedMax", em.rotSpeedMax, -3600.f, 3600.f);
    optFloat(L, 2, "lifetime_min", "lifetimeMin", em.lifetimeMin, 0.02f, 120.f);
    optFloat(L, 2, "lifetime_max", "lifetimeMax", em.lifetimeMax, 0.02f, 120.f);

    // MeshSurface properties
    auto parseFilter = [&](const char *key) {
      lua_getfield(L, 2, key);
      if (lua_isinteger(L, -1)) {
        em.surfaceFilter = std::clamp(int(lua_tointeger(L, -1)), 0, 2);
      } else if (lua_isstring(L, -1)) {
        std::string sf = lowerStr(lua_tostring(L, -1));
        if (sf == "leaves" || sf == "alphamask" || sf == "alpha_mask" || sf == "mask" || sf == "foliage")
          em.surfaceFilter = 1;
        else if (sf == "branches" || sf == "opaque" || sf == "wood" || sf == "trunk" || sf == "bark")
          em.surfaceFilter = 2;
        else
          em.surfaceFilter = 0;
      }
      lua_pop(L, 1);
    };
    parseFilter("surface_filter");
    parseFilter("surfaceFilter");
    optString(L, 2, "target_entity", em.targetEntity);
    optString(L, 2, "targetEntity", em.targetEntity);
    optFloat(L, 2, "surface_offset", "surfaceOffset", em.surfaceOffset, -1.f, 2.f);
    optBool(L, 2, "inherit_normal", "inheritSurfaceNormal", em.inheritSurfaceNormal);
    optBool(L, 2, "inherit_surface_normal", nullptr, em.inheritSurfaceNormal);
    optFloat(L, 2, "ignition_spread_speed", "ignitionSpreadSpeed", em.ignitionSpreadSpeed, 0.f, 50.f);
    optFloat(L, 2, "ignition_radius", "ignitionRadius", em.ignitionRadius, 0.f, 100.f);
  }
  return 0;
}

int particlesPlay(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *em = reg.try_get<ParticleEmitter>(e))
    em->enabled = true;
  ensureParticleState(reg).system.play(ownerKey(e));
  return 0;
}

int particlesPause(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  ensureParticleState(reg).system.pause(ownerKey(e));
  return 0;
}

int particlesStop(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  bool clearNow = lua_isboolean(L, 2) ? (lua_toboolean(L, 2) != 0) : false;
  if (auto *ps = reg.ctx().find<ParticleSimState>())
    ps->system.stop(ownerKey(e), clearNow);
  return 0;
}

int particlesClear(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto *ps = reg.ctx().find<ParticleSimState>();
  if (!ps)
    return 0;
  if (lua_isnoneornil(L, 1)) {
    ps->system.clear();
  } else {
    auto e = checkEntity(L, 1);
    ps->system.clearOwner(ownerKey(e));
  }
  return 0;
}

int particlesBurst(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  auto *em = reg.try_get<ParticleEmitter>(e);
  if (!em)
    return luaL_error(L, "Entity has no ParticleEmitter component");
  int count = lua_isinteger(L, 2) ? std::clamp(int(lua_tointeger(L, 2)), 1, 4096) : -1;
  const auto &tr = reg.get<Transform>(e);
  auto &ps = ensureParticleState(reg);
  ParticleEmitterFeed feed{};
  feed.id = ownerKey(e);
  feed.worldPos = tr.position;
  feed.worldRot = glm::quat(glm::radians(tr.angles));
  feed.emitter = *em;
  lua_pushinteger(L, static_cast<lua_Integer>(ps.system.burst(feed, count)));
  return 1;
}

int particlesSetEnabled(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  if (auto *em = reg.try_get<ParticleEmitter>(e))
    em->enabled = lua_toboolean(L, 2) != 0;
  return 0;
}

int particlesPreset(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  auto e = checkEntity(L, 1);
  const char *name = luaL_checkstring(L, 2);
  auto &em = reg.get_or_emplace<ParticleEmitter>(e);
  bool ok = applyParticlePreset(em, lowerStr(name));
  if (!ok)
    return luaL_error(L, "Unknown particle preset: %s", name);
  return 0;
}

int particlesSpawn(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  glm::dvec3 pos{};
  if (!readDVec3(L, 1, pos))
    return luaL_error(L, "particles.spawn expects pos table {x, y, z} as argument 1");
  glm::vec3 vel{0.f, 1.f, 0.f};
  if (lua_istable(L, 2))
    readVec3(L, 2, vel);
  ParticleSpawnOptions opts{};
  if (lua_istable(L, 3)) {
    optInt(L, 3, "count", nullptr, opts.count, 1, 2048);
    optFloat(L, 3, "speed_min", "speedMin", opts.speedMin, 0.f, 200.f);
    optFloat(L, 3, "speed_max", "speedMax", opts.speedMax, 0.f, 200.f);
    optFloat(L, 3, "spread", nullptr, opts.spread, 0.f, 180.f);
    optFloat(L, 3, "lifetime_min", "lifetimeMin", opts.lifetimeMin, 0.02f, 120.f);
    optFloat(L, 3, "lifetime_max", "lifetimeMax", opts.lifetimeMax, 0.02f, 120.f);
    optFloat(L, 3, "lifetime", nullptr, opts.lifetimeMin, 0.02f, 120.f);
    lua_getfield(L, 3, "lifetime");
    if (lua_isnumber(L, -1))
      opts.lifetimeMax = opts.lifetimeMin;
    lua_pop(L, 1);
    optFloat(L, 3, "size", nullptr, opts.sizeStart, 0.001f, 100.f);
    lua_getfield(L, 3, "size");
    if (lua_isnumber(L, -1)) {
      opts.sizeMid = opts.sizeStart;
      opts.sizeEnd = opts.sizeStart;
    }
    lua_pop(L, 1);
    optFloat(L, 3, "size_start", "sizeStart", opts.sizeStart, 0.001f, 100.f);
    optFloat(L, 3, "size_mid", "sizeMid", opts.sizeMid, 0.001f, 100.f);
    optFloat(L, 3, "size_end", "sizeEnd", opts.sizeEnd, 0.001f, 100.f);
    optFloat(L, 3, "size_mid_time", "sizeMidTime", opts.sizeMidTime, 0.01f, 0.99f);
    optVec3(L, 3, "color", nullptr, opts.colorStart);
    lua_getfield(L, 3, "color");
    if (lua_istable(L, -1)) {
      opts.colorMid = opts.colorStart;
      opts.colorEnd = opts.colorStart;
    }
    lua_pop(L, 1);
    optVec3(L, 3, "color_start", "colorStart", opts.colorStart);
    optVec3(L, 3, "color_mid", "colorMid", opts.colorMid);
    optVec3(L, 3, "color_end", "colorEnd", opts.colorEnd);
    optFloat(L, 3, "color_mid_time", "colorMidTime", opts.colorMidTime, 0.01f, 0.99f);
    optFloat(L, 3, "alpha", nullptr, opts.alpha, 0.f, 1.f);
    optFloat(L, 3, "fade_in", "fadeIn", opts.fadeIn, 0.f, 1.f);
    optFloat(L, 3, "fade_out", "fadeOut", opts.fadeOut, 0.f, 1.f);
    optFloat(L, 3, "gravity_scale", "gravityScale", opts.gravityScale, -10.f, 10.f);
    optFloat(L, 3, "drag", nullptr, opts.drag, 0.f, 30.f);
    optVec3(L, 3, "wind", nullptr, opts.wind);
    optFloat(L, 3, "turbulence_strength", "turbulenceStrength", opts.turbulenceStrength, 0.f, 50.f);
    optFloat(L, 3, "turbulence_freq", "turbulenceFreq", opts.turbulenceFreq, 0.05f, 20.f);
    optFloat(L, 3, "turbulence_speed", "turbulenceSpeed", opts.turbulenceSpeed, -20.f, 20.f);
    optFloat(L, 3, "radial_force", "radialForce", opts.radialForce, -100.f, 100.f);
    optBool(L, 3, "floor_collision", "floorCollision", opts.floorCollision);
    optFloat(L, 3, "floor_y", "floorY", opts.floorY, -10000.f, 10000.f);
    optFloat(L, 3, "bounce", nullptr, opts.bounce, 0.f, 1.f);
    optFloat(L, 3, "friction", nullptr, opts.friction, 0.f, 1.f);
    optBool(L, 3, "kill_on_hit", "killOnHit", opts.killOnHit);
    optBool(L, 3, "world_collision", "worldCollision", opts.worldCollision);
    optString(L, 3, "texture", opts.texture);
    optInt(L, 3, "flipbook_cols", "flipbookCols", opts.flipbookCols, 1, 64);
    optInt(L, 3, "flipbook_rows", "flipbookRows", opts.flipbookRows, 1, 64);
    optFloat(L, 3, "softness", nullptr, opts.softness, 0.f, 20.f);
    optFloat(L, 3, "receive_lighting", "receiveLighting", opts.receiveLighting, 0.f, 1.f);
    optFloat(L, 3, "stretch_factor", "stretchFactor", opts.stretchFactor, 0.f, 20.f);
    optFloat(L, 3, "hdr_intensity", "hdrIntensity", opts.hdrIntensity, 0.f, 50.f);
    optFloat(L, 3, "distortion_strength", "distortionStrength", opts.distortionStrength, 0.f, 0.25f);
    lua_getfield(L, 3, "blend");
    if (!lua_isnil(L, -1)) opts.blendMode = parseBlend(L, -1, opts.blendMode);
    lua_pop(L, 1);
    lua_getfield(L, 3, "align");
    if (!lua_isnil(L, -1)) opts.alignMode = parseAlign(L, -1, opts.alignMode);
    lua_pop(L, 1);
    lua_getfield(L, 3, "procedural");
    if (!lua_isnil(L, -1)) opts.proceduralTex = parseProcedural(L, -1, opts.proceduralTex);
    lua_pop(L, 1);
  }
  auto &ps = ensureParticleState(reg);
  lua_pushinteger(L, static_cast<lua_Integer>(ps.system.spawn(pos, vel, opts)));
  return 1;
}

int particlesEffect(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  const char *name = luaL_checkstring(L, 1);
  glm::dvec3 pos{};
  if (!readDVec3(L, 2, pos))
    return luaL_error(L, "particles.effect expects pos table {x, y, z} as argument 2");
  float scale = 1.f;
  glm::vec3 dir{0.f, 1.f, 0.f};
  if (lua_istable(L, 3)) {
    optFloat(L, 3, "scale", nullptr, scale, 0.05f, 20.f);
    optVec3(L, 3, "dir", "direction", dir);
  }
  auto &ps = ensureParticleState(reg);
  uint32_t spawned = ps.system.spawnEffect(lowerStr(name), pos, scale, dir);
  lua_pushinteger(L, static_cast<lua_Integer>(spawned));
  return 1;
}

int particlesCount(lua_State *L) {
  auto &reg = pctx(L).scene.entities;
  const auto *ps = reg.ctx().find<ParticleSimState>();
  if (!ps) {
    lua_pushinteger(L, 0);
    return 1;
  }
  if (lua_isnoneornil(L, 1)) {
    lua_pushinteger(L, static_cast<lua_Integer>(ps->system.activeCount()));
  } else {
    auto e = checkEntity(L, 1);
    lua_pushinteger(L, static_cast<lua_Integer>(ps->system.countByOwner(ownerKey(e))));
  }
  return 1;
}

} // namespace

void bindParticlesApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg particlesApi[] = {{"config", particlesConfig},
                             {"play", particlesPlay},
                             {"pause", particlesPause},
                             {"stop", particlesStop},
                             {"clear", particlesClear},
                             {"burst", particlesBurst},
                             {"set_enabled", particlesSetEnabled},
                             {"preset", particlesPreset},
                             {"spawn", particlesSpawn},
                             {"effect", particlesEffect},
                             {"count", particlesCount},
                             {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, particlesApi, 1);
  lua_setglobal(L, "particles");
}

} // namespace fr
