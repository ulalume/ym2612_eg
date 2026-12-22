#pragma once

// An envelope as a polyline: every level the simulator goes through, thinned to
// what a graph can show.

#include "simulator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace ym2612_eg {

inline constexpr double kNever = std::numeric_limits<double>::infinity();

struct TracePoint {
  float ms;
  uint16_t out; ///< the attenuation heard
  /// The attenuation behind it, which moves on where TL holds `out` at the
  /// floor.
  uint16_t att;
};

struct Trace {
  std::vector<TracePoint> points;
  std::vector<float> fold_ms{}; ///< where an SSG-EG loop starts another ramp
  /// The first end of each phase; negative when it has none.
  float attack_end_ms = -1.0f;
  float decay_end_ms = -1.0f;
  double park_ms = kNever;    ///< where the envelope first comes to rest
  double silence_ms = kNever; ///< where the output goes silent for good
};

namespace detail {

inline constexpr double samples_to_ms(int64_t samples) {
  return static_cast<double>(samples) * 1000.0 / kSampleRateHz;
}

/// The most vertices a trace has.
inline constexpr std::size_t kMaxPoints = 4096;

/// Drops the vertices within kFlatness of the line that is left without them,
/// except those `keep` marks.
inline void thin(std::vector<TracePoint> &points, std::vector<uint8_t> &keep) {
  constexpr double kFlatness = 0.9; // attenuation units
  struct Span {
    std::size_t from, to;
  };
  std::vector<Span> spans;
  keep.front() = keep.back() = 1;
  std::size_t to = points.size() - 1;
  for (std::size_t i = to; i-- > 0;) {
    if (keep[i]) {
      spans.push_back({i, to});
      to = i;
    }
  }

  // Splits at the vertex furthest off the line. An envelope that turns on every
  // sample would make that quadratic, so past this much work the rest is kept.
  std::size_t budget = 400000;
  while (!spans.empty()) {
    const Span span = spans.back();
    spans.pop_back();
    if (budget == 0) {
      std::fill(keep.begin() + static_cast<std::ptrdiff_t>(span.from),
                keep.begin() + static_cast<std::ptrdiff_t>(span.to),
                uint8_t{1});
      continue;
    }
    if (span.to - span.from < 2) {
      continue;
    }
    budget -= std::min(budget, span.to - span.from);
    const TracePoint &a = points[span.from];
    const TracePoint &b = points[span.to];
    const double dt = static_cast<double>(b.ms) - a.ms;
    double worst = 0.0;
    std::size_t worst_i = 0;
    for (std::size_t i = span.from + 1; i < span.to; ++i) {
      const TracePoint &p = points[i];
      const double u = dt > 0.0 ? (static_cast<double>(p.ms) - a.ms) / dt : 0.0;
      const double off =
          std::max(std::fabs(p.out - (a.out + (b.out - a.out) * u)),
                   std::fabs(p.att - (a.att + (b.att - a.att) * u)));
      if (off > worst) {
        worst = off;
        worst_i = i;
      }
    }
    if (worst >= kFlatness) {
      keep[worst_i] = 1;
      spans.push_back({span.from, worst_i});
      spans.push_back({worst_i, span.to});
    }
  }

  std::size_t kept = 0;
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (keep[i]) {
      points[kept++] = points[i];
    }
  }
  points.resize(kept);
}

/// Where there are still more than kMaxPoints, keeps the loudest and the
/// quietest of each of kMaxPoints / 2 slots of time.
inline void reduce(std::vector<TracePoint> &points) {
  constexpr std::size_t kSlots = kMaxPoints / 2;
  if (points.size() <= kMaxPoints) {
    return;
  }
  const auto louder = [](const TracePoint &a, const TracePoint &b) {
    return a.out < b.out;
  };
  const double start = points.front().ms;
  const double span = points.back().ms - start;
  std::vector<TracePoint> out;
  out.reserve(kMaxPoints + 1);
  auto from = points.begin();
  for (std::size_t slot = 1; from != points.end(); ++slot) {
    const double end = start + span * static_cast<double>(slot) / kSlots;
    const auto to =
        std::find_if(from + 1, points.end(),
                     [end](const TracePoint &p) { return p.ms > end; });
    const auto loudest = std::min_element(from, to, louder);
    const auto quietest = std::max_element(from, to, louder);
    out.push_back(*std::min(loudest, quietest));
    if (loudest != quietest) {
      out.push_back(*std::max(loudest, quietest));
    }
    from = to;
  }
  if (out.back().ms != points.back().ms) {
    out.push_back(points.back());
  }
  points = std::move(out);
}

