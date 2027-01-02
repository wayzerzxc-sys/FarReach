#include <Game.hpp>
#include <Reflection.hpp>
#include <Vehicle.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool cond, const char *msg) {
  if (!cond)
    throw std::runtime_error(msg);
}

void testReflectionAndSerialization() {
  fr::registerEngineExtensionComponents();
  const auto *desc = fr::ReflectionRegistry::instance().findComponent("Vehicle");
  require(desc != nullptr, "Vehicle component not registered in ReflectionRegistry");

  fr::Object vehObj;
  vehObj.name = "CustomRig";
  vehObj.pos = {1.0, 2.0, 3.0};
  fr::Vehicle v;
  v.mass = 1320.f;
  v.maxTorque = 620.f;
  v.gearRatios = {3.1f, 2.0f, 1.3f, 0.9f};
  v.wheels[0].visualEntity = "Wheel_0";
  v.playerControlled = true;
  v.autoCamera = true;
  fr::writeVehicle(vehObj, v);

  fr::Vehicle restored{};
  require(fr::readVehicle(vehObj, restored), "readVehicle failed");
  require(std::abs(restored.mass - 1320.f) < 0.5f, "mass mismatch");
  require(restored.gearRatios.size() == 4, "gearRatios count mismatch");
  require(restored.wheels.size() == 4, "wheel count mismatch");
  require(restored.wheels[0].visualEntity == "Wheel_0", "visualEntity mismatch");
  require(restored.playerControlled && restored.autoCamera, "player/camera flags mismatch");

  namespace fs = std::filesystem;
  fs::path tmp = fs::temp_directory_path() / "farreach_vehicle_proj.frproj";
  fr::Project proj;
  proj.objects.push_back(vehObj);
  fr::writeProject(tmp, proj);
  fr::Project loaded = fr::readProject(tmp);
  std::error_code ec;
  fs::remove(tmp, ec);
  require(loaded.objects.size() == 1, "project round-trip object count mismatch");
  fr::Vehicle fromDisk{};
  require(fr::readVehicle(loaded.objects[0], fromDisk), "readVehicle after disk round-trip failed");
  require(fromDisk.wheels.size() == 4 && fromDisk.wheels[0].visualEntity == "Wheel_0",
          "wheel data lost during .frproj round-trip");

  std::puts("PASS: Vehicle ReflectionRegistry and .frproj serialization");
}

void testFourWheelDrivingAndVisualSync() {
  fr::Object ground;
  ground.name = "Road";
  ground.pos = {0.0, -0.5, 0.0};
  ground.body = fr::Body::Static;
  ground.size = {400.f, 1.f, 400.f};

  fr::Object car;
  car.name = "Car";
  car.pos = {0.0, 0.35, 0.0};
  fr::Vehicle veh;
  veh.wheels[0].visualEntity = "Wheel_0";
  fr::writeVehicle(car, veh);

  fr::Object wheel0;
  wheel0.name = "Wheel_0";
  wheel0.pos = {0.0, 5.0, 0.0};

  fr::Camera cam{};
  fr::Game game({ground, car, wheel0}, cam, [](std::string) {}, {}, false);
  auto cars = game.vehicleEntities();
  require(cars.size() == 1, "Expected 1 active vehicle entity");
  entt::entity carEnt = cars[0];
  entt::entity wheelEnt = game.findByGuid(wheel0.guid);
  require(wheelEnt != entt::null, "Wheel visual entity not found");

  fr::Actions idle{};
  for (int i = 0; i < 36; ++i)
    game.tickFixed(1.f / 60.f, idle);

  auto telSettled = game.vehicleTelemetry(carEnt);
  require(telSettled.active, "Vehicle telemetry not active");
  require(telSettled.groundedWheels == 4, "Expected all 4 wheels grounded on flat road");

  const double startZ = game.registry().get<fr::Transform>(carEnt).position.z;
  const glm::dvec3 wheelPosBefore = game.registry().get<fr::Transform>(wheelEnt).position;
  require(std::abs(wheelPosBefore.y - 5.0) > 2.0,
          "Visual wheel entity was not synced to vehicle wheel world position");

  game.setVehicleInput(carEnt, 1.0f, 0.0f, 0.0f, 0.0f);
  for (int i = 0; i < 120; ++i)
    game.tickFixed(1.f / 60.f, idle);

  auto telAccel = game.vehicleTelemetry(carEnt);
  const double accelZ = game.registry().get<fr::Transform>(carEnt).position.z;
  require(telAccel.forwardSpeed > 6.0f, "Vehicle did not accelerate forward");
  require(accelZ > startZ + 5.0, "Vehicle did not travel along +Z");
  require(telAccel.gear >= 1, "Automatic transmission did not engage forward gear");
  require(telAccel.rpm > 1000.f, "Engine RPM did not rise");
  require(telAccel.wheels.size() == 4 && telAccel.wheels[0].angularVelocity > 5.f,
          "Wheels did not spin while accelerating");

  const glm::dvec3 wheelPosAfter = game.registry().get<fr::Transform>(wheelEnt).position;
  require(wheelPosAfter.z > wheelPosBefore.z + 5.0,
          "Visual wheel entity did not follow vehicle");

  const double preSteerX = game.registry().get<fr::Transform>(carEnt).position.x;
  game.setVehicleInput(carEnt, 0.6f, 1.0f, 0.0f, 0.0f);
  for (int i = 0; i < 60; ++i)
    game.tickFixed(1.f / 60.f, idle);
  const double postSteerX = game.registry().get<fr::Transform>(carEnt).position.x;
  // Facing +Z in right-handed +Y-up space: right is -X.
  require(postSteerX < preSteerX - 1.0, "Vehicle steering (+1 = right) did not turn right (-X)");

  const float preBrakeSpeed = game.vehicleTelemetry(carEnt).speed;
  game.setVehicleInput(carEnt, 0.0f, 0.0f, 1.0f, 0.5f);
  for (int i = 0; i < 90; ++i)
    game.tickFixed(1.f / 60.f, idle);
  const float postBrakeSpeed = game.vehicleTelemetry(carEnt).speed;
  require(postBrakeSpeed < preBrakeSpeed * 0.35f, "Vehicle braking did not decelerate");

  game.flipVehicle(carEnt);
  game.tickFixed(1.f / 60.f, idle);
  require(std::isfinite(game.registry().get<fr::Transform>(carEnt).position.y),
          "Flip produced non-finite position");

  std::puts("PASS: 4-wheel Jolt vehicle settle, accelerate, steer, brake, wheel sync, flip");
}

