#pragma once
// The time that everything moving by itself asks for: wind, waves, clouds, eyes getting used to the light.
// For a person this is the computer's clock. With --step every frame of an automated run is equally long, so the same
// run always shows the same moments, however slow the computer is.

#include <SDL3/SDL_timer.h>

#include <cstdint>

namespace cave {

struct Clock {
  static inline double step = 0;      // seconds per frame. 0: the computer's clock
  static inline uint64_t frames = 0;  // steps taken so far
  // An automated run starts at ten seconds, because zero means "never" in several places.
  static uint64_t Ns() { return held ? heldAt : Raw() - lost; }
  static uint64_t Ms() { return Ns() / 1000000; }

  // A paused game: the wind stops too. `Forward` lets a paused clock go on by a single step.
  static void Hold(bool on)
  {
    if (on == held) return;
    if (on) heldAt = Ns();
    else lost = Raw() - heldAt;
    held = on;
  }
  static void Forward(double seconds) { if (held) heldAt += uint64_t(seconds * 1e9); }

private:
  static uint64_t Raw() { return step > 0 ? uint64_t((10.0 + double(frames) * step) * 1e9) : SDL_GetTicksNS(); }
  static inline bool held = false;
  static inline uint64_t heldAt = 0, lost = 0;
};

}  // namespace cave
