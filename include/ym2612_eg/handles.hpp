#pragma once

// The dots an envelope is dragged by: where they stand on the plot, and what a
// drag asks the registers to become.

#include "detail/solve.hpp"
#include "graph.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace ym2612_eg::graph {

/// In the pixels the graph is drawn in.
struct Point {
  float x = 0.0f;
  float y = 0.0f;
};

/// The values are fixed, so a handle can be passed on as an integer.
enum HandleIndex {
  kAttackHandle = 0,
  kDecayHandle = 1,
  kSustainHandle = 2,
  kReleaseHandle = 3,
  kHandleCount = 4,
};

/// The rectangle the curve is drawn in: ms across, attenuation down.
struct PlotArea {
  Point min;
  Point max;
  double span_ms = 1.0;

  float width() const { return std::max(max.x - min.x, 1.0f); }
  float height() const { return std::max(max.y - min.y, 1.0f); }

  float x_of(double ms) const {
    return min.x +
           static_cast<float>(std::clamp(ms / span_ms, 0.0, 1.0)) * width();
  }
  float y_of(double out) const {
    return min.y + static_cast<float>(std::clamp(out / kFullScale, 0.0, 1.0)) *
                       height();
  }
  Point at(double ms, double out) const { return {x_of(ms), y_of(out)}; }

  double ms_per_px() const { return span_ms / width(); }
  double out_per_px() const { return kFullScale / height(); }
};

/// In pixels.
struct HandleMetrics {
  float radius = 3.0f;
  float grab = 6.0f;
  /// The least room a sustain has to have for its handle to stand on it.
  float min_sustain_height = 6.0f;
  float min_sustain_width = 8.0f;
  /// The least room between two dots; with 0 they may cover each other.
  float gap = 0.0f;
};

struct EnvelopeHandle {
  bool shown = false; ///< drawn, and can be dragged
  Point pos{};        ///< the whole dot is on the plot
  double ms = 0.0;    ///< the length of the handle's phase
  double out = 0.0;
  /// Where the dot stands on the axis, before the gap moves it.
  double at_ms = 0.0;
  /// Where the handle's phase starts: the end the line turns about.
  double anchor_ms = 0.0;
  double anchor_out = 0.0;
  /// The curve has no such place, and the handle waits for one to be made.
  bool parked = false;
  /// How long the phase is for each ms the dot is from its start: more than one
  /// where the output reaches the floor before the attenuation does.
  double ms_per_drawn = 1.0;
  double reach_out = kFullScale; ///< the level a release runs to
};

struct EnvelopeHandles {
  PlotArea plot;
  HandleMetrics metrics;
  EnvelopeHandle items[kHandleCount];
};

