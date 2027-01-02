#include "internal.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace fr {
namespace {

ScriptContext &vctx(lua_State *L) {
  return *static_cast<ScriptContext *>(lua_touserdata(L, lua_upvalueindex(1)));
}

entt::entity checkVehicleEntity(lua_State *L, int arg) {
  auto &c = vctx(L);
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

VehicleSimState &ensureVehState(entt::registry &reg) {
  return reg.ctx().contains<VehicleSimState>()
             ? reg.ctx().get<VehicleSimState>()
             : reg.ctx().emplace<VehicleSimState>();
}

void pushFieldNum(lua_State *L, const char *k, double v) {
  lua_pushnumber(L, v);
  lua_setfield(L, -2, k);
}

void pushFieldInt(lua_State *L, const char *k, lua_Integer v) {
  lua_pushinteger(L, v);
  lua_setfield(L, -2, k);
}

void pushFieldBool(lua_State *L, const char *k, bool v) {
  lua_pushboolean(L, v);
  lua_setfield(L, -2, k);
}

bool readVec3Field(lua_State *L, int tblIdx, const char *key, glm::vec3 &dst) {
  bool ok = false;
  lua_getfield(L, tblIdx, key);
  if (lua_istable(L, -1)) {
    lua_rawgeti(L, -1, 1);
    lua_rawgeti(L, -2, 2);
    lua_rawgeti(L, -3, 3);
    if (lua_isnumber(L, -3) && lua_isnumber(L, -2) && lua_isnumber(L, -1)) {
      glm::vec3 v{float(lua_tonumber(L, -3)), float(lua_tonumber(L, -2)),
                  float(lua_tonumber(L, -1))};
      if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
        dst = v;
        ok = true;
      }
    }
    lua_pop(L, 3);
  }
  lua_pop(L, 1);
  return ok;
}

bool readFloatField(lua_State *L, int tblIdx, const char *key, float &dst,
                    float lo, float hi) {
  bool ok = false;
  lua_getfield(L, tblIdx, key);
  if (lua_isnumber(L, -1)) {
    float v = float(lua_tonumber(L, -1));
    if (std::isfinite(v)) {
      dst = std::clamp(v, lo, hi);
      ok = true;
    }
  }
  lua_pop(L, 1);
  return ok;
}

bool readBoolField(lua_State *L, int tblIdx, const char *key, bool &dst) {
  bool ok = false;
  lua_getfield(L, tblIdx, key);
  if (lua_isboolean(L, -1)) {
    dst = lua_toboolean(L, -1) != 0;
    ok = true;
  }
  lua_pop(L, 1);
  return ok;
}

int vehicleSetInput(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  float throttle = float(luaL_checknumber(L, 2));
  float steer = float(luaL_checknumber(L, 3));
  float brake = float(luaL_optnumber(L, 4, 0.0));
  float handBrake = float(luaL_optnumber(L, 5, 0.0));
  if (!std::isfinite(throttle) || !std::isfinite(steer) ||
      !std::isfinite(brake) || !std::isfinite(handBrake))
    return luaL_error(L, "Expected finite vehicle input values");
  auto &vs = ensureVehState(reg);
  auto &in = vs.inputs[e];
  in.throttle = std::clamp(throttle, -1.f, 1.f);
  in.steer = std::clamp(steer, -1.f, 1.f);
  in.brake = std::clamp(brake, 0.f, 1.f);
  in.handBrake = std::clamp(handBrake, 0.f, 1.f);
  in.scripted = true;
  return 0;
}

int vehicleReleaseInput(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (auto *vs = reg.ctx().find<VehicleSimState>()) {
    auto it = vs->inputs.find(e);
    if (it != vs->inputs.end()) {
      it->second.scripted = false;
      it->second.throttle = 0.f;
      it->second.steer = 0.f;
      it->second.brake = 0.f;
      it->second.handBrake = 0.f;
    }
  }
  return 0;
}

int vehicleSetGear(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  int gear = int(luaL_checkinteger(L, 2));
  float clutch = float(luaL_optnumber(L, 3, 1.0));
  if (!std::isfinite(clutch))
    return luaL_error(L, "Expected finite clutch value");
  auto &vs = ensureVehState(reg);
  auto &in = vs.inputs[e];
  in.manualGear = std::clamp(gear, -1, 10);
  in.clutch = std::clamp(clutch, 0.f, 1.f);
  return 0;
}

int vehicleState(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e)) {
    lua_pushnil(L);
    return 1;
  }
  VehicleTelemetry tel{};
  if (const auto *vs = reg.ctx().find<VehicleSimState>()) {
    if (auto it = vs->telemetry.find(e); it != vs->telemetry.end())
      tel = it->second;
  }
  lua_newtable(L);
  pushFieldBool(L, "active", tel.active);
  pushFieldNum(L, "speed", tel.speed);
  pushFieldNum(L, "speed_kmh", tel.speedKmh);
  pushFieldNum(L, "forward_speed", tel.forwardSpeed);
  pushFieldNum(L, "rpm", tel.rpm);
  pushFieldInt(L, "gear", tel.gear);
  pushFieldInt(L, "grounded_wheels", tel.groundedWheels);
  pushFieldNum(L, "throttle", tel.throttle);
  pushFieldNum(L, "steer", tel.steer);
  pushFieldNum(L, "brake", tel.brake);
  pushFieldNum(L, "handbrake", tel.handBrake);
  pushFieldNum(L, "pitch", tel.pitch);
  pushFieldNum(L, "roll", tel.roll);
  pushFieldNum(L, "yaw", tel.yaw);
  pushFieldInt(L, "wheels_count", lua_Integer(tel.wheels.size()));
  return 1;
}

