#include <Animation.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
void Animator::play(std::string name, bool loop, float fade) {
  previous = current;
  current = {std::move(name), 0, loop};
  duration = blend = std::max(0.f, fade);
  paused = false;
  ++playSerial;
}
void Animator::stop(float fade) { play({}, true, fade); }
void Animator::seek(double time) {
  if (!std::isfinite(time))
    return;
  current.time = time;
  ++seekSerial;
}
void Animator::advance(float dt) {
  if (paused || !std::isfinite(dt))
    return;
  current.time += dt * speed;
  if (blend > 0) {
    previous.time += dt * speed;
    blend = std::max(0.f, blend - dt);
  }
}
void Rig::buildIndices() {
  nodeByName.clear();
  nodeByName.reserve(nodes.size());
  for (int i = 0; i < int(nodes.size()); ++i) {
    nodes[i].children.clear();
    if (!nodes[i].name.empty())
      nodeByName.try_emplace(nodes[i].name, i);
  }
  for (int i = 0; i < int(nodes.size()); ++i) {
    int p = nodes[i].parent;
    if (p >= 0 && p < int(nodes.size()))
      nodes[p].children.push_back(i);
  }
  clipByName.clear();
  clipByName.reserve(clips.size());
  for (int i = 0; i < int(clips.size()); ++i) {
    if (!clips[i].name.empty())
      clipByName.try_emplace(clips[i].name, i);
  }
}
int Rig::findNode(std::string_view name) const {
  if (name.empty())
    return -1;
  if (!nodeByName.empty()) {
    auto it = nodeByName.find(std::string(name));
    return it != nodeByName.end() ? it->second : -1;
  }
  for (int i = 0; i < int(nodes.size()); ++i)
    if (nodes[i].name == name)
      return i;
  return -1;
}
int Rig::findClipIndex(std::string_view name) const {
  if (name.empty())
    return -1;
  if (!clipByName.empty()) {
    auto it = clipByName.find(std::string(name));
    return it != clipByName.end() ? it->second : -1;
  }
  for (int i = 0; i < int(clips.size()); ++i)
    if (clips[i].name == name)
      return i;
  return -1;
}
const Rig::Clip *Rig::findClip(std::string_view name) const {
  int idx = findClipIndex(name);
  return idx >= 0 ? &clips[idx] : nullptr;
}
static glm::quat safeQuat(glm::vec4 v) {
  float d = glm::dot(v, v);
  if (!(d > 1e-12f) || !std::isfinite(d))
    return glm::quat(1, 0, 0, 0);
  return glm::normalize(glm::quat(v.w, v.x, v.y, v.z));
}
glm::vec4 Rig::Track::sample(float t) const {
  if (times.empty() || values.empty())
    return path == Rotation ? glm::vec4(0, 0, 0, 1) : glm::vec4(0);
  auto key = [&](size_t i) { return mode == Cubic ? 3 * i + 1 : i; };
  if (t <= times.front() || times.size() == 1)
    return values[key(0)];
  if (t >= times.back())
    return values[key(times.size() - 1)];
  auto b =
      size_t(std::upper_bound(times.begin(), times.end(), t) - times.begin());
  auto a = b - 1;
  float dt = times[b] - times[a];
  if (!(dt > 1e-8f))
    return values[key(a)];
  float u = std::clamp((t - times[a]) / dt, 0.f, 1.f);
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
  auto q = glm::slerp(safeQuat(x), safeQuat(y), u);
  return {q.x, q.y, q.z, q.w};
}
static void sampleClip(const Rig &rig, const Playback &state,
                       std::vector<JointPose> &pose) {
  pose.resize(rig.nodes.size());
  for (auto i : rig.order)
    pose[i] = rig.nodes[i].rest;
  const Rig::Clip *clip = rig.findClip(state.clip);
  if (!clip)
    return;
  double t = state.time;
  if (state.loop && clip->length > 0) {
    t = std::fmod(t, clip->length);
    if (t < 0)
      t += clip->length;
  } else if (clip->length > 0) {
    t = std::clamp(t, 0.0, double(clip->length));
  }
  for (auto &track : clip->tracks) {
    if (track.node < 0 || size_t(track.node) >= pose.size())
      continue;
    auto &local = pose[track.node];
    auto v = track.sample(float(t));
    switch (track.path) {
    case Rig::Track::Translation:
      local.translation = v;
      break;
    case Rig::Track::Rotation:
      local.rotation = safeQuat(v);
      break;
    case Rig::Track::Scale:
      local.scale = v;
      break;
    }
  }
}
void PoseSampler::sampleLocal(const Rig &rig, const Animator &a) {
  sampleClip(rig, a.current, pose);
  if (a.blend > 0 && a.duration > 0)
    sampleClip(rig, a.previous, previous);
}
void PoseSampler::blendLocal(const Rig &rig, const Animator &a) {
  const size_t n = rig.nodes.size();
  blended.resize(n);
  const bool blending = a.blend > 0 && a.duration > 0 && previous.size() == n;
  const float u = blending ? std::clamp(a.blend / a.duration, 0.f, 1.f) : 0.f;
  for (auto i : rig.order) {
    auto p = pose[i];
    if (blending) {
      p.translation = glm::mix(p.translation, previous[i].translation, u);
      p.scale = glm::mix(p.scale, previous[i].scale, u);
      p.rotation = glm::slerp(p.rotation, previous[i].rotation, u);
    }
    blended[i] = p;
  }
}
void PoseSampler::computeGlobal(const Rig &rig,
                                const std::vector<JointPose> &localPoses) {
  global.resize(rig.nodes.size());
  for (auto i : rig.order) {
    auto &node = rig.nodes[i];
    const auto &p = localPoses[i];
    auto local = glm::scale(glm::mat4_cast(p.rotation), p.scale);
    local[3] = glm::vec4(p.translation, 1);
    global[i] =
        (node.parent < 0 ? node.matrix : global[node.parent] * node.matrix) *
        local;
  }
}
void PoseSampler::computeGlobalFromBlended(const Rig &rig) {
  computeGlobal(rig, blended);
}
void PoseSampler::evaluate(const Rig &rig, const Animator &a) {
  sampleLocal(rig, a);
  blendLocal(rig, a);
  computeGlobalFromBlended(rig);
}
} // namespace fr
