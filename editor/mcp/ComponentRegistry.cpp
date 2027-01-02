#include "ComponentRegistry.hpp"
#include <algorithm>
#include <cmath>

namespace fr::mcp {
namespace {

FieldDesc mkField(std::string name, FieldType type, std::string desc,
                  ReflectValue def = {}, bool readOnly = false,
                  bool editMode = true, bool playMode = true) {
  FieldDesc f;
  f.name = std::move(name);
  f.label = f.name;
  f.description = std::move(desc);
  f.type = type;
  f.defaultValue = std::move(def);
  f.readOnly = readOnly;
  f.editMode = editMode;
  f.playMode = playMode;
  return f;
}

FieldDesc &withRange(FieldDesc &f, double minV, double maxV,
                     double stepV = 0.0, std::string unit = {}) {
  f.hasMin = true;
  f.min = minV;
  f.hasMax = true;
  f.max = maxV;
  f.step = stepV;
  if (!unit.empty())
    f.unit = std::move(unit);
  return f;
}

FieldDesc &withMin(FieldDesc &f, double minV, std::string unit = {}) {
  f.hasMin = true;
  f.min = minV;
  if (!unit.empty())
    f.unit = std::move(unit);
  return f;
}

glm::vec3 toVec3(const ReflectValue &v, glm::vec3 def = {}) {
  if (auto *p = std::get_if<glm::vec3>(&v.data))
    return *p;
  if (auto *p = std::get_if<glm::dvec3>(&v.data))
    return glm::vec3(*p);
  if (auto *a = std::get_if<ReflectArray>(&v.data); a && a->size() >= 3)
    return {float((*a)[0].asDouble()), float((*a)[1].asDouble()),
            float((*a)[2].asDouble())};
  return def;
}

glm::dvec3 toDVec3(const ReflectValue &v, glm::dvec3 def = {}) {
  if (auto *p = std::get_if<glm::dvec3>(&v.data))
    return *p;
  if (auto *p = std::get_if<glm::vec3>(&v.data))
    return glm::dvec3(*p);
  if (auto *a = std::get_if<ReflectArray>(&v.data); a && a->size() >= 3)
    return {(*a)[0].asDouble(), (*a)[1].asDouble(), (*a)[2].asDouble()};
  return def;
}

bool readFieldMapDouble(const ReflectMap &m, const char *k,
                        std::map<std::string, double> &out) {
  auto it = m.find(k);
  if (it == m.end() || !it->second.isMap())
    return false;
  out.clear();
  for (const auto &[pk, pv] : std::get<ReflectMap>(it->second.data))
    out[pk] = pv.asDouble();
  return true;
}

ReflectValue mapDoubleToReflect(const std::map<std::string, double> &m) {
  ReflectMap out;
  for (const auto &[k, v] : m)
    out[k] = ReflectValue(v);
  return ReflectValue(std::move(out), FieldType::Map);
}

// ---------- AnimationConfig <-> ReflectValue ----------

ReflectValue rootMotionToReflect(const RootMotionConfig &rm) {
  return ReflectValue::makeStruct({
      {"enabled", rm.enabled},
      {"mode", ReflectValue::makeEnum(int64_t(rm.mode))},
      {"boneName", rm.boneName},
      {"extractX", rm.extractX},
      {"extractY", rm.extractY},
      {"extractZ", rm.extractZ},
      {"extractRotation", rm.extractRotation},
      {"weight", double(rm.weight)},
  });
}

void applyRootMotionReflect(const ReflectValue &v, RootMotionConfig &rm) {
  if (!v.isMap())
    return;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("enabled"); it != m.end())
    rm.enabled = it->second.asBool();
  if (auto it = m.find("mode"); it != m.end()) {
    if (it->second.isString()) {
      auto s = toLowerAscii(it->second.asString());
      if (s == "disabled" || s == "none") rm.mode = RootMotionMode::Disabled;
      else if (s == "extract") rm.mode = RootMotionMode::ExtractOnly;
      else if (s == "transform") rm.mode = RootMotionMode::ApplyToTransform;
      else if (s == "character") rm.mode = RootMotionMode::ApplyToCharacter;
    } else {
      rm.mode = RootMotionMode(std::clamp<int>(int(it->second.asInt()), 0, 3));
    }
  }
  if (auto it = m.find("boneName"); it != m.end())
    rm.boneName = it->second.asString();
  if (auto it = m.find("bone"); it != m.end())
    rm.boneName = it->second.asString();
  if (auto it = m.find("extractX"); it != m.end())
    rm.extractX = it->second.asBool();
  if (auto it = m.find("extractY"); it != m.end())
    rm.extractY = it->second.asBool();
  if (auto it = m.find("extractZ"); it != m.end())
    rm.extractZ = it->second.asBool();
  if (auto it = m.find("extractRotation"); it != m.end())
    rm.extractRotation = it->second.asBool();
  if (auto it = m.find("weight"); it != m.end())
    rm.weight = std::clamp(float(it->second.asDouble()), 0.f, 1.f);
}

ReflectValue boneMappingToReflect(const BoneMapping &bm) {
  ReflectMap m;
  for (size_t i = 0; i < size_t(HumanoidBone::Count); ++i) {
    auto b = HumanoidBone(i);
    if (!bm.names[i].empty())
      m[humanoidBoneKey(b)] = bm.names[i];
  }
  return ReflectValue(std::move(m), FieldType::Map);
}

void applyBoneMappingReflect(const ReflectValue &v, BoneMapping &bm) {
  if (!v.isMap())
    return;
  for (const auto &[k, val] : std::get<ReflectMap>(v.data)) {
    auto hb = humanoidBoneFromKey(k);
    if (hb != HumanoidBone::Count && val.isString())
      bm.set(hb, val.asString());
  }
}

ReflectValue ikToReflect(const IKConstraintDesc &c) {
  ReflectArray bones, weights, limits;
  for (const auto &b : c.bones) bones.push_back(b);
  for (float w : c.boneWeights) weights.push_back(double(w));
  for (const auto &l : c.jointLimits) limits.push_back(double(l.maxAngleDeg));
  return ReflectValue::makeStruct({
      {"id", c.id},
      {"type", ReflectValue::makeEnum(int64_t(c.type))},
      {"enabled", c.enabled},
      {"weight", double(c.weight)},
      {"smoothSpeed", double(c.smoothSpeed)},
      {"space", ReflectValue::makeEnum(int64_t(c.space))},
      {"rootBone", c.rootBone},
      {"midBone", c.midBone},
      {"tipBone", c.tipBone},
      {"bones", ReflectValue(std::move(bones))},
      {"boneWeights", ReflectValue(std::move(weights))},
      {"jointLimits", ReflectValue(std::move(limits))},
      {"targetPos", ReflectValue(c.targetPos)},
      {"targetRotDeg", ReflectValue(c.targetRotDeg)},
      {"useTargetRotation", c.useTargetRotation},
      {"targetEntityGuid", ReflectValue::makeEntity(c.targetEntityGuid)},
      {"targetLocalOffset", ReflectValue(c.targetLocalOffset)},
      {"targetLocalRotDeg", ReflectValue(c.targetLocalRotDeg)},
      {"poleVector", ReflectValue(c.poleVector)},
      {"usePole", c.usePole},
      {"poleWorldSpace", c.poleWorldSpace},
      {"allowStretch", c.allowStretch},
      {"maxStretch", double(c.maxStretch)},
      {"tolerance", double(c.tolerance)},
      {"maxIterations", int64_t(c.maxIterations)},
      {"maxYawDeg", double(c.maxYawDeg)},
      {"maxPitchDeg", double(c.maxPitchDeg)},
      {"localForward", ReflectValue(c.localForward)},
      {"localUp", ReflectValue(c.localUp)},
  });
}

IKConstraintDesc reflectToIk(const ReflectValue &v) {
  IKConstraintDesc c;
  if (!v.isMap())
    return c;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("id"); it != m.end()) c.id = it->second.asString();
  if (auto it = m.find("type"); it != m.end()) {
    if (it->second.isString()) {
      auto s = toLowerAscii(it->second.asString());
      if (s == "twobone" || s == "two_bone") c.type = IKChainType::TwoBone;
      else if (s == "fabrik") c.type = IKChainType::Fabrik;
      else if (s == "lookat" || s == "look_at") c.type = IKChainType::LookAt;
      else if (s == "hand") c.type = IKChainType::Hand;
    } else {
      c.type = IKChainType(std::clamp<int>(int(it->second.asInt()), 0, 3));
    }
  }
  if (auto it = m.find("enabled"); it != m.end()) c.enabled = it->second.asBool();
  if (auto it = m.find("weight"); it != m.end()) c.weight = std::clamp(float(it->second.asDouble()), 0.f, 1.f);
  if (auto it = m.find("smoothSpeed"); it != m.end()) c.smoothSpeed = std::max(0.f, float(it->second.asDouble()));
  if (auto it = m.find("space"); it != m.end()) c.space = IKSpace(std::clamp<int>(int(it->second.asInt()), 0, 1));
  if (auto it = m.find("rootBone"); it != m.end()) c.rootBone = it->second.asString();
  if (auto it = m.find("midBone"); it != m.end()) c.midBone = it->second.asString();
  if (auto it = m.find("tipBone"); it != m.end()) c.tipBone = it->second.asString();
  if (auto it = m.find("bones"); it != m.end() && it->second.isArray()) {
    for (const auto &b : std::get<ReflectArray>(it->second.data))
      c.bones.push_back(b.asString());
  }
  if (auto it = m.find("boneWeights"); it != m.end() && it->second.isArray()) {
    for (const auto &w : std::get<ReflectArray>(it->second.data))
      c.boneWeights.push_back(float(w.asDouble()));
  }
  if (auto it = m.find("jointLimits"); it != m.end() && it->second.isArray()) {
    for (const auto &l : std::get<ReflectArray>(it->second.data))
      c.jointLimits.push_back({std::clamp(float(l.asDouble()), 0.f, 180.f)});
  }
  if (auto it = m.find("targetPos"); it != m.end()) c.targetPos = toDVec3(it->second);
  if (auto it = m.find("targetRotDeg"); it != m.end()) c.targetRotDeg = toVec3(it->second);
  if (auto it = m.find("useTargetRotation"); it != m.end()) c.useTargetRotation = it->second.asBool();
  if (auto it = m.find("targetEntityGuid"); it != m.end()) c.targetEntityGuid = it->second.asString();
  if (auto it = m.find("targetLocalOffset"); it != m.end()) c.targetLocalOffset = toVec3(it->second);
  if (auto it = m.find("targetLocalRotDeg"); it != m.end()) c.targetLocalRotDeg = toVec3(it->second);
  if (auto it = m.find("poleVector"); it != m.end()) c.poleVector = toVec3(it->second);
  if (auto it = m.find("usePole"); it != m.end()) c.usePole = it->second.asBool();
  if (auto it = m.find("poleWorldSpace"); it != m.end()) c.poleWorldSpace = it->second.asBool();
  if (auto it = m.find("allowStretch"); it != m.end()) c.allowStretch = it->second.asBool();
  if (auto it = m.find("maxStretch"); it != m.end()) c.maxStretch = std::max(1.f, float(it->second.asDouble()));
  if (auto it = m.find("tolerance"); it != m.end()) c.tolerance = std::max(1e-5f, float(it->second.asDouble()));
  if (auto it = m.find("maxIterations"); it != m.end()) c.maxIterations = std::clamp(int(it->second.asInt()), 1, 64);
  if (auto it = m.find("maxYawDeg"); it != m.end()) c.maxYawDeg = std::clamp(float(it->second.asDouble()), 0.f, 180.f);
  if (auto it = m.find("maxPitchDeg"); it != m.end()) c.maxPitchDeg = std::clamp(float(it->second.asDouble()), 0.f, 89.f);
  if (auto it = m.find("localForward"); it != m.end()) c.localForward = toVec3(it->second, {0, 0, 1});
  if (auto it = m.find("localUp"); it != m.end()) c.localUp = toVec3(it->second, {0, 1, 0});
  return c;
}

ReflectValue footPlacementToReflect(const FootPlacementConfig &fp) {
  return ReflectValue::makeStruct({
      {"enabled", fp.enabled},
      {"pelvisBone", fp.pelvisBone},
      {"leftUpperLeg", fp.leftUpperLeg},
      {"leftLowerLeg", fp.leftLowerLeg},
      {"leftFoot", fp.leftFoot},
      {"rightUpperLeg", fp.rightUpperLeg},
      {"rightLowerLeg", fp.rightLowerLeg},
      {"rightFoot", fp.rightFoot},
      {"rayLength", double(fp.rayLength)},
      {"rayHeightAbove", double(fp.rayHeightAbove)},
      {"footOffset", double(fp.footOffset)},
      {"smoothing", double(fp.smoothing)},
      {"maxPelvisDrop", double(fp.maxPelvisDrop)},
      {"maxPelvisLift", double(fp.maxPelvisLift)},
      {"maxFootTiltDeg", double(fp.maxFootTiltDeg)},
      {"kneePoleDir", ReflectValue(fp.kneePoleDir)},
      {"footLocking", fp.footLocking},
      {"lockBreakDistance", double(fp.lockBreakDistance)},
      {"weight", double(fp.weight)},
  });
}

void applyFootPlacementReflect(const ReflectValue &v, FootPlacementConfig &fp) {
  if (!v.isMap())
    return;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("enabled"); it != m.end()) fp.enabled = it->second.asBool();
  if (auto it = m.find("pelvisBone"); it != m.end()) fp.pelvisBone = it->second.asString();
  if (auto it = m.find("leftUpperLeg"); it != m.end()) fp.leftUpperLeg = it->second.asString();
  if (auto it = m.find("leftLowerLeg"); it != m.end()) fp.leftLowerLeg = it->second.asString();
  if (auto it = m.find("leftFoot"); it != m.end()) fp.leftFoot = it->second.asString();
  if (auto it = m.find("rightUpperLeg"); it != m.end()) fp.rightUpperLeg = it->second.asString();
  if (auto it = m.find("rightLowerLeg"); it != m.end()) fp.rightLowerLeg = it->second.asString();
  if (auto it = m.find("rightFoot"); it != m.end()) fp.rightFoot = it->second.asString();
  if (auto it = m.find("rayLength"); it != m.end()) fp.rayLength = std::max(0.1f, float(it->second.asDouble()));
  if (auto it = m.find("rayHeightAbove"); it != m.end()) fp.rayHeightAbove = std::max(0.1f, float(it->second.asDouble()));
  if (auto it = m.find("footOffset"); it != m.end()) fp.footOffset = float(it->second.asDouble());
  if (auto it = m.find("smoothing"); it != m.end()) fp.smoothing = std::max(0.f, float(it->second.asDouble()));
  if (auto it = m.find("maxPelvisDrop"); it != m.end()) fp.maxPelvisDrop = std::max(0.f, float(it->second.asDouble()));
  if (auto it = m.find("maxPelvisLift"); it != m.end()) fp.maxPelvisLift = std::max(0.f, float(it->second.asDouble()));
  if (auto it = m.find("maxFootTiltDeg"); it != m.end()) fp.maxFootTiltDeg = std::clamp(float(it->second.asDouble()), 0.f, 85.f);
  if (auto it = m.find("kneePoleDir"); it != m.end()) fp.kneePoleDir = toVec3(it->second, {0, 0, 1});
  if (auto it = m.find("footLocking"); it != m.end()) fp.footLocking = it->second.asBool();
  if (auto it = m.find("lockBreakDistance"); it != m.end()) fp.lockBreakDistance = std::max(0.05f, float(it->second.asDouble()));
  if (auto it = m.find("weight"); it != m.end()) fp.weight = std::clamp(float(it->second.asDouble()), 0.f, 1.f);
}

