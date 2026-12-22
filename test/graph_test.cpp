// The curve a graph draws: how wide its axis is, what its named levels and
// slopes say, and how its traces become paths.

#include "test.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace test;

namespace {

/// Calls `check` with an even spread of patches and notes.
void sweep(
    const std::function<void(const OperatorParams &, NotePitch)> &check) {
  Random random;
  for (int n = 0; n < 500; ++n) {
    const OperatorParams op = random.op();
    const NotePitch pitch = random.pitch();
    CAPTURE(op);
    CAPTURE(pitch.fnum);
    CAPTURE(+pitch.block);
    check(op, pitch);
  }
}

std::vector<TraceVertex> path_of(const Trace &trace, double slope, double span,
                                 double from = 0.0, double limit = kNever,
                                 double shift = 0.0) {
  std::vector<TraceVertex> path;
  build_trace_path(path, trace, slope, span, from, limit, shift);
  return path;
}

} // namespace

TEST_CASE("the axis holds what there is to see") {
  sweep([](const OperatorParams &op, NotePitch pitch) {
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const eg::PhaseDurations phases = eg::phase_durations(op, pitch);
    CHECK(curve.span_ms > 0.0);
    CHECK(curve.content_ms >= curve.span_ms);
    CHECK(curve.simulated_ms == curve.content_ms);
    if (curve.loop_ramps != 0) {
      CHECK(curve.ramp_end_ms > 0.0);
      return;
    }
    CHECK(curve.span_ms >= 25.0);
    CHECK(curve.span_ms <= kMaxSpanMs);
    // An envelope that ends is drawn to its end.
    const double whole = phases.attack + phases.decay + phases.sustain;
    CHECK(curve.span_ms >=
          std::min(whole, std::isfinite(whole) ? kMaxSpanMs : 0.0));
    if (!curve.release_truncated()) {
      CHECK(curve.span_ms >=
            std::min<double>(curve.release.points.back().ms, kMaxSpanMs));
    }
    // The start of a sustain is on the axis.
    if (phases.attack + phases.decay < kMaxSpanMs) {
      CHECK(phases.attack + phases.decay <= curve.span_ms);
    }
  });
}

TEST_CASE("an axis is as wide as the longer of its two traces") {
  struct Row {
    const char *what;
    OperatorParams op;
    double span_ms;
  };
  for (const Row &row : {
           Row{"the sustain",
               {.ar = 31, .dr = 10, .sr = 10, .rr = 15, .sl = 2},
               4825.0},
           Row{"the release", {.ar = 31, .dr = 31, .sr = 31, .rr = 7}, 907.7},
           Row{"no less than a glimpse",
               {.ar = 31, .dr = 31, .sr = 31, .rr = 15},
               50.0},
           Row{"a flat hold",
               {.ar = 31, .dr = 10, .rr = 15, .sl = 2},
               306.4 / 0.95},
           Row{"no more than the widest",
               {.ar = 1, .dr = 1, .sr = 1, .rr = 1, .sl = 8},
               kMaxSpanMs},
           Row{"nothing that moves", {}, kMaxSpanMs},
       }) {
    CAPTURE(row.what);
    CHECK(build_envelope_curve(row.op, kC4).span_ms ==
          doctest::Approx(row.span_ms).epsilon(0.02));
  }
}

TEST_CASE("a slower rate never narrows the axis") {
  for (const auto field : {&OperatorParams::ar, &OperatorParams::dr,
                           &OperatorParams::sr, &OperatorParams::rr}) {
    for (const NotePitch pitch : {kC1, kC4, kC7}) {
      double wider = kMaxSpanMs;
      for (int value = 1; value <= (field == &OperatorParams::rr ? 15 : 31);
           ++value) {
        const double span =
            build_envelope_curve(with(kPlain, field, value), pitch).span_ms;
        CHECK(span <= wider * 1.0001);
        wider = span;
      }
    }
  }
}

