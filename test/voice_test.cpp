// Where a sounding note is on the graph.

#include "test.hpp"

#include <cmath>
#include <cstdlib>
#include <vector>

using namespace test;

namespace {

/// What an operator is heard at, sample by sample, with the key held.
std::vector<int> heard(const OperatorParams &op, NotePitch pitch, double ms) {
  EgSimulator sim = eg::drawn_note(op, pitch);
  std::vector<int> levels{sim.output()};
  while (eg::samples_to_ms(static_cast<int64_t>(levels.size())) <= ms) {
    sim.step();
    levels.push_back(sim.output());
  }
  return levels;
}

} // namespace

TEST_CASE("a held cursor is where the time says, until the envelope rests") {
  const EnvelopeCurve moving = build_envelope_curve(kPlain, kC4);
  CHECK(cursor_for_voice(moving, 200, -1, moving.span_ms).ms == 200.0);
  CHECK(cursor_for_voice(moving, -5, -1, moving.span_ms).ms == 0.0);
  const VoiceCursor past =
      cursor_for_voice(moving, moving.span_ms - 1, -1, 100);
  CHECK(past.ms > 100.0);
  CHECK(past.held_to_ms == 100.0);
  CHECK(past.release_from_ms < 0.0);

  const EnvelopeCurve still =
      build_envelope_curve(with(kPlain, &OperatorParams::sr, 0), kC4);
  const VoiceCursor rested = cursor_for_voice(still, 1e6, -1, still.span_ms);
  CHECK(rested.ms == doctest::Approx(still.decay_end_ms));
  CHECK(rested.silent_for_ms == 0.0);
}

TEST_CASE("the cursor of a loop goes round with the sound") {
  for (const int ssg : {8, 10, 12, 14}) {
    for (const int sr :
         {14, ssg_ramps_per_period(with(kLoop, &OperatorParams::ssg, ssg)) == 2
                  ? 3
                  : 5}) {
      const OperatorParams op{.ar = 31,
                              .dr = 21,
                              .sr = static_cast<uint8_t>(sr),
                              .rr = 7,
                              .sl = 4,
                              .ssg = static_cast<uint8_t>(ssg)};
      CAPTURE(op);
      const EnvelopeCurve curve = build_envelope_curve(op, kC4);
      const double turns = 6.0 * curve.span_ms;
      const std::vector<int> levels = heard(op, kC4, turns);
      double error = 0.0;
      int samples = 0;
      for (double ms = 1.0; ms < turns; ms += turns / 300.0) {
        const VoiceCursor cursor =
            cursor_for_voice(curve, ms, -1, curve.span_ms);
        CHECK(cursor.ms <= curve.span_ms);
        const auto at = static_cast<std::size_t>(ms * kSampleRateHz / 1000.0);
        error += std::abs(curve_out_at_ms(curve.held, cursor.ms) - levels[at]);
        ++samples;
      }
      CHECK(error / samples < 25.0);
    }
  }
}

TEST_CASE(
    "a second ramp longer than the first is not drawn before the key-on") {
  const EnvelopeCurve curve = build_envelope_curve(
      {.ar = 31, .dr = 5, .sr = 23, .rr = 5, .sl = 2, .ks = 1, .ssg = 10},
      NotePitch::from_midi(107));
  for (double ms = 0.0; ms < 3.0 * curve.span_ms; ms += 0.7) {
    CHECK(cursor_for_voice(curve, ms, -1, curve.span_ms).ms >= 0.0);
  }
}

TEST_CASE("the cursor of a mode that holds rests on the axis") {
  for (const int ssg : {9, 11, 13, 15}) {
    for (int dr = 8; dr < 32; dr += 3) {
      for (int sr = 6; sr < 32; sr += 5) {
        for (int sl = 0; sl < 16; sl += 3) {
          const OperatorParams op{.ar = 31,
                                  .dr = static_cast<uint8_t>(dr),
                                  .sr = static_cast<uint8_t>(sr),
                                  .rr = 7,
                                  .sl = static_cast<uint8_t>(sl),
                                  .ssg = static_cast<uint8_t>(ssg)};
          CAPTURE(op);
          const EnvelopeCurve curve = build_envelope_curve(op, kC4);
          CHECK(cursor_for_voice(curve, 60000, -1, curve.span_ms).ms <=
                curve.span_ms);
        }
      }
    }
  }
}

TEST_CASE("a loop with less than two folds on its axis does not wrap") {
  const EnvelopeCurve curve = build_envelope_curve(kLoop, kC4);
  const double axis = curve.held.fold_ms.front() * 1.1;
  CHECK(cursor_for_voice(curve, 5.0 * axis, -1, axis).ms == 5.0 * axis);
}

