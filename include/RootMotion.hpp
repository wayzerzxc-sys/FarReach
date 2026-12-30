#pragma once
#include "Animation.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace fr {

enum class RootMotionMode : int {
  Disabled = 0,
  ExtractOnly = 1,
  ApplyToTransform = 2,
  ApplyToCharacter = 3
};

struct RootMotionConfig {
  bool enabled = false;
  RootMotionMode mode = RootMotionMode::Disabled;
  std::string boneName; // Empty = auto-detect root bone.
  bool extractX = true;
  bool extractY = false;
  bool extractZ = true;
  bool extractRotation = true;
  float weight = 1.0f;

  bool operator==(const RootMotionConfig &o) const {
    return enabled == o.enabled && mode == o.mode && boneName == o.boneName &&
           extractX == o.extractX && extractY == o.extractY &&
           extractZ == o.extractZ && extractRotation == o.extractRotation &&
           weight == o.weight;
  }
};

struct RootMotionDelta {
  glm::vec3 translation{};      // Model-space delta (already scaled by model scale & weight).
  glm::quat rotation{1, 0, 0, 0}; // Model-space delta rotation (weighted).
  float yawDegrees = 0.0f;      // Extracted yaw rotation in degrees around +Y.
  glm::vec3 velocity{};         // translation / dt (model-space units/sec).
  float yawVelocityDeg = 0.0f;  // yawDegrees / dt (deg/sec).
  bool valid = false;
};

struct RootMotionState {
  // Cached bone lookup.
  const Rig *cachedRig = nullptr;
  std::string cachedBoneName;
  int rootNode = -1;

  // Per-slot playback tracking for loop wrapping & crossfade blending.
  struct TrackAnchor {
    std::string clip;
    double time = 0.0;
    bool loop = true;
    bool valid = false;
  };
  TrackAnchor current, previous;
  uint64_t lastPlaySerial = 0;
  uint64_t lastSeekSerial = 0;
  bool initialized = false;
  bool wasPaused = false;

  RootMotionDelta lastDelta{};

  void reset();
  int resolveRootBone(const Rig &rig, const RootMotionConfig &cfg);
};

// Extracts delta translation & rotation from the Animator/Rig and strips the
// applied motion from localPose so there is zero double movement.
RootMotionDelta extractRootMotion(const Rig &rig, const Animator &anim,
                                  const RootMotionConfig &cfg,
                                  RootMotionState &state, float dt,
                                  float modelScale,
                                  std::vector<JointPose> &localPose,
                                  const std::vector<glm::mat4> *parentGlobals = nullptr);

// Samples a clip's root motion trajectory in model space (for editor debug preview).
void sampleRootMotionTrajectory(const Rig &rig, const std::string &clipName,
                                const RootMotionConfig &cfg,
                                std::vector<glm::vec3> &outPoints,
                                int samples = 32);

} // namespace fr
