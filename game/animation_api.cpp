#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &context(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

entt::entity entityArg(lua_State *L, int arg = 1) {
  auto &c = context(L);
  auto &reg = c.scene.entities;
  auto raw = luaL_checkinteger(L, arg);
  if (raw < 0 || raw > std::numeric_limits<uint32_t>::max())
    luaL_error(L, "Unknown object");
  auto e = static_cast<entt::entity>(static_cast<uint32_t>(raw));
  if (!reg.valid(e) || reg.all_of<PendingDestroy>(e) ||
      !reg.all_of<Identity, Transform>(e))
    luaL_error(L, "Unknown object");
  return e;
}

float num(lua_State *L, int i) {
  float v = float(luaL_checknumber(L, i));
  if (!std::isfinite(v))
    luaL_error(L, "Expected finite number");
  return v;
}

bool getBool(lua_State *L, int tbl, const char *key, bool def) {
  lua_getfield(L, tbl, key);
  bool out = lua_isnil(L, -1) ? def : (lua_toboolean(L, -1) != 0);
  lua_pop(L, 1);
  return out;
}

float getFloat(lua_State *L, int tbl, const char *key, float def) {
  lua_getfield(L, tbl, key);
  float out = def;
  if (lua_isnumber(L, -1)) {
    double v = lua_tonumber(L, -1);
    if (std::isfinite(v))
      out = float(v);
  }
  lua_pop(L, 1);
  return out;
}

int getInt(lua_State *L, int tbl, const char *key, int def) {
  lua_getfield(L, tbl, key);
  int out = lua_isinteger(L, -1) ? int(lua_tointeger(L, -1))
                                 : (lua_isnumber(L, -1) ? int(lua_tonumber(L, -1)) : def);
  lua_pop(L, 1);
  return out;
}

std::string getStr(lua_State *L, int tbl, const char *key, const std::string &def = {}) {
  lua_getfield(L, tbl, key);
  std::string out = lua_isstring(L, -1) ? lua_tostring(L, -1) : def;
  lua_pop(L, 1);
  return out;
}

