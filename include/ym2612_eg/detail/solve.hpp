#pragma once

// From a shape back to the register value that comes closest to it.

#include "../graph.hpp"

#include <algorithm>
#include <cmath>

namespace ym2612_eg::graph::detail {

/// The value in `first`..`last` with the least `distance`, the lower on a tie.
template <typename Distance>
int nearest(int first, int last, Distance distance) {
  int best = first;
  double least = kNever;
  for (int value = first; value <= last; ++value) {
    const double d = distance(value);
    if (d < least) {
      least = d;
      best = value;
    }
  }
  return best;
}

/// The rate whose phase lasts closest to `target_ms` in ratio, `duration` being
/// how long it lasts at one.
template <typename Duration>
int nearest_rate(int slowest, int fastest, double target_ms,
                 Duration duration) {
  if (!(target_ms > 0.0)) {
    return fastest;
  }
  const auto length = [](double ms) {
    // A phase that is over within a tick counts as half of one.
    return std::log(std::max(ms, 500.0 / kTickRateHz));
  };
  return nearest(slowest, fastest, [&](int rate) {
    return std::fabs(length(duration(rate)) - length(target_ms));
  });
}

/// AR and DR are solved from 1: 0 is no slow rate but a phase that never moves.
inline int solve_attack_rate(OperatorParams op, NotePitch pitch,
                             double target_ms) {
  return nearest_rate(1, 31, target_ms, [&](int rate) {
    op.ar = static_cast<uint8_t>(rate);
    return phase_durations(op, pitch).attack;
  });
}

inline int solve_decay_rate(OperatorParams op, NotePitch pitch,
                            double target_ms) {
  return nearest_rate(1, 31, target_ms, [&](int rate) {
    op.dr = static_cast<uint8_t>(rate);
    const PhaseDurations phases = phase_durations(op, pitch);
    // A decay that steps past the sustain level has no end to drag.
    return counter_decides_sustain(op, pitch) && phases.sustain == 0.0
               ? kNever
               : phases.decay;
  });
}

inline int solve_release_rate(OperatorParams op, NotePitch pitch,
                              double target_ms) {
  return nearest_rate(0, 15, target_ms, [&](int rate) {
    op.rr = static_cast<uint8_t>(rate);
    return climb_ms(phase_rate(op, pitch, EgPhase::Release), 0,
                    phase_end_attenuation(op), ssg_enabled(op));
  });
}

/// The sustain rate that is closest to the level `out` when `elapsed_ms` into
/// the sustain.
inline int solve_sustain_rate(OperatorParams op, NotePitch pitch,
                              double elapsed_ms, double out, bool mirrored) {
  const bool ssg = ssg_enabled(op);
  const int end = phase_end_attenuation(op);
  const int start = std::min(sustain_attenuation(op.sl), end);
  const double target = std::clamp(out, 0.0, kFullScale);
  return nearest(0, 31, [&](int rate) {
    op.sr = static_cast<uint8_t>(rate);
    const double whole_ms =
        climb_ms(phase_rate(op, pitch, EgPhase::Sustain), start, end, ssg);
    // At its end an envelope is cut, and an SSG-EG ramp folds.
    const double att = elapsed_ms < whole_ms
                           ? start + (end - start) * (elapsed_ms / whole_ms)
                       : ssg ? end
                             : kMaxAttenuation;
    return std::fabs(heard(op, att, mirrored) - target);
  });
}

inline int solve_sustain_level(const OperatorParams &op, double out,
                               bool mirrored) {
  return nearest(0, 15, [&](int sl) {
    const double att =
        std::min(sustain_attenuation(sl), phase_end_attenuation(op));
    return std::fabs((mirrored ? kSsgFoldAttenuation - att : att) +
                     tl_attenuation(op) - out);
  });
}

inline int solve_total_level(double out) {
  return static_cast<int>(std::clamp(std::round(out / 8.0), 0.0, 127.0));
}

} // namespace ym2612_eg::graph::detail
