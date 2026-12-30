#include <Animation.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
void Animator::play(std::string name, bool loop, float fade) {
  previous = current;
  current = {std::move(name), 0, loop};
  duration = blend = std::max(0.f, fade);
  paused = false;
}
void Animator::advance(float dt) {
  if (paused)
    return;
  current.time += dt * speed;
  if (blend > 0) {
    previous.time += dt * speed;
    blend = std::max(0.f, blend - dt);
  }
}
static glm::quat quat(glm::vec4 v) {
  return glm::dot(v, v) > 1e-12f ? glm::normalize(glm::quat(v.w, v.x, v.y, v.z))
                                 : glm::quat(1, 0, 0, 0);
}
glm::vec4 Rig::Track::sample(float t) const {
  auto key = [&](size_t i) { return mode == Cubic ? 3 * i + 1 : i; };
  if (t <= times.front())
    return values[key(0)];
  if (t >= times.back())
    return values[key(times.size() - 1)];
  auto b =
      size_t(std::upper_bound(times.begin(), times.end(), t) - times.begin());
  auto a = b - 1;
  float dt = times[b] - times[a], u = (t - times[a]) / dt;
  auto x = values[key(a)], y = values[key(b)];
  if (mode == Step)
    return x;
  if (mode == Cubic) {
    float v = 1 - u;
    return (1 + 2 * u) * v * v * x + (1 + 2 * v) * u * u * y +
           dt * u * v * (v * values[key(a) + 1] - u * values[key(b) - 1]);
  }
  if (path != Rotation)
    return glm::mix(x, y, u);
  auto q = glm::slerp(quat(x), quat(y), u);
  return {q.x, q.y, q.z, q.w};
}
static void sampleClip(const Rig &rig, const Playback &state,
                       std::vector<JointPose> &pose) {
  pose.resize(rig.nodes.size());
  for (auto i : rig.order)
    pose[i] = rig.nodes[i].rest;
  if (state.clip.empty())
    return;
  for (auto &clip : rig.clips) {
    if (clip.name != state.clip)
      continue;
    double t = state.time;
    if (state.loop && clip.length > 0) {
      t = std::fmod(t, clip.length);
      if (t < 0)
        t += clip.length;
    }
    for (auto &track : clip.tracks) {
      auto &local = pose[track.node];
      auto v = track.sample(float(t));
      switch (track.path) {
      case Rig::Track::Translation:
        local.translation = v;
        break;
      case Rig::Track::Rotation:
        local.rotation = quat(v);
        break;
      case Rig::Track::Scale:
        local.scale = v;
        break;
      }
    }
    break;
  }
}
void PoseSampler::evaluate(const Rig &rig, const Animator &a) {
  sampleClip(rig, a.current, pose);
  if (a.blend > 0)
    sampleClip(rig, a.previous, previous);
  global.resize(rig.nodes.size());
  for (auto i : rig.order) {
    auto &node = rig.nodes[i];
    auto p = pose[i];
    if (a.blend > 0) {
      float u = a.blend / a.duration;
      p.translation = glm::mix(p.translation, previous[i].translation, u);
      p.scale = glm::mix(p.scale, previous[i].scale, u);
      p.rotation = glm::slerp(p.rotation, previous[i].rotation, u);
    }
    auto local = glm::scale(glm::mat4_cast(p.rotation), p.scale);
    local[3] = glm::vec4(p.translation, 1);
    global[i] =
        (node.parent < 0 ? node.matrix : global[node.parent] * node.matrix) *
        local;
  }
}
} // namespace fr
