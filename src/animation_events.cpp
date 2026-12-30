#include <AnimationEvents.hpp>
#include <algorithm>
#include <cmath>

namespace fr {
namespace {

double wrapT(double t, double len) {
  if (!(len > 0.0))
    return 0.0;
  double w = std::fmod(t, len);
  if (w < 0.0)
    w += len;
  return w;
}

bool crossedForward(double t0, double t1, double ev, double len, bool wrapped) {
  if (!wrapped)
    return ev > t0 && ev <= t1;
  return (ev > t0 && ev <= len) || (ev >= 0.0 && ev <= t1);
}

bool crossedBackward(double t0, double t1, double ev, double len, bool wrapped) {
  if (!wrapped)
    return ev < t0 && ev >= t1;
  return (ev < t0 && ev >= 0.0) || (ev <= len && ev >= t1);
}

} // namespace

void AnimationEventState::reset() {
  lastClip.clear();
  lastTime = 0.0;
  lastPlaySerial = 0;
  lastSeekSerial = 0;
  initialized = false;
  wasPaused = false;
  fired.clear();
}

void evaluateAnimationEvents(const Rig &rig, const Animator &anim,
                             const std::vector<AnimationEvent> &events,
                             AnimationEventState &state) {
  state.fired.clear();
  if (events.empty())
    return;

  if (!state.initialized || state.lastSeekSerial != anim.seekSerial ||
      state.lastPlaySerial != anim.playSerial ||
      state.lastClip != anim.current.clip || anim.paused || state.wasPaused) {
    state.lastClip = anim.current.clip;
    state.lastTime = anim.current.time;
    state.lastPlaySerial = anim.playSerial;
    state.lastSeekSerial = anim.seekSerial;
    state.wasPaused = anim.paused;
    state.initialized = true;
    return;
  }

  const Rig::Clip *clip = rig.findClip(anim.current.clip);
  if (!clip || !(clip->length > 0.0f)) {
    state.lastTime = anim.current.time;
    return;
  }

  const double L = double(clip->length);
  const double rawDt = anim.current.time - state.lastTime;
  if (std::abs(rawDt) < 1e-9 || std::abs(rawDt) > std::max(2.0, L * 4.0)) {
    state.lastTime = anim.current.time;
    return;
  }

  if (anim.current.loop) {
    double t0 = wrapT(state.lastTime, L);
    double t1 = wrapT(anim.current.time, L);
    bool wrapped = std::abs(rawDt) >= L ||
                   (rawDt > 0.0 && t1 < t0) ||
                   (rawDt < 0.0 && t1 > t0);
    for (const auto &e : events) {
      if (e.clip != anim.current.clip)
        continue;
      double ev = std::clamp(double(e.time), 0.0, L);
      bool hit = rawDt > 0.0 ? crossedForward(t0, t1, ev, L, wrapped)
                             : crossedBackward(t0, t1, ev, L, wrapped);
      if (hit)
        state.fired.push_back({e.name, e.clip, e.time, e.payload});
    }
  } else {
    double t0 = std::clamp(state.lastTime, 0.0, L);
    double t1 = std::clamp(anim.current.time, 0.0, L);
    for (const auto &e : events) {
      if (e.clip != anim.current.clip)
        continue;
      double ev = std::clamp(double(e.time), 0.0, L);
      bool hit = rawDt > 0.0 ? (ev > t0 && ev <= t1) : (ev < t0 && ev >= t1);
      if (hit)
        state.fired.push_back({e.name, e.clip, e.time, e.payload});
    }
  }

  state.lastTime = anim.current.time;
}

} // namespace fr
