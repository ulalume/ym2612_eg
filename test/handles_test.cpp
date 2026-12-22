// Where the handles stand and what a drag of one asks for.

#include "test.hpp"

#include <ym2612_eg/handles.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

using namespace test;

namespace {

constexpr HandleMetrics kTouching{.radius = 3,
                                  .grab = 6,
                                  .min_sustain_height = 6,
                                  .min_sustain_width = 8,
                                  .gap = 0};
constexpr HandleMetrics kApart{.radius = 3,
                               .grab = 6,
                               .min_sustain_height = 6,
                               .min_sustain_width = 8,
                               .gap = 2};

PlotArea plot_of(double span_ms, float width = 400, float height = 100) {
  return {{5, 10}, {5 + width, 10 + height}, span_ms};
}

EnvelopeHandles layout(const OperatorParams &op,
                       const HandleMetrics &metrics = kTouching,
                       NotePitch pitch = kC4) {
  const EnvelopeCurve curve = build_envelope_curve(op, pitch);
  return handle_layout(curve, plot_of(curve.span_ms), metrics);
}

std::optional<int> written(const HandleEdit &edit, HandleField field) {
  for (int i = 0; i < edit.count; ++i) {
    if (edit.writes[static_cast<std::size_t>(i)].field == field) {
      return edit.writes[static_cast<std::size_t>(i)].value;
    }
  }
  return std::nullopt;
}

} // namespace

TEST_CASE("the plot maps the curve onto its rectangle") {
  const PlotArea plot = plot_of(1000);
  CHECK(plot.x_of(0) == 5.0f);
  CHECK(plot.x_of(500) == 205.0f);
  CHECK(plot.x_of(2000) == 405.0f);
  CHECK(plot.y_of(0) == 10.0f);
  CHECK(plot.y_of(kFullScale) == 110.0f);
  CHECK(plot.ms_per_px() == doctest::Approx(2.5));
  CHECK(plot.out_per_px() == doctest::Approx(10.23));
}

TEST_CASE("every dot is on the line it edits, and wholly on the plot") {
  Random random;
  for (int n = 0; n < 500; ++n) {
    const OperatorParams op = random.op();
    const NotePitch pitch = random.pitch();
    CAPTURE(op);
    CAPTURE(pitch.fnum);
    CAPTURE(+pitch.block);
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const PlotArea plot = plot_of(curve.span_ms);
    const EnvelopeHandles handles = handle_layout(curve, plot, kTouching);
    for (int i = 0; i < kHandleCount; ++i) {
      const EnvelopeHandle &handle = handles.items[i];
      CAPTURE(i);
      if (!handle.shown) {
        continue;
      }
      CHECK(handle.pos.x ==
            doctest::Approx(std::clamp(plot.x_of(handle.at_ms), plot.min.x + 3,
                                       plot.max.x - 3)));
      CHECK(handle.pos.y ==
            doctest::Approx(std::clamp(plot.y_of(handle.out), plot.min.y + 3,
                                       plot.max.y - 3)));
      CHECK(handle.ms >= 0.0);
      const Trace &trace = i == kReleaseHandle ? curve.release : curve.held;
      if (op.ssg != 10 && op.ssg != 14) {
        CHECK(on_line(trace, handle.at_ms, handle.out));
      }
    }
    CHECK(handles.items[kReleaseHandle].shown);
    CHECK(handles.items[kAttackHandle].shown ==
          (curve.attack_end_ms >= 0.0 || (curve.ssg && op.ar != 0)));
  }
}

