#pragma once
#include "Animation.hpp"
#include <array>
#include <string>
#include <string_view>

namespace fr {

enum class HumanoidBone : int {
  Root = 0,
  Hips,
  Spine,
  Chest,
  UpperChest,
  Neck,
  Head,
  LeftUpperArm,
  LeftLowerArm,
  LeftHand,
  RightUpperArm,
  RightLowerArm,
  RightHand,
  LeftUpperLeg,
  LeftLowerLeg,
  LeftFoot,
  LeftToes,
  RightUpperLeg,
  RightLowerLeg,
  RightFoot,
  RightToes,
  Count
};

const char *humanoidBoneLabel(HumanoidBone bone);
const char *humanoidBoneKey(HumanoidBone bone);
HumanoidBone humanoidBoneFromKey(std::string_view key);

struct BoneMapping {
  std::array<std::string, size_t(HumanoidBone::Count)> names{};
  // Cached node indices resolved against a specific Rig (not serialized).
  mutable std::array<int, size_t(HumanoidBone::Count)> indices{};
  mutable const Rig *cachedRig = nullptr;
  mutable size_t cachedNodeCount = 0;

  BoneMapping() { indices.fill(-1); }
  bool operator==(const BoneMapping &o) const { return names == o.names; }

  void set(HumanoidBone bone, std::string name);
  const std::string &get(HumanoidBone bone) const;
  int resolve(const Rig &rig, HumanoidBone bone) const;
  void resolveAll(const Rig &rig) const;
  void invalidate() const;
  void autoMap(const Rig &rig, bool overwrite = false);
  bool hasAny() const;
};

// Automatically detects the best root bone for Root Motion extraction.
// Manual bone name takes precedence if found in the rig.
int findRootBone(const Rig &rig, std::string_view manualName = {});

} // namespace fr
