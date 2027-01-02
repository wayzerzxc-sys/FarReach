#include "world_runtime.hpp"
#include <chrono>
#include <cmath>

namespace fr {
bool WorldControl::add(WorldChunk c) {
  if (c.path.empty() || !c.path.ends_with(".frproj") || !std::isfinite(c.x) ||
      !std::isfinite(c.z) || !std::isfinite(c.loadRadius) ||
      !std::isfinite(c.unloadRadius) || c.loadRadius <= 0 ||
      c.unloadRadius < c.loadRadius)
    return false;
  auto path = fs::u8path(c.path);
  if (path.has_root_path() || path.lexically_normal() != path ||
      *path.begin() == ".." || c.path.find('\0') != std::string::npos)
    return false;
  auto &request = chunks[c.path];
  request.config = std::move(c);
  request.remove = false;
  if (request.status == ChunkStatus::Failed)
    request.status = ChunkStatus::Unloaded;
  return true;
}
bool WorldControl::remove(std::string_view path) {
  auto it = chunks.find(std::string(path));
  if (it == chunks.end())
    return false;
  it->second.remove = true;
  return true;
}
ChunkStatus WorldControl::status(std::string_view path) const {
  auto it = chunks.find(std::string(path));
  return it == chunks.end() ? ChunkStatus::Unloaded : it->second.status;
}

// One batch at a time gives all chunks a shared per-frame upload budget.
// Each resident object owns a reference. A small LRU keeps the last assets
// warm across a boundary crossing, independently of live object references.
struct WorldRuntime::Stream {
  Jobs jobs{2};
  AssetLoader loader{jobs};
  std::future<Baseline> reading;
  std::string key;
  Baseline incoming;
  Engine *engine = nullptr;
  struct CacheEntry {
    std::vector<Mesh> meshes;
    uint64_t stamp;
  };
  std::map<fs::path, CacheEntry> cache;
  uint64_t clock = 0;