ReflectValue socketToReflect(const SocketConfig &s) {
  return ReflectValue::makeStruct({
      {"name", s.name},
      {"boneName", s.boneName},
      {"localOffset", ReflectValue(s.localOffset)},
      {"localRotationDeg", ReflectValue(s.localRotationDeg)},
      {"localScale", double(s.localScale)},
  });
}

SocketConfig reflectToSocket(const ReflectValue &v) {
  SocketConfig s;
  if (!v.isMap()) return s;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("name"); it != m.end()) s.name = it->second.asString();
  if (auto it = m.find("boneName"); it != m.end()) s.boneName = it->second.asString();
  if (auto it = m.find("bone"); it != m.end()) s.boneName = it->second.asString();
  if (auto it = m.find("localOffset"); it != m.end()) s.localOffset = toVec3(it->second);
  if (auto it = m.find("localRotationDeg"); it != m.end()) s.localRotationDeg = toVec3(it->second);
  if (auto it = m.find("localScale"); it != m.end()) s.localScale = float(it->second.asDouble(1.0));
  return s;
}

ReflectValue eventToReflect(const AnimationEvent &ev) {
  return ReflectValue::makeStruct({
      {"clip", ev.clip},
      {"time", double(ev.time)},
      {"name", ev.name},
      {"payload", ev.payload},
  });
}

AnimationEvent reflectToEvent(const ReflectValue &v) {
  AnimationEvent ev;
  if (!v.isMap()) return ev;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("clip"); it != m.end()) ev.clip = it->second.asString();
  if (auto it = m.find("time"); it != m.end()) ev.time = float(it->second.asDouble());
  if (auto it = m.find("name"); it != m.end()) ev.name = it->second.asString();
  if (auto it = m.find("payload"); it != m.end()) ev.payload = it->second.asString();
  return ev;
}

ReflectValue lodToReflect(const AnimationLodConfig &l) {
  return ReflectValue::makeStruct({
      {"enabled", l.enabled},
      {"ikHalfRateDistance", double(l.ikHalfRateDistance)},
      {"ikDisableDistance", double(l.ikDisableDistance)},
      {"poseThrottleDistance", double(l.poseThrottleDistance)},
  });
}

void applyLodReflect(const ReflectValue &v, AnimationLodConfig &l) {
  if (!v.isMap()) return;
  const auto &m = std::get<ReflectMap>(v.data);
  if (auto it = m.find("enabled"); it != m.end()) l.enabled = it->second.asBool();
  if (auto it = m.find("ikHalfRateDistance"); it != m.end()) l.ikHalfRateDistance = float(it->second.asDouble());
  if (auto it = m.find("ikDisableDistance"); it != m.end()) l.ikDisableDistance = float(it->second.asDouble());
  if (auto it = m.find("poseThrottleDistance"); it != m.end()) l.poseThrottleDistance = float(it->second.asDouble());
}

void registerIdentity(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "Identity";
  d.category = "Core";
  d.description = "Entity identity: name, tag, persistent GUID, parent hierarchy link, and enabled flag.";
  d.implicit = true;
  d.fields = {
      mkField("name", FieldType::String, "Display name of the entity.", std::string{}),
      mkField("tag", FieldType::String, "Optional grouping or gameplay tag.", std::string{}),
      mkField("guid", FieldType::String, "Persistent unique entity identifier.", std::string{}, true),
      mkField("parent", FieldType::Entity, "Parent entity GUID (empty for root).", std::string{}, false, true, false),
      mkField("enabled", FieldType::Bool, "Whether the entity is active in simulation and rendering.", true),
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Identity>(t.entity);
    return t.readObject() != nullptr;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *id = r->try_get<Identity>(t.entity)) {
        out = {{"name", id->name}, {"tag", id->tag}, {"guid", id->guid},
               {"parent", ReflectValue::makeEntity("")}, {"enabled", id->enabled}};
        return true;
      }
    } else if (auto *o = t.readObject()) {
      out = {{"name", o->name}, {"tag", o->tag}, {"guid", o->guid},
             {"parent", ReflectValue::makeEntity(o->parentGuid)}, {"enabled", o->enabled}};
      return true;
    }
    err = {"not_found", "Entity not found", ""};
    return false;
  };
  d.set = [](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &, ReflectError &err) {
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      auto &id = t.registry->get_or_emplace<Identity>(t.entity);
      for (const auto &[k, v] : props) {
        if (k == "name") id.name = v.asString();
        else if (k == "tag") id.tag = v.asString();
        else if (k == "enabled") id.enabled = v.asBool();
      }
      return true;
    }
    if (t.object) {
      for (const auto &[k, v] : props) {
        if (k == "name") t.object->name = v.asString();
        else if (k == "tag") t.object->tag = v.asString();
        else if (k == "parent") {
          auto pg = v.asString();
          if (pg == t.object->guid) {
            err = {"invalid_hierarchy", "Entity cannot be its own parent", "parent"};
            return false;
          }
          t.object->parentGuid = std::move(pg);
        } else if (k == "enabled") t.object->enabled = v.asBool();
      }
      return true;
    }
    err = {"read_only", "Target is read-only", ""};
    return false;
  };
  d.add = d.set;
  d.remove = [](ComponentTarget &, std::vector<std::string> &, ReflectError &err) {
    err = {"cannot_remove", "Identity is an implicit component and cannot be removed", ""};
    return false;
  };
  d.reset = [](ComponentTarget &t, std::vector<std::string> &, ReflectError &err) {
    if (t.object) {
      t.object->tag.clear();
      t.object->enabled = true;
      return true;
    }
    err = {"wrong_mode", "Reset Identity only supported in Edit Mode", ""};
    return false;
  };
  reg.registerComponent(std::move(d));
}

void registerTransform(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "Transform";
  d.category = "Core";
  d.description = "Double-precision world position, Euler rotation (degrees), non-uniform vec3 scale, and constant yaw spin.";
  d.implicit = true;
  d.notifySubsystems = {"physics", "transform"};
  auto pos = mkField("position", FieldType::DVec3, "Position in world space (double precision).", glm::dvec3{});
  pos.unit = "m";
  auto rot = mkField("rotation", FieldType::Vec3, "Euler angles [pitch, yaw, roll] in degrees.", glm::vec3{});
  rot.unit = "deg";
  auto scale = mkField("scale", FieldType::Vec3, "Scale multiplier [x, y, z] (also accepts scalar for uniform scale).", glm::vec3{1.f});
  withRange(scale, 0.001, 1000.0, 0.05, "x");
  auto spin = mkField("spin", FieldType::Float, "Continuous yaw rotation speed (non-physics bodies).", 0.f);
  spin.unit = "deg/s";
  d.fields = {pos, rot, scale, spin};
  auto parseScale = [](const ReflectValue &v, glm::vec3 cur) {
    if (v.isNumber())
      return glm::max(glm::vec3(float(v.asDouble(1.0))), glm::vec3(0.001f));
    return glm::max(toVec3(v, cur), glm::vec3(0.001f));
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Transform>(t.entity);
    return t.readObject() != nullptr;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *tr = r->try_get<Transform>(t.entity)) {
        out = {{"position", tr->position}, {"rotation", tr->angles},
               {"scale", tr->scale}, {"spin", double(tr->spin)}};
        return true;
      }
    } else if (auto *o = t.readObject()) {
      out = {{"position", o->pos}, {"rotation", o->angles},
             {"scale", o->scale}, {"spin", double(o->spin)}};
      return true;
    }
    err = {"not_found", "Entity not found", ""};
    return false;
  };
  d.set = [parseScale](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      auto &tr = t.registry->get_or_emplace<Transform>(t.entity);
      for (const auto &[k, v] : props) {
        if (k == "position") tr.position = toDVec3(v, tr.position);
        else if (k == "rotation") tr.angles = toVec3(v, tr.angles);
        else if (k == "scale") tr.scale = parseScale(v, tr.scale);
        else if (k == "spin") tr.spin = float(v.asDouble(tr.spin));
      }
      if (t.game) t.game->markTeleport(t.entity);
      notify.push_back("physics");
      return true;
    }
    if (t.object) {
      for (const auto &[k, v] : props) {
        if (k == "position") t.object->pos = toDVec3(v, t.object->pos);
        else if (k == "rotation") t.object->angles = toVec3(v, t.object->angles);
        else if (k == "scale") t.object->scale = parseScale(v, t.object->scale);
        else if (k == "spin") t.object->spin = float(v.asDouble(t.object->spin));
      }
      notify.push_back("transform");
      return true;
    }
    err = {"read_only", "Target is read-only", ""};
    return false;
  };
  d.add = d.set;
  d.remove = [](ComponentTarget &, std::vector<std::string> &, ReflectError &err) {
    err = {"cannot_remove", "Transform is an implicit component and cannot be removed", ""};
    return false;
  };
  d.reset = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      t.object->pos = {};
      t.object->angles = {};
      t.object->scale = glm::vec3(1.f);
      t.object->spin = 0.f;
      notify.push_back("transform");
      return true;
    }
    if (t.registry && t.entity != entt::null && t.registry->valid(t.entity)) {
      auto &tr = t.registry->get_or_emplace<Transform>(t.entity);
      tr = {};
      if (t.game) t.game->markTeleport(t.entity);
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Target is read-only", ""};
    return false;
  };
  d.actions.push_back({
      "translate", "Add a delta vector to world position.", true, true, true,
      {mkField("delta", FieldType::DVec3, "Translation delta [x, y, z].", glm::dvec3{})},
      "dvec3",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        auto it = args.find("delta");
        if (it == args.end()) {
          err = {"missing_field", "Expected delta", "delta"};
          return false;
        }
        auto delta = toDVec3(it->second);
        if (ctx.target.object) {
          ctx.target.object->pos += delta;
          out = ReflectValue(ctx.target.object->pos);
          ctx.notify("transform");
          return true;
        }
        if (ctx.target.registry && ctx.target.registry->valid(ctx.target.entity)) {
          auto &tr = ctx.target.registry->get_or_emplace<Transform>(ctx.target.entity);
          tr.position += delta;
          if (ctx.target.game) ctx.target.game->markTeleport(ctx.target.entity);
          out = ReflectValue(tr.position);
          ctx.notify("physics");
          return true;
        }
        err = {"not_found", "Invalid target", ""};
        return false;
      }});
  d.actions.push_back({
      "look_at", "Rotate entity yaw/pitch to face a world target point.", true, true, true,
      {mkField("target", FieldType::DVec3, "World position to look at.", glm::dvec3{})},
      "vec3",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        auto it = args.find("target");
        if (it == args.end()) {
          err = {"missing_field", "Expected target", "target"};
          return false;
        }
        glm::dvec3 tp = toDVec3(it->second);
        glm::dvec3 pos{};
        if (ctx.target.object) pos = ctx.target.object->pos;
        else if (ctx.target.registry && ctx.target.registry->valid(ctx.target.entity))
          pos = ctx.target.registry->get<Transform>(ctx.target.entity).position;
        else { err = {"not_found", "Invalid target", ""}; return false; }
        glm::dvec3 dir = tp - pos;
        if (glm::length(dir) < 1e-6) { err = {"invalid_argument", "Target equals position", "target"}; return false; }
        dir = glm::normalize(dir);
        float yaw = glm::degrees(float(std::atan2(-dir.x, -dir.z)));
        float pitch = glm::degrees(float(std::asin(std::clamp(dir.y, -1.0, 1.0))));
        glm::vec3 angles{pitch, yaw, 0.f};
        if (ctx.target.object) ctx.target.object->angles = angles;
        else {
          ctx.target.registry->get<Transform>(ctx.target.entity).angles = angles;
          if (ctx.target.game) ctx.target.game->markTeleport(ctx.target.entity);
        }
        out = ReflectValue(angles);
        ctx.notify("transform");
        return true;
      }});
  reg.registerComponent(std::move(d));
}

void registerAssetRef(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "AssetRef";
  d.category = "Rendering";
  d.description = "3D model asset reference (.glb / .gltf) and uploaded GPU mesh count.";
  d.notifySubsystems = {"assets"};
  auto model = mkField("model", FieldType::Asset, "Model file path (.glb/.gltf).", std::string{}, false, true, false);
  model.assetKinds = {".glb", ".gltf"};
  auto meshCount = mkField("meshCount", FieldType::Int, "Number of uploaded mesh primitives.", int64_t(0), true);
  d.fields = {model, meshCount};
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<AssetRef>(t.entity);
    if (auto *o = t.readObject())
      return !o->source.empty() || !o->meshes.empty();
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *a = r->try_get<AssetRef>(t.entity)) {
        out = {{"model", ReflectValue::makeAsset(utf(a->source))},
               {"meshCount", int64_t(a->meshes.size())}};
        return true;
      }
    } else if (auto *o = t.readObject()) {
      out = {{"model", ReflectValue::makeAsset(utf(o->source))},
             {"meshCount", int64_t(o->meshes.size())}};
      return true;
    }
    err = {"not_found", "AssetRef not present", ""};
    return false;
  };
  d.set = [](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (!t.object) {
      err = {"wrong_mode", "AssetRef model path can only be modified in Edit Mode", "model"};
      return false;
    }
    if (auto it = props.find("model"); it != props.end()) {
      auto raw = it->second.asString();
      if (raw.empty()) {
        t.object->source.clear();
      } else {
        fs::path p = fs::u8path(raw);
        if (!p.is_absolute() && !t.projectDir.empty())
          p = t.projectDir / p;
        t.object->source = fs::absolute(p);
      }
      notify.push_back("assets");
    }
    return true;
  };
  d.add = d.set;
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (!t.object) {
      err = {"wrong_mode", "Remove AssetRef only supported in Edit Mode", ""};
      return false;
    }
    t.object->source.clear();
    notify.push_back("assets");
    return true;
  };
  d.reset = d.remove;
  reg.registerComponent(std::move(d));
}