int vehicleWheel(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  lua_Integer idx1 = luaL_checkinteger(L, 2);
  const auto *vs = reg.ctx().find<VehicleSimState>();
  if (!vs) {
    lua_pushnil(L);
    return 1;
  }
  auto it = vs->telemetry.find(e);
  if (it == vs->telemetry.end() || idx1 < 1 ||
      size_t(idx1) > it->second.wheels.size()) {
    lua_pushnil(L);
    return 1;
  }
  const auto &w = it->second.wheels[size_t(idx1 - 1)];
  const glm::vec3 deg = glm::degrees(glm::eulerAngles(w.worldRotation));
  lua_newtable(L);
  pushFieldBool(L, "grounded", w.grounded);
  pushFieldNum(L, "suspension_length", w.suspensionLength);
  pushFieldNum(L, "compression", w.compression);
  pushFieldNum(L, "steer_angle", w.steerAngleDeg);
  pushFieldNum(L, "rotation_angle", w.rotationAngleDeg);
  pushFieldNum(L, "angular_velocity", w.angularVelocity);
  pushFieldNum(L, "longitudinal_slip", w.longitudinalSlip);
  pushFieldNum(L, "lateral_slip", w.lateralSlip);
  pushFieldNum(L, "x", w.worldPosition.x);
  pushFieldNum(L, "y", w.worldPosition.y);
  pushFieldNum(L, "z", w.worldPosition.z);
  pushFieldNum(L, "rx", deg.x);
  pushFieldNum(L, "ry", deg.y);
  pushFieldNum(L, "rz", deg.z);
  pushFieldNum(L, "contact_x", w.contactPosition.x);
  pushFieldNum(L, "contact_y", w.contactPosition.y);
  pushFieldNum(L, "contact_z", w.contactPosition.z);
  return 1;
}

int vehicleSetPlayer(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  auto *veh = reg.try_get<Vehicle>(e);
  if (!veh)
    return luaL_error(L, "Entity has no Vehicle component");
  bool enabled = lua_toboolean(L, 2) != 0;
  veh->playerControlled = enabled;
  if (!lua_isnoneornil(L, 3))
    veh->autoCamera = lua_toboolean(L, 3) != 0;
  if (enabled) {
    if (auto *vs = reg.ctx().find<VehicleSimState>()) {
      if (auto it = vs->inputs.find(e); it != vs->inputs.end())
        it->second.scripted = false;
    }
  }
  return 0;
}

