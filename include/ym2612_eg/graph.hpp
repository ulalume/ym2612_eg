#pragma once

// One operator's envelope as a graph: two traces on one time axis. The held
// envelope never has its key let go, which is the only way its sustain rate can
// be read; the release is on its own, from full volume.

#include "detail/timing.hpp"
#include "detail/trace.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ym2612_eg::graph {

/// The attenuation at the bottom of the graph; full volume, 0, is at the top.
inline constexpr double kFullScale = kMaxAttenuation;

/// The widest axis, in ms.
inline constexpr double kMaxSpanMs = 20000.0;

/// Everything the graph needs for one operator. Times are in ms, and negative
/// for a phase that does not end; levels are attenuations as heard, TL
/// included.
struct EnvelopeCurve {
  Trace held;    ///< attack, decay and sustain, drawn as a line
  Trace release; ///< from full volume at 0, drawn as an area

  double span_ms = 0.0;    ///< the width of the axis
  double content_ms = 0.0; ///< the least the held trace is simulated for
  double simulated_ms = 0.0;

  /// The slope a trace that ends on the axis goes on along, in units per ms.
  double held_tail_slope = 0.0;
  double release_tail_slope = 0.0;

  /// Where a trace goes silent for good; infinite if it does not.
  double held_silence_ms = kNever;
  double release_silence_ms = kNever;

  double attack_end_ms = -1.0;
  double decay_end_ms = -1.0;
  double attack_ms = 0.0;    ///< the attack's length, on the axis or not
  double ramp_end_ms = -1.0; ///< with SSG-EG, where the first ramp ends

  uint16_t peak_out = 0;
  uint16_t sustain_out = 0;
  uint16_t ramp_end_out = kMaxAttenuation;

  bool ssg = false;
  int loop_ramps = 0; ///< ramps an SSG-EG loop repeats after; 0 for no loop

  std::string warning; ///< empty when there is none

  /// The release was still falling at the widest axis.
  bool release_truncated() const { return std::isinf(release.park_ms); }
};

namespace detail {

using namespace ym2612_eg::detail;

/// The slope of the last edge that is not level.
inline double last_slope(const Trace &trace) {
  const std::vector<TracePoint> &points = trace.points;
  const TracePoint &last = points.back();
  for (std::size_t i = points.size() - 1; i-- > 0;) {
    if (points[i].out != last.out) {
      return (last.out - points[i].out) /
             (static_cast<double>(last.ms) - points[i].ms);
    }
  }
  return 0.0;
}

/// The axis an envelope that does not loop needs: to the end of its sustain, or
/// a little flat line for one that never ends.
inline double held_axis_ms(const PhaseDurations &phases) {
  constexpr double kMinMs = 50.0;
  constexpr double kFlatShare = 0.05;
  const double sustain_start = phases.attack + phases.decay;
  const double whole = std::isfinite(phases.sustain)
                           ? sustain_start + phases.sustain
                           : sustain_start / (1.0 - kFlatShare);
  return std::clamp(whole, std::clamp(sustain_start, kMinMs, kMaxSpanMs),
                    kMaxSpanMs);
}

/// `att` as it is heard on a ramp drawn upright or `mirrored`.
inline double heard(const OperatorParams &op, double att, bool mirrored) {
  return std::min((mirrored ? kSsgFoldAttenuation - att : att) +
                      tl_attenuation(op),
                  kFullScale);
}

/// The release alone, from the loudest level the operator can be let go at.
inline Trace release_trace(const OperatorParams &op, NotePitch pitch) {
  // An attack that never moves holds the level until the key comes up.
  OperatorParams still = op;
  still.ar = 0;
  EgSimulator sim(still, pitch);
  // Inverted, the fold is the loudest and is only passed through.
  sim.reset(0, sim.ssg_inverted() ? kSsgFoldAttenuation - 1 : 0);
  sim.key_on();
  sim.step();
  sim.step();
  sim.key_off();
  return sample_trace(sim, kMaxSpanMs);
}

} // namespace detail

