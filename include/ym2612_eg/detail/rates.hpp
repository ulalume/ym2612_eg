#pragma once

// How fast an envelope phase moves: its effective rate, and the increment that
// rate takes at each value of the chip's envelope counter.

#include "../operator.hpp"

#include <algorithm>
#include <cstdint>

namespace ym2612_eg {

enum class EgPhase : uint8_t { Attack, Decay, Sustain, Release };

namespace detail {

/// The effective rate, 0..63, `op` runs `phase` at. A register value of 0 is a
/// rate that never moves, whatever the key scale.
inline int phase_rate(const OperatorParams &op, NotePitch pitch,
                      EgPhase phase) {
  const int registers[] = {op.ar & 31, op.dr & 31, op.sr & 31,
                           2 * (op.rr & 15) + 1};
  const int r = registers[static_cast<int>(phase)];
  return r == 0 ? 0 : std::min(2 * r + key_scale_value(op, pitch), 63);
}

/// An attack at this rate or above is instant.
inline constexpr int kInstantAttackRate = 62;

/// A rate below 48 moves on every (1 << rate_shift)th tick, by the next of the
/// eight increments in its row; a faster one moves on every tick.
inline constexpr int rate_shift(int rate) {
  return std::max(11 - (rate >> 2), 0);
}

struct IncrementTable {
  uint8_t rows[64][8] = {};

  constexpr IncrementTable() {
    constexpr uint8_t kSlow[4][8] = {{0, 1, 0, 1, 0, 1, 0, 1},
                                     {0, 1, 0, 1, 1, 1, 0, 1},
                                     {0, 1, 1, 1, 0, 1, 1, 1},
                                     {0, 1, 1, 1, 1, 1, 1, 1}};
    // From rate 48, whether a step is twice the 1, 2, 4 or 8 of its four rates.
    constexpr uint8_t kDoubled[4][4] = {
        {0, 0, 0, 0}, {1, 0, 0, 0}, {1, 0, 1, 0}, {1, 1, 1, 0}};
    for (int rate = 2; rate < 64; ++rate) {
      for (int i = 0; i < 8; ++i) {
        // Below rate 8 the 12-bit counter reaches only the start of a row.
        rows[rate][i] =
            rate < 8 ? kSlow[rate < 6 ? 0 : 2][i]
            : rate < 48
                ? kSlow[rate & 3][i]
                : static_cast<uint8_t>(std::min(
                      1 << ((rate - 48) / 4 + kDoubled[rate & 3][i & 3]), 8));
      }
    }
  }
};
inline constexpr IncrementTable kIncrements;

/// What `rate` adds on the tick that leaves the counter at `counter`.
inline constexpr int increment_at(int rate, int counter) {
  const int shift = rate_shift(rate);
  const bool moves = (counter & ((1 << shift) - 1)) == 0;
  return moves ? kIncrements.rows[rate][(counter >> shift) & 7] : 0;
}

/// What an attack adds to `att` where its rate's increment is `increment`.
inline constexpr int attack_step(int att, int increment) {
  return (~att * increment) >> 4;
}

} // namespace detail
} // namespace ym2612_eg
