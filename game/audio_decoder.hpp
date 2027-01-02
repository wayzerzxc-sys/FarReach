#pragma once
#include <filesystem>
#include <memory>
#include <span>

namespace fr {
class AudioDecoder {
  struct Impl;
  std::unique_ptr<Impl> p;

public:
  explicit AudioDecoder(const std::filesystem::path &);
  ~AudioDecoder();
  unsigned channels() const;
  unsigned sampleRate() const;
  // Interleaved float PCM. Returns the number of frames.
  unsigned read(std::span<float> output, bool loop);
};
} // namespace fr