/// The curve of `op` at `pitch`. The held trace covers `min_span_ms` at least.
inline EnvelopeCurve build_envelope_curve(const OperatorParams &op,
                                          NotePitch pitch,
                                          double min_span_ms = 0.0) {
  EnvelopeCurve out;
  out.ssg = ssg_enabled(op);
  const int period_ramps = ssg_ramps_per_period(op);
  const EgSimulator sim = detail::drawn_note(op, pitch);
  detail::HeldRun run;
  if (out.ssg) {
    constexpr int kPeriods = 5;
    run =
        detail::run_held(op, sim, ssg_loops(op) ? kPeriods * period_ramps : 0);
  }
  if (run.ramp_end >= 0) {
    out.ramp_end_ms = detail::samples_to_ms(run.ramp_end);
  }
  out.release = detail::release_trace(op, pitch);
  const double release_ms =
      std::min<double>(out.release.points.back().ms, kMaxSpanMs);

  const detail::PhaseDurations phases = detail::phase_durations(op, pitch);
  out.attack_ms = phases.attack;
  if (const double ramp_ms = run.loop_ramp_ms(); ramp_ms > 0.0) {
    // A loop has a scale of its own: a ramp and a little past the first fold,
    // which a long release may widen to twice that.
    const double period_ms = ramp_ms * period_ramps;
    const double widest = std::clamp(1.2 * period_ms, 10000.0, kMaxSpanMs);
    const double window = std::min(out.ramp_end_ms + 1.2 * ramp_ms, widest);
    out.loop_ramps = period_ramps;
    out.span_ms = std::clamp(release_ms, window, 2.0 * window);
    out.content_ms = std::max(out.span_ms, std::min(3.5 * period_ms, widest));
  } else {
    constexpr double kMinSpanMs = 25.0;
    out.span_ms =
        std::max({detail::held_axis_ms(phases), release_ms, kMinSpanMs});
    if (run.ramp_end >= 0) {
      // A mode that holds comes to rest on the sample after its ramp.
      const double rest_ms = detail::samples_to_ms(run.ramp_end + 1);
      out.span_ms = std::max(out.span_ms, std::min(rest_ms, kMaxSpanMs));
    }
    out.content_ms = out.span_ms;
  }

  out.simulated_ms = std::max(out.content_ms, min_span_ms);
  out.held = detail::sample_trace(sim, out.simulated_ms);
  out.attack_end_ms = out.held.attack_end_ms;
  out.decay_end_ms = out.held.decay_end_ms;
  out.held_silence_ms = out.held.silence_ms;
  out.release_silence_ms = out.release.silence_ms;

  // A trace cut inside a phase goes on at the phase's mean rate: its own last
  // edge can be one step of a staircase. An attack and a loop have no such
  // rate.
  const auto rise = [&](EgPhase phase) {
    return detail::mean_increment(detail::phase_rate(op, pitch, phase),
                                  out.ssg) *
           kTickRateHz / 1000.0;
  };
  if (std::isinf(out.held.park_ms)) {
    out.held_tail_slope =
        out.ssg || out.attack_end_ms < 0.0
            ? detail::last_slope(out.held)
            : rise(out.decay_end_ms < 0.0 ? EgPhase::Decay : EgPhase::Sustain);
  }
  if (out.release_truncated()) {
    out.release_tail_slope = rise(EgPhase::Release);
  }

  const auto level = [&](int att) {
    return static_cast<uint16_t>(detail::heard(op, att, run.mirrored));
  };
  out.peak_out = level(0);
  out.sustain_out =
      level(std::min(sustain_attenuation(op.sl), phase_end_attenuation(op)));
  if (out.ssg) {
    out.ramp_end_out = level(kSsgFoldAttenuation);
  }

  const double skipped = detail::sustain_skip_share(op, pitch);
  if (skipped > 0.0 && skipped < 1.0) {
    out.warning = "SL skipped on " +
                  std::to_string(std::lround(skipped * 100.0)) + "% of notes";
  } else if (out.ssg && op.ar < 31) {
    out.warning = "AR<31: non-standard SSG-EG";
  }
  return out;
}

/// The interval of the time grid: a round number, 3 to 6 to `span_ms`.
inline double grid_step_ms(double span_ms) {
  constexpr double kSteps[] = {0.5,   1.0,   2.5,   5.0,    10.0,   25.0,  50.0,
                               100.0, 250.0, 500.0, 1000.0, 2500.0, 5000.0};
  for (const double step : kSteps) {
    if (span_ms <= step * 6.0) {
      return step;
    }
  }
  return 10000.0;
}

/// Whether two register sets draw the same curve.
inline bool same_envelope(const OperatorParams &a, const OperatorParams &b) {
  return a == b;
}

/// The attenuation heard at `ms`.
inline double curve_out_at_ms(const Trace &trace, double ms) {
  const std::vector<TracePoint> &points = trace.points;
  const auto after = std::upper_bound(
      points.begin(), points.end(), ms,
      [](double at, const TracePoint &p) { return at < p.ms; });
  if (after == points.end()) {
    return points.empty() ? kFullScale : points.back().out;
  }
  if (after == points.begin()) {
    return after->out;
  }
  const TracePoint &a = after[-1];
  const double u = (ms - a.ms) / (static_cast<double>(after->ms) - a.ms);
  return a.out + (after->out - a.out) * u;
}