int vehicleLoadJson(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  const char *raw = luaL_checkstring(L, 2);
  fs::path baseDir;
  if (reg.valid(c.id)) {
    if (auto *sc = reg.try_get<Script>(c.id); sc && !sc->path.empty())
      baseDir = sc->path.parent_path();
  }
  fs::path root = c.shared.projectRoot.empty() ? baseDir : c.shared.projectRoot;
  fs::path resolved = resolveProjectPath(root, baseDir, raw ? raw : "");
  if (resolved.empty()) {
    lua_pushboolean(L, 0);
    lua_pushstring(L, "Vehicle JSON not found (or outside project)");
    return 2;
  }
  auto &veh = reg.get_or_emplace<Vehicle>(e);
  std::string err;
  if (!loadVehicleFromJsonFile(resolved, veh, &err)) {
    lua_pushboolean(L, 0);
    lua_pushstring(L, err.empty() ? "Failed to parse vehicle JSON" : err.c_str());
    return 2;
  }
  ensureMotion(reg, e).rebuild = true;
  lua_pushboolean(L, 1);
  return 1;
}

int vehicleFlip(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  ensureVehState(reg).inputs[e].flipRequested = true;
  return 0;
}

int vehicleSetStunt(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  bool enabled = lua_toboolean(L, 2) != 0;
  float maxDeg = float(luaL_optnumber(L, 3, 180.0));
  if (!std::isfinite(maxDeg))
    return luaL_error(L, "Expected finite max pitch/roll angle");
  auto &in = ensureVehState(reg).inputs[e];
  in.stuntActive = enabled;
  in.stuntMaxPitchRollDeg = std::clamp(maxDeg, 7.f, 180.f);
  in.stuntDirty = true;
  return 0;
}

int vehicleImpulse(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  float x = float(luaL_checknumber(L, 2));
  float y = float(luaL_checknumber(L, 3));
  float z = float(luaL_checknumber(L, 4));
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
    return luaL_error(L, "Expected finite impulse values");
  auto &imp = ensureVehState(reg).inputs[e].pendingImpulse;
  imp += glm::vec3(x, y, z);
  const float len = glm::length(imp);
  if (len > 20.f)
    imp *= 20.f / len;
  return 0;
}

int vehicleTorque(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  float pitchNm = float(luaL_checknumber(L, 2));
  float yawNm = float(luaL_checknumber(L, 3));
  float rollNm = float(luaL_checknumber(L, 4));
  if (!std::isfinite(pitchNm) || !std::isfinite(yawNm) ||
      !std::isfinite(rollNm))
    return luaL_error(L, "Expected finite torque values");
  auto &tq = ensureVehState(reg).inputs[e].pendingTorque;
  tq = glm::clamp(tq + glm::vec3(pitchNm, yawNm, rollNm), glm::vec3(-5000.f),
                  glm::vec3(5000.f));
  return 0;
}

int vehicleAirSpin(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  if (!reg.all_of<Vehicle>(e))
    return luaL_error(L, "Entity has no Vehicle component");
  float pitchRate = float(luaL_checknumber(L, 2));
  float yawRate = float(luaL_checknumber(L, 3));
  float rollRate = float(luaL_checknumber(L, 4));
  if (!std::isfinite(pitchRate) || !std::isfinite(yawRate) ||
      !std::isfinite(rollRate))
    return luaL_error(L, "Expected finite air_spin rates");
  auto &in = ensureVehState(reg).inputs[e];
  in.airSpinDegPerSec = {std::clamp(pitchRate, -540.f, 540.f),
                         std::clamp(yawRate, -540.f, 540.f),
                         std::clamp(rollRate, -540.f, 540.f)};
  in.hasAirSpin = true;
  return 0;
}