void testLuaBicycleAndJsonGyroscooter() {
  namespace fs = std::filesystem;
  fs::path tempDir = fs::temp_directory_path() / "farreach_vehicle_lua_test";
  std::error_code ec;
  fs::remove_all(tempDir, ec);
  fs::create_directories(tempDir);

  // 1) A 2-wheel side-by-side gyroscooter defined purely in JSON!
  fs::path gyroJson = tempDir / "gyroscooter.json";
  {
    std::ofstream out(gyroJson);
    out << R"JSON({
      "mass": 18.0,
      "chassis_size": [0.60, 0.14, 0.24],
      "chassis_offset": [0.0, 0.14, 0.0],
      "com_offset": [0.0, -0.05, 0.0],
      "max_pitch_roll": 12.0,
      "max_torque": 12.0,
      "min_rpm": 300.0,
      "max_rpm": 3200.0,
      "shift_up_rpm": 2800.0,
      "shift_down_rpm": 800.0,
      "differential_ratio": 1.6,
      "gear_ratios": [1.4],
      "reverse_gear_ratios": [-1.4],
      "max_brake_torque": 120.0,
      "anti_roll": 0.0,
      "yaw_torque": 4.0,
      "wheels": [
        { "position": [ 0.28, 0.12, 0.0], "radius": 0.11, "width": 0.07, "suspension_min": 0.01, "suspension_max": 0.04, "frequency": 4.0, "damping": 0.85, "max_steer": 0.0, "driven": true, "handbrake": true, "friction_lat": 0.6 },
        { "position": [-0.28, 0.12, 0.0], "radius": 0.11, "width": 0.07, "suspension_min": 0.01, "suspension_max": 0.04, "frequency": 4.0, "damping": 0.85, "max_steer": 0.0, "driven": true, "handbrake": true, "friction_lat": 0.6 }
      ]
    })JSON";
  }

  // 2) Lua script configures a 2-wheel bicycle inline AND loads the gyroscooter from JSON!
  fs::path scriptPath = tempDir / "vehicles_test.lua";
  {
    std::ofstream out(scriptPath);
    out << R"LUA(
function start()
  local bike = world.find("Bike")
  local gyro = world.find("Gyro")

  -- Inline 2-wheel bicycle configured purely from Lua (no hardcoded presets)
  vehicle.config(bike, {
    mass = 85.0,
    chassis_size = {0.38, 0.75, 1.55},
    chassis_offset = {0.0, 0.65, 0.0},
    com_offset = {0.0, -0.25, 0.0},
    max_pitch_roll = 16.0,
    max_torque = 110.0,
    min_rpm = 600.0,
    max_rpm = 5500.0,
    differential_ratio = 2.8,
    gear_ratios = {2.5, 1.6, 1.1},
    max_brake_torque = 400.0,
    anti_roll = 0.0,
    wheels = {
      { position = {0.0, 0.42,  0.65}, radius = 0.34, width = 0.07, suspension_min = 0.05, suspension_max = 0.16, frequency = 3.0, damping = 0.75, max_steer = 38.0, driven = false, handbrake = false },
      { position = {0.0, 0.42, -0.65}, radius = 0.34, width = 0.07, suspension_min = 0.05, suspension_max = 0.16, frequency = 3.0, damping = 0.75, max_steer = 0.0,  driven = true,  handbrake = true }
    }
  })

  -- Load gyroscooter from project JSON via Lua
  local ok, err = vehicle.load_json(gyro, "gyroscooter.json")
  state.gyro_loaded = ok
  state.gyro_err = err or ""

  vehicle.set_input(bike, 1.0, 0.0, 0.0, 0.0)
  vehicle.set_input(gyro, 1.0, 0.5, 0.0, 0.0)
  state.started = true
end

function fixed_update(dt)
  local bike = world.find("Bike")
  local gyro = world.find("Gyro")
  local bs = vehicle.state(bike)
  local gs = vehicle.state(gyro)
  if bs then
    state.bike_wheels = bs.wheels_count
    state.bike_speed = bs.forward_speed
    state.bike_grounded = bs.grounded_wheels
  end
  if gs then
    state.gyro_wheels = gs.wheels_count
    state.gyro_speed = gs.speed
    state.gyro_grounded = gs.grounded_wheels
  end
  local bw = vehicle.wheel(bike, 2)
  if bw then
    state.bike_rear_omega = bw.angular_velocity
  end
end
)LUA";
  }

  fr::Object ground;
  ground.name = "Ground";
  ground.pos = {0.0, -0.5, 0.0};
  ground.body = fr::Body::Static;
  ground.size = {300.f, 1.f, 300.f};

  fr::Object bike;
  bike.name = "Bike";
  bike.pos = {-4.0, 0.20, 0.0};
  bike.script = scriptPath;

  fr::Object gyro;
  gyro.name = "Gyro";
  gyro.pos = {4.0, 0.15, 0.0};

  std::string errors;
  fr::Camera cam{};
  {
    fr::Game game({ground, bike, gyro}, cam, [&](std::string msg) { errors += msg + "\n"; },
                  tempDir, false, tempDir);
    entt::entity bikeEnt = game.findByGuid(bike.guid);
    entt::entity gyroEnt = game.findByGuid(gyro.guid);
    fr::Actions idle{};
    for (int i = 0; i < 120; ++i)
      game.tickFixed(1.f / 60.f, idle);

    fr::ReflectMap st;
    require(game.readScriptState(bikeEnt, st), "Failed to read Lua script state");
    require(st["started"].asBool(false), "Lua start() did not run");
    require(st["gyro_loaded"].asBool(false), "vehicle.load_json(gyroscooter.json) failed");
    require(st["bike_wheels"].asInt(0) == 2, "Bicycle should have 2 wheels");
    require(st["bike_grounded"].asInt(0) == 2, "Bicycle 2 wheels should be grounded");
    require(st["bike_speed"].asDouble(0.0) > 4.0, "Bicycle did not accelerate");
    require(st["bike_rear_omega"].asDouble(0.0) > 5.0, "Bicycle rear wheel did not spin");

    require(st["gyro_wheels"].asInt(0) == 2, "Gyroscooter should have 2 wheels");
    require(st["gyro_grounded"].asInt(0) == 2, "Gyroscooter 2 wheels should be grounded");
    require(st["gyro_speed"].asDouble(0.0) > 1.0, "Gyroscooter did not move");
    const float gyroYaw = std::abs(game.registry().get<fr::Transform>(gyroEnt).angles.y);
    require(gyroYaw > 5.f, "Gyroscooter yawTorque did not turn it");
    require(errors.empty(), ("Unexpected Lua errors: " + errors).c_str());
  }

  // Test built-in WASD player control + auto chase camera
  {
    fr::Object vehObj;
    vehObj.name = "PlayerVeh";
    vehObj.pos = {0.0, 0.35, 0.0};
    fr::Vehicle pv;
    pv.playerControlled = true;
    pv.autoCamera = true;
    fr::writeVehicle(vehObj, pv);
    fr::Game game({ground, vehObj}, cam, [](std::string) {}, {}, false);
    entt::entity vEnt = game.vehicleEntities()[0];
    fr::Actions drive{};
    drive.move = {0.f, 1.f};
    for (int i = 0; i < 90; ++i)
      game.tick(1.f / 60.f, drive);
    require(game.vehicleTelemetry(vEnt).forwardSpeed > 4.0f,
            "Player WASD vehicle control did not accelerate");
    require(game.camera().position.z < game.registry().get<fr::Transform>(vEnt).position.z,
            "Auto chase camera did not follow behind +Z vehicle");
  }

  fs::remove_all(tempDir, ec);
  std::puts("PASS: Lua 2-wheel bicycle, JSON 2-wheel gyroscooter, WASD & chase camera");
}