TEST_CASE("a loop is drawn at its own scale, whatever its release") {
  for (int ssg = 8; ssg < 16; ssg += 2) {
    for (const int dr : {12, 16, 20, 24, 26}) {
      for (const int rr : {2, 7, 15}) {
        OperatorParams op = with(kLoop, &OperatorParams::ssg, ssg);
        op.dr = static_cast<uint8_t>(dr);
        op.rr = static_cast<uint8_t>(rr);
        CAPTURE(op);
        const EnvelopeCurve curve = build_envelope_curve(op, kC4);
        const std::vector<float> &folds = curve.held.fold_ms;
        REQUIRE(curve.loop_ramps == ssg_ramps_per_period(op));
        REQUIRE(folds.size() >= 3);
        const double ramp = static_cast<double>(folds.back() - folds[0]) /
                            static_cast<double>(folds.size() - 1);
        const double window = curve.ramp_end_ms + 1.2 * ramp;
        const double release = curve.release.points.back().ms;
        CHECK(curve.span_ms ==
              doctest::Approx(std::clamp(release, window, 2.0 * window))
                  .epsilon(0.03));
        // Three periods or more are there for a cursor to go round in.
        CHECK(static_cast<int>(folds.size()) >= 3 * curve.loop_ramps);
        CHECK(curve.held.points.back().ms ==
              doctest::Approx(curve.content_ms).epsilon(0.001));
      }
    }
  }
}

TEST_CASE("the named levels are on the trace") {
  sweep([](const OperatorParams &op, NotePitch pitch) {
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const bool band = op.ssg == 10 || op.ssg == 14;
    if (curve.attack_end_ms >= 0.0 && !band) {
      CHECK(on_line(curve.held, curve.attack_end_ms, curve.peak_out));
    }
    if (curve.decay_end_ms >= 0.0 && !band) {
      CHECK(on_line(curve.held, curve.decay_end_ms, curve.sustain_out));
      CHECK(curve.decay_end_ms >= curve.attack_end_ms);
    }
  });
}

TEST_CASE("the decay of the worked example") {
  const EnvelopeCurve curve = build_envelope_curve(kPlain, kC4);
  CHECK(curve.decay_end_ms == doctest::Approx(306.4).epsilon(0.001));
  CHECK(curve.sustain_out == 64);
  CHECK(curve.peak_out == 0);
  CHECK(build_envelope_curve(with(kPlain, &OperatorParams::tl, 10), kC4)
            .sustain_out == 64 + 80);
  // TL is seven bits.
  CHECK(build_envelope_curve(with(kPlain, &OperatorParams::tl, 0x8A), kC4)
            .sustain_out == 64 + 80);
}

TEST_CASE("the phases of an alternating mode end after a slow attack") {
  for (const int ssg : {10, 14}) {
    for (int ar = 6; ar < 31; ++ar) {
      const OperatorParams op{.ar = static_cast<uint8_t>(ar),
                              .dr = 20,
                              .sr = 14,
                              .rr = 7,
                              .sl = 4,
                              .ssg = static_cast<uint8_t>(ssg)};
      CAPTURE(op);
      const EnvelopeCurve curve = build_envelope_curve(op, kC4);
      CHECK(curve.attack_end_ms > 0.0);
      CHECK(curve.decay_end_ms > curve.attack_end_ms);
      CHECK(curve.ramp_end_ms > curve.decay_end_ms);
    }
  }
}

TEST_CASE("the release falls from the loudest level to silence") {
  sweep([](const OperatorParams &op, NotePitch pitch) {
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const std::vector<TracePoint> &points = curve.release.points;
    CHECK(points.front().ms == 0.0f);
    CHECK(std::abs(points.front().out - tl_attenuation(op)) <=
          (curve.ssg ? 1 : 0));
    CHECK(std::is_sorted(points.begin(), points.end(),
                         [](const TracePoint &a, const TracePoint &b) {
                           return a.out < b.out;
                         }));
    if (!curve.release_truncated()) {
      CHECK(points.back().out == kMaxAttenuation);
      CHECK(curve.release_silence_ms <= points.back().ms);
    } else {
      CHECK(curve.release_tail_slope > 0.0);
    }
  });
  // SSG-EG releases at four times the speed and is cut half way.
  const double plain =
      build_envelope_curve(with(kLoop, &OperatorParams::ssg, 0), kC4)
          .release.points.back()
          .ms;
  const double ssg = build_envelope_curve(kLoop, kC4).release.points.back().ms;
  CHECK(plain / ssg == doctest::Approx(1008.0 / 128.0).epsilon(0.02));
}

