#include <AssetLoader.hpp>
#include <Game.hpp>
#include "texture_compress.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace fr;

namespace {

void expect(bool ok, const std::string &msg) {
  if (!ok)
    throw std::runtime_error(msg);
}

void writeSimpleGltf(const fs::path &path) {
  const std::string json = R"({
  "asset": {"version": "2.0"},
  "buffers": [{"byteLength": 42, "uri": "data:application/octet-stream;base64,AACAvwAAgL8AAAAAAACAPwAAgL8AAAAAAAAAAAAAgD8AAAAAAAABAAIA"}],
  "bufferViews": [
    {"buffer": 0, "byteLength": 36},
    {"buffer": 0, "byteOffset": 36, "byteLength": 6}
  ],
  "accessors": [
    {"bufferView": 0, "componentType": 5126, "type": "VEC3", "count": 3, "min": [-1, -1, 0], "max": [1, 1, 0]},
    {"bufferView": 1, "componentType": 5123, "type": "SCALAR", "count": 3}
  ],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
  "nodes": [{"mesh": 0}],
  "scenes": [{"nodes": [0]}],
  "scene": 0
})";
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out)
    throw std::runtime_error("Failed to create temp glTF: " + path.string());
  out << json;
}

bool waitPumpUntilDone(AssetLoader &loader, Engine &engine,
                       unsigned maxUploads = kDefaultAssetUploadsPerFrame,
                       double budgetMs = kDefaultAssetUploadBudgetMs) {
  for (int i = 0; i < 400; ++i) {
    if (loader.pump(engine, maxUploads, budgetMs))
      return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return loader.done();
}

void pumpFrames(Engine &engine, int count = 4) {
  for (int i = 0; i < count; ++i)
    engine.render({}, {});
}

} // namespace