  void release(const Baseline &objects) {
    for (auto &o : objects)
      for (auto id : o.meshes)
        engine->release(id);
  }
  void discard() {
    loader.cancel();
    reading = {};
    release(incoming);
    incoming.clear();
    key.clear();
  }
  ~Stream() {
    discard();
    clearCache();
  }
  void clearCache() {
    for (auto &[path, entry] : cache)
      for (auto mesh : entry.meshes)
        engine->release(mesh);
    cache.clear();
  }
  void trim() {
    while (cache.size() > 16) {
      auto it =
          std::min_element(cache.begin(), cache.end(), [](auto &a, auto &b) {
            return a.second.stamp < b.second.stamp;
          });
      for (auto mesh : it->second.meshes)
        engine->release(mesh);
      cache.erase(it);
    }
  }
  void start(const fs::path &root, const std::string &name) {
    key = name;
    reading = jobs.submit([root, name] {
      auto file = resolveProjectPath(root, root, name);
      if (file.empty())
        throw std::runtime_error("Chunk missing or outside project");
      auto data = readProject(file);
      for (auto &o : data.objects)
        o.source = o.source.lexically_normal();
      return std::move(data.objects);
    });
  }
  bool ready(Physics &physics) {
    if (reading.valid()) {
      if (reading.wait_for(std::chrono::seconds(0)) !=
          std::future_status::ready)
        return false;
      incoming = reading.get();
      std::vector<fs::path> paths;
      for (auto &o : incoming) {
        if (o.source.empty())
          continue;
        if (!engine)
          throw std::runtime_error("Model streaming requires bindRenderEngine");
        if (!cache.contains(o.source))
          paths.push_back(o.source);
      }
      if (!paths.empty()) {
        std::map<fs::path, std::vector<std::pair<Collider, glm::vec3>>> shapes;
        for (auto &o : incoming)
          if (o.body != Body::None && (isStaticOnlyCollider(o.collider) ||
                                       o.collider == Collider::ConvexHull))
            shapes[o.source].emplace_back(o.collider, o.scale);
        // Stream's Jobs join before Physics is destroyed. No ECS or GPU access
        // here.
        loader.start(paths, [&physics,
                             shapes = std::move(shapes)](const fs::path &path) {
          auto parts = loadGltf(path);
          if (auto it = shapes.find(path); it != shapes.end())
            for (auto &[type, scale] : it->second)
              physics.prepareCollider(path, type, scale, parts);
          return parts;
        });
      }
    }
    if (loader.active()) {
      if (!loader.pump(*engine))
        return false;
      auto result = loader.takeResults();
      if (!result.errors.empty()) {
        result.releaseAll(*engine);
        throw std::runtime_error(result.errors.front().message);
      }
      for (auto &[id, path] : result.paths)
        cache.emplace(path,
                      CacheEntry{std::move(result.meshes.at(id)), ++clock});
      result.releaseAll(*engine);
    }
    for (auto &o : incoming) {
      if (o.source.empty())
        continue;
      auto &entry = cache.at(o.source);
      entry.stamp = ++clock;
      for (auto mesh : entry.meshes) {
        if (!engine->retain(mesh))
          throw std::runtime_error("Stale mesh");
        o.meshes.push_back(mesh);
      }
    }
    trim();
    return true;
  }
};

WorldRuntime::WorldRuntime(Scene &s, SharedState &sh, Scripts &sc, Physics &ph,
                           Baseline data, std::function<void()> cleanup)
    : scene(s), shared(sh), scripts(sc), physics(ph), reap(std::move(cleanup)) {
  resident.emplace("", std::move(data));
}
WorldRuntime::~WorldRuntime() {
  if (stream)
    for (auto &[key, objects] : resident)
      if (!key.empty())
        stream->release(objects);
}
void WorldRuntime::unload(const std::string &key) {
  auto &reg = scene.entities;
  for (auto e : reg.view<WorldMember>())
    if (reg.get<WorldMember>(e).scope == key)
      reg.get_or_emplace<PendingDestroy>(e);
  reap();
  auto it = resident.find(key);
  if (it != resident.end()) {
    stream->release(it->second);
    resident.erase(it);
  }
  physics.flushNavTiles();
}
void WorldRuntime::pump(glm::dvec3 focus) {
  auto &chunks = shared.worldControl.chunks;
  if (chunks.empty()) {
    if (stream)
      stream->clearCache();
    return;
  }
  if (!stream)
    stream = std::make_unique<Stream>();
  auto &job = *stream;
  auto &reg = scene.entities;
  auto *owner = reg.try_get<WorldMember>(shared.activePlayer);
  const std::string pinned = owner ? owner->scope : "";
  std::string nearest;
  double best = std::numeric_limits<double>::infinity();
  for (auto it = chunks.begin(); it != chunks.end();) {
    auto &[key, request] = *it;
    auto &c = request.config;
    if (request.status == ChunkStatus::Unloaded && resident.contains(key))
      request.status = ChunkStatus::Loaded;
    const auto distance =
        key == pendingScope ? -1.0 : std::hypot(focus.x - c.x, focus.z - c.z);
    if ((request.remove || distance > c.unloadRadius) && pinned != key) {
      if (job.key == key)
        job.discard();
      if (resident.contains(key)) {
        try {
          dormant[key] = capture(key);
          unload(key);
        } catch (const std::exception &ex) {
          if (request.status != ChunkStatus::Failed && shared.log)
            shared.log("Chunk kept resident: " + key + " " + ex.what());
          request.status = ChunkStatus::Failed;
          ++it;
          continue;
        }
      }
      request.status = ChunkStatus::Unloaded;
      if (request.remove) {
        it = chunks.erase(it);
        continue;
      }
    } else if (request.status == ChunkStatus::Unloaded &&
               distance <= c.loadRadius && distance < best) {
      best = distance;
      nearest = key;
    }
    ++it;
  }
  if (job.key.empty() && nearest.empty())
    return;
  try {
    if (job.key.empty()) {
      chunks.at(nearest).status = ChunkStatus::Loading;
      job.engine = shared.mutableEngine;
      job.start(shared.projectRoot, nearest);
    }
    if (!job.ready(physics))
      return;
    auto key = job.key;
    if (resident.contains(key))
      throw std::runtime_error("Chunk is already resident");
    auto plan =
        prepare(key, job.incoming,
                dormant.contains(key) ? dormant.at(key) : Json::object());
    if (reg.view<Identity>().size() + plan.size() > 32768)
      throw std::runtime_error("Runtime object limit");
    std::unordered_set<std::string> ids;
    for (auto e : reg.view<Identity>())
      ids.insert(reg.get<Identity>(e).guid);
    for (auto &[scope, objects] : resident)
      for (auto &o : objects)
        ids.insert(o.guid);
    for (auto &o : job.incoming)
      if (ids.contains(o.guid))
        throw std::runtime_error("Duplicate chunk GUID: " + o.guid);
    for (auto &r : plan)
      if (!ids.insert(r.object.guid).second)
        throw std::runtime_error("Duplicate live GUID");
    resident.emplace(key, std::move(job.incoming));
    job.incoming.clear();
    try {
      apply(key, plan);
      physics.flushNavTiles();
    } catch (...) {
      unload(key);
      throw;
    }
    if (key == pendingScope) {
      for (auto e : reg.view<Identity, Character>()) {
        if (reg.get<Identity>(e).guid == pendingPlayer &&
            shared.activePlayer == entt::null) {
          shared.activePlayer = e;
          shared.playerChanged = true;
        }
      }
      pendingPlayer.clear();
      pendingScope.clear();
    }
    dormant.erase(key);
    chunks.at(key).status = ChunkStatus::Loaded;
    job.key.clear();
    scripts.attachPending();
  } catch (const std::exception &ex) {
    if (shared.log)
      shared.log("Chunk " + job.key + ": " + ex.what());
    if (!job.key.empty())
      chunks.at(job.key).status = ChunkStatus::Failed;
    job.discard();
    job.trim();
  }
}
void WorldRuntime::update(glm::dvec3 camera) {
  auto &control = shared.worldControl;
  if (!control.slot.empty()) {
    auto slot = std::exchange(control.slot, {});
    const bool success = control.loading ? load(slot) : save(slot);
    if (control.slot.empty())
      control.result = success ? "ok" : "failed";
  }
  if (auto *tr = scene.entities.try_get<Transform>(shared.activePlayer))
    camera = tr->position;
  if (!control.chunks.empty() || stream)
    pump(control.focus.value_or(camera));
  physics.flushNavTiles();
}
} // namespace fr