/// The first instant from `from_ms` at which the trace is at `level` or below
/// it on the graph; `to_ms` if there is none before it.
inline double first_time_at_level(const Trace &trace, double level,
                                  double from_ms, double to_ms) {
  if (from_ms >= to_ms || curve_out_at_ms(trace, from_ms) >= level) {
    return std::min(from_ms, to_ms);
  }
  for (std::size_t i = 1; i < trace.points.size(); ++i) {
    const TracePoint &a = trace.points[i - 1];
    const TracePoint &b = trace.points[i];
    if (b.ms > from_ms && b.out >= level) {
      const double u = (level - a.out) / (b.out - a.out);
      return std::clamp(a.ms + (static_cast<double>(b.ms) - a.ms) * u, from_ms,
                        to_ms);
    }
  }
  return to_ms;
}

struct TraceVertex {
  double ms = 0.0;
  double out = 0.0;
};

/// `trace` as drawn, into `path`: from `from_ms` of its own time, moved right
/// by `shift_ms`, to `limit_ms` or the right edge of an axis of `span_ms`. Past
/// its last point it follows `tail_slope`.
inline void build_trace_path(std::vector<TraceVertex> &path, const Trace &trace,
                             double tail_slope, double span_ms,
                             double from_ms = 0.0, double limit_ms = kNever,
                             double shift_ms = 0.0) {
  path.clear();
  const double limit = std::min(limit_ms, span_ms) - shift_ms;
  if (trace.points.empty() || !(limit > from_ms)) {
    return;
  }
  const auto cut_at = [](TraceVertex a, TraceVertex b, double ms) {
    return TraceVertex{ms,
                       a.out + (b.out - a.out) * ((ms - a.ms) / (b.ms - a.ms))};
  };
  const auto add_edge = [&](TraceVertex a, TraceVertex b) {
    if (b.ms <= from_ms) {
      return;
    }
    if (a.ms < from_ms) {
      a = cut_at(a, b, from_ms);
    }
    if (b.ms > limit) {
      b = cut_at(a, b, limit);
    }
    if (path.empty()) {
      path.push_back({a.ms + shift_ms, a.out});
    }
    path.push_back({b.ms + shift_ms, b.out});
  };

  const auto vertex = [&](std::size_t i) {
    return TraceVertex{trace.points[i].ms,
                       static_cast<double>(trace.points[i].out)};
  };
  path.reserve(trace.points.size() + 1);
  for (std::size_t i = 1;
       i < trace.points.size() && trace.points[i - 1].ms < limit; ++i) {
    add_edge(vertex(i - 1), vertex(i));
  }
  const TraceVertex last = vertex(trace.points.size() - 1);
  TraceVertex end{limit, last.out};
  if (tail_slope != 0.0) {
    const double edge = tail_slope > 0.0 ? kFullScale : 0.0;
    end.ms = std::min(limit, last.ms + (edge - last.out) / tail_slope);
    end.out =
        std::clamp(last.out + tail_slope * (end.ms - last.ms), 0.0, kFullScale);
  }
  if (end.ms > last.ms) {
    add_edge(last, end);
  }
}

/// A stretch of the held line in one phase: `count` vertices from `first`, the
/// last of them shared with the next run.
struct PhaseRun {
  EgPhase phase = EgPhase::Attack;
  std::size_t first = 0;
  std::size_t count = 0;
};

struct PhaseRuns {
  std::array<PhaseRun, 3> items{};
  int count = 0;
};

/// The held trace's `path`, not shifted, cut where the phase changes. An edge
/// is in the phase it starts in.
inline PhaseRuns held_phase_runs(const EnvelopeCurve &curve,
                                 const std::vector<TraceVertex> &path) {
  PhaseRuns runs;
  PhaseRun *run = nullptr;
  for (std::size_t i = 0; i + 1 < path.size(); ++i) {
    const auto ended = [&](double end_ms) {
      return end_ms >= 0.0 && path[i].ms >= end_ms;
    };
    const EgPhase phase = !ended(curve.attack_end_ms)  ? EgPhase::Attack
                          : !ended(curve.decay_end_ms) ? EgPhase::Decay
                                                       : EgPhase::Sustain;
    if (run == nullptr || phase > run->phase) {
      run = &runs.items[static_cast<std::size_t>(runs.count++)];
      *run = {phase, i, 1};
    }
    ++run->count;
  }
  return runs;
}

} // namespace ym2612_eg::graph
