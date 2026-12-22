#pragma once

// How long the phases of an envelope last with the key held.

#include "trace.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

namespace ym2612_eg::detail {

/// What a tick adds on average to a decay, a sustain or a release.
inline double mean_increment(int rate, bool ssg) {
  int sum = 0;
  for (const uint8_t increment : kIncrements.rows[rate]) {
    sum += increment;
  }
  return sum / 8.0 / (1 << rate_shift(rate)) * (ssg ? 4.0 : 1.0);
}

/// How long `rate` takes from one attenuation to a higher one.
inline double climb_ms(int rate, int from, int to, bool ssg) {
  if (to <= from) {
    return 0.0;
  }
  const double increment = mean_increment(rate, ssg);
  return increment > 0.0 ? (to - from) / increment * 1000.0 / kTickRateHz
                         : kNever;
}

/// An attack multiplies what is left, so it is run rather than divided.
inline double attack_ms(int rate) {
  if (rate >= kInstantAttackRate) {
    return 0.0;
  }
  if (rate < 2) {
    return kNever;
  }
  int increments = 0;
  for (int att = kMaxAttenuation; att > 0; ++increments) {
    att += attack_step(att, kIncrements.rows[rate][increments % 8]);
  }
  return (increments << rate_shift(rate)) * 1000.0 / kTickRateHz;
}

/// A held envelope: in samples from the key-on, the first end of each phase,
/// -1 where it has none.
struct HeldRun {
  int64_t attack_end = -1;
  int64_t decay_end = -1;
  int64_t ramp_end = -1; ///< the scale ran out
  /// The first ramp is drawn upside down.
  bool mirrored = false;
  std::vector<int64_t> folds;

  /// The mean ramp of a loop, in ms; 0 for no loop. The one before the first
  /// fold still carries the key-on.
  double loop_ramp_ms() const {
    return folds.size() < 3 ? 0.0
                            : static_cast<double>(folds.back() - folds[1]) /
                                  static_cast<double>(folds.size() - 2) *
                                  1000.0 / kSampleRateHz;
  }
};

/// Follows a held envelope to its `folds`th fold, or with 0 to the end of its
/// first ramp, unless it comes to rest first.
inline HeldRun run_held(const OperatorParams &op, EgSimulator sim,
                        int folds = 0) {
  HeldRun run;
  run.mirrored = sim.ssg_inverted();
  int64_t samples = 0;
  while (folds == 0 ? run.ramp_end < 0 : std::ssize(run.folds) < folds) {
    const uint32_t ahead = sim.repeat().samples;
    if (ahead == EgSimulator::Repeat::kForever) {
      break;
    }
    sim.skip(ahead);
    sim.step();
    samples += ahead + 1;
    if ((sim.events() & kAttackEnded) && run.attack_end < 0) {
      run.attack_end = samples;
      run.mirrored = sim.ssg_inverted();
    }
    if ((sim.events() & kDecayEnded) && run.decay_end < 0) {
      run.decay_end = samples;
    }
    if (run.attack_end >= 0 && run.ramp_end < 0 &&
        sim.attenuation() >= phase_end_attenuation(op)) {
      run.ramp_end = samples;
    }
    if (sim.events() & kFolded) {
      run.folds.push_back(samples);
    }
  }
  return run;
}

/// Whether the counter decides if the first decay ends at the sustain level or
/// steps past it to the fold. The level is met anywhere in a window of 16, and
/// at these rates SSG-EG mixes steps of 32 with steps of 16.
inline bool counter_decides_sustain(const OperatorParams &op, NotePitch pitch) {
  const int rate = phase_rate(op, pitch, EgPhase::Decay);
  const int sustain = sustain_attenuation(op.sl);
  return ssg_enabled(op) && sustain > 0 && sustain < kSsgFoldAttenuation &&
         rate >= 57 && rate <= 59;
}

/// Wherever the counter decides, it does so within its low four bits.
inline constexpr int kCounterPhases = 16;

/// The note a graph shows, its key just gone down. Where the counter decides,
/// it is one whose first decay ends at the sustain level, if there is one.
inline EgSimulator drawn_note(const OperatorParams &op, NotePitch pitch) {
  EgSimulator sim(op, pitch);
  sim.key_on();
  if (counter_decides_sustain(op, pitch)) {
    for (int counter = 0; counter < kCounterPhases; ++counter) {
      EgSimulator other(op, pitch);
      other.reset(counter);
      other.key_on();
      if (run_held(op, other).decay_end >= 0) {
        return other;
      }
    }
  }
  return sim;
}

/// The share of key-ons whose first decay steps past the sustain level.
inline double sustain_skip_share(const OperatorParams &op, NotePitch pitch) {
  if (!counter_decides_sustain(op, pitch)) {
    return 0.0;
  }
  int skips = 0;
  for (int counter = 0; counter < kCounterPhases; ++counter) {
    EgSimulator sim(op, pitch);
    sim.reset(kCounterPhases + counter);
    for (int i = 0; i < kSamplesPerTick; ++i) {
      sim.step();
      EgSimulator keyed = sim;
      keyed.key_on();
      skips += run_held(op, keyed).decay_end < 0;
    }
  }
  return skips / static_cast<double>(kCounterPhases * kSamplesPerTick);
}

struct PhaseDurations {
  double attack = 0.0;
  double decay = 0.0;
  double sustain = 0.0;
};

/// How long each phase lasts, in ms, kNever for one that does not end. A decay
/// that steps past the sustain level runs to the fold.
inline PhaseDurations phase_durations(const OperatorParams &op,
                                      NotePitch pitch) {
  const bool ssg = ssg_enabled(op);
  const int end = phase_end_attenuation(op);
  const int sustain = std::min(sustain_attenuation(op.sl), end);
  if (!counter_decides_sustain(op, pitch)) {
    return {
        attack_ms(phase_rate(op, pitch, EgPhase::Attack)),
        climb_ms(phase_rate(op, pitch, EgPhase::Decay), 0, sustain, ssg),
        climb_ms(phase_rate(op, pitch, EgPhase::Sustain), sustain, end, ssg)};
  }
  const HeldRun run = run_held(op, drawn_note(op, pitch));
  const auto ms = [](int64_t from, int64_t to) {
    constexpr double kSampleMs = 1000.0 / kSampleRateHz;
    return to < 0 ? kNever : static_cast<double>(to - from) * kSampleMs;
  };
  if (run.attack_end < 0) {
    return {kNever, 0.0, 0.0};
  }
  if (run.decay_end < 0) {
    return {ms(0, run.attack_end), ms(run.attack_end, run.ramp_end), 0.0};
  }
  return {ms(0, run.attack_end), ms(run.attack_end, run.decay_end),
          ms(run.decay_end, run.ramp_end)};
}

} // namespace ym2612_eg::detail
