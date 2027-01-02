#include "audio.hpp"
#include "audio_decoder.hpp"
#include <thread>
#include <atomic>
#include <windows.h>
#include <xaudio2.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace fr {
namespace {
struct WavData {
  WAVEFORMATEX format{};
  std::vector<uint8_t> pcm;
  std::vector<uint8_t> extFormat; // holds WAVEFORMATEXTENSIBLE if needed
  const WAVEFORMATEX *wf() const {
    return extFormat.empty()
               ? &format
               : reinterpret_cast<const WAVEFORMATEX *>(extFormat.data());
  }
};

uint32_t readU32(const uint8_t *d) {
  uint32_t v;
  std::memcpy(&v, d, 4);
  return v;
}
uint16_t readU16(const uint8_t *d) {
  uint16_t v;
  std::memcpy(&v, d, 2);
  return v;
}

bool loadWav(const fs::path &path, WavData &out, std::string &err) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    err = "Cannot open audio file";
    return false;
  }
  auto size = in.tellg();
  if (size < 44) {
    err = "File too small for WAV";
    return false;
  }
  if (size > 128LL * 1024 * 1024) {
    err = "Audio file too large (>128 MiB)";
    return false;
  }
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  in.seekg(0);
  in.read(reinterpret_cast<char *>(bytes.data()), bytes.size());
  if (!in) {
    err = "Failed reading audio file";
    return false;
  }
  if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
      std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
    err = "Unsupported audio format (expected PCM/float WAV)";
    return false;
  }
  bool hasFmt = false, hasData = false;
  size_t off = 12;
  while (off + 8 <= bytes.size()) {
    const uint8_t *chunk = bytes.data() + off;
    uint32_t chunkSize = readU32(chunk + 4);
    off += 8;
    if (off + chunkSize > bytes.size())
      break;
    if (std::memcmp(chunk, "fmt ", 4) == 0 && chunkSize >= 16) {
      if (chunkSize > 18) {
        out.extFormat.assign(bytes.begin() + off,
                             bytes.begin() + off + chunkSize);
        auto *wf = reinterpret_cast<WAVEFORMATEX *>(out.extFormat.data());
        std::memcpy(&out.format, wf, sizeof(WAVEFORMATEX));
      } else {
        out.extFormat.clear();
        std::memset(&out.format, 0, sizeof(WAVEFORMATEX));
        out.format.wFormatTag = readU16(bytes.data() + off);
        out.format.nChannels = readU16(bytes.data() + off + 2);
        out.format.nSamplesPerSec = readU32(bytes.data() + off + 4);
        out.format.nAvgBytesPerSec = readU32(bytes.data() + off + 8);
        out.format.nBlockAlign = readU16(bytes.data() + off + 12);
        out.format.wBitsPerSample = readU16(bytes.data() + off + 14);
        out.format.cbSize =
            chunkSize >= 18 ? readU16(bytes.data() + off + 16) : 0;
      }
      hasFmt = (out.format.nChannels >= 1 && out.format.nChannels <= 8 &&
                out.format.nSamplesPerSec >= 8000 &&
                out.format.nSamplesPerSec <= 192000 &&
                (out.format.wFormatTag == WAVE_FORMAT_PCM ||
                 out.format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                 out.format.wFormatTag == WAVE_FORMAT_EXTENSIBLE));
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      out.pcm.assign(bytes.begin() + off, bytes.begin() + off + chunkSize);
      hasData = !out.pcm.empty();
    }
    off += chunkSize + (chunkSize & 1u);
  }
  if (!hasFmt || !hasData) {
    err = "Invalid or unsupported WAV chunks";
    return false;
  }
  return true;
}

// One producer per compressed voice. XAudio2 consumes buffers in FIFO order.
struct Stream {
  AudioDecoder decoder;
  std::array<std::array<float, 8192>, 3> blocks;
  size_t next = 0;
  std::atomic<bool> done = false;
  std::jthread worker;
  explicit Stream(const fs::path &path) : decoder(path) {}
  bool submit(IXAudio2SourceVoice *voice, bool loop) {
    auto &block = blocks[next];
    unsigned frames = decoder.read(block, loop);
    if (!frames) return false;
    XAUDIO2_BUFFER buf{};
    buf.AudioBytes = frames * decoder.channels() * sizeof(float);
    buf.pAudioData = reinterpret_cast<const BYTE *>(block.data());
    next = (next + 1) % blocks.size();
    return SUCCEEDED(voice->SubmitSourceBuffer(&buf));
  }
  void start(IXAudio2SourceVoice *voice, bool loop) {
    worker = std::jthread([this, voice, loop](std::stop_token stop) {
      while (!stop.stop_requested()) {
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued == blocks.size())
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
        else if (!submit(voice, loop))
          break;
      }
      done = true;
    });
  }
};
struct Voice {
  std::unique_ptr<Stream> stream;
  void close() {
    if (stream) stream->worker = {};
    if (voice) voice->DestroyVoice();
    voice = nullptr;
  }
  uint32_t handle = 0;
  IXAudio2SourceVoice *voice = nullptr;
  std::shared_ptr<WavData> data;
  float volume = 1.f;
  bool loop = false;
  bool is3D = false;
  glm::dvec3 pos{};
  float maxDist = 25.f;
};
} // namespace