void testInlineTwoWheelStabilityAndSteering() {
  auto makeScooter = []() {
    fr::Vehicle v;
    v.chassisSize = {0.22f, 0.08f, 0.80f};
    v.chassisOffset = {0.f, 0.10f, 0.f};
    v.centerOfMassOffset = {0.f, -0.05f, 0.f};
    v.mass = 76.f;
    v.maxPitchRollAngle = 5.f;
    v.maxTorque = 23.f;
    v.minRpm = 300.f;
    v.maxRpm = 5000.f;
    v.shiftUpRpm = 4200.f;
    v.shiftDownRpm = 1200.f;
    v.differentialRatio = 1.8f;
    v.gearRatios = {2.0f, 1.3f};
    v.reverseGearRatios = {-2.0f};
    v.maxBrakeTorque = 80.f;
    v.maxHandBrakeTorque = 560.f;
    v.antiRollStiffness = 0.f;
    v.steeringSpeed = 4.0f;
    v.steeringHighSpeedFactor = 0.45f;
    v.linearDamping = 0.22f;
    v.angularDamping = 4.0f;
    fr::VehicleWheel wf{};
    wf.position = {0.f, 0.150f, 0.38f};
    wf.radius = 0.125f;
    wf.width = 0.06f;
    wf.suspensionMin = 0.012f;
    wf.suspensionMax = 0.042f;
    wf.suspensionFrequency = 4.3f;
    wf.suspensionDamping = 0.92f;
    wf.maxSteerAngle = 28.f;
    wf.driven = false;
    wf.handBrake = false;
    wf.frictionLongitudinal = 1.35f;
    wf.frictionLateral = 1.45f;
    fr::VehicleWheel wr = wf;
    wr.position = {0.f, 0.150f, -0.37f};
    wr.maxSteerAngle = 0.f;
    wr.driven = true;
    wr.handBrake = true;
    v.wheels = {wf, wr};
    return v;
  };
  auto makeBicycle = []() {
    fr::Vehicle v;
    v.chassisSize = {0.30f, 0.24f, 1.15f};
    v.chassisOffset = {0.f, 0.24f, 0.f};
    v.centerOfMassOffset = {0.f, -0.10f, 0.f};
    v.mass = 84.f;
    v.maxPitchRollAngle = 7.f;
    v.maxTorque = 36.f;
    v.minRpm = 500.f;
    v.maxRpm = 5600.f;
    v.shiftUpRpm = 4600.f;
    v.shiftDownRpm = 1600.f;
    v.differentialRatio = 2.4f;
    v.gearRatios = {2.5f, 1.65f, 1.15f};
    v.reverseGearRatios = {-2.2f};
    v.maxBrakeTorque = 160.f;
    v.maxHandBrakeTorque = 850.f;
    v.antiRollStiffness = 0.f;
    v.steeringSpeed = 4.0f;
    v.steeringHighSpeedFactor = 0.42f;
    v.linearDamping = 0.14f;
    v.angularDamping = 3.5f;
    fr::VehicleWheel wf{};
    wf.position = {0.f, 0.39f, 0.53f};
    wf.radius = 0.34f;
    wf.width = 0.06f;
    wf.suspensionMin = 0.03f;
    wf.suspensionMax = 0.08f;
    wf.suspensionFrequency = 3.6f;
    wf.suspensionDamping = 0.92f;
    wf.maxSteerAngle = 31.f;
    wf.driven = false;
    wf.handBrake = false;
    wf.frictionLongitudinal = 1.35f;
    wf.frictionLateral = 1.50f;
    fr::VehicleWheel wr = wf;
    wr.position = {0.f, 0.39f, -0.51f};
    wr.maxSteerAngle = 0.f;
    wr.driven = true;
    wr.handBrake = true;
    v.wheels = {wf, wr};
    return v;
  };
  auto makeGyro = []() {
    fr::Vehicle v;
    v.chassisSize = {0.54f, 0.07f, 0.20f};
    v.chassisOffset = {0.f, 0.095f, 0.f};
    v.centerOfMassOffset = {0.f, -0.04f, 0.f};
    v.mass = 68.f;
    v.maxPitchRollAngle = 2.5f;
    v.maxTorque = 22.f;
    v.minRpm = 300.f;
    v.maxRpm = 4500.f;
    v.shiftUpRpm = 3900.f;
    v.shiftDownRpm = 800.f;
    v.differentialRatio = 1.6f;
    v.gearRatios = {1.5f};
    v.reverseGearRatios = {-1.5f};
    v.maxBrakeTorque = 46.f;
    v.maxHandBrakeTorque = 480.f;
    v.antiRollStiffness = 0.f;
    v.steeringSpeed = 6.0f;
    v.steeringHighSpeedFactor = 0.85f;
    v.yawTorque = 31.f;
    v.linearDamping = 0.35f;
    v.angularDamping = 6.0f;
    fr::VehicleWheel wl{};
    wl.position = {0.285f, 0.132f, 0.f};
    wl.radius = 0.110f;
    wl.width = 0.068f;
    wl.suspensionMin = 0.012f;
    wl.suspensionMax = 0.034f;
    wl.suspensionFrequency = 4.8f;
    wl.suspensionDamping = 0.98f;
    wl.maxSteerAngle = 0.f;
    wl.driven = true;
    wl.handBrake = true;
    wl.frictionLongitudinal = 1.35f;
    wl.frictionLateral = 1.1f;
    fr::VehicleWheel wr = wl;
    wr.position.x = -0.285f;
    v.wheels = {wl, wr};
    return v;
  };

  auto verify = [&](const char *label, const fr::Vehicle &v, bool expectLeanIn,
                    bool expectFlatPitch) {
    fr::Object ground;
    ground.name = "Road";
    ground.pos = {0.0, -0.5, 0.0};
    ground.body = fr::Body::Static;
    ground.size = {400.f, 1.f, 400.f};

    fr::Object obj;
    obj.name = label;
    obj.pos = {0.0, 0.05, 0.0};
    fr::writeVehicle(obj, v);

    fr::Camera cam{};
    fr::Game game({ground, obj}, cam, [](std::string) {}, {}, false);
    entt::entity e = game.vehicleEntities()[0];
    fr::Actions idle{};
    for (int i = 0; i < 30; ++i)
      game.tickFixed(1.f / 60.f, idle);

    game.setVehicleInput(e, 0.78f, 0.0f, 0.0f, 0.0f);
    float maxAbsRoll = 0.f, maxAbsPitch = 0.f, prevRoll = 0.f, maxRollStep = 0.f;
    int signFlips = 0;
    for (int i = 0; i < 120; ++i) {
      game.tickFixed(1.f / 60.f, idle);
      const auto &tr = game.registry().get<fr::Transform>(e);
      glm::quat q(glm::radians(tr.angles));
      glm::vec3 up = q * glm::vec3(0.f, 1.f, 0.f);
      glm::vec3 fwd = q * glm::vec3(0.f, 0.f, 1.f);
      glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.f, 1.f, 0.f)));
      float rollDeg = glm::degrees(std::asin(std::clamp(glm::dot(up, right), -1.f, 1.f)));
      float pitchDeg = glm::degrees(std::asin(std::clamp(glm::dot(fwd, glm::vec3(0.f, 1.f, 0.f)), -1.f, 1.f)));
      maxAbsRoll = std::max(maxAbsRoll, std::abs(rollDeg));
      maxAbsPitch = std::max(maxAbsPitch, std::abs(pitchDeg));
      if (i > 0) {
        maxRollStep = std::max(maxRollStep, std::abs(rollDeg - prevRoll));
        if (rollDeg * prevRoll < -0.05f)
          signFlips++;
      }
      prevRoll = rollDeg;
    }
    require(maxAbsRoll < 0.5f && maxRollStep < 0.25f && signFlips == 0,
            "Straight-line roll chatter detected on narrow/single-axle vehicle");
    if (expectFlatPitch)
      require(maxAbsPitch < 1.0f, "Single-axle vehicle pitch did not stabilize");

    const double preX = game.registry().get<fr::Transform>(e).position.x;
    game.setVehicleInput(e, 0.65f, 1.0f, 0.0f, 0.0f);
    float turnMaxRollStep = 0.f, lastRollDeg = 0.f;
    int turnFlips = 0;
    for (int i = 0; i < 90; ++i) {
      game.tickFixed(1.f / 60.f, idle);
      const auto &tr = game.registry().get<fr::Transform>(e);
      glm::quat q(glm::radians(tr.angles));
      glm::vec3 up = q * glm::vec3(0.f, 1.f, 0.f);
      glm::vec3 fwd = q * glm::vec3(0.f, 0.f, 1.f);
      glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.f, 1.f, 0.f)));
      float rollDeg = glm::degrees(std::asin(std::clamp(glm::dot(up, right), -1.f, 1.f)));
      if (i > 0) {
        turnMaxRollStep = std::max(turnMaxRollStep, std::abs(rollDeg - prevRoll));
        if (rollDeg * prevRoll < -0.05f)
          turnFlips++;
      }
      prevRoll = rollDeg;
      lastRollDeg = rollDeg;
    }
    const double postX = game.registry().get<fr::Transform>(e).position.x;
    require(postX < preX - 1.5, "Steer +1 (right) did not turn vehicle toward -X");
    require(turnMaxRollStep < 0.8f && turnFlips == 0,
            "Turn roll jitter detected on narrow/single-axle vehicle");
    if (expectLeanIn)
      require(lastRollDeg > 1.5f,
              "Inline 2-wheeler did not lean INTO the right turn (leaned outward!)");
  };

  verify("Scooter", makeScooter(), true, false);
  verify("Bicycle", makeBicycle(), true, false);
  verify("Gyro", makeGyro(), false, true);
  std::puts("PASS: Inline 2-wheelers & single-axle balance, lean-in, and steering sign");
}