int main(int argc, char **) try {
  const bool validation = argc > 1;
  const fs::path tempDir =
      fs::temp_directory_path() /
      ("fr-async-loader-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::create_directories(tempDir);
  struct Cleanup {
    fs::path dir;
    ~Cleanup() {
      std::error_code ec;
      fs::remove_all(dir, ec);
    }
  } cleanup{tempDir};

  const fs::path modelA = tempDir / "model_a.gltf";
  const fs::path modelB = tempDir / "model_b.gltf";
  const fs::path modelC = tempDir / "model_c.gltf";
  const fs::path modelD = tempDir / "model_d.gltf";
  const fs::path missing = tempDir / "does_not_exist.gltf";
  writeSimpleGltf(modelA);
  writeSimpleGltf(modelB);
  writeSimpleGltf(modelC);
  writeSimpleGltf(modelD);

  Engine engine({640, 360, false, validation, true});
  Jobs pool(2);

  // 1. Empty batch completes immediately.
  {
    AssetLoader loader(pool);
    loader.start({});
    expect(loader.done(), "empty batch done()");
    expect(!loader.active(), "empty batch !active()");
    expect(loader.total() == 0 && loader.completed() == 0 && loader.failed() == 0,
           "empty batch counts == 0");
    expect(loader.fraction() == 1.f, "empty batch fraction() == 1");
    auto res = loader.takeResults();
    expect(res.meshes.empty() && res.errors.empty(), "empty batch result empty");
  }

  // 2. Deduplication: 3 copies of same path decode once and share valid Mesh handles.
  {
    std::atomic<int> decodeCalls{0};
    AssetLoader loader(pool);
    std::vector<fs::path> req = {modelA, tempDir / "." / "model_a.gltf", modelA};
    loader.start(req, [&](const fs::path &p) {
      ++decodeCalls;
      return loadGltf(p);
    });
    expect(loader.active() && !loader.done(), "dedup batch active");
    expect(loader.total() == 1, "dedup total() == 1");
    expect(waitPumpUntilDone(loader, engine), "dedup batch completed");
    expect(decodeCalls.load() == 1, "dedup decoded exactly once");
    if (loader.failed() != 0 && !loader.errors().empty())
      throw std::runtime_error("dedup unexpected error: " + loader.errors().front().message);
    expect(loader.completed() == 1 && loader.failed() == 0, "dedup counts");

    auto res = loader.takeResults();
    expect(res.meshes.size() == 1 && res.errors.empty(), "dedup 1 unique result");
    auto m0 = res.claimOrAcquire(engine, req[0]);
    auto m1 = res.claimOrAcquire(engine, req[1]);
    auto m2 = res.claimOrAcquire(engine, req[2]);
    expect(!m0.empty() && m0 == m1 && m1 == m2, "dedup shared handles match");
    res.releaseAll(engine);

    // Re-running a batch for an already-cached asset must skip worker decode completely.
    std::atomic<int> cacheDecodeCalls{0};
    std::vector<fs::path> singleReq = {modelA};
    loader.start(singleReq, [&](const fs::path &p) {
      ++cacheDecodeCalls;
      return loadGltf(p);
    });
    expect(loader.pump(engine, 1, 1000.0), "cache hit completes on first pump");
    expect(cacheDecodeCalls.load() == 0, "cache hit skipped decode");
    auto res2 = loader.takeResults();
    expect(res2.meshes.size() == 1, "cache hit returned mesh");
    res2.releaseAll(engine);

    // Release all 3 claimed refs and verify cache entry is evicted cleanly.
    for (auto id : m0)
      engine.release(id);
    for (auto id : m1)
      engine.release(id);
    for (auto id : m2)
      engine.release(id);
    expect(engine.tryAcquireAsset(modelA).empty(), "all refs released, evicted");
    pumpFrames(engine);
  }

  // 3. Frame-budgeted pump: maxUploads=1 uploads strictly 1 asset per pump call.
  {
    AssetLoader loader(pool);
    std::atomic<int> decoded{0};
    std::vector<fs::path> req = {modelA, modelB, modelC};
    loader.start(req, [&](const fs::path &p) {
      auto data = loadGltf(p);
      ++decoded;
      return data;
    });
    expect(loader.total() == 3, "budget total == 3");

    // First pump dispatches workers; wait until all 3 decodes finish on pool.
    expect(!loader.pump(engine, 1, 1000.0), "budget first pump dispatches");
    for (int i = 0; i < 400 && decoded.load() < 3; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    expect(decoded.load() == 3, "all 3 decodes finished on worker pool");
    // Give packaged_task promises a moment to mark futures ready.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    expect(!loader.pump(engine, 1, 1000.0), "pump 1 not yet done");
    expect(loader.completed() == 1, "pump 1 uploaded strictly 1");
    expect(std::abs(loader.fraction() - (1.f / 3.f)) < 0.01f, "fraction 1/3");

    expect(!loader.pump(engine, 1, 1000.0), "pump 2 not yet done");
    expect(loader.completed() == 2, "pump 2 uploaded strictly 2");
    expect(std::abs(loader.fraction() - (2.f / 3.f)) < 0.01f, "fraction 2/3");

    expect(loader.pump(engine, 1, 1000.0), "pump 3 finished");
    expect(loader.done() && loader.completed() == 3 && loader.failed() == 0,
           "pump 3 completed 3/3");
    expect(loader.fraction() == 1.f, "fraction 1.0");

    auto res = loader.takeResults();
    expect(res.meshes.size() == 3, "budget loaded 3 meshes");
    res.releaseAll(engine);
    expect(engine.tryAcquireAsset(modelA).empty(), "modelA released");
    expect(engine.tryAcquireAsset(modelB).empty(), "modelB released");
    expect(engine.tryAcquireAsset(modelC).empty(), "modelC released");
    pumpFrames(engine);
  }

  // 4. Cancellation before pumping AND mid-batch after 1 upload.
  {
    // 4a. Cancel before any pump.
    AssetLoader loader(pool);
    std::atomic<int> cancelledDecodeCount{0};
    std::vector<fs::path> cancelReq = {modelA, modelB};
    loader.start(cancelReq, [&](const fs::path &p) {
      ++cancelledDecodeCount;
      return loadGltf(p);
    });
    loader.cancel(&engine);
    expect(loader.cancelled() && !loader.active() && !loader.done(),
           "cancel before pump state");
    expect(!loader.pump(engine, 4, 1000.0), "pump after cancel returns false");
    expect(cancelledDecodeCount.load() == 0, "cancel before pump decoded 0");
    expect(engine.tryAcquireAsset(modelA).empty(), "cancel before pump uploaded 0");

    // 4b. Cancel mid-batch after uploading 1 of 3 items.
    std::atomic<int> midDecoded{0};
    std::vector<fs::path> midReq = {modelA, modelB, modelC};
    loader.start(midReq, [&](const fs::path &p) {
      auto data = loadGltf(p);
      ++midDecoded;
      return data;
    });
    expect(!loader.pump(engine, 1, 1000.0), "mid-cancel dispatch");
    for (int i = 0; i < 400 && midDecoded.load() < 3; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    expect(!loader.pump(engine, 1, 1000.0), "mid-cancel upload 1");
    expect(loader.completed() == 1, "mid-cancel uploaded 1 item");
    loader.cancel(&engine);
    expect(loader.cancelled() && !loader.active() && !loader.done(),
           "mid-cancel state");
    // All uploaded/cached handles must have been released automatically.
    expect(engine.tryAcquireAsset(modelA).empty(), "mid-cancel released modelA");
    expect(engine.tryAcquireAsset(modelB).empty(), "mid-cancel did not leak modelB");
    expect(engine.tryAcquireAsset(modelC).empty(), "mid-cancel did not leak modelC");
    pumpFrames(engine);
  }

  // 5. Missing/corrupt asset error resilience: sibling valid glTF still loads.
  {
    AssetLoader loader(pool);
    std::vector<fs::path> errReq = {missing, modelD};
    loader.start(errReq);
    expect(waitPumpUntilDone(loader, engine), "error batch finished");
    expect(loader.completed() == 2 && loader.failed() == 1,
           "error batch 2 completed, 1 failed");
    expect(loader.errors().size() == 1, "1 recorded error");
    auto res = loader.takeResults();
    expect(res.errors.size() == 1, "result contains 1 error");
    expect(res.meshes.size() == 1, "sibling valid asset loaded");
    auto d = res.claimOrAcquire(engine, modelD);
    expect(!d.empty(), "modelD mesh handle valid");
    res.releaseAll(engine);
    for (auto id : d)
      engine.release(id);
    expect(engine.tryAcquireAsset(modelD).empty(), "modelD cleaned up");
    pumpFrames(engine);
  }

  // 6. Worker-thread BC precompression: zero CPU compression or disk cache I/O
  //    on the main thread during AssetLoader::pump() upload.
  if (engine.supportsTextureCompression()) {
    const fs::path texCacheDir = tempDir / "texcache";
    const fs::path texModel = tempDir / "textured_bc.gltf";
    writeSimpleGltf(texModel);
    struct CacheDirGuard {
      ~CacheDirGuard() { setTextureCacheDirOverride({}); }
    } cacheGuard;
    setTextureCacheDirOverride(texCacheDir);
    resetTextureCacheStats();

    auto bigImg = std::make_shared<Image>();
    bigImg->width = 64;
    bigImg->height = 64;
    bigImg->rgba.resize(64 * 64 * 4);
    for (uint32_t y = 0; y < 64; ++y)
      for (uint32_t x = 0; x < 64; ++x) {
        size_t idx = (size_t(y) * 64 + x) * 4;
        bigImg->rgba[idx + 0] = uint8_t(x * 4);
        bigImg->rgba[idx + 1] = uint8_t(y * 4);
        bigImg->rgba[idx + 2] = uint8_t((x ^ y) * 4);
        bigImg->rgba[idx + 3] = 255;
      }
    auto mat = std::make_shared<Material>();
    mat->albedo = bigImg;

    AssetLoader loader(pool);
    std::vector<fs::path> texReq = {texModel};
    loader.start(texReq, [&](const fs::path &p) {
      auto parts = loadGltf(p);
      parts[0].material = mat;
      return parts;
    });

    // First pump dispatches the worker (which decodes + BC-compresses).
    expect(!loader.pump(engine, 1, 1000.0), "tex precomp dispatch");
    // Wait until the worker finishes compressing (miss recorded off main thread).
    TextureCacheStats workerStats{};
    for (int i = 0; i < 400; ++i) {
      workerStats = textureCacheStats();
      if (workerStats.misses + workerStats.hits > 0)
        break;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    expect(workerStats.misses == 1 && workerStats.hits == 0,
           "BC compression ran on worker thread");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));

    const auto beforeUpload = textureCacheStats();
    expect(waitPumpUntilDone(loader, engine, 1, 1000.0), "tex upload completed");
    const auto afterUpload = textureCacheStats();
    expect(afterUpload.misses == beforeUpload.misses &&
               afterUpload.hits == beforeUpload.hits &&
               afterUpload.encodeMs == beforeUpload.encodeMs &&
               afterUpload.cacheReadMs == beforeUpload.cacheReadMs,
           "zero BC compression or cache I/O on main thread during pump");

    auto res = loader.takeResults();
    expect(res.meshes.size() == 1 && res.errors.empty(), "tex model loaded");
    auto ids = res.claimOrAcquire(engine, texModel);
    expect(!ids.empty(), "tex mesh handle valid");
    Draw d{ids[0], {0, 0, -3}};
    engine.render({}, std::span(&d, 1));
    res.releaseAll(engine);
    for (auto id : ids)
      engine.release(id);
    pumpFrames(engine);
  }

  // Reuse live GPU handles even when the file stamp changes between visits.
  {
    Object a, b;
    a.source = b.source = modelA;
    a.body = b.body = Body::Static;
    a.collider = b.collider = Collider::Mesh;
    Project chunk;
    chunk.objects = {a, b};
    writeProject(tempDir / "tile.frproj", chunk);
    Mesh id{};
    {
      Game g(
          {}, {},
          [](std::string msg) { std::fprintf(stderr, "%s\n", msg.c_str()); },
          tempDir / "storage", false, tempDir);
      g.bindRenderEngine(engine);
      expect(g.registerChunk({"tile.frproj", 0, 0, 10, 14}), "register chunk");
      auto enter = [&] {
        g.setStreamingFocus(glm::dvec3{});
        for (int i = 0;
             i < 500 && g.chunkStatus("tile.frproj") != ChunkStatus::Loaded;
             ++i) {
          g.tickFixed(1.f / 60, {});
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        expect(g.chunkStatus("tile.frproj") == ChunkStatus::Loaded,
               "GPU chunk ready");
        auto &ma = g.registry().get<AssetRef>(g.findByGuid(a.guid)).meshes;
        auto &mb = g.registry().get<AssetRef>(g.findByGuid(b.guid)).meshes;
        expect(!ma.empty() && ma == mb && g.physicsStats().staticBodies == 2,
               "shared meshes and Jolt shapes");
        return ma.front();
      };
      auto leave = [&] {
        g.setStreamingFocus(glm::dvec3{20, 0, 0});
        g.tickFixed(1.f / 60, {});
        expect(g.findByGuid(a.guid) == entt::null, "GPU chunk unloaded");
      };
      id = enter();
      leave();
      std::ofstream(modelA, std::ios::trunc) << "not a model";
      expect(enter() == id, "re-enter without filesystem decode");
      expect(engine.retain(id), "retain live mesh");
      engine.release(id);
      engine.render({}, std::array<Draw, 1>{{{id, {0, 0, -3}}}});
      leave();
      g.setStreamingFocus(glm::dvec3{});
      g.tickFixed(1.f / 60, {});
      leave();
      expect(g.chunkStatus("tile.frproj") == ChunkStatus::Unloaded,
             "cancel pending chunk");
    }
    expect(!engine.retain(id), "streaming released all shared references");
    pumpFrames(engine);
  }

  puts("AsyncLoaderTest passed!");
  return 0;
} catch (const std::exception &ex) {
  std::fprintf(stderr, "FAIL: %s\n", ex.what());
  return 1;
}
