#pragma once
#include <Game.hpp>
#include <cstdint>
#include <memory>

namespace fr {
class AudioEngine {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  explicit AudioEngine(Logger log);
  ~AudioEngine();
  uint32_t play(const fs::path &path, float volume = 1.f, bool loop = false);
  uint32_t play3D(const fs::path &path, const glm::dvec3 &pos,
                  float volume = 1.f, float maxDist = 25.f, bool loop = false);
  void stop(uint32_t handle);
  void stopAll();
  void setMasterVolume(float volume);
  float masterVolume() const;
  void update(const Camera &listener);
};
} // namespace fr