void testVehicleStuntHooksAndPitchSign() {
  fr::Object ground;
  ground.name = "Road";
  ground.pos = {0.0, -0.5, 0.0};
  ground.body = fr::Body::Static;
  ground.size = {400.f, 1.f, 400.f};

  fr::Vehicle v;
  v.chassisSize = {0.30f, 0.24f, 1.15f};
  v.chassisOffset = {0.f, 0.24f, 0.f};
  v.centerOfMassOffset = {0.f, -0.10f, 0.f};
  v.mass = 84.f;
  v.maxPitchRollAngle = 7.f;
  v.maxTorque = 36.f;
  v.minRpm = 500.f;
  v.maxRpm = 5600.f;
  v.differentialRatio = 2.4f;
  v.gearRatios = {2.5f, 1.65f, 1.15f};
  v.reverseGearRatios = {-2.2f};
  v.maxBrakeTorque = 160.f;
  v.maxHandBrakeTorque = 850.f;
  v.antiRollStiffness = 0.f;
  v.linearDamping = 0.14f;
  v.angularDamping = 3.5f;
  fr::VehicleWheel wf{};
  wf.position = {0.f, 0.39f, 0.53f};
  wf.radius = 0.34f;
  wf.width = 0.06f;
  wf.suspensionMin = 0.03f;
  wf.suspensionMax = 0.08f;
  wf.suspensionFrequency = 3.6f;
  wf.suspensionDamping = 0.92f;
  wf.maxSteerAngle = 31.f;
  wf.driven = false;
  wf.handBrake = false;
  fr::VehicleWheel wr = wf;
  wr.position = {0.f, 0.39f, -0.51f};
  wr.maxSteerAngle = 0.f;
  wr.driven = true;
  wr.handBrake = true;
  v.wheels = {wf, wr};

  fr::Object bike;
  bike.name = "StuntBike";
  bike.pos = {0.0, 0.05, 0.0};
  fr::writeVehicle(bike, v);

  fr::Camera cam{};
  fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
  entt::entity e = game.vehicleEntities()[0];
  fr::Actions idle{};
  for (int i = 0; i < 30; ++i)
    game.tickFixed(1.f / 60.f, idle);

  auto tel0 = game.vehicleTelemetry(e);
  require(tel0.groundedWheels == 2, "Stunt bike should start grounded on 2 wheels");
  require(std::abs(tel0.pitch) < 5.f, "Stunt bike should start nearly level");

  // 1) Enable stunt mode (raise pitch/roll limit to 180 deg)
  game.setVehicleStunt(e, true, 180.f);
  // 2) Impulse launches cleanly off the ground
  game.applyVehicleImpulse(e, {0.f, 6.f, 0.f});
  for (int i = 0; i < 6; ++i)
    game.tickFixed(1.f / 60.f, idle);
  auto telAir = game.vehicleTelemetry(e);
  require(telAir.groundedWheels == 0, "Impulse did not launch bike off the ground");
  require(game.velocity(e).y > 3.0f, "Vertical velocity after impulse should be > 3 m/s");

  // 3) Positive air_spin pitchRate must lift the NOSE UP (pitch > 15 deg, forward.y > 0.25)
  for (int i = 0; i < 15; ++i) {
    game.setVehicleAirSpin(e, 240.f, 0.f, 0.f);
    game.tickFixed(1.f / 60.f, idle);
  }
  auto telSpin = game.vehicleTelemetry(e);
  const auto &tr = game.registry().get<fr::Transform>(e);
  glm::quat q(glm::radians(tr.angles));
  glm::vec3 fwd = q * glm::vec3(0.f, 0.f, 1.f);
  require(telSpin.pitch > 15.f, "Positive pitchRate did not produce positive telemetry pitch (> 15 deg)");
  require(fwd.y > 0.25f, "Positive pitchRate did not lift nose UP (forward.y > 0.25)");

  // 4) Let the bike land and verify setVehicleStunt(false) restores the original limit
  game.setVehicleStunt(e, false);
  for (int i = 0; i < 150; ++i)
    game.tickFixed(1.f / 60.f, idle);
  auto telSettled = game.vehicleTelemetry(e);
  require(telSettled.groundedWheels == 2, "Stunt bike did not settle back on 2 wheels");
  require(std::abs(telSettled.pitch) < 10.f, "Restored pitch limit did not keep bike level");

  // Verify the restored hard cone actually clamps large pitch attempts when stunt is off
  game.applyVehicleImpulse(e, {0.f, 6.f, 0.f});
  for (int i = 0; i < 30; ++i) {
    game.setVehicleAirSpin(e, 300.f, 0.f, 0.f);
    game.tickFixed(1.f / 60.f, idle);
  }
  auto telClamped = game.vehicleTelemetry(e);
  require(telClamped.pitch < 28.f, "set_stunt(false) did not restore original pitch/roll limit");

  std::puts("PASS: Vehicle stunt mode, impulse launch, positive pitchRate=nose UP, limit restore");
}

