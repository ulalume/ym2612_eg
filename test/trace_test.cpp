// A trace against the simulator it is drawn from, and the lengths of phases
// against the runs they stand for.

#include "test.hpp"

#include <cmath>
#include <limits>

using namespace test;

TEST_CASE("a trace is within a unit of every sample") {
  Random random;
  for (int n = 0; n < 300; ++n) {
    OperatorParams op = random.op();
    if (op.ssg == 10 || op.ssg == 14) {
      op.ar = 31; // no band
    }
    const NotePitch pitch = random.pitch();
    CAPTURE(op);
    CAPTURE(pitch.fnum);
    CAPTURE(+pitch.block);
    EgSimulator sim = eg::drawn_note(op, pitch);
    const Trace trace = eg::sample_trace(sim, 150.0);
    // Between two levels the line leads and the envelope steps: it is compared
    // where the level has just changed.
    // It starts with the level the first sample leaves.
    double worst = 0.0;
    sim.step();
    int last = sim.output();
    for (int64_t i = 2; eg::samples_to_ms(i) <= trace.points.back().ms; ++i) {
      sim.step();
      if (sim.output() != last) {
        last = sim.output();
        worst = std::max(
            worst, std::fabs(curve_out_at_ms(trace, static_cast<float>(
                                                        eg::samples_to_ms(i))) -
                             last));
      }
    }
    CHECK(worst < 1.0);
  }
}

TEST_CASE("a band is drawn to both its levels, in a bounded number of points") {
  for (const int ssg : {10, 14}) {
    for (const int ar : {0, 3, 12, 25}) {
      const OperatorParams op{.ar = static_cast<uint8_t>(ar),
                              .dr = 20,
                              .sr = 14,
                              .sl = 4,
                              .ssg = static_cast<uint8_t>(ssg)};
      CAPTURE(op);
      const Trace trace = eg::sample_trace(eg::drawn_note(op, kC1), 10000.0);
      CHECK(trace.points.size() <= eg::kMaxPoints + 1);
      EgSimulator sim = eg::drawn_note(op, kC1);
      int low = kMaxAttenuation, high = 0;
      for (int i = 0; i < 5000; ++i) {
        sim.step();
        low = std::min(low, sim.output());
        high = std::max(high, sim.output());
      }
      const double end = eg::samples_to_ms(5000);
      int drawn_low = kMaxAttenuation, drawn_high = 0;
      for (const TracePoint &p : trace.points) {
        if (p.ms <= end) {
          drawn_low = std::min<int>(drawn_low, p.out);
          drawn_high = std::max<int>(drawn_high, p.out);
        }
      }
      CHECK(drawn_low == low);
      CHECK(drawn_high == high);
    }
  }
}

TEST_CASE(
    "the ends of the phases, the rest and the silence are where they happen") {
  const Trace held = eg::sample_trace(
      eg::drawn_note(with(kPlain, &OperatorParams::sr, 0), kC4), 2000.0);
  CHECK(held.attack_end_ms == doctest::Approx(eg::samples_to_ms(2)));
  CHECK(held.decay_end_ms == doctest::Approx(306.4).epsilon(0.001));
  CHECK(held.park_ms == doctest::Approx(held.decay_end_ms));
  CHECK(std::isinf(held.silence_ms));

  const Trace cut = eg::sample_trace(
      eg::drawn_note({.ar = 31, .dr = 25, .sr = 25, .sl = 5}, kC4), 2000.0);
  CHECK(cut.points.back().out == kMaxAttenuation);
  CHECK(cut.silence_ms < cut.park_ms);
  CHECK(curve_out_at_ms(cut, cut.silence_ms) >= kSilenceAttenuation - 1);

  const Trace mute =
      eg::sample_trace(eg::drawn_note({.ar = 31, .tl = 127}, kC4), 100.0);
  CHECK(mute.silence_ms == 0.0);
}

TEST_CASE("a width no graph has is cut") {
  const double infinity = std::numeric_limits<double>::infinity();
  for (const double ms : {infinity, 1e300}) {
    CHECK(eg::sample_trace(eg::drawn_note(kLoop, kC1), ms).points.size() > 2);
    CHECK(build_envelope_curve(kLoop, kC1, ms).held.points.size() > 2);
  }
  for (const double ms : {0.0, -1.0, -infinity}) {
    CHECK(eg::sample_trace(eg::drawn_note(kLoop, kC1), ms).points.size() <= 2);
  }
}

TEST_CASE("the lengths of the phases are those of the run, to one step of the "
          "counter") {
  Random random;
  for (int n = 0; n < 400; ++n) {
    const OperatorParams op = random.op();
    const NotePitch pitch = random.pitch();
    CAPTURE(op);
    CAPTURE(pitch.fnum);
    CAPTURE(+pitch.block);
    const eg::PhaseDurations phases = eg::phase_durations(op, pitch);
    const eg::HeldRun run = eg::run_held(op, eg::drawn_note(op, pitch));
    // The increments of a rate repeat every eight steps of its counter.
    const auto step_ms = [&](EgPhase phase) {
      return 8.0 * (1 << eg::rate_shift(eg::phase_rate(op, pitch, phase))) *
                 1000.0 / kTickRateHz +
             0.2;
    };
    const auto near = [&](double expected, int64_t from, int64_t to,
                          double slack) {
      if (to < 0) {
        return std::isinf(expected);
      }
      return std::fabs(expected - eg::samples_to_ms(to - from)) <= slack;
    };
    CHECK(near(phases.attack, 0, run.attack_end, step_ms(EgPhase::Attack)));
    if (run.attack_end >= 0 && run.decay_end >= 0) {
      CHECK(near(phases.decay, run.attack_end, run.decay_end,
                 step_ms(EgPhase::Decay)));
      CHECK(near(phases.sustain, run.decay_end, run.ramp_end,
                 step_ms(EgPhase::Decay) + 2.0 * step_ms(EgPhase::Sustain)));
    }
  }
}

TEST_CASE("the share of notes that step past the sustain level") {
  // Rates 57, 58 and 59, by the block.
  struct Row {
    uint8_t block, ar, sl;
    double share;
  };
  for (const Row &row :
       {Row{2, 31, 4, 0.25}, Row{2, 20, 1, 0.75}, Row{4, 31, 4, 0.5},
        Row{4, 31, 3, 0.0}, Row{4, 20, 1, 1.0}, Row{4, 20, 2, 0.0},
        Row{6, 31, 3, 0.75}, Row{6, 20, 4, 0.375}}) {
    const OperatorParams op{
        .ar = row.ar, .dr = 28, .rr = 15, .sl = row.sl, .ssg = 9};
    CAPTURE(op);
    CAPTURE(+row.block);
    CHECK(eg::sustain_skip_share(op, NotePitch{644, row.block}) == row.share);
  }
}
