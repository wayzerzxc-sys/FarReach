#include <AssetLoader.hpp>
#include <chrono>
#include <stdexcept>

namespace fr {

std::string assetCanonicalKey(const std::filesystem::path &path) {
  if (path.empty())
    return {};
  std::error_code ec;
  auto canonical = std::filesystem::weakly_canonical(path, ec);
  auto u = (ec ? path.lexically_normal() : canonical).u8string();
  return {u.begin(), u.end()};
}

std::vector<Mesh>
AssetBatchResult::claimOrAcquire(Engine &engine,
                                 const std::filesystem::path &path) {
  if (path.empty())
    return {};
  const std::string key = assetCanonicalKey(path);
  if (!claimedKeys_.contains(key)) {
    auto it = meshes.find(key);
    if (it != meshes.end()) {
      claimedKeys_.insert(key);
      return it->second;
    }
  }
  if (auto it = meshes.find(key); it != meshes.end()) {
    std::vector<Mesh> acquired;
    for (auto id : it->second) {
      if (!engine.retain(id)) {
        for (auto held : acquired)
          engine.release(held);
        return engine.tryAcquireAsset(path);
      }
      acquired.push_back(id);
    }
    return acquired;
  }
  return engine.tryAcquireAsset(path);
}

void AssetBatchResult::releaseAll(Engine &engine) {
  for (auto &[key, ids] : meshes) {
    if (claimedKeys_.contains(key))
      continue;
    for (auto id : ids)
      engine.release(id);
  }
  meshes.clear();
  paths.clear();
  claimedKeys_.clear();
}

AssetLoader::AssetLoader(Jobs &pool) : jobs_(pool) {}

AssetLoader::~AssetLoader() { cancel(); }

std::string AssetLoader::pathLabel(const std::filesystem::path &path) {
  auto u = path.filename().u8string();
  if (u.empty())
    u = path.u8string();
  return {u.begin(), u.end()};
}

void AssetLoader::releaseOwnedMeshes(Engine *engine) {
  Engine *target = engine ? engine : ownerEngine_;
  if (target) {
    for (auto &[_, ids] : ownedMeshes_)
      for (auto id : ids)
        target->release(id);
  }
  ownedMeshes_.clear();
  ownedPaths_.clear();
  ownerEngine_ = nullptr;
}

void AssetLoader::start(std::span<const std::filesystem::path> paths,
                        DecodeFn decodeFn) {
  cancel();
  ++generation_;
  cancelled_ = false;
  done_ = false;
  loadedCount_ = 0;
  failedCount_ = 0;
  errors_.clear();
  currentLabel_.clear();
  decodeFn_ = decodeFn ? std::move(decodeFn)
                       : DecodeFn([](const std::filesystem::path &p) {
                           return loadGltf(p);
                         });
  token_ = std::make_shared<std::atomic<bool>>(false);

  std::unordered_set<std::string> seen;
  items_.clear();
  items_.reserve(paths.size());
  for (const auto &p : paths) {
    if (p.empty())
      continue;
    std::string key = assetCanonicalKey(p);
    if (!seen.insert(key).second)
      continue;
    Item item;
    item.path = p;
    item.key = std::move(key);
    item.label = pathLabel(p);
    items_.push_back(std::move(item));
  }

  if (items_.empty()) {
    active_ = false;
    done_ = true;
    return;
  }
  active_ = true;
  currentLabel_ = items_.front().label;
}

void AssetLoader::cancel(Engine *engine) {
  if (token_)
    token_->store(true, std::memory_order_release);
  token_.reset();
  // Futures come from Jobs::submit (std::packaged_task), so clearing them
  // never blocks waiting for an in-flight decode.
  items_.clear();
  releaseOwnedMeshes(engine);
  errors_.clear();
  loadedCount_ = 0;
  failedCount_ = 0;
  active_ = false;
  done_ = false;
  cancelled_ = true;
  currentLabel_.clear();
}

void AssetLoader::updateCurrentLabel() {
  for (const auto &item : items_) {
    if (item.state == ItemState::Decoding ||
        item.state == ItemState::PendingCheck) {
      currentLabel_ = item.label;
      return;
    }
  }
  currentLabel_.clear();
}

bool AssetLoader::pump(Engine &engine, unsigned maxUploads, double budgetMs) {
  if (done_)
    return true;
  if (!active_)
    return false;

  const auto startClock = std::chrono::steady_clock::now();
  const auto activeToken = token_;
  const uint64_t activeGen = generation_;
  const bool compressBC = engine.supportsTextureCompression();

  // 1) Resolve GPU cache hits and dispatch uncached items to Jobs,
  //    time-sliced by budgetMs so large projects never spike frame time.
  unsigned checkedThisPump = 0;
  for (auto &item : items_) {
    if (item.state != ItemState::PendingCheck)
      continue;
    if (activeToken && activeToken->load(std::memory_order_acquire))
      return false;
    if (checkedThisPump > 0) {
      double elapsedMs =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - startClock)
              .count();
      if (elapsedMs >= budgetMs)
        break;
    }
    ++checkedThisPump;

    if (auto cached = engine.tryAcquireAsset(item.path); !cached.empty()) {
      ownerEngine_ = &engine;
      ownedMeshes_.emplace(item.key, std::move(cached));
      ownedPaths_.emplace(item.key, item.path);
      item.state = ItemState::Loaded;
      ++loadedCount_;
      continue;
    }

    auto pathCopy = item.path;
    auto fnCopy = decodeFn_;
    auto tokCopy = activeToken;
    item.state = ItemState::Decoding;
    item.future = jobs_.submit([pathCopy = std::move(pathCopy),
                                fnCopy = std::move(fnCopy),
                                tokCopy = std::move(tokCopy),
                                compressBC]() mutable {
      DecodeOutput out;
      if (tokCopy && tokCopy->load(std::memory_order_acquire)) {
        out.cancelled = true;
        return out;
      }
      try {
        out.asset.parts = fnCopy(pathCopy);
        if (tokCopy && tokCopy->load(std::memory_order_acquire)) {
          out.asset.parts.clear();
          out.cancelled = true;
          return out;
        }
        if (compressBC && !out.asset.parts.empty()) {
          out.asset.textures =
              precompressAssetTextures(out.asset.parts, tokCopy.get());
        }
      } catch (const std::exception &e) {
        out.error = e.what();
      } catch (...) {
        out.error = "Unknown decode error";
      }
      if (tokCopy && tokCopy->load(std::memory_order_acquire)) {
        out.asset.parts.clear();
        out.asset.textures.reset();
        out.cancelled = true;
      }
      return out;
    });
  }