TEST_CASE("where the handles stand") {
  struct Row {
    const char *what;
    OperatorParams op;
    HandleIndex handle;
    bool shown, parked;
  };
  for (const Row &row : {
           Row{"a knee", kPlain, kDecayHandle, true, false},
           Row{"no sustain level: beside the peak",
               with(kPlain, &OperatorParams::sl, 0), kDecayHandle, true, true},
           Row{"no decay rate: at the right edge",
               with(kPlain, &OperatorParams::dr, 0), kDecayHandle, true, true},
           Row{"nor a sustain then", with(kPlain, &OperatorParams::dr, 0),
               kSustainHandle, false, false},
           Row{"a sustain", kPlain, kSustainHandle, true, false},
           Row{"a sliver of one",
               {.ar = 31, .dr = 10, .sr = 31, .rr = 7, .sl = 14},
               kSustainHandle,
               true,
               true},
           Row{"a release", kPlain, kReleaseHandle, true, false},
           Row{"one that never ends", with(kPlain, &OperatorParams::rr, 0),
               kReleaseHandle, true, true},
           Row{"no attack", with(kPlain, &OperatorParams::ar, 0), kAttackHandle,
               false, false},
           Row{"a loop's knee", kLoop, kDecayHandle, true, false},
           Row{"a loop's sustain", kLoop, kSustainHandle, true, false},
           Row{"a ramp that is all decay", with(kLoop, &OperatorParams::sl, 15),
               kDecayHandle, true, false},
           Row{"has no sustain", with(kLoop, &OperatorParams::sl, 15),
               kSustainHandle, false, false},
       }) {
    CAPTURE(row.what);
    const EnvelopeHandle handle = layout(row.op).items[row.handle];
    CHECK(handle.shown == row.shown);
    CHECK(handle.parked == row.parked);
  }
  // A loop's attack longer than its axis waits at the right edge.
  const EnvelopeCurve slow =
      build_envelope_curve(with(kLoop, &OperatorParams::ar, 4), kC4);
  const PlotArea narrow = plot_of(slow.attack_ms / 2);
  const EnvelopeHandle waiting =
      handle_layout(slow, narrow, kTouching).items[kAttackHandle];
  CHECK(waiting.parked);
  CHECK(waiting.at_ms == narrow.span_ms);
  CHECK(waiting.ms == slow.attack_ms);
}

TEST_CASE("the gap keeps the dots apart and in order") {
  Random random;
  for (int n = 0; n < 2000; ++n) {
    const OperatorParams op = random.op();
    const NotePitch pitch = random.pitch();
    CAPTURE(op);
    CAPTURE(pitch.fnum);
    CAPTURE(+pitch.block);
    const EnvelopeCurve curve = build_envelope_curve(op, pitch);
    const PlotArea plot = plot_of(curve.span_ms, 120, 60);
    const EnvelopeHandles free = handle_layout(curve, plot, kTouching);
    const EnvelopeHandles spread = handle_layout(curve, plot, kApart);
    float last_x = 0.0f;
    for (int i = 0; i < kHandleCount; ++i) {
      const EnvelopeHandle &dot = spread.items[i];
      // Only the dots move, and only along the axis.
      CHECK(dot.shown == free.items[i].shown);
      CHECK(dot.ms == free.items[i].ms);
      CHECK(dot.at_ms == free.items[i].at_ms);
      CHECK(dot.pos.y == free.items[i].pos.y);
      if (!dot.shown) {
        continue;
      }
      CHECK(dot.pos.x >= plot.min.x + 2.99f);
      CHECK(dot.pos.x <= plot.max.x - 2.99f);
      for (int j = 0; j < i; ++j) {
        const EnvelopeHandle &other = spread.items[j];
        if (other.shown) {
          CHECK(std::hypot(dot.pos.x - other.pos.x, dot.pos.y - other.pos.y) >=
                7.99f);
        }
      }
      if (i != kReleaseHandle) {
        CHECK(dot.pos.x >= last_x);
        last_x = dot.pos.x;
      }
    }
  }
}

TEST_CASE("the pointer takes the handle it is nearest") {
  EnvelopeHandles handles{plot_of(1000), kTouching, {}};
  handles.items[kAttackHandle] = {.shown = true, .pos = {20, 50}};
  handles.items[kDecayHandle] = {.shown = true, .pos = {26, 50}};
  handles.items[kReleaseHandle] = {.shown = false, .pos = {100, 50}};
  CHECK(nearest_handle(handles, {21, 50}) == kAttackHandle);
  CHECK(nearest_handle(handles, {25, 52}) == kDecayHandle);
  CHECK(nearest_handle(handles, {26, 56}) == kDecayHandle);
  CHECK(nearest_handle(handles, {26, 57}) == kHandleCount);
  CHECK(nearest_handle(handles, {100, 50}) == kHandleCount);
}

TEST_CASE("the numbers a host passes on are fixed") {
  CHECK(kAttackHandle == 0);
  CHECK(kDecayHandle == 1);
  CHECK(kSustainHandle == 2);
  CHECK(kReleaseHandle == 3);
  CHECK(static_cast<int>(HandleField::AttackRate) == 0);
  CHECK(static_cast<int>(HandleField::DecayRate) == 1);
  CHECK(static_cast<int>(HandleField::SustainLevel) == 2);
  CHECK(static_cast<int>(HandleField::SustainRate) == 3);
  CHECK(static_cast<int>(HandleField::ReleaseRate) == 4);
  CHECK(static_cast<int>(HandleField::TotalLevel) == 5);
}

