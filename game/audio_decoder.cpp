#include "audio_decoder.hpp"
#define DR_MP3_IMPLEMENTATION
#include "../third_party/dr_mp3.h"
#define STB_VORBIS_NO_PUSHDATA_API
#include "../third_party/stb_vorbis.c"

namespace fr {
struct AudioDecoder::Impl {
  drmp3 mp3{};
  stb_vorbis *ogg = nullptr;
  unsigned rate = 0, channels = 0;
  bool mp3Open = false;
  ~Impl() {
    if (ogg)
      stb_vorbis_close(ogg);
    if (mp3Open)
      drmp3_uninit(&mp3);
  }
};
AudioDecoder::AudioDecoder(const std::filesystem::path &file)
    : p(std::make_unique<Impl>()) {
  if (!_wcsicmp(file.extension().c_str(), L".ogg")) {
    if (auto *f = _wfopen(file.c_str(), L"rb"))
      p->ogg = stb_vorbis_open_file(f, 1, nullptr, nullptr);
    if (p->ogg) {
      auto info = stb_vorbis_get_info(p->ogg);
      p->channels = info.channels;
      p->rate = info.sample_rate;
    }
  } else if (drmp3_init_file_w(&p->mp3, file.c_str(), nullptr)) {
    p->mp3Open = true;
    p->channels = p->mp3.channels;
    p->rate = p->mp3.sampleRate;
  }
  if (p->channels > 2 || p->rate < 8000 || p->rate > 192000)
    p->channels = 0;
}
AudioDecoder::~AudioDecoder() = default;
unsigned AudioDecoder::channels() const { return p->channels; }
unsigned AudioDecoder::sampleRate() const { return p->rate; }
unsigned AudioDecoder::read(std::span<float> output, bool loop) {
  if (!channels())
    return 0;
  unsigned total = 0;
  bool rewound = false;
  while (output.size() >= channels()) {
    unsigned frames =
        p->ogg ? stb_vorbis_get_samples_float_interleaved(
                     p->ogg, channels(), output.data(), int(output.size()))
               : unsigned(drmp3_read_pcm_frames_f32(
                     &p->mp3, output.size() / channels(), output.data()));
    if (!frames) {
      if (!loop || rewound)
        break;
      if (!(p->ogg ? stb_vorbis_seek_start(p->ogg)
                   : drmp3_seek_to_pcm_frame(&p->mp3, 0)))
        break;
      rewound = true;
      continue;
    }
    rewound = false;
    total += frames;
    output = output.subspan(frames * channels());
  }
  return total;
}
} // namespace fr