template <typename Vec>
Vec getVec3(lua_State *L, int tbl, const char *key, Vec def) {
  lua_getfield(L, tbl, key);
  Vec out = def;
  if (lua_istable(L, -1)) {
    for (int i = 0; i < 3; ++i) {
      lua_rawgeti(L, -1, i + 1);
      if (lua_isnumber(L, -1)) {
        double v = lua_tonumber(L, -1);
        if (std::isfinite(v))
          out[i] = typename Vec::value_type(v);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  return out;
}

std::vector<std::string> getStrArray(lua_State *L, int tbl, const char *key) {
  std::vector<std::string> out;
  lua_getfield(L, tbl, key);
  if (lua_istable(L, -1)) {
    int n = int(lua_rawlen(L, -1));
    out.reserve(size_t(n));
    for (int i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isstring(L, -1))
        out.emplace_back(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  return out;
}

std::vector<float> getFloatArray(lua_State *L, int tbl, const char *key) {
  std::vector<float> out;
  lua_getfield(L, tbl, key);
  if (lua_istable(L, -1)) {
    int n = int(lua_rawlen(L, -1));
    out.reserve(size_t(n));
    for (int i = 1; i <= n; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isnumber(L, -1)) {
        double v = lua_tonumber(L, -1);
        out.push_back(std::isfinite(v) ? float(v) : 0.f);
      }
      lua_pop(L, 1);
    }
  }
  lua_pop(L, 1);
  return out;
}

IKConstraintDesc *findConstraint(AnimationConfig &cfg, std::string_view id) {
  for (auto &c : cfg.ikConstraints)
    if (c.id == id)
      return &c;
  return nullptr;
}

IKConstraintDesc &upsertConstraint(AnimationConfig &cfg, const std::string &id,
                                   IKChainType type) {
  if (auto *existing = findConstraint(cfg, id)) {
    existing->type = type;
    return *existing;
  }
  IKConstraintDesc d;
  d.id = id;
  d.type = type;
  cfg.ikConstraints.push_back(std::move(d));
  return cfg.ikConstraints.back();
}

void invalidateChainCache(entt::registry &reg, entt::entity e) {
  if (auto *rt = reg.try_get<AnimationRuntime>(e))
    rt->ikCaches.clear();
}

// ── animation.* extensions ─────────────────────────────────────────────────

int animRootMotion(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  auto &rm = cfg.rootMotion;
  rm.enabled = getBool(L, 2, "enabled", rm.enabled);
  std::string mode = getStr(L, 2, "mode");
  if (!mode.empty()) {
    if (mode == "disabled" || mode == "none")
      rm.mode = RootMotionMode::Disabled;
    else if (mode == "extract" || mode == "extract_only")
      rm.mode = RootMotionMode::ExtractOnly;
    else if (mode == "transform" || mode == "object")
      rm.mode = RootMotionMode::ApplyToTransform;
    else if (mode == "character" || mode == "controller")
      rm.mode = RootMotionMode::ApplyToCharacter;
  } else if (rm.enabled && rm.mode == RootMotionMode::Disabled) {
    rm.mode = c.scene.entities.all_of<Character>(e)
                  ? RootMotionMode::ApplyToCharacter
                  : RootMotionMode::ApplyToTransform;
  }
  lua_getfield(L, 2, "bone");
  if (lua_isstring(L, -1))
    rm.boneName = lua_tostring(L, -1);
  lua_pop(L, 1);
  rm.extractX = getBool(L, 2, "x", rm.extractX);
  rm.extractY = getBool(L, 2, "y", rm.extractY);
  rm.extractZ = getBool(L, 2, "z", rm.extractZ);
  rm.extractRotation = getBool(L, 2, "rotation", rm.extractRotation);
  rm.weight = std::clamp(getFloat(L, 2, "weight", rm.weight), 0.f, 1.f);
  if (auto *rt = c.scene.entities.try_get<AnimationRuntime>(e))
    rt->rootMotion.reset();
  return 0;
}

int animRootDelta(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  glm::vec3 d{};
  float yaw = 0.f;
  if (rt) {
    d = rt->rootMotion.lastDelta.translation;
    yaw = rt->rootMotion.lastDelta.yawDegrees;
  }
  lua_pushnumber(L, d.x);
  lua_pushnumber(L, d.y);
  lua_pushnumber(L, d.z);
  lua_pushnumber(L, yaw);
  return 4;
}

int animRootVelocity(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  glm::vec3 v{};
  float yawRate = 0.f;
  if (rt) {
    v = rt->rootMotion.lastDelta.velocity;
    yawRate = rt->rootMotion.lastDelta.yawVelocityDeg;
  }
  lua_pushnumber(L, v.x);
  lua_pushnumber(L, v.y);
  lua_pushnumber(L, v.z);
  lua_pushnumber(L, yawRate);
  return 4;
}

int animBones(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  lua_newtable(L);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (rt && rt->skin && rt->skin->rig) {
    int i = 0;
    for (const auto &n : rt->skin->rig->nodes) {
      lua_pushstring(L, n.name.c_str());
      lua_rawseti(L, -2, ++i);
    }
  }
  return 1;
}

int animClips(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  lua_newtable(L);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (rt && rt->skin && rt->skin->rig) {
    int i = 0;
    for (const auto &cl : rt->skin->rig->clips) {
      lua_pushstring(L, cl.name.c_str());
      lua_rawseti(L, -2, ++i);
    }
  }
  return 1;
}

int animBoneTransform(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string bone = luaL_checkstring(L, 2);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 0;
  auto &tr = c.scene.entities.get<Transform>(e);
  glm::dvec3 pos{};
  glm::quat rot{1, 0, 0, 0};
  if (!AnimationSystem::getBoneWorldTransform(
          *rt, bone, tr.position, glm::quat(glm::radians(tr.angles)), tr.scale.y,
          pos, rot))
    return 0;
  glm::vec3 euler = glm::degrees(glm::eulerAngles(rot));
  lua_pushnumber(L, pos.x);
  lua_pushnumber(L, pos.y);
  lua_pushnumber(L, pos.z);
  lua_pushnumber(L, euler.x);
  lua_pushnumber(L, euler.y);
  lua_pushnumber(L, euler.z);
  return 6;
}

int animBonePosition(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string bone = luaL_checkstring(L, 2);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 0;
  auto &tr = c.scene.entities.get<Transform>(e);
  glm::dvec3 pos{};
  glm::quat rot{1, 0, 0, 0};
  if (!AnimationSystem::getBoneWorldTransform(
          *rt, bone, tr.position, glm::quat(glm::radians(tr.angles)), tr.scale.y,
          pos, rot))
    return 0;
  lua_pushnumber(L, pos.x);
  lua_pushnumber(L, pos.y);
  lua_pushnumber(L, pos.z);
  return 3;
}

int animBoneRotation(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string bone = luaL_checkstring(L, 2);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 0;
  auto &tr = c.scene.entities.get<Transform>(e);
  glm::dvec3 pos{};
  glm::quat rot{1, 0, 0, 0};
  if (!AnimationSystem::getBoneWorldTransform(
          *rt, bone, tr.position, glm::quat(glm::radians(tr.angles)), tr.scale.y,
          pos, rot))
    return 0;
  glm::vec3 euler = glm::degrees(glm::eulerAngles(rot));
  lua_pushnumber(L, euler.x);
  lua_pushnumber(L, euler.y);
  lua_pushnumber(L, euler.z);
  return 3;
}

int animAddEvent(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string clip = luaL_checkstring(L, 2);
  float time = std::max(0.f, num(L, 3));
  std::string name = luaL_checkstring(L, 4);
  std::string payload = luaL_optstring(L, 5, "");
  c.scene.entities.get_or_emplace<AnimationConfig>(e).events.push_back(
      {std::move(clip), time, std::move(name), std::move(payload)});
  return 0;
}

int animClearEvents(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  if (auto *cfg = c.scene.entities.try_get<AnimationConfig>(e))
    cfg->events.clear();
  return 0;
}

int animSocket(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string name = luaL_checkstring(L, 2);
  std::string bone = luaL_checkstring(L, 3);
  glm::vec3 off{float(luaL_optnumber(L, 4, 0)), float(luaL_optnumber(L, 5, 0)),
                float(luaL_optnumber(L, 6, 0))};
  glm::vec3 rot{float(luaL_optnumber(L, 7, 0)), float(luaL_optnumber(L, 8, 0)),
                float(luaL_optnumber(L, 9, 0))};
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  for (auto &s : cfg.sockets) {
    if (s.name == name) {
      s.boneName = bone;
      s.localOffset = off;
      s.localRotationDeg = rot;
      s.cachedRig = nullptr;
      return 0;
    }
  }
  cfg.sockets.push_back({name, bone, off, rot, 1.f});
  return 0;
}

int animAttachSocket(lua_State *L) {
  auto &c = context(L);
  auto child = entityArg(L, 1);
  auto target = entityArg(L, 2);
  std::string socketName = luaL_checkstring(L, 3);
  std::string targetGuid;
  if (auto *id = c.scene.entities.try_get<Identity>(target))
    targetGuid = id->guid;
  c.scene.entities.emplace_or_replace<SocketAttachment>(
      child, SocketAttachment{target, targetGuid, socketName});
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(child);
  cfg.attachTargetGuid = targetGuid;
  cfg.attachSocketName = socketName;
  return 0;
}

int animDetachSocket(lua_State *L) {
  auto &c = context(L);
  auto child = entityArg(L, 1);
  (void)c.scene.entities.remove<SocketAttachment>(child);
  if (auto *cfg = c.scene.entities.try_get<AnimationConfig>(child)) {
    cfg->attachTargetGuid.clear();
    cfg->attachSocketName.clear();
  }
  return 0;
}

int animSocketTransform(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view name = luaL_checkstring(L, 2);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 0;
  for (const auto &sp : rt->socketPoses) {
    if (sp.name == name && sp.valid) {
      glm::vec3 euler = glm::degrees(glm::eulerAngles(sp.rotation));
      lua_pushnumber(L, sp.position.x);
      lua_pushnumber(L, sp.position.y);
      lua_pushnumber(L, sp.position.z);
      lua_pushnumber(L, euler.x);
      lua_pushnumber(L, euler.y);
      lua_pushnumber(L, euler.z);
      return 6;
    }
  }
  return 0;
}

int animAutoMap(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  bool overwrite = lua_toboolean(L, 2) != 0;
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (rt && rt->skin && rt->skin->rig) {
    auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
    cfg.boneMapping.autoMap(*rt->skin->rig, overwrite);
    lua_pushboolean(L, 1);
    return 1;
  }
  lua_pushboolean(L, 0);
  return 1;
}

int animBoneMapping(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  lua_pushnil(L);
  while (lua_next(L, 2)) {
    if (lua_isstring(L, -2) && lua_isstring(L, -1)) {
      auto hb = humanoidBoneFromKey(lua_tostring(L, -2));
      if (hb != HumanoidBone::Count)
        cfg.boneMapping.set(hb, lua_tostring(L, -1));
    }
    lua_pop(L, 1);
  }
  return 0;
}

int animLod(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &lod = c.scene.entities.get_or_emplace<AnimationConfig>(e).lod;
  lod.enabled = getBool(L, 2, "enabled", lod.enabled);
  lod.ikHalfRateDistance =
      getFloat(L, 2, "ik_half_rate", lod.ikHalfRateDistance);
  lod.ikDisableDistance = getFloat(L, 2, "ik_disable", lod.ikDisableDistance);
  lod.poseThrottleDistance =
      getFloat(L, 2, "pose_throttle", lod.poseThrottleDistance);
  return 0;
}

int animBoneOffset(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string bone = luaL_checkstring(L, 2);
  luaL_checktype(L, 3, LUA_TTABLE);
  if (bone.empty())
    return 0;

  auto &rt = c.scene.entities.get_or_emplace<AnimationRuntime>(e);
  BoneOverride ov;
  ov.boneName = bone;
  // Preserve previous fields if updating an existing override.
  for (const auto &ex : rt.boneOverrides) {
    if (ex.boneName == bone) {
      ov = ex;
      break;
    }
  }

  auto readFiniteVec3 = [&](const char *key, glm::vec3 cur) {
    lua_getfield(L, 3, key);
    if (lua_istable(L, -1)) {
      glm::vec3 next = cur;
      for (int i = 0; i < 3; ++i) {
        lua_rawgeti(L, -1, i + 1);
        if (lua_isnumber(L, -1)) {
          double v = lua_tonumber(L, -1);
          if (!std::isfinite(v)) {
            lua_pop(L, 2);
            luaL_error(L, "Expected finite number in %s", key);
          }
          next[i] = float(v);
        }
        lua_pop(L, 1);
      }
      cur = next;
    }
    lua_pop(L, 1);
    return cur;
  };

  ov.pos = readFiniteVec3("pos", ov.pos);
  ov.rotDeg = readFiniteVec3("rot", ov.rotDeg);
  ov.scale = readFiniteVec3("scale", ov.scale);

  lua_getfield(L, 3, "weight");
  if (!lua_isnil(L, -1)) {
    double v = luaL_checknumber(L, -1);
    if (!std::isfinite(v)) {
      lua_pop(L, 1);
      luaL_error(L, "Expected finite number for weight");
    }
    ov.weight = std::clamp(float(v), 0.f, 1.f);
  }
  lua_pop(L, 1);

  std::string spaceStr = getStr(L, 3, "space");
  if (!spaceStr.empty()) {
    if (spaceStr == "model" || spaceStr == "armature")
      ov.space = BoneOverride::Space::Model;
    else if (spaceStr == "local")
      ov.space = BoneOverride::Space::Local;
    else
      luaL_error(L, "Unknown bone_offset space '%s' (expected 'local' or 'model')",
                 spaceStr.c_str());
  }

  ov.additive = getBool(L, 3, "additive", ov.additive);
  rt.setBoneOverride(std::move(ov));
  return 0;
}

int animClearBoneOffsets(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 0;
  if (lua_isnoneornil(L, 2)) {
    rt->clearBoneOverrides();
  } else {
    rt->clearBoneOverride(luaL_checkstring(L, 2));
  }
  return 0;
}

int animBoneOffsets(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  lua_newtable(L);
  auto *rt = c.scene.entities.try_get<AnimationRuntime>(e);
  if (!rt)
    return 1;
  int idx = 0;
  auto pushVec3 = [&](const char *key, glm::vec3 v) {
    lua_newtable(L);
    lua_pushnumber(L, v.x);
    lua_rawseti(L, -2, 1);
    lua_pushnumber(L, v.y);
    lua_rawseti(L, -2, 2);
    lua_pushnumber(L, v.z);
    lua_rawseti(L, -2, 3);
    lua_setfield(L, -2, key);
  };
  for (const auto &ov : rt->boneOverrides) {
    lua_newtable(L);
    lua_pushstring(L, ov.boneName.c_str());
    lua_setfield(L, -2, "bone");
    pushVec3("pos", ov.pos);
    pushVec3("rot", ov.rotDeg);
    pushVec3("scale", ov.scale);
    lua_pushnumber(L, ov.weight);
    lua_setfield(L, -2, "weight");
    lua_pushstring(L, ov.space == BoneOverride::Space::Model ? "model" : "local");
    lua_setfield(L, -2, "space");
    lua_pushboolean(L, ov.additive ? 1 : 0);
    lua_setfield(L, -2, "additive");
    lua_rawseti(L, -2, ++idx);
  }
  return 1;
}

// ── ik.* namespace ─────────────────────────────────────────────────────────

IKSpace parseSpace(lua_State *L, int tbl, IKSpace def = IKSpace::World) {
  std::string s = getStr(L, tbl, "space");
  if (s == "local" || s == "model")
    return IKSpace::Local;
  if (s == "world")
    return IKSpace::World;
  return def;
}

int ikTwoBoneImpl(lua_State *L, IKChainType kind) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  std::string id =
      getStr(L, 2, "id", kind == IKChainType::Hand ? "hand" : "two_bone");
  auto &d = upsertConstraint(cfg, id, kind);
  d.enabled = getBool(L, 2, "enabled", d.enabled);
  d.weight = std::clamp(getFloat(L, 2, "weight", d.weight), 0.f, 1.f);
  d.smoothSpeed = std::max(0.f, getFloat(L, 2, "smoothing", d.smoothSpeed));
  d.space = parseSpace(L, 2, d.space);
  d.rootBone = getStr(L, 2, "root", d.rootBone);
  d.midBone = getStr(L, 2, "mid", d.midBone);
  d.tipBone = getStr(L, 2, "tip", d.tipBone);
  d.targetPos = getVec3<glm::dvec3>(L, 2, "target", d.targetPos);
  lua_getfield(L, 2, "rotation");
  if (lua_istable(L, -1)) {
    d.useTargetRotation = true;
    d.targetRotDeg = getVec3<glm::vec3>(L, 2, "rotation", d.targetRotDeg);
  }
  lua_pop(L, 1);
  lua_getfield(L, 2, "pole");
  if (lua_istable(L, -1)) {
    d.usePole = true;
    d.poleVector = getVec3<glm::vec3>(L, 2, "pole", d.poleVector);
  }
  lua_pop(L, 1);
  d.poleWorldSpace = getBool(L, 2, "pole_world", d.poleWorldSpace);
  d.allowStretch = getBool(L, 2, "stretch", d.allowStretch);
  d.maxStretch = std::max(1.f, getFloat(L, 2, "max_stretch", d.maxStretch));
  d.targetLocalOffset =
      getVec3<glm::vec3>(L, 2, "local_offset", d.targetLocalOffset);
  d.targetLocalRotDeg =
      getVec3<glm::vec3>(L, 2, "local_rotation", d.targetLocalRotDeg);
  lua_getfield(L, 2, "target_entity");
  if (lua_isinteger(L, -1)) {
    d.targetEntityRaw = uint32_t(lua_tointeger(L, -1));
    d.hasTargetEntityRaw = true;
  } else if (lua_isstring(L, -1)) {
    d.targetEntityGuid = lua_tostring(L, -1);
    d.hasTargetEntityRaw = false;
  }
  lua_pop(L, 1);
  invalidateChainCache(c.scene.entities, e);
  return 0;
}

int ikTwoBone(lua_State *L) { return ikTwoBoneImpl(L, IKChainType::TwoBone); }
int ikHand(lua_State *L) { return ikTwoBoneImpl(L, IKChainType::Hand); }

int ikFabrik(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  std::string id = getStr(L, 2, "id", "fabrik");
  auto &d = upsertConstraint(cfg, id, IKChainType::Fabrik);
  d.enabled = getBool(L, 2, "enabled", d.enabled);
  d.weight = std::clamp(getFloat(L, 2, "weight", d.weight), 0.f, 1.f);
  d.smoothSpeed = std::max(0.f, getFloat(L, 2, "smoothing", d.smoothSpeed));
  d.space = parseSpace(L, 2, d.space);
  auto bones = getStrArray(L, 2, "bones");
  if (!bones.empty())
    d.bones = std::move(bones);
  auto limits = getFloatArray(L, 2, "limits");
  if (!limits.empty()) {
    d.jointLimits.resize(limits.size());
    for (size_t i = 0; i < limits.size(); ++i)
      d.jointLimits[i].maxAngleDeg = std::clamp(limits[i], 0.f, 180.f);
  }
  d.targetPos = getVec3<glm::dvec3>(L, 2, "target", d.targetPos);
  lua_getfield(L, 2, "rotation");
  if (lua_istable(L, -1)) {
    d.useTargetRotation = true;
    d.targetRotDeg = getVec3<glm::vec3>(L, 2, "rotation", d.targetRotDeg);
  }
  lua_pop(L, 1);
  d.tolerance = std::max(1e-5f, getFloat(L, 2, "tolerance", d.tolerance));
  d.maxIterations = std::clamp(getInt(L, 2, "iterations", d.maxIterations), 1, 64);
  invalidateChainCache(c.scene.entities, e);
  return 0;
}

int ikLookAt(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &cfg = c.scene.entities.get_or_emplace<AnimationConfig>(e);
  std::string id = getStr(L, 2, "id", "look_at");
  auto &d = upsertConstraint(cfg, id, IKChainType::LookAt);
  d.enabled = getBool(L, 2, "enabled", d.enabled);
  d.weight = std::clamp(getFloat(L, 2, "weight", d.weight), 0.f, 1.f);
  d.smoothSpeed = std::max(0.f, getFloat(L, 2, "smoothing", d.smoothSpeed));
  d.space = parseSpace(L, 2, d.space);
  auto bones = getStrArray(L, 2, "bones");
  if (!bones.empty())
    d.bones = std::move(bones);
  auto bweights = getFloatArray(L, 2, "bone_weights");
  if (!bweights.empty())
    d.boneWeights = std::move(bweights);
  d.targetPos = getVec3<glm::dvec3>(L, 2, "target", d.targetPos);
  d.maxYawDeg = std::clamp(getFloat(L, 2, "max_yaw", d.maxYawDeg), 0.f, 180.f);
  d.maxPitchDeg =
      std::clamp(getFloat(L, 2, "max_pitch", d.maxPitchDeg), 0.f, 89.f);
  d.localForward = getVec3<glm::vec3>(L, 2, "forward", d.localForward);
  d.localUp = getVec3<glm::vec3>(L, 2, "up", d.localUp);
  invalidateChainCache(c.scene.entities, e);
  return 0;
}

int ikFootPlacement(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &fp = c.scene.entities.get_or_emplace<AnimationConfig>(e).footPlacement;
  fp.enabled = getBool(L, 2, "enabled", fp.enabled);
  fp.pelvisBone = getStr(L, 2, "pelvis", fp.pelvisBone);
  auto left = getStrArray(L, 2, "left");
  if (left.size() >= 3) {
    fp.leftUpperLeg = left[0];
    fp.leftLowerLeg = left[1];
    fp.leftFoot = left[2];
  }
  auto right = getStrArray(L, 2, "right");
  if (right.size() >= 3) {
    fp.rightUpperLeg = right[0];
    fp.rightLowerLeg = right[1];
    fp.rightFoot = right[2];
  }
  fp.rayLength = std::max(0.1f, getFloat(L, 2, "ray_length", fp.rayLength));
  fp.rayHeightAbove =
      std::max(0.1f, getFloat(L, 2, "ray_above", fp.rayHeightAbove));
  fp.footOffset = getFloat(L, 2, "foot_offset", fp.footOffset);
  fp.smoothing = std::max(0.f, getFloat(L, 2, "smoothing", fp.smoothing));
  fp.maxPelvisDrop =
      std::max(0.f, getFloat(L, 2, "max_pelvis_drop", fp.maxPelvisDrop));
  fp.maxFootTiltDeg =
      std::clamp(getFloat(L, 2, "max_tilt", fp.maxFootTiltDeg), 0.f, 85.f);
  fp.kneePoleDir = getVec3<glm::vec3>(L, 2, "knee_pole", fp.kneePoleDir);
  fp.footLocking = getBool(L, 2, "foot_locking", fp.footLocking);
  fp.lockBreakDistance =
      std::max(0.05f, getFloat(L, 2, "lock_break_dist", fp.lockBreakDistance));
  fp.weight = std::clamp(getFloat(L, 2, "weight", fp.weight), 0.f, 1.f);
  if (auto *rt = c.scene.entities.try_get<AnimationRuntime>(e))
    rt->footPlacement.cachedRig = nullptr;
  return 0;
}

int ikFootContact(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  auto &rt = c.scene.entities.get_or_emplace<AnimationRuntime>(e);
  if (lua_isnoneornil(L, 2) && lua_isnoneornil(L, 3)) {
    rt.footPlacement.hasContactOverride = false;
    return 0;
  }
  rt.footPlacement.hasContactOverride = true;
  rt.footPlacement.leftContactOverride = lua_toboolean(L, 2) != 0;
  rt.footPlacement.rightContactOverride = lua_toboolean(L, 3) != 0;
  return 0;
}

int ikSetTarget(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  if (auto *d = findConstraint(*cfg, chain)) {
    d->targetPos = {luaL_checknumber(L, 3), luaL_checknumber(L, 4),
                    luaL_checknumber(L, 5)};
    d->hasTargetEntityRaw = false;
    d->targetEntityGuid.clear();
    if (lua_gettop(L) >= 8) {
      d->useTargetRotation = true;
      d->targetRotDeg = {num(L, 6), num(L, 7), num(L, 8)};
    }
  }
  return 0;
}

int ikSetTargetEntity(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  if (auto *d = findConstraint(*cfg, chain)) {
    if (lua_isnil(L, 3)) {
      d->hasTargetEntityRaw = false;
      d->targetEntityGuid.clear();
    } else {
      auto target = entityArg(L, 3);
      d->targetEntityRaw = uint32_t(entt::to_integral(target));
      d->hasTargetEntityRaw = true;
      if (lua_gettop(L) >= 6)
        d->targetLocalOffset = {num(L, 4), num(L, 5), num(L, 6)};
    }
  }
  return 0;
}

int ikSetPole(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  if (auto *d = findConstraint(*cfg, chain)) {
    d->poleVector = {num(L, 3), num(L, 4), num(L, 5)};
    d->usePole = true;
  }
  return 0;
}

int ikSetWeight(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  float w = std::clamp(num(L, 3), 0.f, 1.f);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  if (auto *d = findConstraint(*cfg, chain)) {
    d->weight = w;
    if (!lua_isnoneornil(L, 4))
      d->smoothSpeed = std::max(0.f, num(L, 4));
  }
  return 0;
}

int ikGetWeight(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  auto *d = findConstraint(*cfg, chain);
  if (!d)
    return 0;
  lua_pushnumber(L, d->weight);
  return 1;
}

int ikEnable(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  bool en = lua_isnoneornil(L, 3) || (lua_toboolean(L, 3) != 0);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  if (auto *d = findConstraint(*cfg, chain))
    d->enabled = en;
  return 0;
}

int ikRemove(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  std::string_view chain = luaL_checkstring(L, 2);
  auto *cfg = c.scene.entities.try_get<AnimationConfig>(e);
  if (!cfg)
    return 0;
  std::erase_if(cfg->ikConstraints,
                [&](const IKConstraintDesc &d) { return d.id == chain; });
  invalidateChainCache(c.scene.entities, e);
  return 0;
}

int ikClear(lua_State *L) {
  auto &c = context(L);
  auto e = entityArg(L, 1);
  if (auto *cfg = c.scene.entities.try_get<AnimationConfig>(e))
    cfg->ikConstraints.clear();
  invalidateChainCache(c.scene.entities, e);
  return 0;
}

} // namespace

void bindAnimationApis(lua_State *L, ScriptContext &ctx) {
  // Extend existing global `animation` table with Root Motion, bones, events, sockets, LOD.
  const luaL_Reg animExt[] = {
      {"root_motion", animRootMotion},
      {"root_delta", animRootDelta},
      {"root_velocity", animRootVelocity},
      {"bones", animBones},
      {"clips", animClips},
      {"bone_transform", animBoneTransform},
      {"bone_position", animBonePosition},
      {"bone_rotation", animBoneRotation},
      {"add_event", animAddEvent},
      {"clear_events", animClearEvents},
      {"socket", animSocket},
      {"attach_socket", animAttachSocket},
      {"detach_socket", animDetachSocket},
      {"socket_transform", animSocketTransform},
      {"auto_map", animAutoMap},
      {"bone_mapping", animBoneMapping},
      {"lod", animLod},
      {"bone_offset", animBoneOffset},
      {"clear_bone_offsets", animClearBoneOffsets},
      {"bone_offsets", animBoneOffsets},
      {nullptr, nullptr},
  };
  lua_getglobal(L, "animation");
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "animation");
  }
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, animExt, 1);
  lua_pop(L, 1);

  // Create global `ik` table.
  const luaL_Reg ikApi[] = {
      {"two_bone", ikTwoBone},
      {"hand", ikHand},
      {"fabrik", ikFabrik},
      {"look_at", ikLookAt},
      {"foot_placement", ikFootPlacement},
      {"foot_contact", ikFootContact},
      {"set_target", ikSetTarget},
      {"set_target_entity", ikSetTargetEntity},
      {"set_pole", ikSetPole},
      {"set_weight", ikSetWeight},
      {"get_weight", ikGetWeight},
      {"enable", ikEnable},
      {"remove", ikRemove},
      {"clear", ikClear},
      {nullptr, nullptr},
  };
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, ikApi, 1);
  lua_setglobal(L, "ik");
}

} // namespace fr