void registerLight(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "Light";
  d.category = "Rendering";
  d.description = "Point or Spot light source emitting physically-based illumination with optional shadows.";
  d.notifySubsystems = {"lighting"};
  auto color = mkField("color", FieldType::Color, "Linear RGB light color.", ReflectValue::makeColor(glm::vec3{1.f, 0.85f, 0.66f}));
  auto power = mkField("power", FieldType::Float, "Light intensity / power.", 10.f);
  withRange(power, 0.0, 10000.0, 0.5, "lm");
  auto radius = mkField("radius", FieldType::Float, "Attenuation range radius.", 12.f);
  withRange(radius, 0.01, 500.0, 0.5, "m");
  FieldDesc ltype;
  ltype.name = "type"; ltype.label = "type"; ltype.type = FieldType::Enum;
  ltype.description = "Light type (Point or Spot).";
  ltype.defaultValue = ReflectValue::makeEnum("Point");
  ltype.enumValues = {{0, "Point", "Point"}, {1, "Spot", "Spot"}};
  auto inner = mkField("innerCone", FieldType::Float, "Spot inner cone angle (degrees).", 25.f);
  withRange(inner, 1.0, 89.0, 1.0, "deg");
  auto outer = mkField("outerCone", FieldType::Float, "Spot outer cone angle (degrees).", 40.f);
  withRange(outer, 1.5, 89.5, 1.0, "deg");
  auto sh = mkField("castShadows", FieldType::Bool, "Cast dynamic shadow map (optional).", false);
  d.fields = {color, power, radius, ltype, inner, outer, sh};
  auto parseType = [](const ReflectValue &v, LightType cur) {
    if (v.isString())
      return (v.asString() == "Spot" || v.asString() == "spot") ? LightType::Spot : LightType::Point;
    if (v.isNumber())
      return LightType(std::clamp<int>(int(v.asInt()), 0, 1));
    return cur;
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Light>(t.entity);
    if (auto *o = t.readObject()) return o->light;
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *l = r->try_get<Light>(t.entity)) {
        out = {{"color", ReflectValue::makeColor(l->color)},
               {"power", double(l->power)}, {"radius", double(l->radius)},
               {"type", ReflectValue::makeEnum(l->type == LightType::Spot ? "Spot" : "Point")},
               {"innerCone", double(l->innerCone)}, {"outerCone", double(l->outerCone)},
               {"castShadows", l->castShadows}};
        return true;
      }
    } else if (auto *o = t.readObject(); o && o->light) {
      out = {{"color", ReflectValue::makeColor(o->color)},
             {"power", double(o->power)}, {"radius", double(o->radius)},
             {"type", ReflectValue::makeEnum(o->lightType == LightType::Spot ? "Spot" : "Point")},
             {"innerCone", double(o->innerCone)}, {"outerCone", double(o->outerCone)},
             {"castShadows", o->castShadows}};
      return true;
    }
    err = {"not_found", "Light component not present", ""};
    return false;
  };
  d.add = [parseType](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    Light l{};
    if (auto it = props.find("color"); it != props.end()) l.color = toVec3(it->second, l.color);
    if (auto it = props.find("power"); it != props.end()) l.power = std::max(0.f, float(it->second.asDouble()));
    if (auto it = props.find("radius"); it != props.end()) l.radius = std::max(0.01f, float(it->second.asDouble()));
    if (auto it = props.find("type"); it != props.end()) l.type = parseType(it->second, l.type);
    if (auto it = props.find("innerCone"); it != props.end()) l.innerCone = std::clamp(float(it->second.asDouble()), 1.f, 89.f);
    if (auto it = props.find("outerCone"); it != props.end()) l.outerCone = std::clamp(float(it->second.asDouble()), 1.5f, 89.5f);
    if (auto it = props.find("castShadows"); it != props.end()) l.castShadows = it->second.asBool();
    if (t.object) {
      t.object->light = true;
      t.object->color = l.color;
      t.object->power = l.power;
      t.object->radius = l.radius;
      t.object->lightType = l.type;
      t.object->innerCone = l.innerCone;
      t.object->outerCone = l.outerCone;
      t.object->castShadows = l.castShadows;
      notify.push_back("lighting");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      t.registry->emplace_or_replace<Light>(t.entity, l);
      notify.push_back("lighting");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = [parseType](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (!t.object->light) { err = {"not_found", "Light not present", ""}; return false; }
      if (auto it = props.find("color"); it != props.end()) t.object->color = toVec3(it->second, t.object->color);
      if (auto it = props.find("power"); it != props.end()) t.object->power = std::max(0.f, float(it->second.asDouble()));
      if (auto it = props.find("radius"); it != props.end()) t.object->radius = std::max(0.01f, float(it->second.asDouble()));
      if (auto it = props.find("type"); it != props.end()) t.object->lightType = parseType(it->second, t.object->lightType);
      if (auto it = props.find("innerCone"); it != props.end()) t.object->innerCone = std::clamp(float(it->second.asDouble()), 1.f, 89.f);
      if (auto it = props.find("outerCone"); it != props.end()) t.object->outerCone = std::clamp(float(it->second.asDouble()), 1.5f, 89.5f);
      if (auto it = props.find("castShadows"); it != props.end()) t.object->castShadows = it->second.asBool();
      notify.push_back("lighting");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto *l = t.registry->try_get<Light>(t.entity);
      if (!l) { err = {"not_found", "Light not present", ""}; return false; }
      if (auto it = props.find("color"); it != props.end()) l->color = toVec3(it->second, l->color);
      if (auto it = props.find("power"); it != props.end()) l->power = std::max(0.f, float(it->second.asDouble()));
      if (auto it = props.find("radius"); it != props.end()) l->radius = std::max(0.01f, float(it->second.asDouble()));
      if (auto it = props.find("type"); it != props.end()) l->type = parseType(it->second, l->type);
      if (auto it = props.find("innerCone"); it != props.end()) l->innerCone = std::clamp(float(it->second.asDouble()), 1.f, 89.f);
      if (auto it = props.find("outerCone"); it != props.end()) l->outerCone = std::clamp(float(it->second.asDouble()), 1.5f, 89.5f);
      if (auto it = props.find("castShadows"); it != props.end()) l->castShadows = it->second.asBool();
      notify.push_back("lighting");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (!t.object->light) { err = {"not_found", "Light not present", ""}; return false; }
      t.object->light = false;
      notify.push_back("lighting");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<Light>(t.entity);
      notify.push_back("lighting");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    Light def{};
    if (t.object && t.object->light) {
      t.object->color = def.color;
      t.object->power = def.power;
      t.object->radius = def.radius;
      notify.push_back("lighting");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity) && t.registry->all_of<Light>(t.entity)) {
      t.registry->replace<Light>(t.entity, def);
      notify.push_back("lighting");
      return true;
    }
    err = {"not_found", "Light not present", ""};
    return false;
  };
  reg.registerComponent(std::move(d));
}

void registerPhysicsBody(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "PhysicsBody";
  d.category = "Physics";
  d.description = "Jolt double-precision rigidbody, static collider, trigger volume, or character base.";
  d.notifySubsystems = {"physics"};
  auto type = mkField("type", FieldType::Enum, "Body simulation type.", ReflectValue::makeEnum(int64_t(Body::Static)));
  type.enumValues = {
      {0, "None", "No physics"},
      {1, "Static", "Static collider"},
      {2, "Dynamic", "Dynamic rigidbody"},
      {3, "Character", "Character virtual controller"},
  };
  auto size = mkField("size", FieldType::Vec3, "Collider full dimensions [x, y, z] (diameter in x for Sphere, diameter/height in x/y for Capsule/Cylinder).", glm::vec3{1.f});
  size.unit = "m";
  auto offset = mkField("offset", FieldType::Vec3, "Collider center offset in local space.", glm::vec3{});
  offset.unit = "m";
  auto mass = mkField("mass", FieldType::Float, "Rigidbody mass.", 1.f);
  withRange(mass, 0.01, 100000.0, 0.1, "kg");
  auto trigger = mkField("trigger", FieldType::Bool, "Sensor/trigger volume without physical impulse.", false);
  auto vel = mkField("velocity", FieldType::Vec3, "Linear velocity (Play Mode only).", glm::vec3{}, false, false, true);
  vel.unit = "m/s";
  auto grounded = mkField("grounded", FieldType::Bool, "Whether character body is touching ground (Play Mode only).", false, true, false, true);
  auto collider = mkField("collider", FieldType::Enum, "Collider shape (Mesh and HeightField are Static only).", ReflectValue::makeEnum(0));
  collider.enumValues = {
      {0, "Box", "Box"},
      {1, "Mesh", "Triangles (Static only)"},
      {2, "HeightField", "Square XZ grid (Static only)"},
      {3, "Sphere", "Sphere (diameter = size.x)"},
      {4, "Capsule", "Capsule (diameter = size.x, height = size.y)"},
      {5, "Cylinder", "Cylinder (diameter = size.x, height = size.y)"},
      {6, "ConvexHull", "Convex hull from glTF model"},
      {7, "Compound", "Composite of primitive shapes"},
  };
  auto compoundShapes = mkField("compoundShapes", FieldType::Array, "Primitive child shapes for Compound collider.", ReflectValue(ReflectArray{}));
  d.fields = {type, collider, size, offset, mass, trigger, compoundShapes, vel, grounded};
  auto compoundToReflect = [](const std::vector<CompoundPart> &parts) {
    ReflectArray arr;
    arr.reserve(parts.size());
    for (const auto &cp : parts) {
      arr.push_back(ReflectValue::makeStruct({
          {"shape", ReflectValue::makeEnum(int64_t(cp.shape))},
          {"size", cp.size},
          {"offset", cp.offset},
          {"rotation", cp.rotation},
      }));
    }
    return ReflectValue(std::move(arr));
  };
  auto applyCompoundReflect = [](const ReflectValue &v,
                                 std::vector<CompoundPart> &out,
                                 ReflectError &err) -> bool {
    if (!v.isArray()) {
      err = {"invalid_argument", "compoundShapes must be an array",
             "compoundShapes"};
      return false;
    }
    std::vector<CompoundPart> parsedParts;
    for (const auto &elem : std::get<ReflectArray>(v.data)) {
      if (!elem.isMap()) {
        err = {"invalid_argument",
               "Compound sub-shape entry must be an object", "compoundShapes"};
        return false;
      }
      const auto &m = std::get<ReflectMap>(elem.data);
      CompoundPart cp{};
      if (auto it = m.find("shape"); it != m.end()) {
        if (it->second.isString()) {
          auto parsed = parseCollider(it->second.asString());
          if (!parsed || !isCompoundAllowedCollider(*parsed)) {
            err = {"invalid_argument",
                   "Compound sub-shape must be Box, Sphere, Capsule, or Cylinder",
                   "compoundShapes"};
            return false;
          }
          cp.shape = *parsed;
        } else {
          int64_t raw = it->second.asInt(-1);
          if (raw < 0 || raw >= kColliderCount ||
              !isCompoundAllowedCollider(Collider(raw))) {
            err = {"invalid_argument",
                   "Compound sub-shape must be Box, Sphere, Capsule, or Cylinder",
                   "compoundShapes"};
            return false;
          }
          cp.shape = Collider(raw);
        }
      }
      if (auto it = m.find("size"); it != m.end())
        cp.size = glm::max(toVec3(it->second, cp.size),
                           glm::vec3(kMinColliderDimension));
      if (auto it = m.find("offset"); it != m.end())
        cp.offset = toVec3(it->second, cp.offset);
      if (auto it = m.find("rotation"); it != m.end())
        cp.rotation = toVec3(it->second, cp.rotation);
      parsedParts.push_back(cp);
    }
    out = std::move(parsedParts);
    return true;
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<PhysicsBody>(t.entity);
    if (auto *o = t.readObject()) return o->body != Body::None;
    return false;
  };
  d.get = [compoundToReflect](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *pb = r->try_get<PhysicsBody>(t.entity)) {
        out = {
            {"type", ReflectValue::makeEnum(int64_t(pb->type))},
            {"size", pb->size},
            {"offset", pb->offset},
            {"mass", double(pb->mass)},
            {"trigger", pb->trigger},
            {"collider", ReflectValue::makeEnum(int64_t(pb->collider))},
            {"compoundShapes", compoundToReflect(pb->compoundShapes)},
            {"velocity", t.game ? t.game->velocity(t.entity) : glm::vec3{}},
            {"grounded", t.game ? t.game->grounded(t.entity) : false},
        };
        return true;
      }
    } else if (auto *o = t.readObject(); o && o->body != Body::None) {
      out = {
          {"type", ReflectValue::makeEnum(int64_t(o->body))},
          {"size", o->size},
          {"offset", o->offset},
          {"mass", double(o->mass)},
          {"trigger", o->trigger},
          {"collider", ReflectValue::makeEnum(int64_t(o->collider))},
          {"compoundShapes", compoundToReflect(o->compoundShapes)},
      };
      return true;
    }
    err = {"not_found", "PhysicsBody not present", ""};
    return false;
  };
  auto applyProps = [applyCompoundReflect](PhysicsBody &pb,
                                           const ReflectMap &props,
                                           ReflectError &err) -> bool {
    if (auto it = props.find("type"); it != props.end()) {
      if (it->second.isString()) {
        auto s = toLowerAscii(it->second.asString());
        if (s == "none") pb.type = Body::None;
        else if (s == "static") pb.type = Body::Static;
        else if (s == "dynamic") pb.type = Body::Dynamic;
        else if (s == "character") pb.type = Body::Character;
      } else {
        pb.type = Body(std::clamp<int>(int(it->second.asInt()), 0, 3));
      }
    }
    if (auto it = props.find("size"); it != props.end())
      pb.size = glm::max(toVec3(it->second, pb.size),
                         glm::vec3(kMinColliderDimension));
    if (auto it = props.find("offset"); it != props.end())
      pb.offset = toVec3(it->second, pb.offset);
    if (auto it = props.find("mass"); it != props.end())
      pb.mass = std::max(0.01f, float(it->second.asDouble(pb.mass)));
    if (auto it = props.find("collider"); it != props.end()) {
      if (it->second.isString()) {
        auto parsed = parseCollider(it->second.asString());
        if (!parsed) {
          err = {"invalid_argument",
                 "Invalid collider (expected box, mesh, heightfield, sphere, "
                 "capsule, cylinder, convex, or compound)",
                 "collider"};
          return false;
        }
        pb.collider = *parsed;
      } else {
        int64_t raw = it->second.asInt(-1);
        if (raw < 0 || raw >= kColliderCount) {
          err = {"invalid_argument", "Collider index out of range", "collider"};
          return false;
        }
        pb.collider = Collider(raw);
      }
    }
    if (auto it = props.find("compoundShapes"); it != props.end()) {
      if (!applyCompoundReflect(it->second, pb.compoundShapes, err))
        return false;
    } else if (auto it2 = props.find("compound"); it2 != props.end()) {
      if (!applyCompoundReflect(it2->second, pb.compoundShapes, err))
        return false;
    }
    if (auto it = props.find("trigger"); it != props.end())
      pb.trigger = it->second.asBool(pb.trigger);
    if (isStaticOnlyCollider(pb.collider) && pb.type != Body::Static) {
      err = {"invalid_argument",
             "Mesh and HeightField colliders require a Static body",
             "collider"};
      return false;
    }
    return true;
  };
  d.add = [applyProps](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    PhysicsBody pb{};
    pb.type = Body::Static;
    if (!applyProps(pb, props, err))
      return false;
    if (t.object) {
      t.object->body = pb.type;
      t.object->size = pb.size;
      t.object->offset = pb.offset;
      t.object->mass = pb.mass;
      t.object->trigger = pb.trigger;
      t.object->collider = pb.collider;
      t.object->compoundShapes = pb.compoundShapes;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      t.registry->emplace_or_replace<PhysicsBody>(t.entity, pb);
      if (pb.type == Body::Character)
        t.registry->get_or_emplace<Character>(t.entity);
      if (t.game) {
        t.game->markPhysicsRebuild(t.entity);
        if (auto it = props.find("velocity"); it != props.end())
          t.game->setVelocity(t.entity, toVec3(it->second));
      }
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = [applyProps](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (t.object->body == Body::None) { err = {"not_found", "PhysicsBody not present", ""}; return false; }
      PhysicsBody pb{t.object->body, t.object->size, t.object->offset, t.object->mass, t.object->trigger, t.object->collider, t.object->compoundShapes};
      if (!applyProps(pb, props, err))
        return false;
      t.object->body = pb.type;
      t.object->size = pb.size;
      t.object->offset = pb.offset;
      t.object->mass = pb.mass;
      t.object->trigger = pb.trigger;
      t.object->collider = pb.collider;
      t.object->compoundShapes = pb.compoundShapes;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto *pb = t.registry->try_get<PhysicsBody>(t.entity);
      if (!pb) { err = {"not_found", "PhysicsBody not present", ""}; return false; }
      PhysicsBody next = *pb;
      if (!applyProps(next, props, err))
        return false;
      bool rebuild = props.contains("type") || props.contains("size") ||
                     props.contains("offset") || props.contains("mass") ||
                     props.contains("trigger") || props.contains("collider") ||
                     props.contains("compoundShapes") || props.contains("compound");
      *pb = std::move(next);
      if (t.game) {
        if (rebuild) t.game->markPhysicsRebuild(t.entity);
        if (auto it = props.find("velocity"); it != props.end())
          t.game->setVelocity(t.entity, toVec3(it->second));
      }
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (t.object->body == Body::None) { err = {"not_found", "PhysicsBody not present", ""}; return false; }
      t.object->body = Body::None;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<PhysicsBody>(t.entity);
      if (t.game) t.game->markPhysicsRebuild(t.entity);
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    PhysicsBody def{Body::Static};
    if (t.object && t.object->body != Body::None) {
      t.object->body = def.type;
      t.object->size = def.size;
      t.object->offset = def.offset;
      t.object->mass = def.mass;
      t.object->trigger = def.trigger;
      t.object->collider = def.collider;
      t.object->compoundShapes.clear();
      notify.push_back("physics");
      return true;
    }
    err = {"wrong_mode", "Reset PhysicsBody supported in Edit Mode", ""};
    return false;
  };
  d.actions.push_back({
      "impulse", "Apply linear impulse to a Dynamic rigidbody (Play Mode).", false, true, false,
      {mkField("vector", FieldType::Vec3, "Impulse vector [x, y, z].", glm::vec3{})},
      "bool",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game || ctx.target.entity == entt::null) {
          err = {"wrong_mode", "impulse requires Play Mode", ""};
          return false;
        }
        auto it = args.find("vector");
        if (it == args.end()) { err = {"missing_field", "Expected vector", "vector"}; return false; }
        ctx.target.game->applyImpulse(ctx.target.entity, toVec3(it->second));
        out = true;
        return true;
      }});
  d.actions.push_back({
      "contacts", "List active Jolt contact entity GUIDs and sensor flags (Play Mode).", false, true, false,
      {}, "array",
      [](ActionContext &ctx, const ReflectMap &, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game || ctx.target.entity == entt::null) {
          err = {"wrong_mode", "contacts requires Play Mode", ""};
          return false;
        }
        ReflectArray arr;
        auto &r = ctx.target.game->registry();
        for (const auto &[other, isSensor] : ctx.target.game->contacts(ctx.target.entity)) {
          std::string guid;
          if (auto *id = r.try_get<Identity>(other)) guid = id->guid;
          arr.push_back(ReflectValue::makeStruct({{"guid", guid}, {"sensor", isSensor}}));
        }
        out = ReflectValue(std::move(arr));
        return true;
      }});
  reg.registerComponent(std::move(d));
}