TEST_CASE(
    "a drag writes the registers its handle names, and only when it moves") {
  for (const OperatorParams &op : {kPlain, kLoop}) {
    const EnvelopeHandles handles = layout(op);
    for (const HandleIndex index :
         {kAttackHandle, kDecayHandle, kSustainHandle, kReleaseHandle}) {
      const HandleGrab grab = grab_handle(handles, index);
      const HandleFields fields = handle_fields(index);
      const bool line = index == kSustainHandle || index == kReleaseHandle;
      CHECK(drag_handle(grab, op, kC4, {0, 0}).count == 0);
      const HandleEdit across = drag_handle(grab, op, kC4, {9, 0});
      const HandleEdit down = drag_handle(grab, op, kC4, {0, 9});
      CHECK(across.count == 1);
      CHECK(down.count == 1);
      CHECK(written(across, fields.across ? *fields.across : *fields.down)
                .has_value());
      CHECK(written(down, fields.down ? *fields.down : *fields.across)
                .has_value());
      CHECK(drag_handle(grab, op, kC4, {9, 9}).count == (line ? 1 : 2));
    }
    CHECK(drag_handle(grab_handle(handles, kHandleCount), op, kC4, {9, 9})
              .count == 0);
    CHECK(drag_handle({}, op, kC4, {9, 9}).count == 0);
  }
  CHECK_FALSE(handle_fields(kHandleCount).across.has_value());
}

TEST_CASE("a drag to the dot of another value asks for that value") {
  struct Row {
    HandleIndex handle;
    HandleField field;
    uint8_t OperatorParams::*reg;
    int value;
  };
  for (int ssg = 7; ssg < 16; ++ssg) {
    // From AR 31 an alternating mode turns over at the key-on.
    const OperatorParams op{.ar = 22,
                            .dr = 14,
                            .sr = 8,
                            .rr = 7,
                            .sl = 5,
                            .tl = 10,
                            .ssg = static_cast<uint8_t>(ssg == 7 ? 0 : ssg)};
    const EnvelopeCurve curve = build_envelope_curve(op, kC4);
    const PlotArea plot = plot_of(curve.span_ms * 2, 200000, 100000);
    const EnvelopeHandles from = handle_layout(curve, plot, kTouching);
    for (const Row &row : {
             Row{kAttackHandle, HandleField::AttackRate, &OperatorParams::ar,
                 20},
             Row{kAttackHandle, HandleField::TotalLevel, &OperatorParams::tl,
                 20},
             Row{kDecayHandle, HandleField::DecayRate, &OperatorParams::dr, 12},
             Row{kDecayHandle, HandleField::SustainLevel, &OperatorParams::sl,
                 7},
             Row{kReleaseHandle, HandleField::ReleaseRate, &OperatorParams::rr,
                 9},
             Row{kSustainHandle, HandleField::SustainRate, &OperatorParams::sr,
                 6},
         }) {
      const OperatorParams target = with(op, row.reg, row.value);
      CAPTURE(target);
      const EnvelopeCurve aim = build_envelope_curve(target, kC4);
      const EnvelopeHandle &dot = from.items[row.handle];
      Point moved;
      if (row.handle == kSustainHandle) {
        // The line turns about its start: its level under the dot.
        moved.y = plot.y_of(curve_out_at_ms(aim.held, dot.at_ms)) -
                  plot.y_of(dot.out);
      } else {
        const EnvelopeHandle to =
            handle_layout(aim, plot, kTouching).items[row.handle];
        moved = {to.pos.x - dot.pos.x, to.pos.y - dot.pos.y};
      }
      CHECK(written(drag_handle(grab_handle(from, row.handle), op, kC4, moved),
                    row.field) == row.value);
    }
  }
}

