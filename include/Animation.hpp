#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <string>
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
  void play(std::string name, bool loop, float fade);
  void advance(float dt);
};
struct JointPose {
  glm::vec3 translation{}, scale{1};
  glm::quat rotation{1, 0, 0, 0};
};
struct Rig {
  struct Node {
    int parent = -1;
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
};
struct Skin {
  std::shared_ptr<const Rig> rig;
  std::vector<int> joints;
  std::vector<glm::mat4> inverseBind;
};
struct PoseSampler {
  std::vector<JointPose> pose, previous;
  std::vector<glm::mat4> global;
  void evaluate(const Rig &, const Animator &);
};
} // namespace fr
