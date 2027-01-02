#define TINYGLTF_NO_STB_IMAGE_WRITE
#include "gltf_access.hpp"
#include <set>

namespace fr {
std::vector<float> MorphData::sample(const Animator *anim) const {
  auto evaluate = [&](const Playback &play) {
    auto result = defaults;
    auto it = clips.find(play.clip);
    if (it == clips.end())
      return result;
    auto &clip = it->second;
    double t = play.time;
    if (play.loop && clip.length > 0) {
      t = std::fmod(t, clip.length);
      if (t < 0)
        t += clip.length;
    }
    for (size_t i = 0; i < result.size(); ++i)
      result[i] = clip.weights[i].sample(float(t)).x;
    return result;
  };
  if (!anim)
    return defaults;
  auto result = evaluate(anim->current);
  if (anim->blend > 0 && anim->duration > 0) {
    auto previous = evaluate(anim->previous);
    for (size_t i = 0; i < result.size(); ++i)
      result[i] = glm::mix(result[i], previous[i],
                           glm::clamp(anim->blend / anim->duration, 0.f, 1.f));
  }
  for (auto [i, w] : anim->morphWeights)
    if (i < result.size())
      result[i] = w;
  for (const auto &[name, w] : anim->morphWeightsByName) {
    if (auto it = indexByName.find(name);
        it != indexByName.end() && it->second < result.size())
      result[it->second] = w;
  }
  return result;
}

namespace gltf {
std::shared_ptr<const MorphData> readMorph(const tg::Model &m,
                                           const tg::Primitive &p,
                                           const tg::Mesh &mesh, int node,
                                           glm::mat4 world, size_t count) {
  auto out = std::make_shared<MorphData>();
  auto &weights = node >= 0 && !m.nodes[node].weights.empty()
                      ? m.nodes[node].weights
                      : mesh.weights;
  size_t n = p.targets.size();
  valid(weights.empty() || weights.size() == n, "Invalid morph weights");
  for (double value : weights) {
    valid(std::isfinite(float(value)), "Invalid morph weight");
    out->defaults.push_back(float(value));
  }
  out->defaults.resize(n);
  out->names.resize(n);
  if (mesh.extras.IsObject() && mesh.extras.Has("targetNames")) {
    const auto &tn = mesh.extras.Get("targetNames");
    if (tn.IsArray()) {
      const size_t limit = std::min(n, tn.ArrayLen());
      for (size_t i = 0; i < limit; ++i) {
        const auto &item = tn.Get(int(i));
        if (!item.IsString())
          continue;
        std::string name = item.Get<std::string>();
        if (name.empty())
          continue;
        out->names[i] = name;
        out->indexByName.try_emplace(std::move(name), unsigned(i));
      }
    }
  }
  auto normal = glm::transpose(glm::inverse(glm::mat3(world)));
  for (auto &attrs : p.targets) {
    auto &target = out->targets.emplace_back(count);
    for (auto &[key, id] : attrs) {
      if (key != "POSITION" && key != "NORMAL" && key != "TANGENT")
        continue;
      Access a(m, id);
      valid(a.a.count == count && a.components == 3, "Invalid morph target");
      for (size_t i = 0; i < count; ++i) {
        glm::vec3 delta(a.value(i));
        valid(std::isfinite(glm::dot(delta, delta)), "Non-finite morph delta");
        if (key == "POSITION")
          target[i].position = glm::mat3(world) * delta;
        if (key == "NORMAL")
          target[i].normal = normal * delta;
        if (key == "TANGENT")
          target[i].tangent = glm::mat3(world) * delta;
      }
    }
  }
  std::set<std::string> names;
  for (auto &a : m.animations) {
    std::string base =
        a.name.empty() ? "Clip " + std::to_string(names.size() + 1) : a.name;
    auto name = base;
    for (int j = 2; !names.insert(name).second; ++j)
      name = base + " " + std::to_string(j);
    MorphData::Clip clip;
    for (auto &ch : a.channels) {
      auto &s = a.samplers.at(ch.sampler);
      Access times(m, s.input);
      valid(times.components == 1, "Invalid animation times");
      clip.length = std::max(clip.length, times.value(times.a.count - 1).x);
      if (ch.target_node != node || ch.target_path != "weights")
        continue;
      Access values(m, s.output);
      size_t factor = s.interpolation == "CUBICSPLINE" ? 3 : 1;
      valid((factor == 3 || s.interpolation == "STEP" ||
             s.interpolation == "LINEAR") &&
                values.components == 1 &&
                values.a.count == times.a.count * n * factor &&
                clip.weights.empty(),
            "Invalid morph animation");
      for (size_t j = 0; j < n; ++j) {
        auto &track = clip.weights.emplace_back();
        track.path =
            Rig::Track::Translation; // scalar, no quaternion interpolation
        track.mode = factor == 3                 ? Rig::Track::Cubic
                     : s.interpolation == "STEP" ? Rig::Track::Step
                                                 : Rig::Track::Linear;
        for (size_t k = 0; k < times.a.count; ++k) {
          float t = times.value(k).x;
          valid(std::isfinite(t) && t >= 0 && (!k || t > track.times.back()),
                "Invalid morph key time");
          track.times.push_back(t);
          for (size_t l = 0; l < factor; ++l) {
            float v = values.value((k * factor + l) * n + j).x;
            valid(std::isfinite(v), "Invalid morph key");
            track.values.emplace_back(v);
          }
        }
      }
    }
    if (!clip.weights.empty())
      out->clips.emplace(name, std::move(clip));
  }
  return out;
}
} // namespace gltf
} // namespace fr
