#pragma once
#include "Animation.hpp"
#include "BoneMapping.hpp"
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace fr {

enum class IKSpace : int { World = 0, Local = 1 };

enum class IKChainType : int {
  TwoBone = 0,
  Fabrik = 1,
  LookAt = 2,
  Hand = 3
};

struct IKJointLimit {
  float maxAngleDeg = 180.0f; // Cone/swing limit from reference direction.
  bool operator==(const IKJointLimit &o) const {
    return maxAngleDeg == o.maxAngleDeg;
  }
};

// Serializable descriptor for a single IK constraint (TwoBone, FABRIK, LookAt, Hand).
struct IKConstraintDesc {
  std::string id;
  IKChainType type = IKChainType::TwoBone;
  bool enabled = true;
  float weight = 1.0f;
  float smoothSpeed = 14.0f; // 0 = instant.
  IKSpace space = IKSpace::World;

  // TwoBone / Hand bones (root -> mid -> tip).
  std::string rootBone;
  std::string midBone;
  std::string tipBone;
  // FABRIK / LookAt bone list (root -> ... -> tip).
  std::vector<std::string> bones;
  std::vector<float> boneWeights; // Optional per-bone weights (LookAt).
  std::vector<IKJointLimit> jointLimits; // Optional per-joint limits (FABRIK).

  // Target & optional entity tracking (for Hand IK doors/items/levers).
  glm::dvec3 targetPos{};
  glm::vec3 targetRotDeg{};
  bool useTargetRotation = false;
  std::string targetEntityGuid; // Optional persistent entity target.
  glm::vec3 targetLocalOffset{};
  glm::vec3 targetLocalRotDeg{};

  // Pole vector (TwoBone / Hand). Interpreted as a direction hint in model
  // space (or world space if poleWorldSpace is true).
  glm::vec3 poleVector{0, 0, -1};
  bool usePole = true;
  bool poleWorldSpace = false;

  // TwoBone options.
  bool allowStretch = false;
  float maxStretch = 1.15f;

  // FABRIK options.
  float tolerance = 0.005f;
  int maxIterations = 12;

  // LookAt options.
  float maxYawDeg = 75.0f;
  float maxPitchDeg = 45.0f;
  glm::vec3 localForward{0, 0, 1};
  glm::vec3 localUp{0, 1, 0};

  // Runtime transient fields (not persisted in .frproj).
  uint32_t targetEntityRaw = 0; // Optional entt::entity integral value set by Lua.
  bool hasTargetEntityRaw = false;
  bool operator==(const IKConstraintDesc &o) const {
    return id == o.id && type == o.type && enabled == o.enabled &&
           weight == o.weight && smoothSpeed == o.smoothSpeed &&
           space == o.space && rootBone == o.rootBone && midBone == o.midBone &&
           tipBone == o.tipBone && bones == o.bones &&
           boneWeights == o.boneWeights && jointLimits == o.jointLimits &&
           targetPos == o.targetPos && targetRotDeg == o.targetRotDeg &&
           useTargetRotation == o.useTargetRotation &&
           targetEntityGuid == o.targetEntityGuid &&
           targetLocalOffset == o.targetLocalOffset &&
           targetLocalRotDeg == o.targetLocalRotDeg &&
           poleVector == o.poleVector && usePole == o.usePole &&
           poleWorldSpace == o.poleWorldSpace &&
           allowStretch == o.allowStretch && maxStretch == o.maxStretch &&
           tolerance == o.tolerance && maxIterations == o.maxIterations &&
           maxYawDeg == o.maxYawDeg && maxPitchDeg == o.maxPitchDeg &&
           localForward == o.localForward && localUp == o.localUp;
  }
};

struct IKChainCache {
  const Rig *rig = nullptr;
  size_t nodeCount = 0;
  int rootIdx = -1;
  int midIdx = -1;
  int tipIdx = -1;
  std::vector<int> chainIdx;
  float currentWeight = 0.0f;
  bool weightInitialized = false;
  glm::vec3 lastSolvedTargetModel{};
  glm::vec3 lastSolvedPoleModel{};
  bool debugValid = false;
};

struct FootContactPhase {
  std::string clip;
  float startNorm = 0.0f; // 0..1 normalized clip time.
  float endNorm = 0.5f;
  bool left = true;
  bool operator==(const FootContactPhase &o) const {
    return clip == o.clip && startNorm == o.startNorm && endNorm == o.endNorm &&
           left == o.left;
  }
};

struct FootPlacementConfig {
  bool enabled = false;
  std::string pelvisBone;
  std::string leftUpperLeg, leftLowerLeg, leftFoot;
  std::string rightUpperLeg, rightLowerLeg, rightFoot;
  float rayLength = 1.0f;
  float rayHeightAbove = 0.6f;
  float footOffset = 0.08f;
  float smoothing = 12.0f;
  float maxPelvisDrop = 0.45f;
  float maxPelvisLift = 0.0f;
  float maxFootTiltDeg = 45.0f;
  float kneePoleOffset = 1.0f;
  glm::vec3 kneePoleDir{0, 0, 1};
  bool footLocking = true;
  float lockBreakDistance = 0.35f;
  float weight = 1.0f;
  std::vector<FootContactPhase> contactPhases;

  bool operator==(const FootPlacementConfig &o) const {
    return enabled == o.enabled && pelvisBone == o.pelvisBone &&
           leftUpperLeg == o.leftUpperLeg && leftLowerLeg == o.leftLowerLeg &&
           leftFoot == o.leftFoot && rightUpperLeg == o.rightUpperLeg &&
           rightLowerLeg == o.rightLowerLeg && rightFoot == o.rightFoot &&
           rayLength == o.rayLength && rayHeightAbove == o.rayHeightAbove &&
           footOffset == o.footOffset && smoothing == o.smoothing &&
           maxPelvisDrop == o.maxPelvisDrop &&
           maxPelvisLift == o.maxPelvisLift &&
           maxFootTiltDeg == o.maxFootTiltDeg &&
           kneePoleOffset == o.kneePoleOffset &&
           kneePoleDir == o.kneePoleDir && footLocking == o.footLocking &&
           lockBreakDistance == o.lockBreakDistance && weight == o.weight &&
           contactPhases == o.contactPhases;
  }
};

struct FootRaycastResult {
  bool hit = false;
  glm::dvec3 point{};
  glm::vec3 normal{0, 1, 0};
  glm::vec3 pointVelocity{}; // Moving platform velocity at hit point.
  uint32_t hitEntity = 0;
  float distance = 0.0f;
};

using FootRaycastCallback = std::function<FootRaycastResult(
    const glm::dvec3 &origin, const glm::vec3 &direction, float maxDistance)>;

struct FootDebugRay {
  glm::dvec3 origin{};
  glm::dvec3 end{};
  glm::dvec3 hitPoint{};
  glm::vec3 hitNormal{0, 1, 0};
  bool hit = false;
  bool locked = false;
};

struct FootPlacementState {
  const Rig *cachedRig = nullptr;
  size_t cachedNodeCount = 0;
  int pelvis = -1;
  int left[3] = {-1, -1, -1};
  int right[3] = {-1, -1, -1};
  std::string cacheKey;

  float currentWeight = 0.0f;
  float pelvisOffsetY = 0.0f;
  struct LegState {
    float footOffsetY = 0.0f;
    glm::quat footAlign{1, 0, 0, 0};
    bool locked = false;
    glm::dvec3 lockedPos{};
    uint32_t lockedEntity = 0;
    FootDebugRay debugRay;
  } legs[2]; // 0 = left, 1 = right.

  // Optional per-frame Lua overrides for foot contact phases.
  bool hasContactOverride = false;
  bool leftContactOverride = false;
  bool rightContactOverride = false;

  void reset();
  bool resolveBones(const Rig &rig, const FootPlacementConfig &cfg,
                    const BoneMapping &mapping);
};

// Shared internal pose manipulation helpers used by all IK solvers.
namespace ik {
bool isFiniteVec(glm::vec3 v);
bool isFiniteQuat(glm::quat q);
glm::quat safeQuat(glm::quat q);
glm::vec3 safeNormalize(glm::vec3 v, glm::vec3 fallback = {0, 0, 1});
glm::quat fromToRotation(glm::vec3 fromDir, glm::vec3 toDir);
glm::quat extractRotation(const glm::mat4 &m);
glm::vec3 extractPosition(const glm::mat4 &m);
glm::mat4 parentFrame(const Rig &rig, int nodeIdx,
                      const std::vector<glm::mat4> &globalPoses);
void updateNodeGlobal(const Rig &rig, int nodeIdx,
                      const std::vector<JointPose> &localPoses,
                      std::vector<glm::mat4> &globalPoses);
void propagateSubtree(const Rig &rig, int rootNodeIdx,
                      const std::vector<JointPose> &localPoses,
                      std::vector<glm::mat4> &globalPoses,
                      std::vector<int> &scratchStack);
void setBoneModelRotation(const Rig &rig, int nodeIdx,
                          const glm::quat &modelRot,
                          std::vector<JointPose> &localPoses,
                          std::vector<glm::mat4> &globalPoses,
                          std::vector<int> &scratchStack);
void setBoneModelPosition(const Rig &rig, int nodeIdx,
                          const glm::vec3 &modelPos,
                          std::vector<JointPose> &localPoses,
                          std::vector<glm::mat4> &globalPoses,
                          std::vector<int> &scratchStack);
glm::vec3 worldToModelPoint(const glm::dvec3 &worldPos,
                            const glm::dvec3 &entityPos,
                            const glm::quat &entityRot, float entityScale);
glm::dvec3 modelToWorldPoint(const glm::vec3 &modelPos,
                             const glm::dvec3 &entityPos,
                             const glm::quat &entityRot, float entityScale);
glm::quat worldToModelRotation(const glm::quat &worldRot,
                               const glm::quat &entityRot);
glm::quat modelToWorldRotation(const glm::quat &modelRot,
                               const glm::quat &entityRot);
float smoothWeight(float current, float target, float speed, float dt);
} // namespace ik

// Two-Bone analytical IK solver (also handles Hand IK when target rotation is set).
void solveTwoBoneIK(const Rig &rig, int rootIdx, int midIdx, int tipIdx,
                    const glm::vec3 &targetModel,
                    const glm::vec3 &poleDirModel, bool usePole,
                    bool useTargetRot, const glm::quat &targetRotModel,
                    float weight, bool allowStretch, float maxStretch,
                    std::vector<JointPose> &localPoses,
                    std::vector<glm::mat4> &globalPoses,
                    std::vector<int> &scratchStack);

// FABRIK solver for arbitrary chains with optional per-joint cone constraints.
void solveFabrikIK(const Rig &rig, const std::vector<int> &chainIdx,
                   const glm::vec3 &targetModel, bool useTargetRot,
                   const glm::quat &targetRotModel, float weight,
                   float tolerance, int maxIterations,
                   const std::vector<IKJointLimit> &jointLimits,
                   std::vector<JointPose> &localPoses,
                   std::vector<glm::mat4> &globalPoses,
                   std::vector<int> &scratchStack);

// Multi-bone Look-At IK solver with yaw/pitch limits and configurable bone axes.
void solveLookAtIK(const Rig &rig, const std::vector<int> &chainIdx,
                   const std::vector<float> &boneWeights,
                   const glm::vec3 &targetModel, float maxYawDeg,
                   float maxPitchDeg, const glm::vec3 &localForward,
                   const glm::vec3 &localUp, float weight,
                   std::vector<JointPose> &localPoses,
                   std::vector<glm::mat4> &globalPoses,
                   std::vector<int> &scratchStack);

// Foot Placement IK with Jolt/engine-agnostic raycast callback, pelvis drop,
// surface alignment, foot locking, moving platform support, and airborne fade.
void solveFootPlacement(const Rig &rig, const Animator &anim,
                        const FootPlacementConfig &cfg,
                        const BoneMapping &mapping, FootPlacementState &state,
                        const FootRaycastCallback &raycast,
                        const glm::dvec3 &entityPos, const glm::quat &entityRot,
                        float entityScale, bool grounded, float dt,
                        std::vector<JointPose> &localPoses,
                        std::vector<glm::mat4> &globalPoses,
                        std::vector<int> &scratchStack);

} // namespace fr