struct AudioEngine::Impl {
  Logger log;
  IXAudio2 *xaudio = nullptr;
  IXAudio2MasteringVoice *master = nullptr;
  uint32_t destChannels = 2;
  bool initAttempted = false;
  bool comOwned = false;
  bool warnedUnavailable = false;
  float masterVol = 1.f;
  uint32_t nextHandle = 1;
  std::unordered_map<std::string, std::shared_ptr<WavData>> cache;
  std::vector<Voice> voices;
  Camera lastListener{};

  explicit Impl(Logger l) : log(std::move(l)) {}
  ~Impl() { shutdown(); }

  bool ensureInit() {
    if (xaudio && master)
      return true;
    if (initAttempted)
      return false;
    initAttempted = true;
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(comHr))
      comOwned = true;
    HRESULT hr = XAudio2Create(&xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr) || !xaudio) {
      xaudio = nullptr;
      if (!warnedUnavailable && log) {
        log("Audio: XAudio2 unavailable (no audio output device?)");
        warnedUnavailable = true;
      }
      return false;
    }
    hr = xaudio->CreateMasteringVoice(&master);
    if (FAILED(hr) || !master) {
      master = nullptr;
      xaudio->Release();
      xaudio = nullptr;
      if (!warnedUnavailable && log) {
        log("Audio: failed to create mastering voice");
        warnedUnavailable = true;
      }
      return false;
    }
    XAUDIO2_VOICE_DETAILS details{};
    master->GetVoiceDetails(&details);
    destChannels = std::clamp<uint32_t>(details.InputChannels, 1, 8);
    master->SetVolume(masterVol);
    return true;
  }

  void shutdown() {
    stopAll();
    if (master) {
      master->DestroyVoice();
      master = nullptr;
    }
    if (xaudio) {
      xaudio->Release();
      xaudio = nullptr;
    }
    cache.clear();
    if (comOwned) {
      CoUninitialize();
      comOwned = false;
    }
  }

  void stopAll() {
    for (auto &v : voices) v.close();
    voices.clear();
  }

  std::shared_ptr<WavData> loadCached(const fs::path &path) {
    std::error_code ec;
    auto canon = fs::weakly_canonical(path, ec);
    if (ec || !fs::is_regular_file(canon, ec)) {
      if (log)
        log("Audio: missing file " + utf(path));
      return nullptr;
    }
    std::string key = utf(canon);
    if (auto it = cache.find(key); it != cache.end())
      return it->second;
    auto data = std::make_shared<WavData>();
    std::string err;
    if (!loadWav(canon, *data, err)) {
      if (log)
        log("Audio: " + err + " (" + utf(path.filename()) + ")");
      return nullptr;
    }
    cache[key] = data;
    return data;
  }

  void applySpatial(Voice &v, const Camera &listener) {
    if (!v.voice || !v.is3D)
      return;
    glm::dvec3 delta = v.pos - listener.position;
    double dist = glm::length(delta);
    float gain = 1.f;
    float pan = 0.f;
    if (v.maxDist > 0.f) {
      float t = std::clamp(float(dist) / v.maxDist, 0.f, 1.f);
      gain = (1.f - t) * (1.f - t);
    }
    if (dist > 1e-4) {
      glm::vec3 dir = glm::vec3(delta / dist);
      glm::vec3 right = listener.rotation * glm::vec3(1.f, 0.f, 0.f);
      pan = std::clamp(glm::dot(dir, right), -1.f, 1.f);
    }
    v.voice->SetVolume(std::clamp(v.volume * gain, 0.f, 4.f));
    const UINT32 srcCh = v.data->format.nChannels;
    const UINT32 dstCh = destChannels;
    if (dstCh >= 2 && srcCh >= 1) {
      float angle = (pan + 1.f) * 0.25f * 3.14159265f;
      float leftG = std::cos(angle);
      float rightG = std::sin(angle);
      std::vector<float> matrix(size_t(srcCh) * dstCh, 0.f);
      if (srcCh == 1) {
        matrix[0] = leftG;
        matrix[1] = rightG;
      } else {
        // Stereo or multi-channel: fold gently toward pan direction.
        for (UINT32 s = 0; s < srcCh; ++s) {
          float w = 1.f / float(srcCh);
          matrix[size_t(0) * srcCh + s] =
              (s == 0 ? 0.65f : 0.35f * w) * leftG * 1.414f;
          matrix[size_t(1) * srcCh + s] =
              (s == 1 ? 0.65f : 0.35f * w) * rightG * 1.414f;
        }
      }
      v.voice->SetOutputMatrix(master, srcCh, dstCh, matrix.data());
    }
  }

  uint32_t startVoice(const fs::path &path, float volume, bool loop, bool is3D,
                      const glm::dvec3 &pos, float maxDist) {
    if (!std::isfinite(volume))
      volume = 1.f;
    volume = std::clamp(volume, 0.f, 4.f);
    if (!std::isfinite(maxDist) || maxDist < 0.1f)
      maxDist = 25.f;
    // Validate & load file first so missing files always log even without audio
    // device (important for tests & editor diagnostics).
    std::shared_ptr<WavData> data;
    std::unique_ptr<Stream> stream;
    auto ext = path.extension().wstring();
    if (!_wcsicmp(ext.c_str(), L".mp3") || !_wcsicmp(ext.c_str(), L".ogg")) {
      stream = std::make_unique<Stream>(path);
      auto &d = stream->decoder;
      if (!d.channels()) {
        if (log) log("Audio: cannot decode mono/stereo MP3 or Ogg Vorbis: " + utf(path));
        return 0;
      }
      data = std::make_shared<WavData>();
      data->format = {WAVE_FORMAT_IEEE_FLOAT, WORD(d.channels()), d.sampleRate(),
                      d.sampleRate()*d.channels()*4, WORD(d.channels()*4), 32, 0};
    } else data = loadCached(path);
    if (!data)
      return 0;
    if (!ensureInit())
      return 0;
    IXAudio2SourceVoice *voice = nullptr;
    HRESULT hr = xaudio->CreateSourceVoice(&voice, data->wf());
    if (FAILED(hr) || !voice) {
      if (log)
        log("Audio: failed to create voice for " + utf(path.filename()));
      return 0;
    }
    XAUDIO2_BUFFER buf{};
    buf.AudioBytes = UINT32(data->pcm.size());
    buf.pAudioData = data->pcm.data();
    buf.Flags = XAUDIO2_END_OF_STREAM;
    if (loop)
      buf.LoopCount = XAUDIO2_LOOP_INFINITE;
    hr = stream ? (stream->submit(voice, loop) ? S_OK : E_FAIL)
                : voice->SubmitSourceBuffer(&buf);
    if (FAILED(hr)) {
      voice->DestroyVoice();
      if (log)
        log("Audio: failed to submit buffer for " + utf(path.filename()));
      return 0;
    }
    voice->SetVolume(volume);
    Voice v;
    v.handle = nextHandle++;
    if (nextHandle == 0)
      nextHandle = 1;
    v.voice = voice;
    v.data = data;
    v.volume = volume;
    v.loop = loop;
    v.is3D = is3D;
    v.pos = pos;
    v.maxDist = maxDist;
    if (is3D)
      applySpatial(v, lastListener);
    hr = voice->Start(0);
    if (FAILED(hr)) {
      voice->DestroyVoice();
      return 0;
    }
    v.stream = std::move(stream);
    try {
      if (v.stream) v.stream->start(voice, loop);
      voices.push_back(std::move(v));
    } catch (...) {
      v.close();
      throw;
    }
    return voices.back().handle;
  }
};