namespace detail {

/// Moves dots closer than the gap apart along the axis. The attack, decay and
/// sustain keep their order; the release goes to the nearest place clear of
/// them.
inline void spread_handles(EnvelopeHandles &handles) {
  const float radius = handles.metrics.radius;
  const float least = radius * 2.0f + handles.metrics.gap;
  const float left = handles.plot.min.x + radius;
  const float right = handles.plot.max.x - radius;
  // How far apart two dots have to be along the axis at their heights.
  const auto apart = [least](const EnvelopeHandle &a, const EnvelopeHandle &b) {
    const float dy = a.pos.y - b.pos.y;
    return std::abs(dy) < least ? std::sqrt(least * least - dy * dy) : 0.0f;
  };

  std::array<EnvelopeHandle *, 3> chain{};
  std::size_t count = 0;
  for (const HandleIndex i : {kAttackHandle, kDecayHandle, kSustainHandle}) {
    if (handles.items[i].shown) {
      chain[count++] = &handles.items[i];
    }
  }
  for (std::size_t k = 1; k < count; ++k) {
    float &x = chain[k]->pos.x;
    for (std::size_t j = 0; j < k; ++j) {
      x = std::max(x, chain[j]->pos.x + apart(*chain[k], *chain[j]));
    }
  }
  for (std::size_t k = count; k-- > 0;) {
    float limit = right;
    for (std::size_t j = k + 1; j < count; ++j) {
      limit = std::min(limit, chain[j]->pos.x - apart(*chain[k], *chain[j]));
    }
    chain[k]->pos.x = std::max(std::min(chain[k]->pos.x, limit), left);
  }

  EnvelopeHandle &release = handles.items[kReleaseHandle];
  if (!release.shown) {
    return;
  }
  const auto is_clear = [&](float x) {
    return x >= left && x <= right &&
           std::all_of(chain.begin(), chain.begin() + count,
                       [&](const auto *dot) {
                         return std::abs(x - dot->pos.x) >=
                                apart(release, *dot) - 0.01f;
                       });
  };
  if (is_clear(release.pos.x)) {
    return;
  }
  std::optional<float> best;
  for (std::size_t k = 0; k < count; ++k) {
    const float room = apart(release, *chain[k]);
    for (const float x : {chain[k]->pos.x + room, chain[k]->pos.x - room}) {
      if (room > 0.0f && is_clear(x) &&
          (!best ||
           std::abs(x - release.pos.x) < std::abs(*best - release.pos.x))) {
        best = x;
      }
    }
  }
  release.pos.x = best.value_or(release.pos.x);
}

} // namespace detail

/// Every handle `curve` has on `plot`.
inline EnvelopeHandles handle_layout(const EnvelopeCurve &curve,
                                     const PlotArea &plot,
                                     const HandleMetrics &metrics) {
  EnvelopeHandles handles{plot, metrics, {}};
  const double span = plot.span_ms;
  const double attack_end = curve.attack_end_ms;
  const double decay_end = curve.decay_end_ms;
  const double peak = curve.peak_out;
  const double sustain = curve.sustain_out;
  const double grab_ms = metrics.grab * plot.ms_per_px();
  const auto held_at = [&](double ms) {
    return curve_out_at_ms(curve.held, ms);
  };
  const auto place = [&](HandleIndex index, EnvelopeHandle handle) {
    const Point pos = plot.at(handle.at_ms, handle.out);
    const float r = metrics.radius;
    handle.shown = true;
    handle.pos = {std::clamp(pos.x, plot.min.x + r, plot.max.x - r),
                  std::clamp(pos.y, plot.min.y + r, plot.max.y - r)};
    handles.items[index] = handle;
  };

  if (attack_end >= 0.0 && attack_end <= span) {
    place(kAttackHandle, {.ms = attack_end, .out = peak, .at_ms = attack_end});

    // With no sustain, an SSG-EG decay runs to the end of the ramp.
    const bool to_sustain = decay_end >= 0.0;
    const double end = to_sustain ? decay_end : curve.ramp_end_ms;
    const bool on_axis = end >= 0.0 && end <= span;
    EnvelopeHandle knee{.anchor_ms = attack_end, .anchor_out = peak};
    knee.out = !on_axis     ? held_at(span)
               : to_sustain ? sustain
                            : curve.ramp_end_out;
    // TL puts the floor of the graph above the end of the decay.
    knee.at_ms = std::min(end, span);
    if (!curve.ssg) {
      knee.at_ms =
          first_time_at_level(curve.held, knee.out, attack_end, knee.at_ms);
    }
    knee.ms = std::min(end, span) - attack_end;
    knee.parked = !on_axis;
    const double drawn = knee.at_ms - attack_end;
    knee.ms_per_drawn = drawn > 0.0 ? knee.ms / drawn : 1.0;

    const Point peak_pos = plot.at(attack_end, peak);
    const Point knee_pos = plot.at(knee.at_ms, knee.out);
    if (end <= attack_end ||
        (std::abs(knee_pos.x - peak_pos.x) < metrics.radius &&
         std::abs(knee_pos.y - peak_pos.y) < metrics.radius)) {
      // No decay to stand at the end of: beside the peak.
      knee.ms = (metrics.grab + metrics.radius) * plot.ms_per_px();
      knee.at_ms = attack_end + knee.ms;
      knee.out = held_at(knee.at_ms);
      knee.parked = true;
      knee.ms_per_drawn = 1.0;
    }
    place(kDecayHandle, knee);
  } else if (curve.ssg && std::isfinite(curve.attack_ms)) {
    place(kAttackHandle, {.ms = curve.attack_ms,
                          .out = held_at(span),
                          .at_ms = span,
                          .parked = true});
  }

  if (decay_end >= 0.0 && decay_end < span) {
    // Half way along what is seen to fall.
    const double ramp_end = curve.ramp_end_ms > decay_end
                                ? std::min(curve.ramp_end_ms, span)
                                : span;
    const double end = curve.ssg ? ramp_end
                                 : first_time_at_level(curve.held, kFullScale,
                                                       decay_end, span);
    const double at_ms =
        std::max(decay_end + (end - decay_end) * 0.5, decay_end + grab_ms);
    const bool has_room =
        plot.x_of(ramp_end) - plot.x_of(decay_end) >=
            metrics.min_sustain_width &&
        std::abs(plot.y_of(curve.ramp_end_out) - plot.y_of(sustain)) >=
            metrics.min_sustain_height;
    place(kSustainHandle, {.ms = at_ms - decay_end,
                           .out = held_at(at_ms),
                           .at_ms = at_ms,
                           .anchor_ms = decay_end,
                           .anchor_out = sustain,
                           .parked = !has_room});
  }

  const std::vector<TracePoint> &release = curve.release.points;
  if (!release.empty() && release.back().ms > 0.0f) {
    // Where it is seen to end: at the fold with SSG-EG, or at the floor.
    const double length = release.back().ms;
    const double from = release.front().out;
    const double reach = std::max(curve.ramp_end_out, curve.peak_out);
    const double whole = curve.ssg ? kSsgFoldAttenuation : kCutAttenuation;
    const double scale = reach > from ? whole / (reach - from) : 1.0;
    const bool on_axis = !curve.release_truncated() && length / scale <= span;
    const double at_ms = on_axis ? length / scale : span;
    place(kReleaseHandle,
          {.ms = length,
           .out = on_axis ? reach : curve_out_at_ms(curve.release, at_ms),
           .at_ms = at_ms,
           .anchor_out = from,
           .parked = !on_axis,
           .ms_per_drawn = scale,
           .reach_out = reach});
  }

  if (metrics.gap > 0.0f) {
    detail::spread_handles(handles);
  }
  return handles;
}

