#pragma once
#include "internal.hpp"
#include <AssetLoader.hpp>
#include <json.hpp>

namespace fr {
// One scope per authored scene. The empty path is the always resident scene.
// Baselines are immutable input data, never a second simulation.
class WorldRuntime {
  using Json = nlohmann::json;
  using Baseline = std::vector<Object>;
  Scene &scene;
  SharedState &shared;
  Scripts &scripts;
  Physics &physics;
  std::function<void()> reap;
  std::map<std::string, Baseline> resident;
  Json dormant = Json::object();
  std::string pendingPlayer, pendingScope;

  struct Record {
    Object object;
    std::string prefab;
    BodySnapshot motion;
    std::optional<ReflectMap> state;
  };
  using Plan = std::vector<Record>;
  Json capture(const std::string &key) const;
  Json snapshot() const;
  Plan prepare(const std::string &key, const Baseline &base,
               const Json &delta) const;
  void apply(const std::string &key, const Plan &plan);
  void restore(const Json &scopes);

  struct Stream;
  std::unique_ptr<Stream> stream;
  void pump(glm::dvec3 focus);
  void unload(const std::string &key);

public:
  WorldRuntime(Scene &, SharedState &, Scripts &, Physics &, Baseline,
               std::function<void()> reap);
  ~WorldRuntime();
  bool save(std::string_view slot);
  bool load(std::string_view slot);
  void update(glm::dvec3 camera);
};
} // namespace fr