TEST_CASE("a note let go joins the release at the level it was heard at") {
  for (int ssg = 7; ssg < 16; ++ssg) {
    const OperatorParams op =
        with(kLoop, &OperatorParams::ssg, ssg == 7 ? 0 : ssg);
    CAPTURE(op);
    const EnvelopeCurve curve = build_envelope_curve(op, kC4);
    double entry = -1.0;
    for (const double held_for : {5.0, 20.0, 40.0}) {
      const VoiceCursor cursor =
          cursor_for_voice(curve, held_for + 3.0, 3.0, curve.span_ms);
      CHECK(cursor.released);
      const double rested = std::min<double>(held_for, curve.held.park_ms);
      CHECK(cursor.release_origin_ms == doctest::Approx(rested));
      CHECK(cursor.ms == doctest::Approx(rested + 3.0));
      CHECK(curve_out_at_ms(curve.release, cursor.release_from_ms) ==
            doctest::Approx(curve_out_at_ms(curve.held, rested)).epsilon(0.02));
      if (ssg == 7) {
        CHECK(cursor.release_from_ms > entry);
        entry = cursor.release_from_ms;
      }
    }
  }
}

TEST_CASE("the release of a note is the one the chip runs") {
  for (const int rr : {3, 7, 11}) {
    for (const double held_for : {50.0, 300.0, 1500.0}) {
      const OperatorParams op = with(kPlain, &OperatorParams::rr, rr);
      CAPTURE(op);
      const EnvelopeCurve curve = build_envelope_curve(op, kC4);
      EgSimulator sim = eg::drawn_note(op, kC4);
      int64_t samples = 0;
      while (eg::samples_to_ms(samples) < held_for) {
        sim.step();
        ++samples;
      }
      sim.key_off();
      while (sim.output() < kSilenceAttenuation) {
        sim.step();
        ++samples;
      }
      const double silent = eg::samples_to_ms(samples);
      // One step of the counter either way.
      const double step =
          8.0 *
          (1 << eg::rate_shift(eg::phase_rate(op, kC4, EgPhase::Release))) *
          1000.0 / kTickRateHz;
      const VoiceCursor after = cursor_for_voice(
          curve, silent + 1000.0, silent + 1000.0 - held_for, curve.span_ms);
      CHECK(std::abs(after.silent_for_ms - 1000.0) <= step);
    }
  }
}

TEST_CASE("a release past the widest axis goes on along its tail") {
  const OperatorParams op{.ar = 31, .dr = 31, .sr = 31, .rr = 0, .sl = 15};
  const EnvelopeCurve curve = build_envelope_curve(op, kC1);
  REQUIRE(curve.release_truncated());
  const Trace &release = curve.release;
  const double entry =
      release_entry_ms(release, 1000, curve.release_tail_slope);
  CHECK(entry > release.points.back().ms);
  CHECK(release.points.back().out +
            (entry - release.points.back().ms) * curve.release_tail_slope ==
        doctest::Approx(1000.0));
  CHECK(release_entry_ms(release, 1000) == release.points.back().ms);
  CHECK(release_entry_ms(Trace{}, 100) == 0.0);
}

TEST_CASE("a silent note fades, and one let go is then finished") {
  struct Row {
    const char *what;
    VoiceCursor cursor;
    double fade;
    bool finished, on_axis;
  };
  for (const Row &row : {
           Row{"heard", {.ms = 50, .released = true}, 1.0, false, true},
           Row{"past the axis", {.ms = 150}, 1.0, false, false},
           Row{"half faded",
               {.ms = 50, .released = true, .silent_for_ms = 200},
               0.5,
               false,
               true},
           Row{"finished",
               {.ms = 50, .released = true, .silent_for_ms = 400},
               0.0,
               true,
               true},
           Row{"held", {.ms = 50, .silent_for_ms = 900}, 0.0, false, true},
       }) {
    CAPTURE(row.what);
    const VoiceVisibility seen = voice_visibility(row.cursor, 100.0);
    CHECK(seen.fade == doctest::Approx(row.fade));
    CHECK(seen.finished == row.finished);
    CHECK(seen.cursor_on_axis == row.on_axis);
  }
  CHECK(voice_visibility({.ms = 50, .released = true, .silent_for_ms = 30}, 100,
                         60)
            .fade == doctest::Approx(0.5));
  CHECK(voice_visibility({.released = true, .silent_for_ms = 1}, 100, 0)
            .finished);
  CHECK_FALSE(voice_visibility({.released = true}, 100, 0).finished);

  CHECK_FALSE(voice_expired(kMaxSpanMs + kVoiceFadeMs));
  CHECK(voice_expired(kMaxSpanMs + kVoiceFadeMs + 1));
  CHECK(voice_expired(kMaxSpanMs + 11, 10));
}