void registerCharacterController(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "CharacterController";
  d.category = "Physics";
  d.description = "Jolt CharacterVirtual controller settings for player and NPC entities.";
  d.dependencies = {"PhysicsBody"};
  d.notifySubsystems = {"physics"};
  auto speed = mkField("speed", FieldType::Float, "Horizontal move speed.", 5.f);
  withRange(speed, 0.0, 200.0, 0.1, "m/s");
  auto jump = mkField("jump", FieldType::Float, "Jump impulse speed.", 5.f);
  withRange(jump, 0.0, 100.0, 0.1, "m/s");
  auto height = mkField("height", FieldType::Float, "Capsule total height.", 1.8f);
  withRange(height, 0.2, 20.0, 0.05, "m");
  auto width = mkField("width", FieldType::Float, "Capsule radius.", 0.35f);
  withRange(width, 0.05, 10.0, 0.02, "m");
  auto follow = mkField("follow", FieldType::Float, "Camera follow distance (0 = first-person).", 4.f);
  withRange(follow, 0.0, 100.0, 0.1, "m");
  auto grounded = mkField("grounded", FieldType::Bool, "True if grounded on floor (Play Mode).", false, true, false, true);
  d.fields = {speed, jump, height, width, follow, grounded};
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Character>(t.entity);
    if (auto *o = t.readObject()) return o->body == Body::Character;
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *c = r->try_get<Character>(t.entity)) {
        out = {{"speed", double(c->speed)}, {"jump", double(c->jump)},
               {"height", double(c->height)}, {"width", double(c->width)},
               {"follow", double(c->follow)},
               {"grounded", t.game ? t.game->grounded(t.entity) : false}};
        return true;
      }
    } else if (auto *o = t.readObject(); o && o->body == Body::Character) {
      out = {{"speed", double(o->speed)}, {"jump", double(o->jump)},
             {"height", double(o->height)}, {"width", double(o->width)},
             {"follow", double(o->follow)}};
      return true;
    }
    err = {"not_found", "CharacterController not present", ""};
    return false;
  };
  auto apply = [](Character &c, const ReflectMap &props) {
    if (auto it = props.find("speed"); it != props.end()) c.speed = std::max(0.f, float(it->second.asDouble()));
    if (auto it = props.find("jump"); it != props.end()) c.jump = std::max(0.f, float(it->second.asDouble()));
    if (auto it = props.find("height"); it != props.end()) c.height = std::max(0.2f, float(it->second.asDouble()));
    if (auto it = props.find("width"); it != props.end()) c.width = std::max(0.05f, float(it->second.asDouble()));
    if (auto it = props.find("follow"); it != props.end()) c.follow = std::max(0.f, float(it->second.asDouble()));
  };
  d.add = [apply](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    Character c{};
    apply(c, props);
    if (t.object) {
      t.object->body = Body::Character;
      t.object->speed = c.speed;
      t.object->jump = c.jump;
      t.object->height = c.height;
      t.object->width = c.width;
      t.object->follow = c.follow;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      t.registry->get_or_emplace<PhysicsBody>(t.entity).type = Body::Character;
      t.registry->emplace_or_replace<Character>(t.entity, c);
      if (t.game) t.game->markPhysicsRebuild(t.entity);
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = [apply](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (t.object->body != Body::Character) { err = {"not_found", "CharacterController not present", ""}; return false; }
      Character c{t.object->speed, t.object->jump, t.object->height, t.object->width, t.object->follow};
      apply(c, props);
      t.object->speed = c.speed; t.object->jump = c.jump; t.object->height = c.height;
      t.object->width = c.width; t.object->follow = c.follow;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto *c = t.registry->try_get<Character>(t.entity);
      if (!c) { err = {"not_found", "CharacterController not present", ""}; return false; }
      apply(*c, props);
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (t.object->body == Body::Character) t.object->body = Body::None;
      notify.push_back("physics");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<Character>(t.entity);
      notify.push_back("physics");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    Character def{};
    if (t.object && t.object->body == Body::Character) {
      t.object->speed = def.speed; t.object->jump = def.jump; t.object->height = def.height;
      t.object->width = def.width; t.object->follow = def.follow;
      notify.push_back("physics");
      return true;
    }
    err = {"wrong_mode", "Reset CharacterController supported in Edit Mode", ""};
    return false;
  };
  d.actions.push_back({
      "move", "Drive character movement [right, jump, forward] for next fixed step (Play Mode).", false, true, false,
      {mkField("drive", FieldType::Vec3, "[right, jump, forward].", glm::vec3{})},
      "bool",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game) { err = {"wrong_mode", "Requires Play Mode", ""}; return false; }
        auto it = args.find("drive");
        if (it == args.end()) { err = {"missing_field", "Expected drive", "drive"}; return false; }
        ctx.target.game->moveCharacter(ctx.target.entity, toVec3(it->second));
        out = true;
        return true;
      }});
  d.actions.push_back({
      "set_player", "Assign this character as the active player entity (Play Mode).", false, true, false,
      {}, "bool",
      [](ActionContext &ctx, const ReflectMap &, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game) { err = {"wrong_mode", "Requires Play Mode", ""}; return false; }
        ctx.target.game->setPlayerEntity(ctx.target.entity);
        out = true;
        return true;
      }});
  reg.registerComponent(std::move(d));
}