TEST_CASE("a trace that is cut goes on at the rate of its phase") {
  struct Row {
    const char *what;
    OperatorParams op;
    int rate;
  };
  for (const Row &row :
       {Row{"decay", {.ar = 31, .dr = 1, .sr = 1, .rr = 15, .sl = 15}, 1},
        Row{"sustain", {.ar = 31, .dr = 31, .sr = 2, .rr = 15, .sl = 1}, 2}}) {
    CAPTURE(row.what);
    const EnvelopeCurve curve = build_envelope_curve(row.op, kC1);
    const Trace &held = curve.held;
    const double last = held.points.back().ms;
    const double measured =
        (held.points.back().out - curve_out_at_ms(held, last / 2)) / (last / 2);
    CHECK(curve.held_tail_slope == doctest::Approx(measured).epsilon(0.05));
  }
  CHECK(build_envelope_curve(with(kPlain, &OperatorParams::sr, 0), kC4)
            .held_tail_slope == 0.0);
}

TEST_CASE("the warnings") {
  const auto warning = [](OperatorParams op) {
    return build_envelope_curve(op, kC4).warning;
  };
  CHECK(warning(kPlain).empty());
  CHECK(warning(with(kPlain, &OperatorParams::ar, 5)).empty());
  for (int ssg = 8; ssg < 16; ++ssg) {
    const OperatorParams op = with(kLoop, &OperatorParams::ssg, ssg);
    CHECK(warning(op).empty());
    CHECK(warning(with(op, &OperatorParams::ar, 30)) ==
          "AR<31: non-standard SSG-EG");
  }
  CHECK(warning({.ar = 31, .dr = 28, .sl = 4, .ssg = 9}) ==
        "SL skipped on 50% of notes");
  // Every note skips: the graph shows it, and there is nothing to warn of.
  CHECK(warning({.ar = 20, .dr = 28, .sl = 1, .ssg = 9}) ==
        "AR<31: non-standard SSG-EG");
}

TEST_CASE("where the key-on decides, the held line is a note that stops at its "
          "sustain level") {
  for (int dr = 25; dr < 31; ++dr) {
    for (int sl = 1; sl < 15; ++sl) {
      for (const int ssg : {8, 9}) {
        const OperatorParams op{.ar = 31,
                                .dr = static_cast<uint8_t>(dr),
                                .sl = static_cast<uint8_t>(sl),
                                .ssg = static_cast<uint8_t>(ssg)};
        CAPTURE(op);
        const double skipped = eg::sustain_skip_share(op, kC4);
        const EnvelopeCurve curve = build_envelope_curve(op, kC4);
        if (skipped > 0.0) {
          CHECK((curve.decay_end_ms >= 0.0) == (skipped < 1.0));
        }
        if (curve.decay_end_ms >= 0.0) {
          CHECK(std::isfinite(curve.held.park_ms));
        }
      }
    }
  }
}

TEST_CASE("the grid has three to six steps") {
  for (double span = 1.5; span < 2.0 * kMaxSpanMs; span *= 1.07) {
    const double steps = span / grid_step_ms(span);
    CHECK(steps > (span < 3.0 ? 1.0 : 2.0));
    CHECK(steps <= 6.0);
  }
}

TEST_CASE("every register changes the envelope") {
  CHECK(same_envelope(kPlain, kPlain));
  for (const auto field :
       {&OperatorParams::ar, &OperatorParams::dr, &OperatorParams::sr,
        &OperatorParams::rr, &OperatorParams::sl, &OperatorParams::tl,
        &OperatorParams::ks, &OperatorParams::ssg}) {
    CHECK_FALSE(same_envelope(kPlain, with(kPlain, field, kPlain.*field + 1)));
  }
}

TEST_CASE("the first time at a level") {
  const Trace trace{
      .points = {{0, 100, 0}, {10, 0, 0}, {20, 50, 0}, {40, 200, 0}}};
  CHECK(first_time_at_level(trace, 25, 10, 40) == 15.0);
  CHECK(first_time_at_level(trace, 125, 10, 40) == 30.0);
  CHECK(first_time_at_level(trace, 125, 10, 25) == 25.0);
  CHECK(first_time_at_level(trace, 300, 10, 40) == 40.0);
  CHECK(first_time_at_level(trace, 10, 15, 40) == 15.0);
  CHECK(curve_out_at_ms(trace, -1) == 100.0);
  CHECK(curve_out_at_ms(trace, 5) == 50.0);
  CHECK(curve_out_at_ms(trace, 99) == 200.0);
  CHECK(curve_out_at_ms(Trace{}, 5) == kFullScale);
}

