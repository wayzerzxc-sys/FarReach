#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace fr {

struct VehicleWheel {
  glm::vec3 position{0.f, 0.45f, 0.f}; // Suspension attachment point in local space (m)
  float radius = 0.35f;                // Wheel radius (m)
  float width = 0.24f;                 // Tire width (m)
  float suspensionMin = 0.12f;         // Max compressed suspension length (m)
  float suspensionMax = 0.42f;         // Max extended (droop) suspension length (m)
  float suspensionFrequency = 2.0f;    // Spring natural frequency (Hz)
  float suspensionDamping = 0.65f;     // Spring damping ratio (0..2)
  float maxSteerAngle = 0.f;           // Max steering angle (deg, 0 = fixed)
  bool driven = false;                 // Receives engine torque
  bool handBrake = false;              // Locked by handbrake
  float frictionLongitudinal = 1.2f;   // Forward/braking tire grip multiplier
  float frictionLateral = 1.35f;       // Cornering tire grip multiplier
  std::string visualEntity;            // Optional scene entity name or GUID synced as wheel mesh
  glm::vec3 visualRotationOffset{0.f}; // Optional local Euler offset (deg) for wheel mesh orientation

  bool operator==(const VehicleWheel &o) const = default;
};

struct Vehicle {
  bool enabled = true;

  // Chassis geometry & mass (creates dynamic Jolt body automatically)
  glm::vec3 chassisSize{1.8f, 0.7f, 4.2f};          // Collision box extents (m)
  glm::vec3 chassisOffset{0.f, 0.65f, 0.f};         // Local box center offset (m)
  glm::vec3 centerOfMassOffset{0.f, -0.32f, 0.f};   // Offset from chassis center (negative Y = more stable)
  float mass = 1200.f;                              // kg
  glm::vec3 forward{0.f, 0.f, 1.f};                 // Local forward axis (+Z default for glTF)
  float maxPitchRollAngle = 72.f;                   // Stabilization cone angle (deg; 180 = off, small e.g. 15..25 = self-balancing bike/gyroscooter)

  // Engine & transmission
  float maxTorque = 450.f;                          // Peak motor/engine torque (N*m)
  float minRpm = 1000.f;                            // Idle RPM
  float maxRpm = 6500.f;                            // Redline RPM
  float shiftUpRpm = 5200.f;                        // Auto-shift up RPM
  float shiftDownRpm = 2200.f;                      // Auto-shift down RPM
  float differentialRatio = 3.42f;                  // Final drive ratio
  std::vector<float> gearRatios{2.66f, 1.78f, 1.3f, 1.0f, 0.74f};
  std::vector<float> reverseGearRatios{-2.90f};
  bool automaticTransmission = true;

  // Brakes, steering & suspension tuning
  float maxBrakeTorque = 2200.f;       // N*m per wheel
  float maxHandBrakeTorque = 4500.f;   // N*m per handbrake wheel
  float antiRollStiffness = 1500.f;    // N/m for opposite-side wheel pairs on the same axle (0 = off)
  float steeringSpeed = 4.5f;          // Steering input smoothing rate (1/s)
  float steeringHighSpeedFactor = 0.35f; // Steering limit fraction at high speed (0.05..1)
  float yawTorque = 0.f;               // Optional direct yaw torque (N*m, 0 = wheel steering only; >0 enables turning in place e.g. gyroscooter)
  float linearDamping = 0.04f;
  float angularDamping = 0.08f;

  // Optional built-in player driving & chase camera
  bool playerControlled = false; // WASD + Space (handbrake) directly drive when true
  bool autoCamera = false;       // Smooth chase camera when playerControlled is true
  float cameraDistance = 6.0f;   // Chase camera distance behind vehicle (m)
  float cameraHeight = 2.0f;     // Chase camera height above origin (m)

  // Arbitrary 1..16 wheels (unicycle, gyroscooter, bicycle, trike, car, truck, trailer, etc.)
  std::vector<VehicleWheel> wheels{
      {{ 0.85f, 0.48f,  1.30f}, 0.35f, 0.24f, 0.12f, 0.42f, 2.0f, 0.65f, 34.f, true,  false, 1.2f, 1.35f, {}, {}},
      {{-0.85f, 0.48f,  1.30f}, 0.35f, 0.24f, 0.12f, 0.42f, 2.0f, 0.65f, 34.f, true,  false, 1.2f, 1.35f, {}, {}},
      {{ 0.85f, 0.48f, -1.30f}, 0.35f, 0.24f, 0.12f, 0.42f, 2.0f, 0.65f,  0.f, true,  true,  1.2f, 1.35f, {}, {}},
      {{-0.85f, 0.48f, -1.30f}, 0.35f, 0.24f, 0.12f, 0.42f, 2.0f, 0.65f,  0.f, true,  true,  1.2f, 1.35f, {}, {}},
  };

  bool operator==(const Vehicle &o) const = default;
};

struct VehicleInput {
  float throttle = 0.f;  // -1..1 (negative requests reverse in auto transmission)
  float steer = 0.f;     // -1 = left, +1 = right
  float brake = 0.f;     // 0..1
  float handBrake = 0.f; // 0..1
  int manualGear = 1;    // Used when automaticTransmission == false (-1=R, 0=N, 1..N)
  float clutch = 1.f;    // 0..1 (manual mode)
  bool scripted = false; // True when Lua set input explicitly
  bool flipRequested = false;
  bool stuntDirty = false;
  bool stuntActive = false;
  float stuntMaxPitchRollDeg = 180.f;
  glm::vec3 pendingImpulse{};      // World-space linear velocity delta (m/s), consumed next step
  glm::vec3 pendingTorque{};       // Local torque (N*m): x=pitch (+nose UP), y=yaw (+left/+Y), z=roll (+fwd), consumed next step
  bool hasAirSpin = false;
  glm::vec3 airSpinDegPerSec{};    // x=pitch (+nose UP), y=yaw (+CCW around +Y), z=roll (+right)
};

struct VehicleWheelTelemetry {
  bool grounded = false;
  float suspensionLength = 0.f;
  float compression = 0.f;       // 0 = full droop, 1 = full compression
  float steerAngleDeg = 0.f;     // Current steering angle (deg)
  float rotationAngleDeg = 0.f;  // Current wheel spin angle (deg)
  float angularVelocity = 0.f;   // rad/s
  float longitudinalSlip = 0.f;
  float lateralSlip = 0.f;
  glm::dvec3 worldPosition{};
  glm::quat worldRotation{1, 0, 0, 0};
  glm::dvec3 contactPosition{};
  glm::vec3 contactNormal{0, 1, 0};
};

struct VehicleTelemetry {
  bool active = false;
  float speed = 0.f;         // Scalar speed (m/s)
  float speedKmh = 0.f;      // Scalar speed (km/h)
  float forwardSpeed = 0.f;  // Signed speed along vehicle forward axis (m/s)
  float rpm = 0.f;
  int gear = 0;              // -1 = R, 0 = N, 1..N = forward
  int groundedWheels = 0;
  float throttle = 0.f;
  float steer = 0.f;
  float brake = 0.f;
  float handBrake = 0.f;
  float pitch = 0.f;         // Pitch angle (deg, >0 = nose UP)
  float roll = 0.f;          // Roll angle (deg, >0 = leaning right)
  float yaw = 0.f;           // Heading yaw angle (deg around +Y from +Z)
  std::vector<VehicleWheelTelemetry> wheels;
};

bool loadVehicleFromJsonFile(const std::filesystem::path &path, Vehicle &out,
                             std::string *outError = nullptr);

} // namespace fr