void registerScript(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "Script";
  d.category = "Scripting";
  d.description = "Sandboxed Lua 5.4 behavior script with numeric inspector parameters.";
  d.notifySubsystems = {"scripts"};
  auto path = mkField("path", FieldType::Asset, "Project-relative or absolute path to .lua file.", std::string{});
  path.assetKinds = {".lua"};
  auto params = mkField("params", FieldType::Map, "Numeric parameters exposed as Lua `params` table.", ReflectValue(ReflectMap{}, FieldType::Map));
  params.mapValueType = FieldType::Double;
  d.fields = {path, params};
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Script>(t.entity);
    if (auto *o = t.readObject()) return !o->script.empty() || !o->parameters.empty();
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *s = r->try_get<Script>(t.entity)) {
        out = {{"path", ReflectValue::makeAsset(utf(s->path))},
               {"params", mapDoubleToReflect(s->parameters)}};
        return true;
      }
    } else if (auto *o = t.readObject(); o && (!o->script.empty() || !o->parameters.empty())) {
      out = {{"path", ReflectValue::makeAsset(utf(o->script))},
             {"params", mapDoubleToReflect(o->parameters)}};
      return true;
    }
    err = {"not_found", "Script not present", ""};
    return false;
  };
  auto resolveLuaPath = [](const std::string &raw, const fs::path &projectDir,
                           fs::path &outPath, ReflectError &err) -> bool {
    if (raw.empty()) {
      outPath.clear();
      return true;
    }
    if (projectDir.empty()) {
      outPath = fs::u8path(raw);
      return true;
    }
    try {
      outPath = resolveInsideProject(projectDir, raw, true, false);
      if (outPath.extension() != ".lua") {
        err = {"invalid_path", "Expected .lua script file", "path"};
        return false;
      }
      return true;
    } catch (const McpError &e) {
      err = {e.code, e.what(), "path"};
      return false;
    }
  };
  d.add = [resolveLuaPath](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    fs::path luaPath;
    if (auto it = props.find("path"); it != props.end())
      if (!resolveLuaPath(it->second.asString(), t.projectDir, luaPath, err))
        return false;
    std::map<std::string, double> params;
    readFieldMapDouble(props, "params", params);
    if (t.object) {
      t.object->script = luaPath;
      t.object->parameters = std::move(params);
      notify.push_back("scripts");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      t.registry->emplace_or_replace<Script>(t.entity, Script{luaPath, std::move(params)});
      if (t.game) t.game->reloadScriptForEntity(t.entity);
      notify.push_back("scripts");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = [resolveLuaPath](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      if (auto it = props.find("path"); it != props.end()) {
        fs::path lp;
        if (!resolveLuaPath(it->second.asString(), t.projectDir, lp, err)) return false;
        t.object->script = lp;
      }
      if (props.contains("params"))
        readFieldMapDouble(props, "params", t.object->parameters);
      notify.push_back("scripts");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto *s = t.registry->try_get<Script>(t.entity);
      if (!s) { err = {"not_found", "Script not present", ""}; return false; }
      if (auto it = props.find("path"); it != props.end()) {
        fs::path lp;
        if (!resolveLuaPath(it->second.asString(), t.projectDir, lp, err)) return false;
        s->path = lp;
      }
      if (props.contains("params"))
        readFieldMapDouble(props, "params", s->parameters);
      if (t.game) t.game->reloadScriptForEntity(t.entity);
      notify.push_back("scripts");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      t.object->script.clear();
      t.object->parameters.clear();
      notify.push_back("scripts");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<Script>(t.entity);
      notify.push_back("scripts");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = d.remove;
  d.actions.push_back({
      "reload", "Hot reload this entity's Lua script (Play Mode).", false, true, false,
      {}, "bool",
      [](ActionContext &ctx, const ReflectMap &, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game) { err = {"wrong_mode", "Requires Play Mode", ""}; return false; }
        ctx.target.game->reloadScriptForEntity(ctx.target.entity);
        out = true;
        return true;
      }});
  d.actions.push_back({
      "state", "Read Lua `state` table values (Play Mode).", false, true, false,
      {}, "map",
      [](ActionContext &ctx, const ReflectMap &, ReflectValue &out, ReflectError &err) {
        if (!ctx.target.game) { err = {"wrong_mode", "Requires Play Mode", ""}; return false; }
        ReflectMap st;
        if (!ctx.target.game->readScriptState(ctx.target.entity, st)) {
          err = {"not_found", "No running Lua VM for entity", ""};
          return false;
        }
        out = ReflectValue(std::move(st), FieldType::Map);
        return true;
      }});
  reg.registerComponent(std::move(d));
}

void registerAnimator(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "Animator";
  d.category = "Animation";
  d.description = "Skeletal animation playback state, clip crossfade, speed, pause, and time scrubbing.";
  d.notifySubsystems = {"animation"};
  auto speed = mkField("speed", FieldType::Float, "Playback speed multiplier (negative plays backwards).", 1.f);
  withRange(speed, -10.0, 10.0, 0.05, "x");
  auto timeF = mkField("time", FieldType::Float, "Current clip playback time.", 0.f);
  timeF.unit = "s";
  d.fields = {
      mkField("clip", FieldType::String, "Active animation clip name.", std::string{}),
      mkField("loop", FieldType::Bool, "Loop playback when reaching clip end.", true),
      speed,
      mkField("paused", FieldType::Bool, "Pause animation playback.", false),
      timeF,
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<Animator>(t.entity);
    if (auto *o = t.readObject()) return !o->animation.current.clip.empty();
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    const Animator *a = nullptr;
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      a = r->try_get<Animator>(t.entity);
    else if (auto *o = t.readObject())
      a = &o->animation;
    if (!a) { err = {"not_found", "Animator not present", ""}; return false; }
    out = {{"clip", a->current.clip}, {"loop", a->current.loop},
           {"speed", double(a->speed)}, {"paused", a->paused},
           {"time", double(a->current.time)}};
    return true;
  };
  auto apply = [](Animator &a, const ReflectMap &props) {
    if (auto it = props.find("clip"); it != props.end())
      a.play(it->second.asString(), a.current.loop, 0.15f);
    if (auto it = props.find("loop"); it != props.end())
      a.current.loop = it->second.asBool(a.current.loop);
    if (auto it = props.find("speed"); it != props.end())
      a.speed = float(it->second.asDouble(a.speed));
    if (auto it = props.find("paused"); it != props.end())
      a.paused = it->second.asBool(a.paused);
    if (auto it = props.find("time"); it != props.end())
      a.seek(float(it->second.asDouble(a.current.time)));
  };
  d.add = [apply](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      apply(t.object->animation, props);
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto &a = t.registry->get_or_emplace<Animator>(t.entity);
      apply(a, props);
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = d.add;
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      t.object->animation.stop(0.f);
      t.object->animation.current.clip.clear();
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<Animator>(t.entity);
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = d.remove;
  d.actions.push_back({
      "play", "Play clip with optional loop and crossfade duration.", true, true, false,
      {mkField("clip", FieldType::String, "Clip name.", std::string{}),
       mkField("loop", FieldType::Bool, "Loop clip.", true),
       mkField("fade", FieldType::Float, "Crossfade duration in seconds.", 0.15f)},
      "bool",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        std::string clip = args.contains("clip") ? args.at("clip").asString() : "";
        bool loop = args.contains("loop") ? args.at("loop").asBool(true) : true;
        float fade = args.contains("fade") ? float(args.at("fade").asDouble(0.15)) : 0.15f;
        if (ctx.target.object) {
          ctx.target.object->animation.play(clip, loop, fade);
          out = true;
          ctx.notify("animation");
          return true;
        }
        if (ctx.target.registry && ctx.target.registry->valid(ctx.target.entity)) {
          ctx.target.registry->get_or_emplace<Animator>(ctx.target.entity).play(clip, loop, fade);
          out = true;
          ctx.notify("animation");
          return true;
        }
        err = {"not_found", "Invalid target", ""};
        return false;
      }});
  d.actions.push_back({
      "stop", "Stop animation playback with optional fade out.", true, true, false,
      {mkField("fade", FieldType::Float, "Crossfade duration in seconds.", 0.15f)},
      "bool",
      [](ActionContext &ctx, const ReflectMap &args, ReflectValue &out, ReflectError &err) {
        float fade = args.contains("fade") ? float(args.at("fade").asDouble(0.15)) : 0.15f;
        if (ctx.target.object) {
          ctx.target.object->animation.stop(fade);
          out = true;
          return true;
        }
        if (ctx.target.registry && ctx.target.registry->valid(ctx.target.entity)) {
          if (auto *a = ctx.target.registry->try_get<Animator>(ctx.target.entity))
            a->stop(fade);
          out = true;
          return true;
        }
        err = {"not_found", "Invalid target", ""};
        return false;
      }});
  reg.registerComponent(std::move(d));
}

void registerAnimationConfig(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "AnimationConfig";
  d.category = "Animation";
  d.description = "Root Motion, Humanoid Bone Mapping, IK chains (TwoBone, FABRIK, LookAt), Foot Placement, Sockets, Events, and LOD.";
  d.notifySubsystems = {"animation"};
  d.fields = {
      mkField("rootMotion", FieldType::Struct, "Root motion extraction and application config."),
      mkField("boneMapping", FieldType::Map, "Humanoid bone role -> skeleton bone name map."),
      mkField("ikConstraints", FieldType::Array, "List of IK constraint descriptors."),
      mkField("footPlacement", FieldType::Struct, "Procedural foot placement raycast IK config."),
      mkField("sockets", FieldType::Array, "Attachment sockets defined on skeleton bones."),
      mkField("events", FieldType::Array, "Animation events triggered at clip timestamps."),
      mkField("lod", FieldType::Struct, "Distance-based IK/pose LOD thresholds."),
      mkField("attachTargetGuid", FieldType::Entity, "GUID of parent skeleton entity for socket attachment."),
      mkField("attachSocketName", FieldType::String, "Socket name on target entity."),
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<AnimationConfig>(t.entity);
    if (auto *o = t.readObject()) return !o->animConfig.isDefault();
    return false;
  };
  auto exportCfg = [](const AnimationConfig &ac) -> ReflectMap {
    ReflectArray iks, socks, evs;
    for (const auto &c : ac.ikConstraints) iks.push_back(ikToReflect(c));
    for (const auto &s : ac.sockets) socks.push_back(socketToReflect(s));
    for (const auto &ev : ac.events) evs.push_back(eventToReflect(ev));
    return {
        {"rootMotion", rootMotionToReflect(ac.rootMotion)},
        {"boneMapping", boneMappingToReflect(ac.boneMapping)},
        {"ikConstraints", ReflectValue(std::move(iks))},
        {"footPlacement", footPlacementToReflect(ac.footPlacement)},
        {"sockets", ReflectValue(std::move(socks))},
        {"events", ReflectValue(std::move(evs))},
        {"lod", lodToReflect(ac.lod)},
        {"attachTargetGuid", ReflectValue::makeEntity(ac.attachTargetGuid)},
        {"attachSocketName", ac.attachSocketName},
    };
  };
  auto applyCfg = [](AnimationConfig &ac, const ReflectMap &props) {
    if (auto it = props.find("rootMotion"); it != props.end())
      applyRootMotionReflect(it->second, ac.rootMotion);
    if (auto it = props.find("boneMapping"); it != props.end())
      applyBoneMappingReflect(it->second, ac.boneMapping);
    if (auto it = props.find("ikConstraints"); it != props.end() && it->second.isArray()) {
      ac.ikConstraints.clear();
      for (const auto &item : std::get<ReflectArray>(it->second.data))
        ac.ikConstraints.push_back(reflectToIk(item));
    }
    if (auto it = props.find("footPlacement"); it != props.end())
      applyFootPlacementReflect(it->second, ac.footPlacement);
    if (auto it = props.find("sockets"); it != props.end() && it->second.isArray()) {
      ac.sockets.clear();
      for (const auto &item : std::get<ReflectArray>(it->second.data))
        ac.sockets.push_back(reflectToSocket(item));
    }
    if (auto it = props.find("events"); it != props.end() && it->second.isArray()) {
      ac.events.clear();
      for (const auto &item : std::get<ReflectArray>(it->second.data))
        ac.events.push_back(reflectToEvent(item));
    }
    if (auto it = props.find("lod"); it != props.end())
      applyLodReflect(it->second, ac.lod);
    if (auto it = props.find("attachTargetGuid"); it != props.end())
      ac.attachTargetGuid = it->second.asString();
    if (auto it = props.find("attachSocketName"); it != props.end())
      ac.attachSocketName = it->second.asString();
  };
  d.get = [exportCfg](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    const AnimationConfig *ac = nullptr;
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      ac = r->try_get<AnimationConfig>(t.entity);
    else if (auto *o = t.readObject())
      ac = &o->animConfig;
    if (!ac) { err = {"not_found", "AnimationConfig not present", ""}; return false; }
    out = exportCfg(*ac);
    return true;
  };
  d.add = [applyCfg](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      applyCfg(t.object->animConfig, props);
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      auto &ac = t.registry->get_or_emplace<AnimationConfig>(t.entity);
      applyCfg(ac, props);
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = d.add;
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      t.object->animConfig = {};
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<AnimationConfig>(t.entity);
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = d.remove;
  reg.registerComponent(std::move(d));
}

void registerSocketAttachment(ReflectionRegistry &reg) {
  ComponentDesc d;
  d.name = "SocketAttachment";
  d.category = "Animation";
  d.description = "Attaches this entity to a named post-IK skeleton socket on another entity.";
  d.notifySubsystems = {"animation", "transform"};
  d.fields = {
      mkField("targetGuid", FieldType::Entity, "Target entity GUID owning the socket."),
      mkField("socketName", FieldType::String, "Socket name on target entity."),
  };
  d.has = [](const ComponentTarget &t) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity))
      return r->all_of<SocketAttachment>(t.entity);
    if (auto *o = t.readObject())
      return !o->animConfig.attachTargetGuid.empty() &&
             !o->animConfig.attachSocketName.empty();
    return false;
  };
  d.get = [](const ComponentTarget &t, ReflectMap &out, ReflectError &err) {
    if (auto *r = t.readRegistry(); r && t.entity != entt::null && r->valid(t.entity)) {
      if (auto *sa = r->try_get<SocketAttachment>(t.entity)) {
        out = {{"targetGuid", ReflectValue::makeEntity(sa->targetGuid)},
               {"socketName", sa->socketName}};
        return true;
      }
    } else if (auto *o = t.readObject()) {
      out = {{"targetGuid", ReflectValue::makeEntity(o->animConfig.attachTargetGuid)},
             {"socketName", o->animConfig.attachSocketName}};
      return true;
    }
    err = {"not_found", "SocketAttachment not present", ""};
    return false;
  };
  d.add = [](ComponentTarget &t, const ReflectMap &props, std::vector<std::string> &notify, ReflectError &err) {
    std::string tg = props.contains("targetGuid") ? props.at("targetGuid").asString() : "";
    std::string sn = props.contains("socketName") ? props.at("socketName").asString() : "";
    if (t.object) {
      t.object->animConfig.attachTargetGuid = tg;
      t.object->animConfig.attachSocketName = sn;
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      entt::entity resolved = t.game ? t.game->findByGuid(tg) : entt::null;
      t.registry->emplace_or_replace<SocketAttachment>(t.entity, SocketAttachment{resolved, tg, sn});
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.set = d.add;
  d.remove = [](ComponentTarget &t, std::vector<std::string> &notify, ReflectError &err) {
    if (t.object) {
      t.object->animConfig.attachTargetGuid.clear();
      t.object->animConfig.attachSocketName.clear();
      notify.push_back("animation");
      return true;
    }
    if (t.registry && t.registry->valid(t.entity)) {
      (void)t.registry->remove<SocketAttachment>(t.entity);
      notify.push_back("animation");
      return true;
    }
    err = {"read_only", "Invalid target", ""};
    return false;
  };
  d.reset = d.remove;
  reg.registerComponent(std::move(d));
}

// ---------- Environment schema ----------

std::vector<FieldDesc> buildEnvironmentFields() {
  std::vector<FieldDesc> f;
  auto add = [&](std::string name, FieldType type, std::string desc, ReflectValue def = {}) {
    f.push_back(mkField(std::move(name), type, std::move(desc), std::move(def)));
  };
  // Lighting / sun
  add("preset", FieldType::String, "Active environment preset name.", std::string{"Чистый день"});
  add("azimuth", FieldType::Float, "Sun azimuth angle in degrees.", 36.f);
  add("elevation", FieldType::Float, "Sun elevation angle in degrees.", 45.f);
  add("strength", FieldType::Float, "Sun directional intensity.", 4.5f);
  add("exposure", FieldType::Float, "Manual exposure multiplier.", 1.f);
  add("shadows", FieldType::Bool, "Enable sun shadow map.", false);
  add("runtimeGrid", FieldType::Bool, "Show floor grid in Play Mode.", false);
  // Sky & ground
  add("skyColor", FieldType::Color, "Primary sky color.");
  add("zenithColor", FieldType::Color, "Sky zenith color.");
  add("horizonColor", FieldType::Color, "Sky horizon color.");
  add("sunColor", FieldType::Color, "Sun disc and light tint.");
  add("groundColor", FieldType::Color, "Procedural ground albedo.");
  FieldDesc gs = mkField("groundStyle", FieldType::Enum, "Procedural ground style.");
  gs.enumValues = {{0, "Concrete", "Concrete"}, {1, "WetAsphalt", "Wet Asphalt"},
                   {2, "GlossyTile", "Glossy Tile"}, {3, "ClassicGrid", "Classic Grid"},
                   {4, "Horizon", "Horizon"}};
  f.push_back(std::move(gs));
  add("groundRoughness", FieldType::Float, "Ground roughness.", 0.58f);
  add("groundWetness", FieldType::Float, "Ground wetness.", 0.35f);
  add("gridOpacity", FieldType::Float, "Grid overlay opacity.", 0.45f);
  // Clouds & wind
  add("cloudCoverage", FieldType::Float, "Cloud coverage (0..1).", 0.52f);
  add("cloudSpeed", FieldType::Float, "Cloud drift speed (wind).", 0.02f);
  add("cloudScale", FieldType::Float, "Cloud pattern scale.", 1.f);
  add("cloudAltitude", FieldType::Float, "Cloud altitude.", 1.f);
  add("cloudThickness", FieldType::Float, "Cloud thickness.", 1.f);
  add("cloudWindAngle", FieldType::Float, "Cloud wind direction in degrees.", 0.f);
  add("cloudColor", FieldType::Color, "Cloud tint color.");
  add("cloudGlow", FieldType::Float, "Cloud sun-scattering glow.", 0.f);
  add("sunSize", FieldType::Float, "Sun disc size.", 1.f);
  add("sunGlow", FieldType::Float, "Sun halo glow.", 1.f);
  add("horizonSharpness", FieldType::Float, "Horizon sharpness.", 1.f);
  add("mountains", FieldType::Float, "Distant mountain silhouette height.", 1.f);
  add("mountainDetail", FieldType::Float, "Mountain detail.", 1.f);
  add("mountainColor", FieldType::Color, "Mountain color.");
  add("skyAmbient", FieldType::Float, "Sky ambient intensity.", 1.f);
  // Cosmic sky
  add("starsDensity", FieldType::Float, "Starfield density.", 0.f);
  add("starsBrightness", FieldType::Float, "Starfield brightness.", 1.f);
  add("starsSize", FieldType::Float, "Star size.", 1.f);
  add("starsTwinkle", FieldType::Float, "Star twinkle speed.", 1.f);
  add("milkyWayIntensity", FieldType::Float, "Milky Way band intensity.", 0.f);
  add("nebulaIntensity", FieldType::Float, "Nebula intensity.", 0.f);
  add("nebulaColorA", FieldType::Color, "Nebula primary color.");
  add("nebulaColorB", FieldType::Color, "Nebula secondary color.");
  add("auroraIntensity", FieldType::Float, "Aurora intensity.", 0.f);
  add("auroraSpeed", FieldType::Float, "Aurora speed.", 0.18f);
  add("auroraHeight", FieldType::Float, "Aurora height.", 1.f);
  add("auroraFold", FieldType::Float, "Aurora fold.", 1.f);
  add("auroraColorA", FieldType::Color, "Aurora primary color.");
  add("auroraColorB", FieldType::Color, "Aurora secondary color.");
  add("lightningIntensity", FieldType::Float, "Lightning intensity.", 0.f);
  add("shootingStars", FieldType::Float, "Shooting stars frequency.", 0.f);
  // Secondary body
  add("body2Enabled", FieldType::Bool, "Enable second celestial body.", false);
  add("body2Azimuth", FieldType::Float, "Body2 azimuth.", -148.f);
  add("body2Elevation", FieldType::Float, "Body2 elevation.", 22.f);
  add("body2Size", FieldType::Float, "Body2 size.", 0.9f);
  add("body2Glow", FieldType::Float, "Body2 glow.", 0.8f);
  add("body2Crater", FieldType::Float, "Body2 crater detail.", 0.f);
  add("body2Ring", FieldType::Float, "Body2 ring factor.", 0.f);
  add("body2Color", FieldType::Color, "Body2 color.");
  // Fog
  add("fogColor", FieldType::Color, "Fog color.");
  add("fogDensity", FieldType::Float, "Exponential fog density.", 0.f);
  add("fogHeight", FieldType::Float, "Fog height falloff.", 25.f);
  add("fogStart", FieldType::Float, "Fog start distance.", 12.f);
  // Bloom & Tonemap
  add("bloom", FieldType::Bool, "Enable HDR bloom.", false);
  add("bloomThreshold", FieldType::Float, "Bloom luminance threshold.", 1.15f);
  add("bloomIntensity", FieldType::Float, "Bloom intensity.", 0.22f);
  add("bloomScatter", FieldType::Float, "Bloom scatter radius.", 0.72f);
  FieldDesc tm = mkField("toneMap", FieldType::Enum, "Tone mapping operator.");
  tm.enumValues = {{0, "ACES", "ACES"}, {1, "AgX", "AgX"},
                   {2, "Filmic", "Filmic"}, {3, "Reinhard", "Reinhard"},
                   {4, "Linear", "Linear"}};
  f.push_back(std::move(tm));
  // Color grading & post
  add("contrast", FieldType::Float, "Contrast.", 1.f);
  add("saturation", FieldType::Float, "Saturation.", 1.f);
  add("temperature", FieldType::Float, "Color temperature.", 0.f);
  add("tint", FieldType::Float, "Green/magenta tint.", 0.f);
  add("gamma", FieldType::Float, "Gamma.", 1.f);
  add("lift", FieldType::Color, "Shadow lift RGB.");
  add("gain", FieldType::Color, "Highlight gain RGB.");
  add("lensFlare", FieldType::Float, "Lens flare intensity.", 0.f);
  add("lensGhosts", FieldType::Float, "Lens flare ghost count factor.", 1.f);
  add("lensStreak", FieldType::Float, "Lens streak factor.", 1.f);
  add("motionBlur", FieldType::Float, "Motion blur amount.", 0.f);
  add("motionBlurMax", FieldType::Float, "Motion blur max velocity.", 0.04f);
  add("autoExposure", FieldType::Bool, "GPU log-luminance auto-exposure.", false);
  add("adaptKey", FieldType::Float, "Auto-exposure target key.", 0.18f);
  add("adaptMin", FieldType::Float, "Auto-exposure min multiplier.", 0.35f);
  add("adaptMax", FieldType::Float, "Auto-exposure max multiplier.", 2.8f);
  add("adaptSpeedUp", FieldType::Float, "Eye adaptation speed (bright).", 3.f);
  add("adaptSpeedDown", FieldType::Float, "Eye adaptation speed (dark).", 1.2f);
  add("godRays", FieldType::Float, "God rays intensity.", 0.f);
  add("godRaysDecay", FieldType::Float, "God rays decay.", 0.94f);
  add("vignette", FieldType::Float, "Vignette intensity.", 0.f);
  add("vignetteSoftness", FieldType::Float, "Vignette softness.", 1.f);
  add("vignetteColor", FieldType::Color, "Vignette color.");
  add("grain", FieldType::Float, "Film grain.", 0.f);
  add("chromaticAberration", FieldType::Float, "Chromatic aberration.", 0.f);
  add("sharpen", FieldType::Float, "Sharpen intensity.", 0.f);
  add("msaa4x", FieldType::Bool, "4x geometry and cutout multisampling.", true);
  add("fxaa", FieldType::Bool, "Anti-aliasing pass.", false);
  add("scanlines", FieldType::Float, "Scanlines overlay.", 0.f);
  add("dofFocus", FieldType::Float, "Depth-of-field focus distance.", 18.f);
  add("dofBlur", FieldType::Float, "Depth-of-field blur amount.", 0.f);
  add("shadowTint", FieldType::Color, "Split-toning shadow tint.");
  add("highlightTint", FieldType::Color, "Split-toning highlight tint.");
  add("splitBalance", FieldType::Float, "Split-toning balance.", 0.f);
  add("emissiveBoost", FieldType::Float, "Emissive multiplier.", 1.f);
  add("shadowCascades", FieldType::Int, "CSM shadow cascades (1..3).", int64_t(3));
  add("shadowResolution", FieldType::Int, "CSM shadow map resolution per cascade.", int64_t(1024));
  add("shadowSplitLambda", FieldType::Float, "CSM logarithmic/linear split blend (0..1).", 0.65f);
  add("iblIntensity", FieldType::Float, "Procedural IBL intensity (0 disables IBL).", 1.f);
  add("aoEnabled", FieldType::Bool, "Enable half-res GTAO contact darkening.", false);
  add("aoIntensity", FieldType::Float, "GTAO darkening strength.", 0.75f);
  add("aoRadius", FieldType::Float, "GTAO world-space sampling radius (m).", 0.6f);
  add("aoPower", FieldType::Float, "GTAO contrast curve exponent.", 1.25f);
  return f;
}

void registerBuiltinSystems(ReflectionRegistry &reg) {
  {
    SystemDesc s;
    s.name = "environment";
    s.category = "Graphics";
    s.description = "Sky, sun, clouds, wind, fog, lighting, tonemapping, bloom, post-processing, and presets.";
    s.fields = environmentFields();
    s.actions = {
        {"list_presets", "List built-in and user environment presets.", true, true, false, {}, "array"},
        {"apply_preset", "Apply named environment preset.", true, false, false,
         {mkField("name", FieldType::String, "Preset name.")}, "bool"},
        {"save_preset", "Save current environment as a user preset.", true, false, false,
         {mkField("name", FieldType::String, "Preset name.")}, "bool"},
    };
    s.unsupported = {"per_object_material_editing", "runtime_shader_compilation"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "physics";
    s.category = "Physics";
    s.description = "Jolt double-precision physics simulation queries and body controls.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"stats", "Get body, character, contact, and step counts.", false, true, false, {}, "object"},
        {"raycast", "Cast a ray [origin -> origin + delta].", false, true, false,
         {mkField("origin", FieldType::DVec3, "Ray origin."),
          mkField("delta", FieldType::Vec3, "Ray displacement vector."),
          mkField("ignoreGuid", FieldType::Entity, "Optional ignored entity GUID.")}, "object"},
        {"impulse", "Apply linear impulse to a dynamic body.", false, true, false,
         {mkField("entity", FieldType::Entity, "Target entity GUID."),
          mkField("vector", FieldType::Vec3, "Impulse vector.")}, "bool"},
        {"set_velocity", "Set linear velocity of a dynamic body.", false, true, false,
         {mkField("entity", FieldType::Entity, "Target entity GUID."),
          mkField("velocity", FieldType::Vec3, "Velocity vector.")}, "bool"},
        {"move_character", "Drive character virtual controller.", false, true, false,
         {mkField("entity", FieldType::Entity, "Target character GUID."),
          mkField("drive", FieldType::Vec3, "[right, jump, forward].")}, "bool"},
        {"contacts", "Query active contacts for an entity.", false, true, false,
         {mkField("entity", FieldType::Entity, "Target entity GUID.")}, "array"},
        {"set_player", "Switch active player CharacterVirtual controller.", false, true, false,
         {mkField("entity", FieldType::Entity, "Character GUID (empty to clear).")}, "bool"},
    };
    s.unsupported = {"runtime_gravity_override", "joint_constraints"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "nav";
    s.category = "Navigation";
    s.description = "Recast/Detour NavMesh building, pathfinding, dynamic obstacles, and crowd agents (alias: 'navigation').";
    s.editMode = false;
    s.playMode = true;
    s.fields = {
        mkField("built", FieldType::Bool, "Whether a NavMesh is currently built.", false, true, false, true),
        mkField("tiles", FieldType::Int, "Active NavMesh tile count.", int64_t(0), true, false, true),
        mkField("obstacles", FieldType::Int, "Dynamic obstacle count.", int64_t(0), true, false, true),
        mkField("agents", FieldType::Int, "Active crowd agent count.", int64_t(0), true, false, true),
        mkField("cellSize", FieldType::Float, "Voxel cell size (m).", 0.f, true, false, true),
        mkField("tileSizeCells", FieldType::Int, "Tile size in cells.", int64_t(0), true, false, true),
        mkField("origin", FieldType::DVec3, "NavMesh grid origin.", glm::dvec3{}, true, false, true),
    };
    s.actions = {
        {"stats", "Get NavMesh and crowd statistics.", false, true, false, {}, "object"},
        {"build", "Build NavMesh from static non-trigger colliders.", false, true, false,
         {mkField("radius", FieldType::Float, "Agent radius (m).", 0.35f),
          mkField("height", FieldType::Float, "Agent height (m).", 1.8f),
          mkField("climb", FieldType::Float, "Max step climb (m).", 0.4f),
          mkField("slope", FieldType::Float, "Max walkable slope (deg).", 45.f),
          mkField("cell", FieldType::Float, "Cell size (m).", 0.2f),
          mkField("tileSizeCells", FieldType::Int, "Tile size in cells.", int64_t(48))}, "object"},
        {"clear", "Clear built NavMesh.", false, true, false, {}, "bool"},
        {"find_path", "Find world-space polyline path between start and goal.", false, true, false,
         {mkField("start", FieldType::DVec3, "Start world position."),
          mkField("goal", FieldType::DVec3, "Goal world position.")}, "object"},
        {"add_obstacle_cylinder", "Add a dynamic cylindrical NavMesh obstacle.", false, true, false,
         {mkField("position", FieldType::DVec3, "Cylinder bottom center position."),
          mkField("radius", FieldType::Float, "Cylinder radius (m)."),
          mkField("height", FieldType::Float, "Cylinder height (m).")}, "object"},
        {"add_obstacle_box", "Add a dynamic oriented box NavMesh obstacle.", false, true, false,
         {mkField("position", FieldType::DVec3, "Box center position."),
          mkField("halfExtents", FieldType::Vec3, "Box half extents [x,y,z] (m)."),
          mkField("yaw", FieldType::Float, "Yaw rotation (deg).", 0.f)}, "object"},
        {"remove_obstacle", "Remove a dynamic obstacle by handle.", false, true, false,
         {mkField("handle", FieldType::Int, "Obstacle handle.")}, "object"},
        {"clear_obstacles", "Remove all dynamic obstacles.", false, true, false, {}, "bool"},
        {"flush_obstacles", "Apply pending obstacle updates to tile cache immediately.", false, true, false, {}, "bool"},
        {"add_agent", "Add a Detour crowd agent (at position or entity Transform).", false, true, false,
         {mkField("entity", FieldType::Entity, "Optional linked entity GUID/handle."),
          mkField("position", FieldType::DVec3, "Optional spawn position (uses entity Transform if omitted)."),
          mkField("maxSpeed", FieldType::Float, "Max speed (m/s).", 3.5f),
          mkField("maxAccel", FieldType::Float, "Max acceleration (m/s^2).", 8.f),
          mkField("radius", FieldType::Float, "Agent radius (m).", 0.35f),
          mkField("height", FieldType::Float, "Agent height (m).", 1.8f),
          mkField("avoidanceQuality", FieldType::Int, "Obstacle avoidance quality (0..3).", int64_t(2))}, "object"},
        {"remove_agent", "Remove crowd agent by ID.", false, true, false,
         {mkField("agentId", FieldType::Int, "Crowd agent ID.")}, "object"},
        {"set_agent_target", "Set navigation target position for a crowd agent.", false, true, false,
         {mkField("agentId", FieldType::Int, "Crowd agent ID."),
          mkField("target", FieldType::DVec3, "Target world position.")}, "object"},
        {"stop_agent", "Stop crowd agent movement.", false, true, false,
         {mkField("agentId", FieldType::Int, "Crowd agent ID.")}, "object"},
        {"agent_state", "Read active state, position, velocity, and target of a crowd agent.", false, true, false,
         {mkField("agentId", FieldType::Int, "Crowd agent ID.")}, "object"},
        {"clear_agents", "Remove all crowd agents.", false, true, false, {}, "bool"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "gi";
    s.category = "Rendering";
    s.description = "3D irradiance and sky-visibility probe volume baked from static Jolt geometry.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"stats", "Get baked GI probe volume statistics.", false, true, false, {}, "object"},
        {"bake", "Bake 3D sky-visibility + 1-bounce GI probe grid from static non-sensor colliders.", false, true, false,
         {mkField("cellSize", FieldType::Float, "Target cell size (m, 0.5..8.0).", 1.6f),
          mkField("raysPerProbe", FieldType::Int, "Fibonacci sphere rays per probe (16..128).", int64_t(32))}, "object"},
        {"clear", "Clear baked GI probe volume (restores fallback sky visibility = 1.0).", false, true, false, {}, "bool"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "world";
    s.category = "World";
    s.description = "World save/load slots and spatial chunk streaming control.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"save", "Queue/save world state to named slot.", false, true, false,
         {mkField("slot", FieldType::String, "Save slot name.")}, "object"},
        {"load", "Load world state from named slot.", false, true, false,
         {mkField("slot", FieldType::String, "Save slot name.")}, "object"},
        {"register_chunk", "Register a secondary .frproj world chunk for XZ radius streaming.", false, true, false,
         {mkField("path", FieldType::String, "Project-relative chunk .frproj path."),
          mkField("x", FieldType::Double, "Chunk center X (m)."),
          mkField("z", FieldType::Double, "Chunk center Z (m)."),
          mkField("loadRadius", FieldType::Double, "Load radius in XZ (m).", 100.0),
          mkField("unloadRadius", FieldType::Double, "Unload radius in XZ (m).", 130.0)}, "object"},
        {"unregister_chunk", "Unregister a streaming world chunk.", false, true, false,
         {mkField("path", FieldType::String, "Chunk path.")}, "object"},
        {"chunk_status", "Query loading status of a registered chunk.", false, true, false,
         {mkField("path", FieldType::String, "Chunk path.")}, "object"},
        {"set_stream_focus", "Set XZ streaming focus position or null to clear.", false, true, false,
         {mkField("position", FieldType::DVec3, "World position or null to reset.")}, "object"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "vehicle";
    s.category = "Physics";
    s.description = "Runtime vehicle telemetry, driving input, stunt mode, impulses, torque, and flip control.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"list", "List all active vehicle entities and summary telemetry.", false, true, false, {}, "array"},
        {"state", "Get detailed telemetry for a vehicle entity.", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle.")}, "object"},
        {"set_input", "Set throttle, steer, brake, and handBrake inputs.", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle."),
          mkField("throttle", FieldType::Float, "Throttle [-1..1].", 0.f),
          mkField("steer", FieldType::Float, "Steer [-1..1].", 0.f),
          mkField("brake", FieldType::Float, "Brake [0..1].", 0.f),
          mkField("handBrake", FieldType::Float, "Handbrake [0..1].", 0.f)}, "bool"},
        {"set_stunt", "Enable or disable stunt orientation mode.", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle."),
          mkField("enabled", FieldType::Bool, "Enable stunt mode."),
          mkField("maxPitchRollDeg", FieldType::Float, "Stabilization cone angle (deg).", 180.f)}, "bool"},
        {"impulse", "Apply world-space velocity impulse delta (m/s).", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle."),
          mkField("vector", FieldType::Vec3, "Linear velocity delta [x,y,z] (m/s).")}, "bool"},
        {"torque", "Apply local-space torque (N*m).", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle."),
          mkField("vector", FieldType::Vec3, "Local torque [pitch,yaw,roll] (N*m).")}, "bool"},
        {"flip", "Flip vehicle upright.", false, true, false,
         {mkField("entity", FieldType::Entity, "Vehicle entity GUID/handle.")}, "bool"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "ragdoll";
    s.category = "Physics";
    s.description = "Query and toggle articulated Jolt ragdoll simulation on skinned entities.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"get", "Check whether ragdoll is currently active on an entity.", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "object"},
        {"set", "Enable or disable ragdoll on an entity.", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle."),
          mkField("enabled", FieldType::Bool, "Enable ragdoll.")}, "object"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "camera";
    s.category = "Camera";
    s.description = "Play Mode camera extras: orthographic projection, DoF, autofocus, screen/world projections, and override release.";
    s.editMode = false;
    s.playMode = true;
    s.fields = {
        mkField("position", FieldType::DVec3, "Active camera world position.", glm::dvec3{}, true, false, true),
        mkField("fov", FieldType::Float, "Vertical FOV (deg).", 65.f, true, false, true),
        mkField("orthographic", FieldType::Bool, "Orthographic projection active.", false, true, false, true),
        mkField("orthoSize", FieldType::Float, "Orthographic half-height (m).", 10.f, true, false, true),
        mkField("dofFocus", FieldType::Float, "Depth-of-field focus distance (m).", 18.f, true, false, true),
        mkField("dofBlur", FieldType::Float, "Depth-of-field blur amount.", 0.f, true, false, true),
    };
    s.actions = {
        {"ortho", "Enable or disable orthographic projection.", false, true, false,
         {mkField("enabled", FieldType::Bool, "Enable orthographic projection."),
          mkField("size", FieldType::Float, "Orthographic half-height (m).", 10.f)}, "object"},
        {"dof", "Set or query Depth-of-Field focus distance and blur amount.", false, true, false,
         {mkField("focus", FieldType::Float, "Optional focus distance (m)."),
          mkField("blur", FieldType::Float, "Optional blur strength [0..10].")}, "object"},
        {"autofocus", "Configure raycast DoF autofocus.", false, true, false,
         {mkField("enabled", FieldType::Bool, "Optional enable flag."),
          mkField("maxDist", FieldType::Float, "Optional max ray distance (m)."),
          mkField("speed", FieldType::Float, "Optional focus blend speed.")}, "object"},
        {"world_to_screen", "Project world position to normalized [0..1] screen coordinates.", false, true, false,
         {mkField("position", FieldType::DVec3, "World position [x,y,z].")}, "object"},
        {"screen_to_world", "Unproject normalized [0..1] screen coordinates to ray (or point with depth).", false, true, false,
         {mkField("x", FieldType::Double, "Normalized X [0..1]."),
          mkField("y", FieldType::Double, "Normalized Y [0..1]."),
          mkField("depth", FieldType::Double, "Optional depth along view ray (m).")}, "object"},
        {"reset_override", "Release scripted camera override back to player camera.", false, true, false, {}, "object"},
    };
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "animation";
    s.category = "Animation";
    s.description = "Skeleton introspection, clips, playback, crossfade, Root Motion, IK, Foot Placement, Sockets, and LOD.";
    s.actions = {
        {"skeleton", "List skeleton bones and animation clips for an entity.", true, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID.")}, "object"},
        {"play", "Play clip with loop and crossfade.", true, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("clip", FieldType::String, "Clip name."),
          mkField("loop", FieldType::Bool, "Loop.", true),
          mkField("fade", FieldType::Float, "Crossfade seconds.", 0.15f)}, "bool"},
        {"stop", "Stop clip with optional fade out.", true, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("fade", FieldType::Float, "Fade seconds.", 0.15f)}, "bool"},
        {"seek", "Seek playback time (Root Motion teleport safe).", true, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("time", FieldType::Float, "Time in seconds.")}, "bool"},
        {"bone_transform", "Get world transform of a skeleton bone (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("bone", FieldType::String, "Bone name.")}, "object"},
        {"socket_transform", "Get post-IK world transform of a socket (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("socket", FieldType::String, "Socket name.")}, "object"},
        {"root_delta", "Read last Root Motion delta (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID.")}, "object"},
        {"auto_map", "Auto-map humanoid bones from skeleton rig.", true, true, true,
         {mkField("entity", FieldType::Entity, "Entity GUID."),
          mkField("overwrite", FieldType::Bool, "Overwrite existing.", false)}, "object"},
        {"morph_list", "List available morph target names and active weights (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "object"},
        {"set_morph", "Set or clear a morph target weight by 0-based index or name (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle."),
          mkField("target", FieldType::String, "Morph target index (0-based int) or name (string)."),
          mkField("weight", FieldType::Float, "Target weight or null to clear.")}, "object"},
        {"clear_morphs", "Clear all morph target weight overrides on an entity (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "bool"},
        {"bone_offset", "Set or update a procedural bone override (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle."),
          mkField("bone", FieldType::String, "Bone name."),
          mkField("position", FieldType::Vec3, "Optional translation offset/target [x,y,z]."),
          mkField("rotation", FieldType::Vec3, "Optional Euler XYZ degrees."),
          mkField("scale", FieldType::Vec3, "Optional scale [x,y,z]."),
          mkField("weight", FieldType::Float, "Optional blend weight [0..1]."),
          mkField("space", FieldType::String, "Optional space: 'local' or 'model'."),
          mkField("additive", FieldType::Bool, "Optional additive flag.")}, "object"},
        {"clear_bone_offsets", "Clear one or all procedural bone overrides (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle."),
          mkField("bone", FieldType::String, "Optional bone name to clear.")}, "bool"},
        {"deform_get", "Read ProceduralDeform and damped spring state (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "object"},
        {"deform_set", "Modify ProceduralDeform / DeformState fields (radians for angles, Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "object"},
        {"deform_clear", "Remove ProceduralDeform state from an entity (Play Mode).", false, true, false,
         {mkField("entity", FieldType::Entity, "Entity GUID/handle.")}, "bool"},
    };
    s.unsupported = {"blend_trees", "motion_matching"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "story";
    s.category = "Gameplay";
    s.description = "Story flags, saves, dialogue choices, subtitles, prompts, and cutscene camera control.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"all", "Read all story flags.", false, true, false, {}, "object"},
        {"get", "Read one story flag.", false, true, false,
         {mkField("key", FieldType::String, "Flag key.")}, "any"},
        {"set", "Set a story flag (bool/number/string).", false, true, false,
         {mkField("key", FieldType::String, "Flag key."),
          mkField("value", FieldType::String, "Value.")}, "bool"},
        {"delete", "Delete a story flag.", false, true, false,
         {mkField("key", FieldType::String, "Flag key.")}, "bool"},
        {"clear", "Clear all story flags.", false, true, false, {}, "bool"},
        {"save", "Save story.json atomically.", false, true, false, {}, "bool"},
        {"load", "Load story.json.", false, true, false, {}, "bool"},
        {"hud", "Read current HUD state (subtitle, prompt, choice, crosshair, texts, bars).", false, true, false, {}, "object"},
        {"select_choice", "Select active dialogue choice (1-based index).", false, true, false,
         {mkField("index", FieldType::Int, "1-based choice index.")}, "bool"},
        {"camera_set", "Override cutscene camera pose.", false, true, false,
         {mkField("position", FieldType::DVec3, "World position."),
          mkField("yaw", FieldType::Float, "Yaw deg."),
          mkField("pitch", FieldType::Float, "Pitch deg."),
          mkField("roll", FieldType::Float, "Roll deg.", 0.f)}, "bool"},
        {"camera_look_at", "Aim camera at a world point.", false, true, false,
         {mkField("target", FieldType::DVec3, "World target.")}, "bool"},
        {"camera_shake", "Trigger camera shake.", false, true, false,
         {mkField("intensity", FieldType::Float, "Shake intensity."),
          mkField("duration", FieldType::Float, "Seconds.", 0.3f)}, "bool"},
        {"camera_release", "Release camera back to player controller.", false, true, false, {}, "bool"},
        {"set_subtitle", "Set HUD subtitle.", false, true, false,
         {mkField("text", FieldType::String, "Subtitle text."),
          mkField("speaker", FieldType::String, "Speaker name.", std::string{}),
          mkField("duration", FieldType::Float, "Seconds.", 0.f)}, "bool"},
        {"set_prompt", "Set interaction prompt text.", false, true, false,
         {mkField("text", FieldType::String, "Prompt text.")}, "bool"},
    };
    s.unsupported = {"timeline_sequencer"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "ui";
    s.category = "UI";
    s.description = "Game UI widget tree, layouts, computed rects, themes, modals, and simulated widget interactions.";
    s.editMode = false;
    s.playMode = true;
    s.actions = {
        {"state", "Get UI viewport, theme, focus, blocksInput, and active modals.", false, true, false, {}, "object"},
        {"tree", "List all widgets with hierarchy, type, rect, visibility, and values.", false, true, false, {}, "array"},
        {"get", "Get full state and rect of one widget.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "object"},
        {"click", "Simulate clicking a button/checkbox/toggle widget by ID.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"set_value", "Set value of slider/checkbox/toggle/input/dropdown/list/tabs.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID."),
          mkField("value", FieldType::String, "New value.")}, "bool"},
        {"submit", "Submit text input widget.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID."),
          mkField("value", FieldType::String, "Text value.")}, "bool"},
        {"focus", "Focus a widget by ID.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"blur", "Clear UI focus.", false, true, false, {}, "bool"},
        {"show", "Show widget/modal.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"hide", "Hide widget/modal.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"close", "Close modal widget.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"stop_anim", "Stop animations on widget.", false, true, false,
         {mkField("id", FieldType::String, "Widget ID.")}, "bool"},
        {"switch_theme", "Switch active registered theme by name.", false, true, false,
         {mkField("name", FieldType::String, "Theme name.")}, "bool"},
    };
    s.unsupported = {"editor_time_ui_canvas_preview"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "audio";
    s.category = "Audio";
    s.description = "XAudio2 WAV/OGG/MP3 playback, 3D positional audio, and master volume control.";
    s.editMode = false;
    s.playMode = true;
    s.fields = {
        mkField("volume", FieldType::Float, "Master audio volume (0..1).", 1.f, false, false, true),
    };
    s.actions = {
        {"play", "Play project WAV/OGG/MP3 file.", false, true, false,
         {mkField("path", FieldType::Asset, "Project-relative WAV/OGG/MP3 path."),
          mkField("volume", FieldType::Float, "Volume 0..1.", 1.f),
          mkField("loop", FieldType::Bool, "Loop playback.", false)}, "int"},
        {"play_3d", "Play positional 3D WAV/OGG/MP3 sound.", false, true, false,
         {mkField("path", FieldType::Asset, "Project-relative WAV/OGG/MP3 path."),
          mkField("position", FieldType::DVec3, "World position."),
          mkField("volume", FieldType::Float, "Volume 0..1.", 1.f),
          mkField("maxDist", FieldType::Float, "Attenuation max distance.", 25.f),
          mkField("loop", FieldType::Bool, "Loop.", false)}, "int"},
        {"stop", "Stop active sound by handle.", false, true, false,
         {mkField("handle", FieldType::Int, "Sound handle.")}, "bool"},
        {"stop_all", "Stop all playing sounds.", false, true, false, {}, "bool"},
    };
    s.unsupported = {"audio_source_ecs_component", "reverb_zones", "ogg_mp3_streaming"};
    reg.registerSystem(std::move(s));
  }
  {
    SystemDesc s;
    s.name = "render";
    s.category = "Graphics";
    s.description = "Renderer settings, present mode, VSync, FPS limits, and VRAM statistics.";
    s.fields = {
        mkField("vsync", FieldType::Bool, "Editor/viewport VSync.", false),
        mkField("fpsLimit", FieldType::Int, "Focused FPS cap (0 = unlimited).", 60),
        mkField("bgFpsLimit", FieldType::Int, "Background FPS cap.", 30),
        mkField("presentMode", FieldType::String, "Active Vulkan present mode.", std::string{}, true),
        mkField("gpu", FieldType::String, "Active Vulkan GPU name.", std::string{}, true),
    };
    s.unsupported = {"custom_material_graph", "runtime_texture_painting"};
    reg.registerSystem(std::move(s));
  }
}

} // namespace

