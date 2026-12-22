#pragma once

// One operator's envelope generator and SSG-EG, a sample at a time.

#include "rates.hpp"

#include <algorithm>
#include <cstdint>

namespace ym2612_eg {

/// What a sample did while the key was held, as bits.
enum EgEvent : uint32_t {
  kAttackEnded = 1u << 0,
  kDecayEnded = 1u << 1,
  kFolded = 1u << 2, ///< an SSG-EG loop started another ramp
};

class EgSimulator {
public:
  EgSimulator(const OperatorParams &op, NotePitch pitch)
      : ssg_(ssg_enabled(op)), attack_bit_((op.ssg & 4) != 0),
        alternate_((op.ssg & 2) != 0), hold_((op.ssg & 1) != 0),
        tl_(tl_attenuation(op)), sustain_(sustain_attenuation(op.sl)) {
    for (int i = 0; i < 4; ++i) {
      rate_[i] = detail::phase_rate(op, pitch, static_cast<EgPhase>(i));
    }
  }

  /// Back to a silent operator. `counter` is the value of the envelope counter,
  /// which the chip shares between its operators and no key-on resets.
  void reset(int counter = 0, int attenuation = kMaxAttenuation) {
    state_ = State{};
    state_.att = std::min(attenuation, kMaxAttenuation);
    counter_ = counter & 0xFFF;
    to_tick_ = 0;
    events_ = 0;
  }

  /// A key write acts on the next step().
  void key_on() { state_.key = true; }
  void key_off() { state_.key = false; }

  /// Advances one output sample.
  void step() {
    int increment = 0;
    if (to_tick_ == 0) {
      counter_ = counter_ >= 0xFFF ? 1 : counter_ + 1; // never 0
      increment = detail::increment_at(rate(), counter_);
      to_tick_ = kSamplesPerTick;
    }
    --to_tick_;
    events_ = advance(state_, increment);
  }

  int attenuation() const { return state_.att; }

  /// The attenuation heard: turned over by SSG-EG, TL added, clamped.
  int output() const {
    const bool inverted = state_.key_seen && ssg_inverted();
    const int att =
        inverted ? (kSsgFoldAttenuation - state_.att) & 0x3FF : state_.att;
    return std::min(att + tl_, kMaxAttenuation);
  }

  EgPhase phase() const { return state_.phase; }
  bool ssg_inverted() const { return ssg_ && attack_bit_ != state_.inverted; }

  /// The EgEvent bits of the last step().
  uint32_t events() const { return events_; }

  /// A stretch of samples ahead over which nothing new happens.
  struct Repeat {
    static constexpr uint32_t kForever = 1u << 30;
    uint32_t samples = 0;    ///< kForever if only a key write ends it
    bool alternates = false; ///< the output turns over on each of them

    bool at_rest() const { return samples == kForever && !alternates; }
  };

  Repeat repeat() const {
    // The level only moves by increments, so a state that comes back without
    // one comes back until the next.
    State next = state_;
    advance(next, 0);
    Repeat out;
    if (next != state_) {
      advance(next, 0);
      if (next != state_) {
        return out;
      }
      out.alternates = true;
    }
    State moved = state_;
    advance(moved, 8);
    const bool frozen = !out.alternates && moved == state_;
    out.samples =
        frozen || rate() < 2
            ? Repeat::kForever
            : static_cast<uint32_t>(to_tick_ + (ticks_to_increment() - 1) *
                                                   kSamplesPerTick);
    return out;
  }

  /// step() `samples` times, for at most repeat().samples.
  void skip(uint32_t samples) {
    if (samples % 2 != 0) {
      advance(state_, 0);
    }
    events_ = 0;
    const int past_tick = static_cast<int>(samples) - to_tick_;
    if (past_tick <= 0) {
      to_tick_ -= static_cast<int>(samples);
      return;
    }
    const int ticks = (past_tick + kSamplesPerTick - 1) / kSamplesPerTick;
    counter_ = (counter_ + 0xFFE + ticks) % 0xFFF + 1;
    to_tick_ = ticks * kSamplesPerTick - past_tick;
  }

private:
  struct State {
    int att = kMaxAttenuation;
    EgPhase phase = EgPhase::Release;
    bool key = false;
    bool key_seen = false; ///< `key` as the last sample left it
    bool inverted = false;

    bool operator==(const State &) const = default;
  };

  int rate() const { return rate_[static_cast<int>(state_.phase)]; }

  /// One sample of `s`, in which a tick adds `increment`; its events.
  uint32_t advance(State &s, int increment) const {
    uint32_t events = 0;
    const bool pressed = s.key && !s.key_seen;
    const bool instant = rate_[0] >= detail::kInstantAttackRate;
    bool attacks = pressed;
    bool stays = false; // at the end of its scale, where the output is cut
    bool ended = s.att >= kCutAttenuation;
    if (ssg_) {
      // An instant attack leaves the fold on the sample its key goes down.
      const bool at_fold =
          s.att >= kSsgFoldAttenuation && !(pressed && instant);
      attacks = pressed || (at_fold && !hold_ && s.key_seen);
      stays = s.key && hold_ && attack_bit_ != alternate_;
      if (at_fold && alternate_) {
        s.inverted = hold_ || !s.inverted;
      }
      s.inverted = s.inverted && s.key_seen;
      // A key let go releases from the level heard.
      if (s.key_seen && !s.key && attack_bit_ != s.inverted) {
        s.att = (kSsgFoldAttenuation - s.att) & 0x3FF;
      }
      ended = s.att >= kSsgFoldAttenuation;
      // An attack from above the fold is there on every sample until it ends.
      if (at_fold && !hold_ && (pressed || s.phase != EgPhase::Attack)) {
        events |= kFolded;
      }
    }

    // A sample that changes the phase takes no increment.
    if (attacks || (s.phase == EgPhase::Attack && s.att != 0)) {
      if (attacks && instant) {
        s.att = 0;
      } else if (s.phase == EgPhase::Attack && s.key && !instant) {
        s.att += detail::attack_step(s.att, increment);
      }
      s.phase = EgPhase::Attack;
    } else if (s.phase == EgPhase::Attack) {
      s.phase = EgPhase::Decay;
      events |= kAttackEnded;
    } else if (ended && !stays) {
      s.att = kMaxAttenuation;
      s.phase = EgPhase::Release;
    } else if (s.phase == EgPhase::Decay && s.att >> 4 == sustain_ >> 4) {
      s.phase = EgPhase::Sustain;
      events |= kDecayEnded;
    } else if (!ended) {
      s.att += ssg_ ? 4 * increment : increment;
    }
    if (!s.key && !attacks) {
      s.phase = EgPhase::Release;
    }
    s.key_seen = s.key;
    return s.key ? events : 0;
  }

  /// Envelope ticks to the next with an increment, at a rate that has one.
  int ticks_to_increment() const {
    const int stride = 1 << detail::rate_shift(rate());
    int counter = counter_;
    int ticks = 0;
    do {
      const int step = stride - (counter & (stride - 1));
      ticks += step;
      counter = counter + step > 0xFFF ? 1 : counter + step;
    } while (detail::increment_at(rate(), counter) == 0);
    return ticks;
  }

  bool ssg_;
  bool attack_bit_;
  bool alternate_;
  bool hold_;
  int tl_;
  int sustain_;
  int rate_[4] = {}; // by EgPhase
  State state_;
  int counter_ = 0;
  int to_tick_ = 0; ///< samples until the next envelope tick
  uint32_t events_ = 0;
};

} // namespace ym2612_eg