AudioEngine::AudioEngine(Logger log)
    : p(std::make_unique<Impl>(std::move(log))) {}
AudioEngine::~AudioEngine() = default;

uint32_t AudioEngine::play(const fs::path &path, float volume, bool loop) {
  return p->startVoice(path, volume, loop, false, {}, 0.f);
}

uint32_t AudioEngine::play3D(const fs::path &path, const glm::dvec3 &pos,
                             float volume, float maxDist, bool loop) {
  return p->startVoice(path, volume, loop, true, pos, maxDist);
}

void AudioEngine::stop(uint32_t handle) {
  if (!handle)
    return;
  for (auto it = p->voices.begin(); it != p->voices.end(); ++it) {
    if (it->handle == handle) {
      it->close();
      p->voices.erase(it);
      return;
    }
  }
}

void AudioEngine::stopAll() { p->stopAll(); }

void AudioEngine::setMasterVolume(float volume) {
  if (!std::isfinite(volume))
    return;
  p->masterVol = std::clamp(volume, 0.f, 1.f);
  if (p->master)
    p->master->SetVolume(p->masterVol);
}

float AudioEngine::masterVolume() const { return p->masterVol; }

void AudioEngine::update(const Camera &listener) {
  p->lastListener = listener;
  for (size_t i = 0; i < p->voices.size();) {
    auto &v = p->voices[i];
    if (!v.voice) {
      p->voices.erase(p->voices.begin() + i);
      continue;
    }
    const bool mayFinish = v.stream ? v.stream->done.load() : !v.loop;
    XAUDIO2_VOICE_STATE st{};
    v.voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    if (mayFinish && st.BuffersQueued == 0) {
      v.close();
      p->voices.erase(p->voices.begin() + i);
      continue;
    }
    if (v.is3D)
      p->applySpatial(v, listener);
    ++i;
  }
}
} // namespace fr
