#pragma once
#include "Runtime.hpp"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fr {

// Default frame budgets for background GPU uploads (shared by Editor,
// AssetLoader, and World Streaming). Always uploads at least 1 ready
// decoded asset per pump call so large assets guarantee forward progress.
inline constexpr unsigned kDefaultAssetUploadsPerFrame = 2;
inline constexpr double kDefaultAssetUploadBudgetMs = 4.0;

// Canonical UTF-8 cache key matching Engine::tryAcquireAsset / uploadAsset.
std::string assetCanonicalKey(const std::filesystem::path &path);

struct AssetError {
  std::filesystem::path path;
  std::string key;
  std::string message;
};

struct AssetBatchResult {
  // Exactly one acquired/uploaded refcount per unique canonical path.
  std::unordered_map<std::string, std::vector<Mesh>> meshes;
  std::unordered_map<std::string, std::filesystem::path> paths;
  std::vector<AssetError> errors;

  // Transfers ownership of a unique path's meshes to the first caller;
  // subsequent callers sharing the same path acquire an extra refcount via
  // Engine::retain without another file timestamp check.
  std::vector<Mesh> claimOrAcquire(Engine &engine,
                                   const std::filesystem::path &path);

  // Releases every mesh still owned by this result (i.e. not claimed).
  void releaseAll(Engine &engine);

private:
  std::unordered_set<std::string> claimedKeys_;
};

// Reusable background asset batch loader built on Jobs and Engine's asset
// cache. Zero ImGui dependencies — designed to be shared by Editor project
// loading and World Streaming.
//
// Lifetime: cancel() or destroy before the associated Engine is destroyed so
// any un-transferred GPU Mesh handles can be released safely.
class AssetLoader {
public:
  using DecodeFn =
      std::function<std::vector<MeshData>(const std::filesystem::path &)>;

  explicit AssetLoader(Jobs &pool);
  ~AssetLoader();
  AssetLoader(const AssetLoader &) = delete;
  AssetLoader &operator=(const AssetLoader &) = delete;

  // Cancels any previous batch and queues a new deduplicated batch.
  // Empty input completes immediately (done() == true, active() == false).
  // Actual decode dispatch runs on the first pump() so paths already in
  // Engine's GPU cache skip disk decoding altogether.
  void start(std::span<const std::filesystem::path> paths,
             DecodeFn decodeFn = {});

  // Cancels the active batch, ignores late worker completions, and releases
  // any acquired/uploaded meshes not yet transferred via takeResults().
  // Never blocks waiting for in-flight worker tasks.
  void cancel(Engine *engine = nullptr);

  // Must be called on the main thread (owns Engine GPU calls).
  // 1) Checks tryAcquireAsset for any PendingCheck items and submits cache
  //    misses to the Jobs pool.
  // 2) Uploads ready decoded items within maxUploads and budgetMs, always
  //    processing at least 1 ready item per call for forward progress.
  // Returns true when the batch has finished (all items loaded or failed).
  bool pump(Engine &engine,
            unsigned maxUploads = kDefaultAssetUploadsPerFrame,
            double budgetMs = kDefaultAssetUploadBudgetMs);

  // Transfers ownership of all loaded meshes and errors to the caller and
  // clears the completed batch state. Returns empty if not done().
  AssetBatchResult takeResults();

  bool active() const { return active_; }
  bool done() const { return done_; }
  bool cancelled() const { return cancelled_; }
  uint64_t generation() const { return generation_; }
  size_t total() const { return items_.size(); }
  size_t completed() const { return loadedCount_ + failedCount_; }
  size_t failed() const { return failedCount_; }
  float fraction() const;
  std::string currentLabel() const { return currentLabel_; }
  const std::vector<AssetError> &errors() const { return errors_; }

private:
  struct DecodeOutput {
    PreparedAsset asset;
    std::string error;
    bool cancelled = false;
  };
  enum class ItemState { PendingCheck, Decoding, Loaded, Failed };
  struct Item {
    std::filesystem::path path;
    std::string key;
    std::string label;
    ItemState state = ItemState::PendingCheck;
    std::future<DecodeOutput> future;
  };

  void releaseOwnedMeshes(Engine *engine);
  void updateCurrentLabel();
  static std::string pathLabel(const std::filesystem::path &path);

  Jobs &jobs_;
  DecodeFn decodeFn_;
  std::shared_ptr<std::atomic<bool>> token_;
  std::vector<Item> items_;
  std::unordered_map<std::string, std::vector<Mesh>> ownedMeshes_;
  std::unordered_map<std::string, std::filesystem::path> ownedPaths_;
  std::vector<AssetError> errors_;
  Engine *ownerEngine_ = nullptr;
  uint64_t generation_ = 0;
  size_t loadedCount_ = 0;
  size_t failedCount_ = 0;
  bool active_ = false;
  bool done_ = false;
  bool cancelled_ = false;
  std::string currentLabel_;
};

} // namespace fr
