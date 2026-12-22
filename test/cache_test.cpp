// When a curve is built again.

#include "test.hpp"

using namespace test;

namespace {

double g_now_ms = 0.0;
double g_tick_ms = 0.0;

/// Every look at it is `g_tick_ms` later than the last.
double fake_clock() { return g_now_ms += g_tick_ms; }

EnvelopeCurveCache cache_costing(double build_ms) {
  g_now_ms = 1000.0;
  g_tick_ms = build_ms;
  EnvelopeCurveCache cache;
  cache.set_clock(&fake_clock);
  return cache;
}

} // namespace

TEST_CASE("a curve is built when its registers or its note change") {
  EnvelopeCurveCache cache = cache_costing(0.0);
  const OperatorParams louder = with(kPlain, &OperatorParams::sl, 1);
  struct Row {
    OperatorParams op;
    NotePitch pitch;
    int builds;
  };
  for (const Row &row :
       {Row{kPlain, kC4, 1}, Row{kPlain, kC4, 1}, Row{louder, kC4, 2},
        Row{louder, kC7, 3}, Row{louder, kC7, 3}}) {
    const EnvelopeCurve &curve = cache.get(row.op, row.pitch);
    CHECK(cache.rebuild_count() == row.builds);
    CHECK(curve.span_ms == build_envelope_curve(row.op, row.pitch).span_ms);
  }
}

TEST_CASE("only a loop is simulated across a wider axis, once a doubling") {
  EnvelopeCurveCache plain = cache_costing(0.0);
  plain.get(kPlain, kC4, 100.0);
  plain.get(kPlain, kC4, 19000.0);
  CHECK(plain.rebuild_count() == 1);

  EnvelopeCurveCache loop = cache_costing(0.0);
  const double content = loop.get(kLoop, kC4).content_ms;
  for (double axis = content; axis < 15.9 * content; axis *= 1.01) {
    const EnvelopeCurve &curve = loop.get(kLoop, kC4, axis);
    CHECK(curve.held.points.back().ms >= doctest::Approx(axis));
    CHECK(curve.simulated_ms <= std::max(2.0 * axis, content));
  }
  CHECK(loop.rebuild_count() <= 6);
  // And back, as the axis narrows.
  CHECK(loop.get(kLoop, kC4, content).simulated_ms < 2.0 * content + 1.0);
  CHECK(loop.get(kLoop, kC4, 1e9).simulated_ms == doctest::Approx(1e9));
}

TEST_CASE("a cheap curve is built on every frame of a drag, a dear one when it "
          "is due") {
  struct Row {
    double build_ms;
    int builds;
  };
  // 32 frames of 16 ms, on each of which a register moves.
  for (const Row &row :
       {Row{0.0, 32}, Row{1.0, 32}, Row{4.5, 8}, Row{40.0, 4}}) {
    EnvelopeCurveCache cache = cache_costing(row.build_ms);
    for (int frame = 0; frame < 32; ++frame) {
      g_now_ms = 1000.0 + 16.0 * frame;
      cache.get(with(kPlain, &OperatorParams::tl, frame), kC4);
    }
    CAPTURE(row.build_ms);
    CHECK(cache.rebuild_count() == row.builds);
  }
}

TEST_CASE("the value a drag ends on is built on the next call") {
  EnvelopeCurveCache cache = cache_costing(40.0);
  cache.get(kPlain, kC4);
  g_tick_ms = 0.0;
  const OperatorParams end = with(kPlain, &OperatorParams::tl, 20);
  CHECK(cache.get(end, kC4).peak_out == 0);
  CHECK(cache.get(end, kC4).peak_out == 160);
  CHECK(cache.rebuild_count() == 2);
}

TEST_CASE("notes share a curve by their key scale value") {
  const OperatorParams op = with(kPlain, &OperatorParams::ks, 3);
  const EnvelopeCurve reference = build_envelope_curve(op, kC4);
  VoiceCurveCache cache;
  int budget = 1;
  CHECK(cache.get(op, kC4, reference, kC4, budget) == &reference);
  CHECK(cache.get(op, NotePitch::from_midi(61), reference, kC4, budget) ==
        &reference);
  CHECK(budget == 1);
  const EnvelopeCurve *high = cache.get(op, kC7, reference, kC4, budget);
  REQUIRE(high != nullptr);
  CHECK(budget == 0);
  CHECK(high->simulated_ms >= reference.span_ms);
  CHECK(high->decay_end_ms < reference.decay_end_ms);
  // Nothing is left to build with, but what there is can be had.
  CHECK(cache.get(op, kC1, reference, kC4, budget) == nullptr);
  CHECK(cache.get(op, kC7, reference, kC4, budget) == high);
  CHECK(cache.rebuild_count() == 1);

  budget = 100;
  for (int midi = 12; midi < 108; ++midi) {
    cache.get(op, NotePitch::from_midi(midi), reference, kC4, budget);
    CHECK(cache.size() <= VoiceCurveCache::kMaxEntries);
  }
  cache.get(with(op, &OperatorParams::dr, 11), kC7, reference, kC4, budget);
  CHECK(cache.size() == 1);
}

TEST_CASE("a new note takes the place of the one longest not asked for") {
  const OperatorParams op = with(kPlain, &OperatorParams::ks, 3);
  const EnvelopeCurve reference = build_envelope_curve(op, kC4);
  VoiceCurveCache cache;
  int budget = 100;
  // Six blocks beside that of the reference.
  const auto note = [](int voice) {
    return NotePitch{644,
                     static_cast<uint8_t>(voice < 3 ? voice + 1 : voice + 2)};
  };
  const EnvelopeCurve *chord[6];
  for (int voice = 0; voice < 6; ++voice) {
    chord[voice] = cache.get(op, note(voice), reference, kC4, budget);
  }
  REQUIRE(cache.size() == 6);
  // The first is asked for again, so the second is the oldest.
  cache.get(op, note(0), reference, kC4, budget);
  CHECK(cache.get(op, NotePitch{1215, 7}, reference, kC4, budget) == chord[1]);
  budget = 0;
  for (const int voice : {0, 2, 3, 4, 5}) {
    CHECK(cache.get(op, note(voice), reference, kC4, budget) == chord[voice]);
  }
}
