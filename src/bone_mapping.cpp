#include <BoneMapping.hpp>
#include <algorithm>
#include <cctype>
#include <vector>

namespace fr {
namespace {

std::string normalizeName(std::string_view raw) {
  std::string out;
  out.reserve(raw.size());
  for (unsigned char c : raw) {
    if (c == ':' || c == '.' || c == '-' || c == '_' || c == ' ')
      continue;
    out.push_back(char(std::tolower(c)));
  }
  // Strip common Mixamo/Blender/Character Creator rig prefixes when present.
  static constexpr std::string_view prefixes[] = {"mixamorig", "bip01", "bip001",
                                                  "armature",  "ccbase", "def",
                                                  "org",       "mch",    "bone"};
  for (auto p : prefixes) {
    if (out.size() > p.size() + 2 && out.starts_with(p)) {
      out.erase(0, p.size());
      break;
    }
  }
  return out;
}

const std::vector<std::string_view> &aliases(HumanoidBone bone) {
  using HB = HumanoidBone;
  static const std::vector<std::string_view> table[size_t(HB::Count)] = {
      // Root
      {"root", "rootmotion", "characterroot", "motionroot", "armature"},
      // Hips
      {"hips", "pelvis", "hip", "cog", "center", "rootpelvis"},
      // Spine
      {"spine", "spine01", "spine1", "abdomen", "waist", "lowerback"},
      // Chest
      {"chest", "spine02", "spine2", "torso", "midspine", "ribcage"},
      // UpperChest
      {"upperchest", "spine03", "spine3", "spine04", "chestupper"},
      // Neck
      {"neck", "neck01", "neck1", "cervical"},
      // Head
      {"head", "headtop", "skull"},
      // LeftUpperArm
      {"leftupperarm", "leftarm", "upperarml", "luarm", "lupperarm", "larm",
       "shoulderl", "leftshoulderarm", "upperarmleft", "armleft"},
      // LeftLowerArm
      {"leftlowerarm", "leftforearm", "lowerarml", "forearml", "llowerarm",
       "lforearm", "elbowleft", "lowerarmleft", "forearmleft"},
      // LeftHand
      {"lefthand", "handl", "lhand", "wristl", "handleft"},
      // RightUpperArm
      {"rightupperarm", "rightarm", "upperarmr", "ruarm", "rupperarm", "rarm",
       "shoulderr", "rightshoulderarm", "upperarmright", "armright"},
      // RightLowerArm
      {"rightlowerarm", "rightforearm", "lowerarmr", "forearmr", "rlowerarm",
       "rforearm", "elbowright", "lowerarmright", "forearmright"},
      // RightHand
      {"righthand", "handr", "rhand", "wristr", "handright"},
      // LeftUpperLeg
      {"leftupperleg", "leftupleg", "leftthigh", "thighl", "upperlegl", "lupleg",
       "lthigh", "uplegl", "thighleft", "upperlegleft"},
      // LeftLowerLeg
      {"leftlowerleg", "leftleg", "leftshin", "leftcalf", "calfl", "shinl",
       "lowerlegl", "lleg", "lcalf", "lshin", "calfleft", "lowerlegleft"},
      // LeftFoot
      {"leftfoot", "footl", "lfoot", "anklel", "footleft"},
      // LeftToes
      {"lefttoebase", "lefttoe", "lefttoes", "ltoebase", "toebasel", "toel",
       "toesl", "ltoe", "lball", "balll", "toeleft", "toesleft"},
      // RightUpperLeg
      {"rightupperleg", "rightupleg", "rightthigh", "thighr", "upperlegr",
       "rupleg", "rthigh", "uplegr", "thighright", "upperlegright"},
      // RightLowerLeg
      {"rightlowerleg", "rightleg", "rightshin", "rightcalf", "calfr", "shinr",
       "lowerlegr", "rleg", "rcalf", "rshin", "calfright", "lowerlegright"},
      // RightFoot
      {"rightfoot", "footr", "rfoot", "ankler", "footright"},
      // RightToes
      {"righttoebase", "righttoe", "righttoes", "rtoebase", "toebaser", "toer",
       "toesr", "rtoe", "rball", "ballr", "toeright", "toesright"},
  };
  return table[size_t(bone)];
}

bool clipTranslatesNode(const Rig &rig, int nodeIdx) {
  for (const auto &clip : rig.clips)
    for (const auto &tr : clip.tracks)
      if (tr.node == nodeIdx && tr.path == Rig::Track::Translation &&
          tr.values.size() >= 2)
        return true;
  return false;
}

} // namespace

const char *humanoidBoneLabel(HumanoidBone bone) {
  static constexpr const char *kLabels[] = {
      "Root",          "Hips / Pelvis", "Spine",         "Chest",
      "Upper Chest",   "Neck",          "Head",          "Left Upper Arm",
      "Left Forearm",  "Left Hand",     "Right Upper Arm","Right Forearm",
      "Right Hand",    "Left Thigh",    "Left Shin",     "Left Foot",
      "Left Toes",     "Right Thigh",   "Right Shin",    "Right Foot",
      "Right Toes",
  };
  int i = int(bone);
  return (i >= 0 && i < int(HumanoidBone::Count)) ? kLabels[i] : "";
}

const char *humanoidBoneKey(HumanoidBone bone) {
  static constexpr const char *kKeys[] = {
      "root",          "hips",          "spine",         "chest",
      "upper_chest",   "neck",          "head",          "left_upper_arm",
      "left_lower_arm","left_hand",     "right_upper_arm","right_lower_arm",
      "right_hand",    "left_upper_leg","left_lower_leg","left_foot",
      "left_toes",     "right_upper_leg","right_lower_leg","right_foot",
      "right_toes",
  };
  int i = int(bone);
  return (i >= 0 && i < int(HumanoidBone::Count)) ? kKeys[i] : "";
}

HumanoidBone humanoidBoneFromKey(std::string_view key) {
  for (int i = 0; i < int(HumanoidBone::Count); ++i)
    if (key == humanoidBoneKey(HumanoidBone(i)))
      return HumanoidBone(i);
  return HumanoidBone::Count;
}

void BoneMapping::set(HumanoidBone bone, std::string name) {
  size_t i = size_t(bone);
  if (i >= size_t(HumanoidBone::Count))
    return;
  if (names[i] != name) {
    names[i] = std::move(name);
    invalidate();
  }
}

const std::string &BoneMapping::get(HumanoidBone bone) const {
  static const std::string empty;
  size_t i = size_t(bone);
  return i < size_t(HumanoidBone::Count) ? names[i] : empty;
}

void BoneMapping::invalidate() const {
  cachedRig = nullptr;
  cachedNodeCount = 0;
  indices.fill(-1);
}

void BoneMapping::resolveAll(const Rig &rig) const {
  if (cachedRig == &rig && cachedNodeCount == rig.nodes.size())
    return;
  cachedRig = &rig;
  cachedNodeCount = rig.nodes.size();
  for (size_t i = 0; i < size_t(HumanoidBone::Count); ++i)
    indices[i] = names[i].empty() ? -1 : rig.findNode(names[i]);
}

int BoneMapping::resolve(const Rig &rig, HumanoidBone bone) const {
  size_t i = size_t(bone);
  if (i >= size_t(HumanoidBone::Count))
    return -1;
  resolveAll(rig);
  return indices[i];
}

void BoneMapping::autoMap(const Rig &rig, bool overwrite) {
  std::vector<std::string> norm(rig.nodes.size());
  std::vector<int> depth(rig.nodes.size(), 0);
  for (size_t i = 0; i < rig.nodes.size(); ++i) {
    norm[i] = normalizeName(rig.nodes[i].name);
    int d = 0;
    for (int p = rig.nodes[i].parent; p >= 0 && d < 256; p = rig.nodes[p].parent)
      ++d;
    depth[i] = d;
  }

  auto isExcludedSubRoot = [](std::string_view s) {
    static constexpr std::string_view bad[] = {
        "jaw",  "eye",    "tongue", "teeth", "hair", "face",
        "head", "hand",   "foot",   "toe",   "finger", "brow",
        "lash", "cheek",  "lip",    "nose",  "ear",    "rib"};
    for (auto b : bad)
      if (s.find(b) != std::string_view::npos)
        return true;
    return false;
  };

  for (int b = 0; b < int(HumanoidBone::Count); ++b) {
    if (!overwrite && !names[b].empty())
      continue;
    const auto &list = aliases(HumanoidBone(b));
    int best = -1;
    int bestScore = 0;
    int bestDepth = 1 << 20;
    for (int ni = 0; ni < int(rig.nodes.size()); ++ni) {
      if (norm[ni].empty())
        continue;
      const bool isTwist = norm[ni].find("twist") != std::string::npos;
      // Strongly prefer non-twist bones; Neck allows NeckTwist01 fallback (e.g. CC4/CC5).
      const int twistPenalty =
          !isTwist ? 0
                   : (b == int(HumanoidBone::Neck)
                          ? 50
                          : (b == int(HumanoidBone::Root) ? 0 : 200));
      auto consider = [&](int score) {
        if (score <= 0)
          return;
        if (score > bestScore || (score == bestScore && depth[ni] < bestDepth)) {
          bestScore = score;
          bestDepth = depth[ni];
          best = ni;
        }
      };
      // Exact normalized alias match preferred over substring match.
      bool matchedExact = false;
      for (size_t a = 0; a < list.size(); ++a) {
        if (norm[ni] == list[a]) {
          consider(1000 - int(a) - twistPenalty);
          matchedExact = true;
          break;
        }
      }
      if (matchedExact || bestScore >= 900)
        continue;
      if (b == int(HumanoidBone::Hips) || b == int(HumanoidBone::Head) ||
          b == int(HumanoidBone::Neck) || b == int(HumanoidBone::Root)) {
        if (b == int(HumanoidBone::Root) && isExcludedSubRoot(norm[ni]))
          continue;
        for (size_t a = 0; a < list.size(); ++a) {
          if (list[a].size() >= 4 && norm[ni].find(list[a]) != std::string::npos) {
            consider(500 - int(norm[ni].size()) - twistPenalty);
          }
        }
      }
    }
    if (best >= 0)
      names[b] = rig.nodes[best].name;
  }
  invalidate();
  resolveAll(rig);
}

bool BoneMapping::hasAny() const {
  for (const auto &n : names)
    if (!n.empty())
      return true;
  return false;
}

int findRootBone(const Rig &rig, std::string_view manualName) {
  if (rig.nodes.empty())
    return -1;
  if (!manualName.empty()) {
    int idx = rig.findNode(manualName);
    if (idx >= 0)
      return idx;
  }
  // 1. Prefer top-level or near-top-level nodes named "Root" / "RootMotion" etc.
  static constexpr std::string_view rootNames[] = {
      "root", "rootmotion", "characterroot", "motionroot", "hips", "pelvis"};
  for (auto target : rootNames) {
    for (int idx : rig.order) {
      if (normalizeName(rig.nodes[idx].name) == target) {
        if (clipTranslatesNode(rig, idx))
          return idx;
      }
    }
  }
  // 2. Fallback: exact name match even if static (in-place rig).
  for (auto target : rootNames) {
    for (int idx : rig.order) {
      if (normalizeName(rig.nodes[idx].name) == target)
        return idx;
    }
  }
  // 3. Fallback: shallowest node in hierarchy that actually has a translation track.
  for (int idx : rig.order) {
    if (clipTranslatesNode(rig, idx))
      return idx;
  }
  // 4. Last resort: first node in traversal order.
  return rig.order.empty() ? 0 : rig.order.front();
}

} // namespace fr