/// The handle nearest `pos` whose grab box it is in, or kHandleCount.
inline HandleIndex nearest_handle(const EnvelopeHandles &handles, Point pos) {
  HandleIndex nearest = kHandleCount;
  float best = handles.metrics.grab * handles.metrics.grab;
  for (int i = 0; i < kHandleCount; ++i) {
    const float dx = handles.items[i].pos.x - pos.x;
    const float dy = handles.items[i].pos.y - pos.y;
    if (handles.items[i].shown && dx * dx + dy * dy <= best) {
      best = dx * dx + dy * dy;
      nearest = static_cast<HandleIndex>(i);
    }
  }
  return nearest;
}

/// The values are fixed, so a write can be passed on as an integer.
enum class HandleField : uint8_t {
  AttackRate = 0,
  DecayRate = 1,
  SustainLevel = 2,
  SustainRate = 3,
  ReleaseRate = 4,
  TotalLevel = 5,
};

/// The registers a handle sets by moving along the axis and up and down. The
/// sustain and the release set their rate by the angle of their line.
struct HandleFields {
  std::optional<HandleField> across;
  std::optional<HandleField> down;
};

inline HandleFields handle_fields(HandleIndex handle) {
  switch (handle) {
  case kAttackHandle:
    return {HandleField::AttackRate, HandleField::TotalLevel};
  case kDecayHandle:
    return {HandleField::DecayRate, HandleField::SustainLevel};
  case kSustainHandle:
    return {std::nullopt, HandleField::SustainRate};
  case kReleaseHandle:
    return {HandleField::ReleaseRate, std::nullopt};
  default:
    return {};
  }
}