int vehicleConfig(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  auto e = checkVehicleEntity(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  auto &veh = reg.get_or_emplace<Vehicle>(e);
  bool needRebuild = false;

  needRebuild |= readBoolField(L, 2, "enabled", veh.enabled);
  needRebuild |= readBoolField(L, 2, "automatic_transmission", veh.automaticTransmission);
  readBoolField(L, 2, "player_controlled", veh.playerControlled);
  readBoolField(L, 2, "auto_camera", veh.autoCamera);

  needRebuild |= readFloatField(L, 2, "mass", veh.mass, 1.f, 100000.f);
  needRebuild |= readFloatField(L, 2, "max_torque", veh.maxTorque, 1.f, 20000.f);
  needRebuild |= readFloatField(L, 2, "min_rpm", veh.minRpm, 100.f, 5000.f);
  needRebuild |= readFloatField(L, 2, "max_rpm", veh.maxRpm, 500.f, 25000.f);
  needRebuild |= readFloatField(L, 2, "shift_up_rpm", veh.shiftUpRpm, 300.f, 24000.f);
  needRebuild |= readFloatField(L, 2, "shift_down_rpm", veh.shiftDownRpm, 100.f, 20000.f);
  needRebuild |= readFloatField(L, 2, "differential_ratio", veh.differentialRatio, 0.1f, 25.f);
  needRebuild |= readFloatField(L, 2, "max_brake_torque", veh.maxBrakeTorque, 0.f, 50000.f);
  needRebuild |= readFloatField(L, 2, "max_handbrake_torque", veh.maxHandBrakeTorque, 0.f, 50000.f);
  needRebuild |= readFloatField(L, 2, "anti_roll", veh.antiRollStiffness, 0.f, 50000.f);
  needRebuild |= readFloatField(L, 2, "max_pitch_roll", veh.maxPitchRollAngle, 2.f, 180.f);
  needRebuild |= readFloatField(L, 2, "linear_damping", veh.linearDamping, 0.f, 10.f);
  needRebuild |= readFloatField(L, 2, "angular_damping", veh.angularDamping, 0.f, 10.f);
  readFloatField(L, 2, "steering_speed", veh.steeringSpeed, 0.5f, 40.f);
  readFloatField(L, 2, "steering_high_speed", veh.steeringHighSpeedFactor, 0.05f, 1.f);
  readFloatField(L, 2, "yaw_torque", veh.yawTorque, 0.f, 50000.f);
  readFloatField(L, 2, "camera_distance", veh.cameraDistance, 0.5f, 50.f);
  readFloatField(L, 2, "camera_height", veh.cameraHeight, 0.1f, 25.f);

  needRebuild |= readVec3Field(L, 2, "chassis_size", veh.chassisSize);
  needRebuild |= readVec3Field(L, 2, "chassis_offset", veh.chassisOffset);
  needRebuild |= readVec3Field(L, 2, "com_offset", veh.centerOfMassOffset);
  needRebuild |= readVec3Field(L, 2, "forward", veh.forward);

  // Optional gear_ratios = { 2.66, 1.78, ... }
  lua_getfield(L, 2, "gear_ratios");
  if (lua_istable(L, -1)) {
    std::vector<float> ratios;
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n && i <= 12; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isnumber(L, -1)) {
        float g = float(lua_tonumber(L, -1));
        if (std::isfinite(g) && g > 0.05f && g < 30.f)
          ratios.push_back(g);
      }
      lua_pop(L, 1);
    }
    if (!ratios.empty()) {
      veh.gearRatios = std::move(ratios);
      needRebuild = true;
    }
  }
  lua_pop(L, 1);

  // Optional reverse_gear_ratios = { -2.9 }
  lua_getfield(L, 2, "reverse_gear_ratios");
  if (lua_istable(L, -1)) {
    std::vector<float> ratios;
    lua_Integer n = luaL_len(L, -1);
    for (lua_Integer i = 1; i <= n && i <= 4; ++i) {
      lua_rawgeti(L, -1, i);
      if (lua_isnumber(L, -1)) {
        float g = float(lua_tonumber(L, -1));
        if (std::isfinite(g) && std::abs(g) > 0.05f && std::abs(g) < 30.f)
          ratios.push_back(-std::abs(g));
      }
      lua_pop(L, 1);
    }
    if (!ratios.empty()) {
      veh.reverseGearRatios = std::move(ratios);
      needRebuild = true;
    }
  }
  lua_pop(L, 1);

  // Optional wheels = { { position={x,y,z}, radius=..., width=..., ... }, ... }
  lua_getfield(L, 2, "wheels");
  if (lua_istable(L, -1)) {
    const int wArrIdx = lua_gettop(L);
    lua_Integer n = luaL_len(L, wArrIdx);
    std::vector<VehicleWheel> parsed;
    parsed.reserve(std::min<size_t>(size_t(std::max<lua_Integer>(0, n)), 16));
    for (lua_Integer i = 1; i <= n && parsed.size() < 16; ++i) {
      lua_rawgeti(L, wArrIdx, i);
      if (lua_istable(L, -1)) {
        const int wt = lua_gettop(L);
        VehicleWheel w{};
        readVec3Field(L, wt, "position", w.position);
        readVec3Field(L, wt, "pos", w.position);
        readFloatField(L, wt, "radius", w.radius, 0.03f, 5.f);
        readFloatField(L, wt, "width", w.width, 0.01f, 3.f);
        readFloatField(L, wt, "suspension_min", w.suspensionMin, 0.005f, 3.f);
        readFloatField(L, wt, "suspension_max", w.suspensionMax, 0.01f, 4.f);
        readFloatField(L, wt, "frequency", w.suspensionFrequency, 0.2f, 20.f);
        readFloatField(L, wt, "damping", w.suspensionDamping, 0.05f, 4.f);
        readFloatField(L, wt, "max_steer", w.maxSteerAngle, 0.f, 80.f);
        readBoolField(L, wt, "driven", w.driven);
        readBoolField(L, wt, "handbrake", w.handBrake);
        readFloatField(L, wt, "friction_long", w.frictionLongitudinal, 0.05f, 5.f);
        readFloatField(L, wt, "friction_lat", w.frictionLateral, 0.05f, 5.f);
        readVec3Field(L, wt, "visual_rotation", w.visualRotationOffset);
        lua_getfield(L, wt, "visual");
        if (lua_isstring(L, -1))
          w.visualEntity = lua_tostring(L, -1);
        lua_pop(L, 1);
        if (w.suspensionMax <= w.suspensionMin + 0.005f)
          w.suspensionMax = w.suspensionMin + 0.02f;
        parsed.push_back(std::move(w));
      }
      lua_pop(L, 1);
    }
    veh.wheels = std::move(parsed);
    needRebuild = true;
  }
  lua_pop(L, 1);

  if (veh.maxRpm <= veh.minRpm + 100.f)
    veh.maxRpm = veh.minRpm + 500.f;
  if (needRebuild)
    ensureMotion(reg, e).rebuild = true;
  return 0;
}