void testVehicleTorquePhysics() {
  fr::Object ground;
  ground.name = "Road";
  ground.pos = {0.0, -0.5, 0.0};
  ground.body = fr::Body::Static;
  ground.size = {400.f, 1.f, 400.f};

  // Match Vetrodolsk_Test/Assets/bicycle.json (full frame height, angularDamping = 0.65)
  auto makeBike = []() {
    fr::Vehicle v;
    v.chassisSize = {0.46f, 0.72f, 1.08f};
    v.chassisOffset = {0.f, 0.62f, 0.02f};
    v.centerOfMassOffset = {0.f, -0.32f, 0.f};
    v.mass = 84.f;
    v.maxPitchRollAngle = 7.f;
    v.maxTorque = 36.f;
    v.minRpm = 500.f;
    v.maxRpm = 5600.f;
    v.shiftUpRpm = 4600.f;
    v.shiftDownRpm = 1600.f;
    v.differentialRatio = 2.4f;
    v.gearRatios = {2.5f, 1.65f, 1.15f};
    v.reverseGearRatios = {-2.2f};
    v.maxBrakeTorque = 160.f;
    v.maxHandBrakeTorque = 850.f;
    v.antiRollStiffness = 0.f;
    v.steeringSpeed = 4.0f;
    v.steeringHighSpeedFactor = 0.42f;
    v.linearDamping = 0.14f;
    v.angularDamping = 0.65f;
    fr::VehicleWheel wf{};
    wf.position = {0.f, 0.39f, 0.53f};
    wf.radius = 0.34f;
    wf.width = 0.06f;
    wf.suspensionMin = 0.03f;
    wf.suspensionMax = 0.08f;
    wf.suspensionFrequency = 3.6f;
    wf.suspensionDamping = 0.92f;
    wf.maxSteerAngle = 31.f;
    wf.driven = false;
    wf.handBrake = false;
    wf.frictionLongitudinal = 1.35f;
    wf.frictionLateral = 1.50f;
    fr::VehicleWheel wr = wf;
    wr.position = {0.f, 0.39f, -0.51f};
    wr.maxSteerAngle = 0.f;
    wr.driven = true;
    wr.handBrake = true;
    v.wheels = {wf, wr};
    return v;
  };

  auto unwrappedPitch = [](const fr::Game &game, entt::entity e) {
    const auto &tr = game.registry().get<fr::Transform>(e);
    glm::quat q(glm::radians(tr.angles));
    glm::vec3 fwd = q * glm::vec3(0.f, 0.f, 1.f);
    glm::vec3 up = q * glm::vec3(0.f, 1.f, 0.f);
    return glm::degrees(std::atan2(fwd.y, up.y));
  };

  auto spawnSettled = [&](fr::Game &game) -> entt::entity {
    entt::entity e = game.vehicleEntities()[0];
    fr::Actions idle{};
    for (int i = 0; i < 30; ++i)
      game.tickFixed(1.f / 60.f, idle);
    return e;
  };

  const float kWheelieTorque = 580.f;
  const float kAirFlipTorque = 125.f;
  fr::Actions idle{};
  fr::Camera cam{};

  // 1) Ground wheelie torque: smooth acceleration past 15 deg + trajectory readout
  {
    fr::Object bike;
    bike.name = "TorqueBike";
    bike.pos = {0.0, 0.05, 0.0};
    fr::writeVehicle(bike, makeBike());
    fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
    entt::entity e = spawnSettled(game);
    game.setVehicleStunt(e, true, 180.f);
    game.setVehicleInput(e, 0.5f, 0.f, 0.f, 0.f);

    std::printf("TorqueBike ground wheelie (%.0f N*m):\n", kWheelieTorque);
    float pitchAt01 = 0.f, pitchAt06 = 0.f, maxPitch = -180.f;
    bool frontLifted = false;
    for (int step = 0; step <= 36; ++step) {
      float p = unwrappedPitch(game, e);
      auto tel = game.vehicleTelemetry(e);
      if (step == 0 || step == 6 || step == 12 || step == 24 || step == 36) {
        std::printf("  t=%.2fs  pitch=%6.2f deg  frontGrounded=%d  rearGrounded=%d  fwdSpeed=%.2f m/s\n",
                    step / 60.f, p,
                    tel.wheels.size() > 0 && tel.wheels[0].grounded ? 1 : 0,
                    tel.wheels.size() > 1 && tel.wheels[1].grounded ? 1 : 0,
                    tel.forwardSpeed);
      }
      if (step == 6)
        pitchAt01 = p;
      if (step == 36)
        pitchAt06 = p;
      maxPitch = std::max(maxPitch, p);
      if (tel.wheels.size() > 0 && !tel.wheels[0].grounded && p > 10.f)
        frontLifted = true;
      if (step < 36) {
        game.addVehicleTorque(e, {kWheelieTorque, 0.f, 0.f});
        game.tickFixed(1.f / 60.f, idle);
      }
    }
    require(pitchAt01 < 18.f, "Ground wheelie snapped too fast at t=0.1s");
    require(pitchAt06 > 15.f, "Ground wheelie torque did not lift nose above 15 deg");
    require(frontLifted, "Front wheel did not leave ground under wheelie torque");

    // 2) Release torque while still under ~70 deg: gravity must pull front wheel down
    if (maxPitch < 70.f) {
      game.setVehicleInput(e, 0.f, 0.f, 0.f, 0.f);
      for (int i = 0; i < 120; ++i)
        game.tickFixed(1.f / 60.f, idle);
      float pAfter = unwrappedPitch(game, e);
      auto telAfter = game.vehicleTelemetry(e);
      std::printf("  after release (+2.0s): pitch=%.2f deg  groundedWheels=%d\n",
                  pAfter, telAfter.groundedWheels);
      require(std::abs(pAfter) < 10.f && telAfter.groundedWheels == 2,
              "Gravity did not pull bike back onto both wheels after releasing torque");
    }
  }

  // 3) Holding strong torque long enough on ground MUST genuinely loop out past 90 deg
  {
    fr::Object bike;
    bike.name = "LoopOutBike";
    bike.pos = {0.0, 0.05, 0.0};
    fr::writeVehicle(bike, makeBike());
    fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
    entt::entity e = spawnSettled(game);
    game.setVehicleStunt(e, true, 180.f);
    game.setVehicleInput(e, 0.5f, 0.f, 0.f, 0.f);

    float peak = 0.f;
    for (int step = 0; step < 90; ++step) {
      game.addVehicleTorque(e, {650.f, 0.f, 0.f});
      game.tickFixed(1.f / 60.f, idle);
      peak = std::max(peak, unwrappedPitch(game, e));
      if (peak > 95.f)
        break;
    }
    std::printf("TorqueBike loop-out peak pitch: %.2f deg\n", peak);
    require(peak > 90.f, "Holding wheelie torque did not loop out past 90 deg (artificial cap?)");
  }

  // 4) Mid-air angular momentum carry (zero SetAngularVelocity snapping!)
  {
    fr::Object bike;
    bike.name = "AirBike";
    bike.pos = {0.0, 0.05, 0.0};
    fr::writeVehicle(bike, makeBike());
    fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
    entt::entity e = spawnSettled(game);
    game.setVehicleStunt(e, true, 180.f);
    game.applyVehicleImpulse(e, {0.f, 8.5f, 0.f});
    for (int i = 0; i < 6; ++i)
      game.tickFixed(1.f / 60.f, idle);

    for (int i = 0; i < 12; ++i) {
      game.addVehicleTorque(e, {kAirFlipTorque, 0.f, 0.f});
      game.tickFixed(1.f / 60.f, idle);
    }
    const float pitchRelease = unwrappedPitch(game, e);
    for (int i = 0; i < 18; ++i)
      game.tickFixed(1.f / 60.f, idle);
    const float pitchCarry = unwrappedPitch(game, e);
    std::printf("TorqueBike air flip (%.0f N*m): release=%.2f deg  after 0.30s coast=%.2f deg\n",
                kAirFlipTorque, pitchRelease, pitchCarry);
    require(pitchRelease > 3.f, "Mid-air pitch torque did not rotate bike nose UP");
    require(pitchCarry > pitchRelease + 15.f,
            "Mid-air angular momentum did not carry forward after releasing torque");
  }

  // 5) Upside-down crash & near-vertical wheelie: hull keeps wheels/frame above
  //    ground and balanceRoll never explodes near the 90 deg gimbal singularity.
  {
    fr::Object bike;
    bike.name = "CrashBike";
    bike.pos = {0.0, 1.25, 0.0};
    bike.angles = {180.f, 0.f, 0.f};
    fr::writeVehicle(bike, makeBike());
    fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
    entt::entity e = game.vehicleEntities()[0];
    game.setVehicleStunt(e, true, 180.f);
    for (int i = 0; i < 120; ++i)
      game.tickFixed(1.f / 60.f, idle);

    const auto &tr = game.registry().get<fr::Transform>(e);
    require(std::isfinite(tr.position.x) && std::isfinite(tr.position.y) &&
                std::isfinite(tr.position.z),
            "Upside-down bike position became non-finite");
    glm::quat q(glm::radians(tr.angles));
    const double wfY = tr.position.y + double((q * glm::vec3(0.f, 0.39f, 0.53f)).y);
    const double wrY = tr.position.y + double((q * glm::vec3(0.f, 0.39f, -0.51f)).y);
    std::printf("TorqueBike upside-down settle: originY=%.3f  wheelFY=%.3f  wheelRY=%.3f\n",
                tr.position.y, wfY, wrY);
    require(tr.position.y > 0.85,
            "Upside-down bike collapsed into the ground (chassis hull too short)");
    require(wfY > 0.45 && wrY > 0.45,
            "Upside-down bike wheels penetrated the floor");
  }

  // 6) Side fall: bike rests cleanly on handlebar width without sinking underground.
  {
    fr::Object bike;
    bike.name = "SideBike";
    bike.pos = {0.0, 0.65, 0.0};
    bike.angles = {0.f, 0.f, 90.f};
    fr::writeVehicle(bike, makeBike());
    fr::Game game({ground, bike}, cam, [](std::string) {}, {}, false);
    entt::entity e = game.vehicleEntities()[0];
    game.setVehicleStunt(e, true, 180.f);
    for (int i = 0; i < 120; ++i)
      game.tickFixed(1.f / 60.f, idle);

    const auto &tr = game.registry().get<fr::Transform>(e);
    require(std::isfinite(tr.position.y) && tr.position.y > 0.18,
            "Side-fallen bike sank into the ground");
    std::printf("TorqueBike side settle: originY=%.3f\n", tr.position.y);
  }

  std::puts("PASS: Vehicle genuine AddTorque wheelie, gravity return, loop-out >90 deg, mid-air momentum, crash clearance");
}

} // namespace

int main() {
  try {
    testReflectionAndSerialization();
    testFourWheelDrivingAndVisualSync();
    testLuaBicycleAndJsonGyroscooter();
    testInlineTwoWheelStabilityAndSteering();
    testVehicleStuntHooksAndPitchSign();
    testVehicleTorquePhysics();
    std::puts("ALL VEHICLE TESTS PASSED");
    return 0;
  } catch (const std::exception &ex) {
    std::fprintf(stderr, "VehicleTest FAILED: %s\n", ex.what());
    return 1;
  }
}