struct HandleWrite {
  HandleField field;
  uint8_t value;
};

/// The registers a drag asks for, in the order they are to be set.
struct HandleEdit {
  std::array<HandleWrite, 2> writes{};
  int count = 0;
};

/// A handle and its plot as they were when it was grabbed.
struct HandleGrab {
  HandleIndex handle = kHandleCount;
  EnvelopeHandle grabbed;
  PlotArea plot;
};

inline HandleGrab grab_handle(const EnvelopeHandles &handles,
                              HandleIndex handle) {
  if (handle >= kHandleCount) {
    return {};
  }
  return {handle, handles.items[handle], handles.plot};
}

/// What moving `grab` by `moved_px` in all asks `op` to become. An axis the
/// pointer has not moved along asks for nothing.
inline HandleEdit drag_handle(const HandleGrab &grab, const OperatorParams &op,
                              NotePitch pitch, Point moved_px) {
  HandleEdit edit;
  const bool across = moved_px.x != 0.0f;
  const bool down = moved_px.y != 0.0f;
  if (!grab.grabbed.shown || !(across || down)) {
    return edit;
  }
  const auto write = [&edit](HandleField field, int value) {
    edit.writes[static_cast<std::size_t>(edit.count++)] = {
        field, static_cast<uint8_t>(value)};
  };

  const EnvelopeHandle &from = grab.grabbed;
  const double moved_ms = moved_px.x * grab.plot.ms_per_px();
  const double level = from.out + moved_px.y * grab.plot.out_per_px();
  const double phase_ms = from.at_ms + moved_ms - from.anchor_ms;
  // A line cannot be turned by the end it is pinned at.
  const double line_ms = std::max(phase_ms, grab.plot.ms_per_px());
  const bool mirrored =
      ssg_enabled(op) &&
      detail::run_held(op, detail::drawn_note(op, pitch)).mirrored;

  switch (grab.handle) {
  case kAttackHandle:
    if (across) {
      write(HandleField::AttackRate,
            detail::solve_attack_rate(op, pitch, from.ms + moved_ms));
    }
    if (down) {
      write(HandleField::TotalLevel,
            detail::solve_total_level(mirrored ? level - kSsgFoldAttenuation
                                               : level));
    }
    break;
  case kDecayHandle: {
    // The level first: the length of the decay is measured to it.
    OperatorParams aimed = op;
    if (down) {
      const int sl = detail::solve_sustain_level(op, level, mirrored);
      if (sl == 0 && !ssg_enabled(op)) {
        // On the peak there is no decay: it is stopped, and the level left one
        // step down, where the handle can be pulled back out.
        write(HandleField::SustainLevel, 1);
        write(HandleField::DecayRate, 0);
        break;
      }
      write(HandleField::SustainLevel, sl);
      aimed.sl = static_cast<uint8_t>(sl);
    }
    if (across) {
      write(
          HandleField::DecayRate,
          detail::solve_decay_rate(aimed, pitch, phase_ms * from.ms_per_drawn));
    }
    break;
  }
  case kSustainHandle:
    write(HandleField::SustainRate,
          detail::solve_sustain_rate(op, pitch, line_ms, level, mirrored));
    break;
  case kReleaseHandle: {
    // A line turned level or upward never gets to the floor.
    const double fall = level - from.anchor_out;
    const double reach = line_ms * (from.reach_out - from.anchor_out) / fall;
    write(HandleField::ReleaseRate,
          fall > 1.0
              ? detail::solve_release_rate(op, pitch, reach * from.ms_per_drawn)
              : 0);
    break;
  }
  default:
    break;
  }
  return edit;
}

} // namespace ym2612_eg::graph
