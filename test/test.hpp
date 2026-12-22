#pragma once

#include <doctest/doctest.h>
#include <ym2612_eg/ym2612_eg.hpp>

#include <algorithm>
#include <cstdint>
#include <ostream>

namespace ym2612_eg {

inline std::ostream &operator<<(std::ostream &out, const OperatorParams &op) {
  return out << "AR" << +op.ar << " DR" << +op.dr << " SR" << +op.sr << " RR"
             << +op.rr << " SL" << +op.sl << " TL" << +op.tl << " KS" << +op.ks
             << " SSG" << +op.ssg;
}

} // namespace ym2612_eg

namespace test {

using namespace ym2612_eg;
using namespace ym2612_eg::graph;
namespace eg = ym2612_eg::graph::detail;

inline const NotePitch kC1 = NotePitch::from_midi(24);
inline const NotePitch kC4 = NotePitch::from_midi(60);
inline const NotePitch kC7 = NotePitch::from_midi(96);

/// An ordinary patch every phase of which is seen.
inline constexpr OperatorParams kPlain{
    .ar = 31, .dr = 10, .sr = 5, .rr = 7, .sl = 2};
/// A loop of a few turns a second.
inline constexpr OperatorParams kLoop{
    .ar = 31, .dr = 20, .sr = 14, .rr = 7, .sl = 4, .ssg = 8};

inline OperatorParams with(OperatorParams op, uint8_t OperatorParams::*field,
                           int value) {
  op.*field = static_cast<uint8_t>(value);
  return op;
}

/// Whether `level` is on the drawn line within three samples of `ms`, give or
/// take the step it is met in.
inline bool on_line(const Trace &trace, double ms, double level) {
  constexpr double kNearMs = 3000.0 / kSampleRateHz;
  constexpr double kStep = 34.0;
  double low = kFullScale;
  double high = 0.0;
  for (const double at : {ms - kNearMs, ms, ms + kNearMs}) {
    const double out = curve_out_at_ms(trace, at);
    low = std::min(low, out);
    high = std::max(high, out);
  }
  return level >= low - kStep && level <= high + kStep;
}

/// The same patches on every machine.
class Random {
public:
  int in(int lo, int hi) {
    state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
    return lo + static_cast<int>((state_ >> 33) %
                                 static_cast<uint64_t>(hi - lo + 1));
  }
  /// Any registers; half of the patches have SSG-EG on.
  OperatorParams op() {
    OperatorParams op;
    op.ar = static_cast<uint8_t>(in(0, 1) ? in(1, 31) : 31);
    op.dr = static_cast<uint8_t>(in(0, 31));
    op.sr = static_cast<uint8_t>(in(0, 31));
    op.rr = static_cast<uint8_t>(in(0, 15));
    op.sl = static_cast<uint8_t>(in(0, 15));
    op.tl = static_cast<uint8_t>(in(0, 1) ? in(0, 127) : 0);
    op.ks = static_cast<uint8_t>(in(0, 3));
    op.ssg = static_cast<uint8_t>(in(0, 1) ? in(8, 15) : 0);
    return op;
  }
  NotePitch pitch() { return NotePitch::from_midi(in(12, 119)); }

private:
  uint64_t state_ = 1;
};

} // namespace test