TEST_CASE("a path is the part of a trace on the axis") {
  const Trace trace{.points = {{0, 0, 0}, {10, 100, 0}, {20, 300, 0}}};
  struct Row {
    const char *what;
    double slope, span, from, limit, shift;
    std::vector<TraceVertex> path;
  };
  for (const Row &row : {
           Row{"whole, level to the edge",
               0,
               40,
               0,
               kNever,
               0,
               {{0, 0}, {10, 100}, {20, 300}, {40, 300}}},
           Row{"along its tail",
               10,
               40,
               0,
               kNever,
               0,
               {{0, 0}, {10, 100}, {20, 300}, {40, 500}}},
           Row{"along its tail to the floor",
               100,
               40,
               0,
               kNever,
               0,
               {{0, 0}, {10, 100}, {20, 300}, {27.23, 1023}}},
           Row{"cut at both ends",
               0,
               15,
               5,
               kNever,
               0,
               {{5, 50}, {10, 100}, {15, 200}}},
           Row{"cut by a limit", 0, 40, 0, 5, 0, {{0, 0}, {5, 50}}},
           Row{"moved", 0, 18, 5, kNever, 3, {{8, 50}, {13, 100}, {18, 200}}},
           Row{"wholly past its points",
               10,
               40,
               25,
               kNever,
               0,
               {{25, 350}, {40, 500}}},
           Row{"nothing on the axis", 0, 40, 50, kNever, 0, {}},
       }) {
    CAPTURE(row.what);
    const std::vector<TraceVertex> path =
        path_of(trace, row.slope, row.span, row.from, row.limit, row.shift);
    REQUIRE(path.size() == row.path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
      CHECK(path[i].ms == doctest::Approx(row.path[i].ms));
      CHECK(path[i].out == doctest::Approx(row.path[i].out));
    }
  }
  CHECK(path_of(Trace{}, 0, 40).empty());
}

TEST_CASE("every path stays on its axis and moves right") {
  sweep([](const OperatorParams &op, NotePitch pitch) {
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    for (const double span :
         {curve.span_ms * 0.4, curve.span_ms, curve.span_ms * 1.7}) {
      for (const auto &path : {path_of(curve.held, curve.held_tail_slope, span),
                               path_of(curve.release, curve.release_tail_slope,
                                       span, 10.0, kNever, 7.0)}) {
        bool good = true;
        for (std::size_t i = 0; i < path.size(); ++i) {
          good = good && path[i].ms >= 0.0 && path[i].ms <= span * 1.000001 &&
                 path[i].out >= 0.0 && path[i].out <= kFullScale &&
                 (i == 0 || path[i].ms >= path[i - 1].ms);
        }
        CHECK(good);
      }
    }
  });
}

TEST_CASE(
    "the held line is one run for each phase, in order, sharing their ends") {
  sweep([](const OperatorParams &op, NotePitch pitch) {
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const std::vector<TraceVertex> path =
        path_of(curve.held, curve.held_tail_slope, curve.span_ms);
    const PhaseRuns runs = held_phase_runs(curve, path);
    REQUIRE(runs.count >= 1);
    CHECK(runs.items[0].first == 0);
    for (int i = 1; i < runs.count; ++i) {
      const PhaseRun &a = runs.items[static_cast<std::size_t>(i - 1)];
      const PhaseRun &b = runs.items[static_cast<std::size_t>(i)];
      CHECK(a.phase < b.phase);
      CHECK(b.first == a.first + a.count - 1);
      const double end =
          a.phase == EgPhase::Attack ? curve.attack_end_ms : curve.decay_end_ms;
      CHECK(path[b.first].ms == doctest::Approx(end));
    }
    const PhaseRun &last = runs.items[static_cast<std::size_t>(runs.count - 1)];
    CHECK(last.first + last.count == path.size());
  });
  CHECK(held_phase_runs(build_envelope_curve(kPlain, kC4), {}).count == 0);
}
