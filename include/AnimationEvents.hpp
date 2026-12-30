#pragma once
#include "Animation.hpp"
#include <string>
#include <vector>

namespace fr {

struct AnimationEvent {
  std::string clip;
  float time = 0.0f; // Seconds within clip.
  std::string name;
  std::string payload;

  bool operator==(const AnimationEvent &o) const {
    return clip == o.clip && time == o.time && name == o.name &&
           payload == o.payload;
  }
};

struct FiredAnimationEvent {
  std::string name;
  std::string clip;
  float time = 0.0f;
  std::string payload;
};

struct AnimationEventState {
  std::string lastClip;
  double lastTime = 0.0;
  uint64_t lastPlaySerial = 0;
  uint64_t lastSeekSerial = 0;
  bool initialized = false;
  bool wasPaused = false;
  std::vector<FiredAnimationEvent> fired;

  void reset();
};

// Detects events crossed during the last advance interval.
// Supports looping clips, negative playback speed, and suppresses bursts on seek/reload.
void evaluateAnimationEvents(const Rig &rig, const Animator &anim,
                             const std::vector<AnimationEvent> &events,
                             AnimationEventState &state);

} // namespace fr
