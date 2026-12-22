#pragma once

// The curves of the operator being edited and of the notes being played, built
// only when they change.

#include "graph.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace ym2612_eg::graph {

/// One operator's curve. During a drag, building takes a set share of the time:
/// a curve that is not due yet is left out and the last one returned. The value
/// a drag ends on is always built, on the next call.
class EnvelopeCurveCache {
public:
  /// `min_span_ms` is the axis drawn; a loop is simulated across it. One cache
  /// serves one axis.
  const EnvelopeCurve &get(const OperatorParams &op, NotePitch pitch,
                           double min_span_ms = 0.0) {
    const Request request{op, pitch};
    const bool settled = request == requested_;
    requested_ = request;
    const double width_ms =
        ssg_loops(op) ? simulated_width_ms(min_span_ms) : 0.0;
    if (request == built_ &&
        curve_.simulated_ms == std::max(width_ms, curve_.content_ms)) {
      return curve_;
    }
    const double now_ms = now_ms_();
    if (built_ && !settled && now_ms < next_build_ms_) {
      return curve_;
    }
    curve_ = build_envelope_curve(op, pitch, width_ms);
    built_ = request;
    ++rebuilds_;
    next_build_ms_ = now_ms + std::clamp((now_ms_() - now_ms) / kBuildShare,
                                         0.0, kMaxDeferMs);
    return curve_;
  }

  /// What builds are timed with, in ms.
  using Clock = double (*)();
  void set_clock(Clock clock) { now_ms_ = clock; }

  int rebuild_count() const { return rebuilds_; }

private:
  /// 1.5 ms of every frame at 60 fps.
  static constexpr double kBuildShare = 1.5 * 60.0 / 1000.0;
  static constexpr double kMaxDeferMs = 150.0;

  struct Request {
    OperatorParams op;
    NotePitch pitch;
    bool operator==(const Request &) const = default;
  };

  static double steady_ms() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<double, std::milli>(now).count();
  }

  /// The axis rounded up to a power of two: one that is being animated does not
  /// rebuild on every frame, and a trace is never much coarser than its axis.
  static double simulated_width_ms(double axis_ms) {
    if (!(axis_ms > 0.0) || axis_ms >= kMaxSpanMs) {
      return std::max(axis_ms, 0.0);
    }
    const auto whole = static_cast<uint32_t>(std::ceil(axis_ms));
    return std::min<double>(std::bit_ceil(whole), kMaxSpanMs);
  }

  std::optional<Request> requested_;
  std::optional<Request> built_;
  EnvelopeCurve curve_;
  double next_build_ms_ = 0.0;
  int rebuilds_ = 0;
  Clock now_ms_ = &steady_ms;
};

/// The curves of the notes being played. A note changes an envelope only by its
/// key scale value, so notes that share one share a curve.
class VoiceCurveCache {
public:
  static constexpr std::size_t kMaxEntries = 6; // one a voice

  /// The curve of `op` at `pitch` on the axis of `reference`, its curve at
  /// `reference_pitch`, which is returned itself where the two are the same. A
  /// curve that has to be built takes one from `build_budget`; with none left
  /// this is nullptr. A curve returned stays valid until the registers, the
  /// reference or its axis change.
  const EnvelopeCurve *get(const OperatorParams &op, NotePitch pitch,
                           const EnvelopeCurve &reference,
                           NotePitch reference_pitch, int &build_budget) {
    const Context context{op, reference_pitch, reference.span_ms};
    if (context != context_) {
      entries_ = {};
      context_ = context;
    }
    const int ksv = key_scale_value(op, pitch);
    if (ksv == key_scale_value(op, reference_pitch)) {
      return &reference;
    }
    auto entry = std::find_if(entries_.begin(), entries_.end(),
                              [ksv](const Entry &e) { return e.ksv == ksv; });
    if (entry == entries_.end()) {
      if (build_budget <= 0) {
        return nullptr;
      }
      --build_budget;
      entry = std::min_element(entries_.begin(), entries_.end(),
                               [](const Entry &a, const Entry &b) {
                                 return a.last_used < b.last_used;
                               });
      *entry = {ksv, 0, build_envelope_curve(op, pitch, reference.span_ms)};
      ++rebuilds_;
    }
    entry->last_used = ++uses_;
    return &entry->curve;
  }

  int rebuild_count() const { return rebuilds_; }
  std::size_t size() const {
    return static_cast<std::size_t>(
        std::count_if(entries_.begin(), entries_.end(),
                      [](const Entry &e) { return e.ksv >= 0; }));
  }

private:
  struct Context {
    OperatorParams op;
    NotePitch reference_pitch;
    double span_ms = 0.0;
    bool operator==(const Context &) const = default;
  };
  struct Entry {
    int ksv = -1;
    uint64_t last_used = 0;
    EnvelopeCurve curve;
  };

  Context context_;
  std::array<Entry, kMaxEntries> entries_;
  uint64_t uses_ = 0;
  int rebuilds_ = 0;
};

} // namespace ym2612_eg::graph
