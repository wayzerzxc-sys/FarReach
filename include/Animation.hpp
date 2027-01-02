#pragma once
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fr {
struct Playback {
  std::string clip;
  double time = 0;
  bool loop = true;
};
struct Animator {
  Playback current, previous;
  float speed = 1, blend = 0, duration = 0;
  bool paused = false;
  // Monotonic counters so Root Motion and Animation Events can distinguish
  // smooth crossfades from manual seeks, clip switches, pauses, and reloads.
  uint64_t playSerial = 0;
  uint64_t seekSerial = 0;
  std::unordered_map<unsigned,float> morphWeights; // Per-instance target overrides, zero based.
  std::unordered_map<std::string,float> morphWeightsByName; // Per-instance overrides by glTF targetNames.
  void play(std::string name, bool loop, float fade);
  void stop(float fade = 0.15f);
  void seek(double time);
  void advance(float dt);
};
// Runtime-transient procedural offset/override layered on any bone after clip & IK.
struct BoneOverride {
  enum class Space { Local, Model };
  std::string boneName;
  glm::vec3 pos{};      // Translation offset (meters) or target position when additive=false
  glm::vec3 rotDeg{};   // Euler XYZ degrees
  glm::vec3 scale{1.f}; // Multiplicative (additive=true) or target scale (additive=false)
  float weight = 1.f;   // 0..1 blend
  Space space = Space::Local;
  bool additive = true; // true = layered over clip/IK; false = blended override
};
struct JointPose {
  glm::vec3 translation{}, scale{1};
  glm::quat rotation{1, 0, 0, 0};
};
struct Rig {
  struct Node {
    std::string name;
    int parent = -1;
    std::vector<int> children;
    JointPose rest;
    glm::mat4 matrix{1};
  };
  struct Track {
    enum Path { Translation, Rotation, Scale } path;
    enum Mode { Step, Linear, Cubic } mode;
    int node;
    std::vector<float> times;
    std::vector<glm::vec4> values;
    glm::vec4 sample(float t) const;
  };
  struct Clip {
    std::string name;
    float length = 0;
    std::vector<Track> tracks;
  };
  std::vector<Node> nodes;
  std::vector<int> order;
  std::vector<Clip> clips;
  std::unordered_map<std::string, int> nodeByName;
  std::unordered_map<std::string, int> clipByName;
  void buildIndices();
  int findNode(std::string_view name) const;
  int findClipIndex(std::string_view name) const;
  const Clip *findClip(std::string_view name) const;
};
struct Skin {
  std::shared_ptr<const Rig> rig;
  std::vector<int> joints;
  std::vector<glm::mat4> inverseBind;
};
struct PoseSampler {
  std::vector<JointPose> pose, previous, blended;
  std::vector<glm::mat4> global;
  void sampleLocal(const Rig &, const Animator &);
  void blendLocal(const Rig &, const Animator &);
  void computeGlobal(const Rig &, const std::vector<JointPose> &localPoses);
  void computeGlobalFromBlended(const Rig &);
  void evaluate(const Rig &, const Animator &);
};
} // namespace fr
