#pragma once

// One operator's envelope registers, the note that scales them, and the levels
// and clocks they are measured in.

#include <algorithm>
#include <cstdint>

namespace ym2612_eg {

/// The NTSC Mega Drive's chip: an output sample every 144 clocks, an envelope
/// tick every third sample.
inline constexpr double kClockHz = 53693175.0 / 7.0;
inline constexpr int kSamplesPerTick = 3;
inline constexpr double kSampleRateHz = kClockHz / 144;
inline constexpr double kTickRateHz = kClockHz / (144 * kSamplesPerTick);

/// Attenuation: ten bits, 20*log10(2)/64 dB a unit, 0 at full volume.
inline constexpr int kMaxAttenuation = 0x3FF;
/// The sample after a decay or a release gets here, the output is cut.
inline constexpr int kCutAttenuation = 0x3F0;
/// The output is exactly 0 from here on.
inline constexpr int kSilenceAttenuation = 0x340;
/// Where an SSG-EG ramp folds, and where its release is cut.
inline constexpr int kSsgFoldAttenuation = 0x200;

/// Register values, unpacked.
struct OperatorParams {
  uint8_t ar = 0;  // attack rate, 0..31
  uint8_t dr = 0;  // decay rate, 0..31
  uint8_t sr = 0;  // sustain rate, 0..31
  uint8_t rr = 0;  // release rate, 0..15
  uint8_t sl = 0;  // sustain level, 0..15
  uint8_t tl = 0;  // total level, 0..127
  uint8_t ks = 0;  // key scale, 0..3
  uint8_t ssg = 0; // bit 3 SSG-EG on, bit 2 attack, bit 1 alternate, bit 0 hold

  bool operator==(const OperatorParams &) const = default;
};

struct NotePitch {
  uint16_t fnum = 0; // 11 bits
  uint8_t block = 0; // 0..7

  bool operator==(const NotePitch &) const = default;

  /// MIDI 60 is middle C: block 4, F-number 644.
  static NotePitch from_midi(int midi_note) {
    constexpr uint16_t kFnum[12] = {644, 682, 723,  766,  811,  859,
                                    910, 965, 1022, 1083, 1147, 1215};
    const int note = std::clamp(midi_note, 0, 127);
    return {kFnum[note % 12],
            static_cast<uint8_t>(std::clamp(note / 12 - 1, 0, 7))};
  }
};

/// The one number a note reaches an envelope through: notes that share it have
/// the same envelope.
inline int key_scale_value(const OperatorParams &op, NotePitch pitch) {
  const int f11 = (pitch.fnum >> 10) & 1;
  // The key code's low bit, by the top four bits of the F-number.
  const int low = (0xFE80 >> ((pitch.fnum >> 7) & 15)) & 1;
  const int keycode = (pitch.block & 7) << 2 | f11 << 1 | low;
  return keycode >> (3 - (op.ks & 3));
}

inline bool ssg_enabled(const OperatorParams &op) { return (op.ssg & 8) != 0; }

/// SSG-EG starts another ramp at the fold instead of holding there.
inline bool ssg_loops(const OperatorParams &op) { return (op.ssg & 9) == 8; }

/// A loop that alternates turns over at every fold, so its period is two ramps.
inline int ssg_ramps_per_period(const OperatorParams &op) {
  return (op.ssg & 2) != 0 ? 2 : 1;
}

/// Where a decay, a sustain or a release ends.
inline int phase_end_attenuation(const OperatorParams &op) {
  return ssg_enabled(op) ? kSsgFoldAttenuation : kCutAttenuation;
}

/// Where the decay ends and the sustain begins. SL 15 is 0x3E0, not 0x1E0.
inline constexpr int sustain_attenuation(int sl) {
  return ((sl & 15) == 15 ? 31 : sl & 15) << 5;
}

inline int tl_attenuation(const OperatorParams &op) {
  return (op.tl & 0x7F) << 3;
}

} // namespace ym2612_eg
