#define TINYGLTF_NO_STB_IMAGE_WRITE
#include "gltf_access.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <set>

namespace fr::gltf {
static Rig::Clip readClip(const tg::Model &m, const tg::Animation &anim) {
  Rig::Clip clip;
  for (auto &ch : anim.channels) {
    Rig::Track track{};
    auto &path = ch.target_path;
    if (path == "translation")
      track.path = Rig::Track::Translation;
    else if (path == "rotation")
      track.path = Rig::Track::Rotation;
    else if (path == "weights") {
      Access times(m,anim.samplers.at(ch.sampler).input);
      clip.length=std::max(clip.length,times.value(times.a.count-1).x);
      continue;
    }
    else if (path == "scale")
      track.path = Rig::Track::Scale;
    else
      continue;
    track.node = ch.target_node;
    valid(m.nodes.at(track.node).matrix.empty(), "Animated nodes require TRS");
    auto &s = anim.samplers.at(ch.sampler);
    if (s.interpolation == "STEP")
      track.mode = Rig::Track::Step;
    else if (s.interpolation == "LINEAR")
      track.mode = Rig::Track::Linear;
    else if (s.interpolation == "CUBICSPLINE")
      track.mode = Rig::Track::Cubic;
    else
      throw std::runtime_error("Unknown animation interpolation");
    Access times(m, s.input), values(m, s.output);
    valid(times.components == 1 &&
              times.a.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT &&
              values.components ==
                  (track.path == Rig::Track::Rotation ? 4 : 3) &&
              values.a.count ==
                  times.a.count * (track.mode == Rig::Track::Cubic ? 3 : 1),
          "Invalid animation sampler");
    for (size_t k = 0; k < times.a.count; ++k) {
      float t = times.value(k).x;
      valid(std::isfinite(t) && t >= 0 && (!k || t > track.times.back()),
            "Invalid key time");
      track.times.push_back(t);
    }
    for (size_t k = 0; k < values.a.count; ++k) {
      auto v = values.value(k);
      valid(std::isfinite(glm::dot(v, v)), "Invalid key value");
      track.values.push_back(v);
    }
    clip.length = std::max(clip.length, track.times.back());
    clip.tracks.push_back(std::move(track));
  }
  return clip;
}

std::vector<std::shared_ptr<const Skin>> readSkins(const tg::Model &m) {
  if (m.skins.empty())
    return {};
  auto rig = std::make_shared<Rig>();
  rig->nodes.resize(m.nodes.size());
  for (int i = 0; i < int(m.nodes.size()); ++i) {
    auto &n = m.nodes[i];
    auto &node = rig->nodes[i];
    node.name = n.name.empty() ? ("Node_" + std::to_string(i)) : n.name;
    if (n.matrix.size() == 16)
      node.matrix = glm::mat4(glm::make_mat4(n.matrix.data()));
    if (n.translation.size() == 3)
      node.rest.translation = glm::vec3(glm::make_vec3(n.translation.data()));
    if (n.scale.size() == 3)
      node.rest.scale = glm::vec3(glm::make_vec3(n.scale.data()));
    if (n.rotation.size() == 4)
      node.rest.rotation = glm::normalize(glm::quat(
          n.rotation[3], n.rotation[0], n.rotation[1], n.rotation[2]));
    for (int child : n.children) {
      auto &parent = rig->nodes.at(child).parent;
      valid(parent == -1, "Multiple joint parents");
      parent = i;
    }
  }
  for (int i = 0; i < int(m.nodes.size()); ++i)
    if (rig->nodes[i].parent == -1)
      rig->order.push_back(i);
  for (size_t k = 0; k < rig->order.size(); ++k)
    for (int child : m.nodes[rig->order[k]].children)
      rig->order.push_back(child);
  valid(rig->order.size() == m.nodes.size(), "Cyclic skeleton");
  rig->buildIndices();
  std::set<std::string> names;
  for (auto &a : m.animations) {
    auto clip = readClip(m, a);
    std::string base = a.name.empty()
                           ? "Clip " + std::to_string(rig->clips.size() + 1)
                           : a.name;
    clip.name = base;
    for (int n = 2; !names.insert(clip.name).second; ++n)
      clip.name = base + " " + std::to_string(n);
    rig->clips.push_back(std::move(clip));
  }
  rig->buildIndices();
  std::vector<std::shared_ptr<const Skin>> skins;
  for (auto &src : m.skins) {
    auto s = std::make_shared<Skin>();
    s->rig = rig;
    s->joints = src.joints;
    valid(!s->joints.empty() && s->joints.size() <= 65536,
          "Invalid joint count");
    for (int i : s->joints)
      valid(size_t(i) < m.nodes.size(), "Unknown joint");
    s->inverseBind.resize(s->joints.size(), glm::mat4(1));
    if (src.inverseBindMatrices >= 0) {
      Access data(m, src.inverseBindMatrices);
      valid(data.a.type == TINYGLTF_TYPE_MAT4 &&
                data.a.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT &&
                data.a.count >= s->joints.size(),
            "Invalid inverse bind matrices");
      for (size_t i = 0; i < s->joints.size(); ++i)
        std::memcpy(glm::value_ptr(s->inverseBind[i]),
                    data.start + i * data.stride, 64);
    }
    skins.push_back(std::move(s));
  }
  return skins;
}
} // namespace fr::gltf
