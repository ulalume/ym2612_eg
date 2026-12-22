#pragma once

// Where a sounding voice is on the graph of its operator.

#include "graph.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ym2612_eg::graph {

/// How long a voice takes to fade from the graph once it is silent.
inline constexpr double kVoiceFadeMs = 400.0;

/// Where a voice let go at the level `out` joins the release: a release is the
/// same line from any level, entered later.
inline double release_entry_ms(const Trace &release, double out,
                               double tail_slope = 0.0) {
  if (release.points.empty()) {
    return 0.0;
  }
  const TracePoint &last = release.points.back();
  if (last.out < out && tail_slope > 0.0) {
    return last.ms + (out - last.out) / tail_slope;
  }
  return first_time_at_level(release, out, release.points.front().ms, last.ms);
}

struct VoiceCursor {
  double ms = 0.0; ///< on the axis; past its end for a voice that outran it
  bool released = false;
  double silent_for_ms = 0.0;
  /// Where on the release trace this voice's release begins, and where on the
  /// axis; negative while the key is held.
  double release_from_ms = -1.0;
  double release_origin_ms = -1.0;
  double held_to_ms = 0.0; ///< how much of the held trace it has been through
};

/// `ms` into a held loop, taken back by whole periods to one on the axis.
inline double wrapped_into_loop_ms(const EnvelopeCurve &curve, double ms,
                                   double axis_span_ms) {
  // An attack that starts above the fold folds at its key-on as well.
  const std::vector<float> &folds = curve.held.fold_ms;
  const auto first =
      std::upper_bound(folds.begin(), folds.end(), curve.attack_end_ms);
  const auto past = std::upper_bound(first, folds.end(), axis_span_ms);
  if (curve.loop_ramps == 0 || past - first < 2) {
    return ms;
  }
  const auto ramps = (past - first - 1) / curve.loop_ramps * curve.loop_ramps;
  if (ramps > 0) {
    const double length = static_cast<double>(first[ramps]) - *first;
    return ms <= first[ramps] ? ms : *first + std::fmod(ms - *first, length);
  }
  // One ramp of the two is on the axis past the first fold: the other is drawn
  // as the ramp before it.
  const double ramp = static_cast<double>(first[1]) - *first;
  if (ms <= first[1]) {
    return ms;
  }
  const double into = std::fmod(ms - *first, 2.0 * ramp);
  return std::max(*first + (into <= ramp ? into : into - 2.0 * ramp), 0.0);
}

/// The cursor of a voice whose key went down `since_key_on_ms` ago and came up
/// `since_key_off_ms` ago, negative while it is held. It stops where the
/// envelope comes to rest.
inline VoiceCursor cursor_for_voice(const EnvelopeCurve &curve,
                                    double since_key_on_ms,
                                    double since_key_off_ms,
                                    double axis_span_ms) {
  VoiceCursor cursor;
  cursor.released = since_key_off_ms >= 0.0;
  const double released_for = std::max(since_key_off_ms, 0.0);
  const double held_for =
      std::clamp(since_key_on_ms - released_for, 0.0, curve.held.park_ms);
  cursor.held_to_ms = std::min(held_for, std::max(axis_span_ms, 0.0));

  double silence_ms = curve.held_silence_ms;
  if (cursor.released) {
    const double slope = curve.release_tail_slope;
    cursor.release_from_ms = release_entry_ms(
        curve.release, curve_out_at_ms(curve.held, held_for), slope);
    cursor.release_origin_ms = held_for;
    cursor.ms = held_for + released_for;
    const double release_silence_ms =
        slope > 0.0
            ? release_entry_ms(curve.release, kSilenceAttenuation, slope)
            : curve.release_silence_ms;
    silence_ms = held_for + release_silence_ms - cursor.release_from_ms;
  } else {
    cursor.ms = wrapped_into_loop_ms(curve, held_for, axis_span_ms);
  }
  cursor.silent_for_ms = std::max(0.0, cursor.ms - silence_ms);
  return cursor;
}

struct VoiceVisibility {
  double fade = 1.0;     ///< 1 while the voice is heard, then falling to 0
  bool finished = false; ///< released, and nothing of it shows again
  bool cursor_on_axis = false;
};

/// `span_ms` is the axis drawn, which need not be the curve's own.
inline VoiceVisibility voice_visibility(const VoiceCursor &cursor,
                                        double span_ms,
                                        double fade_ms = kVoiceFadeMs) {
  const double silent = cursor.silent_for_ms;
  VoiceVisibility out;
  out.fade = silent > 0.0 ? std::clamp(1.0 - silent / fade_ms, 0.0, 1.0) : 1.0;
  out.finished = cursor.released && silent > 0.0 && silent >= fade_ms;
  out.cursor_on_axis = cursor.ms <= span_ms;
  return out;
}

/// Whether a voice let go this long ago has nothing left on any graph.
inline bool voice_expired(double since_key_off_ms,
                          double fade_ms = kVoiceFadeMs) {
  return since_key_off_ms > kMaxSpanMs + fade_ms;
}

} // namespace ym2612_eg::graph