TEST_CASE("a knee dragged both ways gets its rate to its new level") {
  const OperatorParams op{.ar = 31, .dr = 14, .sr = 8, .rr = 7, .sl = 3};
  const OperatorParams target =
      with(with(op, &OperatorParams::dr, 12), &OperatorParams::sl, 9);
  const EnvelopeCurve curve = build_envelope_curve(op, kC4);
  const PlotArea plot = plot_of(curve.span_ms * 2, 200000, 100000);
  const EnvelopeHandles from = handle_layout(curve, plot, kTouching);
  const EnvelopeHandles to =
      handle_layout(build_envelope_curve(target, kC4), plot, kTouching);
  const Point a = from.items[kDecayHandle].pos;
  const Point b = to.items[kDecayHandle].pos;
  const HandleEdit edit = drag_handle(grab_handle(from, kDecayHandle), op, kC4,
                                      {b.x - a.x, b.y - a.y});
  CHECK(written(edit, HandleField::SustainLevel) == 9);
  CHECK(written(edit, HandleField::DecayRate) == 12);
}

TEST_CASE("where TL has the line at the floor, a drag still means the phase") {
  // The output is at the floor some way before the attenuation is at its end.
  const OperatorParams op{
      .ar = 31, .dr = 14, .sr = 8, .rr = 7, .sl = 12, .tl = 90};
  const EnvelopeCurve curve = build_envelope_curve(op, kC4);
  const PlotArea plot = plot_of(curve.span_ms * 4, 200000, 100000);
  const EnvelopeHandles from = handle_layout(curve, plot, kTouching);
  const auto across = [&](HandleIndex index, uint8_t OperatorParams::*reg,
                          int value) {
    const EnvelopeCurve aim = build_envelope_curve(with(op, reg, value), kC4);
    const EnvelopeHandles to = handle_layout(aim, plot, kTouching);
    const float x = to.items[index].pos.x - from.items[index].pos.x;
    return drag_handle(grab_handle(from, index), op, kC4, {x, 0});
  };
  CHECK(from.items[kDecayHandle].ms_per_drawn > 1.2);
  CHECK(from.items[kReleaseHandle].ms_per_drawn > 1.2);
  for (const int value : {10, 12, 16, 18}) {
    CHECK(written(across(kDecayHandle, &OperatorParams::dr, value),
                  HandleField::DecayRate) == value);
  }
  for (const int value : {5, 6, 9, 11}) {
    CHECK(written(across(kReleaseHandle, &OperatorParams::rr, value),
                  HandleField::ReleaseRate) == value);
  }
  // Half as steep is twice as long: one step of RR.
  const float half =
      (plot.y_of(tl_attenuation(op)) - plot.y_of(kFullScale)) / 2;
  CHECK(written(
            drag_handle(grab_handle(from, kReleaseHandle), op, kC4, {0, half}),
            HandleField::ReleaseRate) == 6);
}

TEST_CASE("a drag asks for more the further it goes") {
  for (const OperatorParams &op :
       {OperatorParams{
            .ar = 14, .dr = 12, .sr = 10, .rr = 7, .sl = 4, .tl = 20},
        kLoop}) {
    CAPTURE(op);
    const EnvelopeHandles handles = layout(op);
    const auto run = [&](HandleIndex handle, HandleField field, Point direction,
                         int sign) {
      std::optional<int> last;
      for (float px = 1; px < 600; px += 7) {
        const auto value =
            written(drag_handle(grab_handle(handles, handle), op, kC4,
                                {direction.x * px, direction.y * px}),
                    field);
        REQUIRE(value.has_value());
        if (last) {
          CHECK((*value - *last) * sign >= 0);
        }
        last = value;
      }
      return *last;
    };
    CHECK(run(kAttackHandle, HandleField::AttackRate, {1, 0}, -1) < 12);
    CHECK(run(kAttackHandle, HandleField::AttackRate, {-1, 0}, 1) == 31);
    CHECK(run(kAttackHandle, HandleField::TotalLevel, {0, 1}, 1) == 127);
    CHECK(run(kAttackHandle, HandleField::TotalLevel, {0, -1}, -1) == 0);
    CHECK(run(kDecayHandle, HandleField::DecayRate, {1, 0}, -1) < 12);
    CHECK(run(kDecayHandle, HandleField::SustainLevel, {0, 1}, 1) == 15);
    CHECK(run(kSustainHandle, HandleField::SustainRate, {0, -1}, -1) == 0);
    CHECK(run(kReleaseHandle, HandleField::ReleaseRate, {-1, 0}, 1) > 12);
    CHECK(run(kReleaseHandle, HandleField::ReleaseRate, {0, -1}, -1) == 0);
  }
}