int vehicleList(lua_State *L) {
  auto &c = vctx(L);
  auto &reg = c.scene.entities;
  lua_newtable(L);
  int idx = 0;
  for (auto e : reg.view<Identity, Vehicle>(entt::exclude<PendingDestroy>)) {
    if (!reg.get<Identity>(e).enabled || !reg.get<Vehicle>(e).enabled)
      continue;
    lua_pushinteger(L, static_cast<lua_Integer>(entt::to_integral(e)));
    lua_rawseti(L, -2, ++idx);
  }
  return 1;
}

} // namespace

void bindVehicleApis(lua_State *L, ScriptContext &ctx) {
  luaL_Reg vehicleApi[] = {{"set_input", vehicleSetInput},
                           {"release_input", vehicleReleaseInput},
                           {"set_gear", vehicleSetGear},
                           {"state", vehicleState},
                           {"wheel", vehicleWheel},
                           {"set_player", vehicleSetPlayer},
                           {"load_json", vehicleLoadJson},
                           {"flip", vehicleFlip},
                           {"set_stunt", vehicleSetStunt},
                           {"impulse", vehicleImpulse},
                           {"torque", vehicleTorque},
                           {"air_spin", vehicleAirSpin},
                           {"config", vehicleConfig},
                           {"list", vehicleList},
                           {nullptr, nullptr}};
  lua_newtable(L);
  lua_pushlightuserdata(L, &ctx);
  luaL_setfuncs(L, vehicleApi, 1);
  lua_setglobal(L, "vehicle");
}

} // namespace fr