const std::vector<FieldDesc> &environmentFields() {
  static const std::vector<FieldDesc> fields = buildEnvironmentFields();
  return fields;
}

ReflectMap projectEnvToReflect(const Project &doc) {
  const auto &e = doc.env;
  return {
      {"preset", doc.preset},
      {"azimuth", double(doc.azimuth)},
      {"elevation", double(doc.elevation)},
      {"strength", double(doc.strength)},
      {"exposure", double(doc.exposure)},
      {"shadows", doc.shadows},
      {"runtimeGrid", doc.runtimeGrid},
      {"skyColor", ReflectValue::makeColor(e.skyColor)},
      {"zenithColor", ReflectValue::makeColor(e.zenithColor)},
      {"horizonColor", ReflectValue::makeColor(e.horizonColor)},
      {"sunColor", ReflectValue::makeColor(e.sunColor)},
      {"groundColor", ReflectValue::makeColor(e.groundColor)},
      {"groundStyle", ReflectValue::makeEnum(int64_t(e.groundStyle))},
      {"groundRoughness", double(e.groundRoughness)},
      {"groundWetness", double(e.groundWetness)},
      {"gridOpacity", double(e.gridOpacity)},
      {"cloudCoverage", double(e.cloudCoverage)},
      {"cloudSpeed", double(e.cloudSpeed)},
      {"cloudScale", double(e.cloudScale)},
      {"cloudAltitude", double(e.cloudAltitude)},
      {"cloudThickness", double(e.cloudThickness)},
      {"cloudWindAngle", double(e.cloudWindAngle)},
      {"cloudColor", ReflectValue::makeColor(e.cloudColor)},
      {"cloudGlow", double(e.cloudGlow)},
      {"sunSize", double(e.sunSize)},
      {"sunGlow", double(e.sunGlow)},
      {"horizonSharpness", double(e.horizonSharpness)},
      {"mountains", double(e.mountains)},
      {"mountainDetail", double(e.mountainDetail)},
      {"mountainColor", ReflectValue::makeColor(e.mountainColor)},
      {"skyAmbient", double(e.skyAmbient)},
      {"starsDensity", double(e.starsDensity)},
      {"starsBrightness", double(e.starsBrightness)},
      {"starsSize", double(e.starsSize)},
      {"starsTwinkle", double(e.starsTwinkle)},
      {"milkyWayIntensity", double(e.milkyWayIntensity)},
      {"nebulaIntensity", double(e.nebulaIntensity)},
      {"nebulaColorA", ReflectValue::makeColor(e.nebulaColorA)},
      {"nebulaColorB", ReflectValue::makeColor(e.nebulaColorB)},
      {"auroraIntensity", double(e.auroraIntensity)},
      {"auroraSpeed", double(e.auroraSpeed)},
      {"auroraHeight", double(e.auroraHeight)},
      {"auroraFold", double(e.auroraFold)},
      {"auroraColorA", ReflectValue::makeColor(e.auroraColorA)},
      {"auroraColorB", ReflectValue::makeColor(e.auroraColorB)},
      {"lightningIntensity", double(e.lightningIntensity)},
      {"shootingStars", double(e.shootingStars)},
      {"body2Enabled", e.body2Enabled},
      {"body2Azimuth", double(e.body2Azimuth)},
      {"body2Elevation", double(e.body2Elevation)},
      {"body2Size", double(e.body2Size)},
      {"body2Glow", double(e.body2Glow)},
      {"body2Crater", double(e.body2Crater)},
      {"body2Ring", double(e.body2Ring)},
      {"body2Color", ReflectValue::makeColor(e.body2Color)},
      {"fogColor", ReflectValue::makeColor(e.fogColor)},
      {"fogDensity", double(e.fogDensity)},
      {"fogHeight", double(e.fogHeight)},
      {"fogStart", double(e.fogStart)},
      {"bloom", e.bloom},
      {"bloomThreshold", double(e.bloomThreshold)},
      {"bloomIntensity", double(e.bloomIntensity)},
      {"bloomScatter", double(e.bloomScatter)},
      {"toneMap", ReflectValue::makeEnum(int64_t(e.toneMap))},
      {"contrast", double(e.contrast)},
      {"saturation", double(e.saturation)},
      {"temperature", double(e.temperature)},
      {"tint", double(e.tint)},
      {"gamma", double(e.gamma)},
      {"lift", ReflectValue::makeColor(e.lift)},
      {"gain", ReflectValue::makeColor(e.gain)},
      {"lensFlare", double(e.lensFlare)},
      {"lensGhosts", double(e.lensGhosts)},
      {"lensStreak", double(e.lensStreak)},
      {"motionBlur", double(e.motionBlur)},
      {"motionBlurMax", double(e.motionBlurMax)},
      {"autoExposure", e.autoExposure},
      {"adaptKey", double(e.adaptKey)},
      {"adaptMin", double(e.adaptMin)},
      {"adaptMax", double(e.adaptMax)},
      {"adaptSpeedUp", double(e.adaptSpeedUp)},
      {"adaptSpeedDown", double(e.adaptSpeedDown)},
      {"godRays", double(e.godRays)},
      {"godRaysDecay", double(e.godRaysDecay)},
      {"vignette", double(e.vignette)},
      {"vignetteSoftness", double(e.vignetteSoftness)},
      {"vignetteColor", ReflectValue::makeColor(e.vignetteColor)},
      {"grain", double(e.grain)},
      {"chromaticAberration", double(e.chromaticAberration)},
      {"sharpen", double(e.sharpen)},
      {"msaa4x", e.msaa4x},
      {"fxaa", e.fxaa},
      {"scanlines", double(e.scanlines)},
      {"dofFocus", double(e.dofFocus)},
      {"dofBlur", double(e.dofBlur)},
      {"shadowTint", ReflectValue::makeColor(e.shadowTint)},
      {"highlightTint", ReflectValue::makeColor(e.highlightTint)},
      {"splitBalance", double(e.splitBalance)},
      {"emissiveBoost", double(e.emissiveBoost)},
      {"shadowCascades", int64_t(e.shadowCascades)},
      {"shadowResolution", int64_t(e.shadowResolution)},
      {"shadowSplitLambda", double(e.shadowSplitLambda)},
      {"iblIntensity", double(e.iblIntensity)},
      {"aoEnabled", e.aoEnabled},
      {"aoIntensity", double(e.aoIntensity)},
      {"aoRadius", double(e.aoRadius)},
      {"aoPower", double(e.aoPower)},
  };
}

