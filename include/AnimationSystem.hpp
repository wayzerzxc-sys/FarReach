#pragma once
#include "Animation.hpp"
#include "AnimationEvents.hpp"
#include "BoneMapping.hpp"
#include "IK.hpp"
#include "RootMotion.hpp"
#include "Sockets.hpp"
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace fr {

struct AnimationLodConfig {
  bool enabled = true;
  float ikDisableDistance = 35.0f;     // Skip IK beyond this distance.
  float ikHalfRateDistance = 15.0f;    // Update IK every 2 frames beyond this.
  float poseThrottleDistance = 50.0f;  // Update visual pose every 2-4 frames beyond this.
  bool operator==(const AnimationLodConfig &o) const {
    return enabled == o.enabled &&
           ikDisableDistance == o.ikDisableDistance &&
           ikHalfRateDistance == o.ikHalfRateDistance &&
           poseThrottleDistance == o.poseThrottleDistance;
  }
};

// Optional callback to resolve entity targets for Hand IK / Two-Bone IK by GUID or raw ID.
using IKEntityTransformResolver = std::function<bool(
    const IKConstraintDesc &desc, glm::dvec3 &outPos, glm::quat &outRot)>;

// Per-entity runtime animation state (kept in EnTT, zero allocations in steady state).
// Designed so future Motion Matching, Inertialization, Blend Trees, or Ragdoll
// can insert stages cleanly between sample/blend and IK/palette generation.
struct SkinPaletteEntry {
  std::shared_ptr<const Skin> skin;
  std::vector<glm::mat4> palette;
  // Used only if a secondary Skin belongs to a different Rig than the primary.
  PoseSampler secondarySampler;
};

struct AnimationRuntime {
  std::shared_ptr<const Skin> skin; // Primary skin (defines the shared Rig for RM/IK/Sockets).
  std::vector<SkinPaletteEntry> skins; // Deduplicated by exact Skin* pointer.
  std::unordered_map<uint64_t, size_t> meshToSkinSlot; // Mesh ID -> index into skins.
  PoseSampler sampler;
  // Fixed-step samples, after root extraction and before any visual IK.
  std::vector<JointPose> previousPose, currentPose;
  uint64_t sampledSeek = 0;
  RootMotionState rootMotion;
  FootPlacementState footPlacement;
  AnimationEventState eventState;
  std::vector<IKChainCache> ikCaches;
  std::vector<SocketWorldPose> socketPoses;
  std::vector<glm::mat4> skinPalette; // Mirror of primary skin palette for legacy callers.
  std::vector<int> scratchStack; // Reusable DFS stack for subtree propagation.

  // Runtime-transient procedural bone overrides (applied after IK, before Sockets & skinning).
  static constexpr size_t kMaxBoneOverrides = 128;
  std::vector<BoneOverride> boneOverrides;
  struct ResolvedBoneOverride {
    int nodeIdx = -1;
    int orderRank = 0;
    size_t overrideIdx = 0;
  };
  const Rig *overrideCacheRig = nullptr;
  size_t overrideCacheNodeCount = 0;
  std::vector<ResolvedBoneOverride> overrideCache;

  void setBoneOverride(BoneOverride ov);
  bool clearBoneOverride(std::string_view boneName);
  void clearBoneOverrides();
  bool hasActiveBoneOverrides() const;

  uint64_t frameCounter = 0;
  bool poseValid = false;
  bool managedByResolver = false;

  void bindSkin(std::shared_ptr<const Skin> s);
  void setSkins(const std::vector<std::pair<uint64_t, std::shared_ptr<const Skin>>> &bindings);
  std::span<const glm::mat4> paletteForMesh(uint64_t meshId,
                                            const Skin **outSkin = nullptr) const;
  void reset();
};

class AnimationSystem {
public:
  // Step 1-3: Advance animation clock, sample & blend pose, extract Root Motion
  // (removing applied motion from visual local pose), and fire Animation Events.
  // Root Motion is ALWAYS evaluated even when visual LOD throttles pose/IK!
  static RootMotionDelta updatePoseAndRootMotion(
      Animator &anim, AnimationRuntime &rt, const RootMotionConfig &rmCfg,
      const std::vector<AnimationEvent> &events, float dt, float modelScale,
      bool advanceClock = true);

  // Step 5-8: Compute model-space transforms from blended local pose (after physics
  // moved the character), apply deterministic IK stack (Foot Placement -> TwoBone/Hand
  // -> FABRIK -> LookAt), evaluate post-IK Sockets (double precision), and build the
  // final skinning palette once for main + shadow passes.
  static void finalizePoseAndIK(
      const Animator &anim, AnimationRuntime &rt, const BoneMapping &mapping,
      const std::vector<IKConstraintDesc> &ikConstraints,
      const FootPlacementConfig &footCfg,
      const std::vector<SocketConfig> &sockets,
      const AnimationLodConfig &lodCfg, double cameraDistance,
      const glm::dvec3 &entityPos, const glm::quat &entityRot, float entityScale,
      bool grounded, float dt, const FootRaycastCallback &raycast,
      const IKEntityTransformResolver &entityResolver, float alpha = 1.f);

  // Query final world-space transform (double precision) of any bone by name.
  static bool getBoneWorldTransform(const AnimationRuntime &rt,
                                    const std::string &boneName,
                                    const glm::dvec3 &entityPos,
                                    const glm::quat &entityRot,
                                    float entityScale, glm::dvec3 &outPos,
                                    glm::quat &outRot);

  static std::vector<std::string> listBones(const Rig &rig);
  static std::vector<std::string> listClips(const Rig &rig);
};

} // namespace fr