TEST_CASE("a line pulled past its start is as steep as it gets") {
  for (const OperatorParams &op : {kPlain, kLoop}) {
    const EnvelopeHandles handles = layout(op);
    for (const HandleIndex index : {kSustainHandle, kReleaseHandle}) {
      const EnvelopeHandle &line = handles.items[index];
      const double to_start =
          (line.anchor_ms - line.at_ms) / handles.plot.ms_per_px();
      const auto pulled = [&](double px) {
        const Point moved{static_cast<float>(px), 5};
        const HandleEdit edit =
            drag_handle(grab_handle(handles, index), op, kC4, moved);
        return edit.writes[0].value;
      };
      CHECK(pulled(to_start - 500.0) == pulled(to_start + 1.0));
    }
  }
}

TEST_CASE(
    "a knee pulled onto the peak stops the decay, but keeps a loop running") {
  const auto pulled = [](const OperatorParams &op) {
    return drag_handle(grab_handle(layout(op), kDecayHandle), op, kC4,
                       {-3, -500});
  };
  const HandleEdit plain = pulled(kPlain);
  CHECK(written(plain, HandleField::SustainLevel) == 1);
  CHECK(written(plain, HandleField::DecayRate) == 0);
  const HandleEdit loop = pulled(kLoop);
  CHECK(written(loop, HandleField::SustainLevel) == 0);
  CHECK(written(loop, HandleField::DecayRate).value_or(0) > 0);
}

TEST_CASE("every rate can be reached, by the length of its phase") {
  using Solver = int (*)(OperatorParams, NotePitch, double);
  struct Row {
    Solver solve;
    uint8_t OperatorParams::*reg;
    int first, last;
    EgPhase phase;
  };
  for (const Row &row :
       {Row{&eg::solve_attack_rate, &OperatorParams::ar, 1, 31,
            EgPhase::Attack},
        Row{&eg::solve_decay_rate, &OperatorParams::dr, 1, 31, EgPhase::Decay},
        Row{&eg::solve_release_rate, &OperatorParams::rr, 0, 15,
            EgPhase::Release}}) {
    for (const NotePitch pitch : {kC1, kC4, kC7}) {
      for (const uint8_t ssg : {uint8_t{0}, uint8_t{8}}) {
        const OperatorParams op{
            .ar = 31, .dr = 10, .sl = 6, .ks = 2, .ssg = ssg};
        const auto length = [&](int value) {
          const OperatorParams at = with(op, row.reg, value);
          const int rate = eg::phase_rate(at, pitch, row.phase);
          return row.phase == EgPhase::Attack ? eg::attack_ms(rate)
                 : row.phase == EgPhase::Decay
                     ? eg::climb_ms(rate, 0, 192, ssg != 0)
                     : eg::climb_ms(rate, 0, phase_end_attenuation(op),
                                    ssg != 0);
        };
        for (int value = row.first; value <= row.last; ++value) {
          const int solved = row.solve(op, pitch, length(value));
          CHECK(length(solved) == length(value));
          // An attack of no length has no slower one to prefer.
          CHECK((length(value) == 0.0 || solved <= value));
        }
        CHECK(row.solve(op, pitch, 1e12) == row.first);
        CHECK(length(row.solve(op, pitch, 1e-9)) == length(row.last));
        for (const double none : {0.0, -1.0, std::nan("")}) {
          CHECK(length(row.solve(op, pitch, none)) == length(row.last));
        }
      }
    }
  }
}

TEST_CASE("the levels a drag can ask for") {
  CHECK(eg::solve_total_level(0) == 0);
  CHECK(eg::solve_total_level(8 * 20 + 3.9) == 20);
  CHECK(eg::solve_total_level(8 * 20 + 4.1) == 21);
  CHECK(eg::solve_total_level(-50) == 0);
  CHECK(eg::solve_total_level(5000) == 127);
  for (const int tl : {0, 13}) {
    const OperatorParams op = with(kPlain, &OperatorParams::tl, tl);
    for (int sl = 0; sl < 16; ++sl) {
      const double out = sustain_attenuation(sl) + tl_attenuation(op);
      CHECK(eg::solve_sustain_level(op, out, false) == sl);
      if (sl < 15) {
        CHECK(eg::solve_sustain_level(op, out + 15, false) == sl);
      }
    }
  }
}
