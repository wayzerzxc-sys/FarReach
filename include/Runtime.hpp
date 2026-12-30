#pragma once
#include "FarReach.hpp"
#include <condition_variable>
#include <deque>
#include <entt/entity/registry.hpp>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <thread>

namespace fr {
class Jobs {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<std::move_only_function<void()>> queue;
  std::vector<std::jthread> workers;
  void run(std::stop_token);

public:
  explicit Jobs(unsigned count = 0);
  ~Jobs();
  template <class F> auto submit(F f) {
    std::packaged_task<std::invoke_result_t<F>()> task(std::move(f));
    auto result = task.get_future();
    {
      std::lock_guard lock(mutex);
      queue.emplace_back(std::move(task));
    }
    wake.notify_one();
    return result;
  }
};
using MeshLoader = std::function<MeshData(const std::filesystem::path &)>;
class MeshStream {
  Jobs &jobs;
  struct Request {
    std::future<MeshData> data;
    std::promise<Mesh> result;
    bool retain;
  };
  std::deque<Request> pending;

public:
  explicit MeshStream(Jobs &pool) : jobs(pool) {}
  std::future<Mesh> load(std::filesystem::path, MeshLoader,
                         bool retainOccluder = false);
  unsigned pump(Engine &, unsigned budget = 4);
};
struct Pose {
  glm::dvec3 position{};
  glm::quat rotation{1, 0, 0, 0};
  glm::vec3 scale{1.f};
};
struct Model {
  Mesh mesh;
  std::vector<Lod> lods;
  bool occluder = false;
};
struct Cluster {
  double distance;
};
struct Member {
  entt::entity parent;
};
class Scene {
  std::vector<Draw> draws;

public:
  entt::registry entities;
  std::span<const Draw> extract(const Camera &);
};
} // namespace fr