bool applyReflectToProjectEnv(Project &doc, const ReflectMap &props,
                              ReflectError &err) {
  auto &e = doc.env;
  for (const auto &[k, v] : props) {
    if (k == "preset") doc.preset = v.asString();
    else if (k == "azimuth") doc.azimuth = float(v.asDouble());
    else if (k == "elevation") doc.elevation = float(v.asDouble());
    else if (k == "strength") doc.strength = std::max(0.f, float(v.asDouble()));
    else if (k == "exposure") doc.exposure = std::clamp(float(v.asDouble()), 0.01f, 20.f);
    else if (k == "shadows") doc.shadows = v.asBool();
    else if (k == "runtimeGrid") doc.runtimeGrid = v.asBool();
    else if (k == "skyColor") e.skyColor = toVec3(v, e.skyColor);
    else if (k == "zenithColor") e.zenithColor = toVec3(v, e.zenithColor);
    else if (k == "horizonColor") e.horizonColor = toVec3(v, e.horizonColor);
    else if (k == "sunColor") e.sunColor = toVec3(v, e.sunColor);
    else if (k == "groundColor") e.groundColor = toVec3(v, e.groundColor);
    else if (k == "groundStyle") e.groundStyle = GroundStyle(std::clamp<int>(int(v.asInt()), 0, 4));
    else if (k == "groundRoughness") e.groundRoughness = float(v.asDouble());
    else if (k == "groundWetness") e.groundWetness = float(v.asDouble());
    else if (k == "gridOpacity") e.gridOpacity = float(v.asDouble());
    else if (k == "cloudCoverage") e.cloudCoverage = float(v.asDouble());
    else if (k == "cloudSpeed") e.cloudSpeed = float(v.asDouble());
    else if (k == "cloudScale") e.cloudScale = float(v.asDouble());
    else if (k == "cloudAltitude") e.cloudAltitude = float(v.asDouble());
    else if (k == "cloudThickness") e.cloudThickness = float(v.asDouble());
    else if (k == "cloudWindAngle") e.cloudWindAngle = float(v.asDouble());
    else if (k == "cloudColor") e.cloudColor = toVec3(v, e.cloudColor);
    else if (k == "cloudGlow") e.cloudGlow = float(v.asDouble());
    else if (k == "sunSize") e.sunSize = float(v.asDouble());
    else if (k == "sunGlow") e.sunGlow = float(v.asDouble());
    else if (k == "horizonSharpness") e.horizonSharpness = float(v.asDouble());
    else if (k == "mountains") e.mountains = float(v.asDouble());
    else if (k == "mountainDetail") e.mountainDetail = float(v.asDouble());
    else if (k == "mountainColor") e.mountainColor = toVec3(v, e.mountainColor);
    else if (k == "skyAmbient") e.skyAmbient = float(v.asDouble());
    else if (k == "starsDensity") e.starsDensity = float(v.asDouble());
    else if (k == "starsBrightness") e.starsBrightness = float(v.asDouble());
    else if (k == "starsSize") e.starsSize = float(v.asDouble());
    else if (k == "starsTwinkle") e.starsTwinkle = float(v.asDouble());
    else if (k == "milkyWayIntensity") e.milkyWayIntensity = float(v.asDouble());
    else if (k == "nebulaIntensity") e.nebulaIntensity = float(v.asDouble());
    else if (k == "nebulaColorA") e.nebulaColorA = toVec3(v, e.nebulaColorA);
    else if (k == "nebulaColorB") e.nebulaColorB = toVec3(v, e.nebulaColorB);
    else if (k == "auroraIntensity") e.auroraIntensity = float(v.asDouble());
    else if (k == "auroraSpeed") e.auroraSpeed = float(v.asDouble());
    else if (k == "auroraHeight") e.auroraHeight = float(v.asDouble());
    else if (k == "auroraFold") e.auroraFold = float(v.asDouble());
    else if (k == "auroraColorA") e.auroraColorA = toVec3(v, e.auroraColorA);
    else if (k == "auroraColorB") e.auroraColorB = toVec3(v, e.auroraColorB);
    else if (k == "lightningIntensity") e.lightningIntensity = float(v.asDouble());
    else if (k == "shootingStars") e.shootingStars = float(v.asDouble());
    else if (k == "body2Enabled") e.body2Enabled = v.asBool();
    else if (k == "body2Azimuth") e.body2Azimuth = float(v.asDouble());
    else if (k == "body2Elevation") e.body2Elevation = float(v.asDouble());
    else if (k == "body2Size") e.body2Size = float(v.asDouble());
    else if (k == "body2Glow") e.body2Glow = float(v.asDouble());
    else if (k == "body2Crater") e.body2Crater = float(v.asDouble());
    else if (k == "body2Ring") e.body2Ring = float(v.asDouble());
    else if (k == "body2Color") e.body2Color = toVec3(v, e.body2Color);
    else if (k == "fogColor") e.fogColor = toVec3(v, e.fogColor);
    else if (k == "fogDensity") e.fogDensity = float(v.asDouble());
    else if (k == "fogHeight") e.fogHeight = float(v.asDouble());
    else if (k == "fogStart") e.fogStart = float(v.asDouble());
    else if (k == "bloom") e.bloom = v.asBool();
    else if (k == "bloomThreshold") e.bloomThreshold = float(v.asDouble());
    else if (k == "bloomIntensity") e.bloomIntensity = float(v.asDouble());
    else if (k == "bloomScatter") e.bloomScatter = float(v.asDouble());
    else if (k == "toneMap") e.toneMap = ToneMap(std::clamp<int>(int(v.asInt()), 0, 4));
    else if (k == "contrast") e.contrast = float(v.asDouble());
    else if (k == "saturation") e.saturation = float(v.asDouble());
    else if (k == "temperature") e.temperature = float(v.asDouble());
    else if (k == "tint") e.tint = float(v.asDouble());
    else if (k == "gamma") e.gamma = float(v.asDouble());
    else if (k == "lift") e.lift = toVec3(v, e.lift);
    else if (k == "gain") e.gain = toVec3(v, e.gain);
    else if (k == "lensFlare") e.lensFlare = float(v.asDouble());
    else if (k == "lensGhosts") e.lensGhosts = float(v.asDouble());
    else if (k == "lensStreak") e.lensStreak = float(v.asDouble());
    else if (k == "motionBlur") e.motionBlur = float(v.asDouble());
    else if (k == "motionBlurMax") e.motionBlurMax = float(v.asDouble());
    else if (k == "autoExposure") e.autoExposure = v.asBool();
    else if (k == "adaptKey") e.adaptKey = float(v.asDouble());
    else if (k == "adaptMin") e.adaptMin = float(v.asDouble());
    else if (k == "adaptMax") e.adaptMax = float(v.asDouble());
    else if (k == "adaptSpeedUp") e.adaptSpeedUp = float(v.asDouble());
    else if (k == "adaptSpeedDown") e.adaptSpeedDown = float(v.asDouble());
    else if (k == "godRays") e.godRays = float(v.asDouble());
    else if (k == "godRaysDecay") e.godRaysDecay = float(v.asDouble());
    else if (k == "vignette") e.vignette = float(v.asDouble());
    else if (k == "vignetteSoftness") e.vignetteSoftness = float(v.asDouble());
    else if (k == "vignetteColor") e.vignetteColor = toVec3(v, e.vignetteColor);
    else if (k == "grain") e.grain = float(v.asDouble());
    else if (k == "chromaticAberration") e.chromaticAberration = float(v.asDouble());
    else if (k == "sharpen") e.sharpen = float(v.asDouble());
    else if (k == "msaa4x") e.msaa4x = v.asBool();
    else if (k == "fxaa") e.fxaa = v.asBool();
    else if (k == "scanlines") e.scanlines = float(v.asDouble());
    else if (k == "dofFocus") e.dofFocus = float(v.asDouble());
    else if (k == "dofBlur") e.dofBlur = float(v.asDouble());
    else if (k == "shadowTint") e.shadowTint = toVec3(v, e.shadowTint);
    else if (k == "highlightTint") e.highlightTint = toVec3(v, e.highlightTint);
    else if (k == "splitBalance") e.splitBalance = float(v.asDouble());
    else if (k == "emissiveBoost") e.emissiveBoost = float(v.asDouble());
    else if (k == "shadowCascades") e.shadowCascades = std::clamp<int>(int(v.asInt()), 1, 3);
    else if (k == "shadowResolution") e.shadowResolution = std::clamp<int>(int(v.asInt()), 256, 2048);
    else if (k == "shadowSplitLambda") e.shadowSplitLambda = std::clamp(float(v.asDouble()), 0.f, 1.f);
    else if (k == "iblIntensity") e.iblIntensity = std::max(0.f, float(v.asDouble()));
    else if (k == "aoEnabled") e.aoEnabled = v.asBool();
    else if (k == "aoIntensity") e.aoIntensity = std::clamp(float(v.asDouble()), 0.f, 2.f);
    else if (k == "aoRadius") e.aoRadius = std::clamp(float(v.asDouble()), 0.05f, 5.f);
    else if (k == "aoPower") e.aoPower = std::clamp(float(v.asDouble()), 0.25f, 4.f);
    else {
      err = {"unknown_field", "Unknown environment property: " + k, k};
      return false;
    }
  }
  return true;
}

Json serializeEnvironment(const Project &doc) {
  return reflectMapToJson(projectEnvToReflect(doc));
}

void registerBuiltinMetadata() {
  static bool initialized = false;
  if (initialized)
    return;
  initialized = true;
  auto &reg = ReflectionRegistry::instance();
  registerIdentity(reg);
  registerTransform(reg);
  registerAssetRef(reg);
  registerLight(reg);
  registerPhysicsBody(reg);
  registerCharacterController(reg);
  registerScript(reg);
  registerAnimator(reg);
  registerAnimationConfig(reg);
  registerSocketAttachment(reg);
  registerEngineExtensionComponents();
  registerBuiltinSystems(reg);
}

} // namespace fr::mcp