/// Follows `sim`, on which a key has just been written, for `max_ms` or until
/// it comes to rest.
inline Trace sample_trace(EgSimulator sim, double max_ms) {
  constexpr double kLongestMs = 3600000.0;
  const auto end = static_cast<int64_t>(
      std::ceil(std::clamp(max_ms, 0.0, kLongestMs) * kSampleRateHz / 1000.0));

  Trace trace;
  std::vector<uint8_t> keep;
  double silent_from_ms = -1.0;
  std::size_t silent_from = 0;
  const auto add = [&](double ms, int out, bool keeps) {
    std::vector<TracePoint> &points = trace.points;
    const TracePoint point{static_cast<float>(ms), static_cast<uint16_t>(out),
                           static_cast<uint16_t>(sim.attenuation())};
    const bool level = !points.empty() && points.back().out == point.out &&
                       points.back().att == point.att;
    if (!level || (keeps && points.back().ms != point.ms)) {
      points.push_back(point);
      keep.push_back(keeps);
    } else if (keeps) {
      keep.back() = 1;
    }
    if (out < kSilenceAttenuation) {
      silent_from_ms = -1.0;
    } else if (silent_from_ms < 0.0) {
      silent_from_ms = ms;
      silent_from = points.size() - 1;
    }
  };

  // An output that turns over on every sample is drawn as a band, by teeth
  // spread over the axis, four to each slot of reduce().
  const auto add_band = [&](int64_t from, int64_t samples) {
    constexpr int64_t kTeeth = 2 * kMaxPoints;
    int levels[2];
    EgSimulator ahead = sim;
    for (int &level : levels) {
      ahead.step();
      level = ahead.output();
    }
    const int64_t stride =
        std::min((from + samples) / kTeeth, samples / 4) | 1; // odd
    for (int64_t k = 0; k < samples - 1; k += stride) {
      add(samples_to_ms(from + k + 1), levels[k % 2], true);
    }
    add(samples_to_ms(from + samples), levels[(samples - 1) % 2], true);
  };

  // The trace starts with the level the first sample leaves.
  const EgSimulator start = sim;
  sim.step();
  add(0.0, sim.output(), true);
  sim = start;

  EgSimulator::Repeat ahead;
  int64_t i = 0;
  while (i < end && !ahead.at_rest()) {
    const int64_t samples = std::min<int64_t>(ahead.samples, end - i);
    if (samples >= 2) {
      if (ahead.alternates) {
        add_band(i, samples);
      }
      sim.skip(static_cast<uint32_t>(samples));
      i += samples;
      ahead = {}; // the next sample moves
      continue;
    }
    sim.step();
    const double ms = samples_to_ms(++i);
    const uint32_t events = sim.events();
    if ((events & kAttackEnded) && trace.attack_end_ms < 0.0f) {
      trace.attack_end_ms = static_cast<float>(ms);
    }
    if ((events & kDecayEnded) && trace.decay_end_ms < 0.0f) {
      trace.decay_end_ms = static_cast<float>(ms);
    }
    if (events & kFolded) {
      trace.fold_ms.push_back(static_cast<float>(ms));
    }
    add(ms, sim.output(), events != 0);
    ahead = sim.repeat();
  }
  add(samples_to_ms(i), sim.output(), true);

  if (ahead.at_rest()) {
    trace.park_ms = samples_to_ms(i);
  }
  if (silent_from_ms >= 0.0 &&
      (ahead.at_rest() || sim.attenuation() == kMaxAttenuation)) {
    trace.silence_ms = static_cast<float>(silent_from_ms);
    keep[silent_from] = 1;
  }
  thin(trace.points, keep);
  reduce(trace.points);
  return trace;
}

} // namespace detail
} // namespace ym2612_eg