  // 2) Upload ready decoded items within count + time budget (always >= 1).
  unsigned uploadedThisPump = 0;
  for (auto &item : items_) {
    if (item.state != ItemState::Decoding)
      continue;
    if (activeToken && activeToken->load(std::memory_order_acquire))
      return false;

    if (uploadedThisPump > 0) {
      if (uploadedThisPump >= maxUploads)
        break;
      double elapsedMs =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - startClock)
              .count();
      if (elapsedMs >= budgetMs)
        break;
    }

    if (item.future.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready)
      continue;

    DecodeOutput out;
    try {
      out = item.future.get();
    } catch (const std::exception &e) {
      out.error = e.what();
    }

    // Double-check generation/token after future.get() in case state shifted.
    if (generation_ != activeGen || out.cancelled ||
        (activeToken && activeToken->load(std::memory_order_acquire))) {
      return false;
    }

    if (!out.error.empty()) {
      errors_.push_back({item.path, item.key, std::move(out.error)});
      item.state = ItemState::Failed;
      ++failedCount_;
      continue;
    }
    if (out.asset.parts.empty()) {
      errors_.push_back({item.path, item.key, "No meshes"});
      item.state = ItemState::Failed;
      ++failedCount_;
      continue;
    }

    try {
      auto ids = engine.uploadAsset(item.path, out.asset);
      ownerEngine_ = &engine;
      ownedMeshes_.emplace(item.key, std::move(ids));
      ownedPaths_.emplace(item.key, item.path);
      item.state = ItemState::Loaded;
      ++loadedCount_;
      ++uploadedThisPump;
    } catch (const std::exception &e) {
      errors_.push_back({item.path, item.key, e.what()});
      item.state = ItemState::Failed;
      ++failedCount_;
    }
  }

  updateCurrentLabel();
  if (loadedCount_ + failedCount_ >= items_.size()) {
    active_ = false;
    done_ = true;
    currentLabel_.clear();
    return true;
  }
  return false;
}

AssetBatchResult AssetLoader::takeResults() {
  AssetBatchResult result;
  if (!done_)
    return result;
  result.meshes = std::move(ownedMeshes_);
  result.paths = std::move(ownedPaths_);
  result.errors = std::move(errors_);
  ownedMeshes_.clear();
  ownedPaths_.clear();
  errors_.clear();
  ownerEngine_ = nullptr;
  items_.clear();
  token_.reset();
  loadedCount_ = 0;
  failedCount_ = 0;
  active_ = false;
  done_ = false;
  currentLabel_.clear();
  return result;
}

float AssetLoader::fraction() const {
  if (items_.empty())
    return done_ ? 1.f : 0.f;
  return float(loadedCount_ + failedCount_) / float(items_.size());
}

} // namespace fr
