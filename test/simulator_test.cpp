// What the recordings of golden_test.cpp do not reach: the register arithmetic,
// crossing stretches of samples at once, and the events.

#include "test.hpp"

using namespace test;

TEST_CASE("a MIDI note is its F-number and block") {
  CHECK(NotePitch::from_midi(60) == NotePitch{644, 4});
  CHECK(NotePitch::from_midi(69) == NotePitch{1083, 4});
  CHECK(NotePitch::from_midi(12) == NotePitch{644, 0});
  CHECK(NotePitch::from_midi(107) == NotePitch{1215, 7});
  // Past the last block and the ends of the range.
  CHECK(NotePitch::from_midi(0) == NotePitch{644, 0});
  CHECK(NotePitch::from_midi(-5) == NotePitch::from_midi(0));
  CHECK(NotePitch::from_midi(200) == NotePitch{965, 7});
}

TEST_CASE("the key scale value is the key code shifted by KS") {
  struct Row {
    NotePitch pitch;
    int by_ks[4];
  };
  for (const Row &row :
       {Row{{644, 4}, {2, 4, 8, 16}}, Row{{1083, 4}, {2, 4, 9, 18}},
        Row{{0, 0}, {0, 0, 0, 0}}, Row{{2047, 7}, {3, 7, 15, 31}},
        Row{{0x380, 7}, {3, 7, 14, 29}}}) {
    for (int ks = 0; ks < 4; ++ks) {
      CHECK(key_scale_value(with(kPlain, &OperatorParams::ks, ks), row.pitch) ==
            row.by_ks[ks]);
    }
  }
}

TEST_CASE("the sustain level is in steps of 32, but the last") {
  CHECK(sustain_attenuation(0) == 0);
  CHECK(sustain_attenuation(1) == 32);
  CHECK(sustain_attenuation(14) == 448);
  CHECK(sustain_attenuation(15) == 0x3E0);
}

TEST_CASE("a rate of 0 stays 0 whatever the key scale, and none passes 63") {
  const OperatorParams op{.ar = 0, .dr = 1, .sr = 31, .rr = 0, .ks = 3};
  CHECK(eg::phase_rate(op, kC7, EgPhase::Attack) == 0);
  CHECK(eg::phase_rate(op, kC7, EgPhase::Decay) ==
        2 + key_scale_value(op, kC7));
  CHECK(eg::phase_rate(op, kC7, EgPhase::Sustain) == 63);
  CHECK(eg::phase_rate(op, kC7, EgPhase::Release) ==
        2 + key_scale_value(op, kC7));
}

TEST_CASE("crossing a stretch of samples is stepping through it") {
  Random random;
  for (int n = 0; n < 400; ++n) {
    const OperatorParams op = random.op();
    CAPTURE(op);
    EgSimulator walked(op, random.pitch());
    walked.reset(random.in(0, 0xFFF),
                 random.in(0, 1) ? kMaxAttenuation : random.in(0, 0x3FF));
    EgSimulator crossed = walked;
    bool down = false;
    for (int section = 0; section < 8; ++section) {
      if (random.in(0, 2) != 0) {
        down = !down;
        down ? walked.key_on() : walked.key_off();
        down ? crossed.key_on() : crossed.key_off();
      }
      int left = random.in(1, 4000);
      bool same = true;
      while (left > 0) {
        const auto ahead = crossed.repeat();
        const int samples = static_cast<int>(std::min<uint32_t>(
            ahead.samples, static_cast<uint32_t>(random.in(1, left))));
        const int first = crossed.output();
        for (int i = 0; i < samples; ++i) {
          walked.step();
          same = same && walked.events() == 0 &&
                 (ahead.alternates || walked.output() == first);
        }
        crossed.skip(static_cast<uint32_t>(samples));
        if (samples == 0) {
          walked.step();
          crossed.step();
          same = same && walked.events() == crossed.events();
        }
        left -= std::max(samples, 1);
        same = same && walked.output() == crossed.output() &&
               walked.attenuation() == crossed.attenuation() &&
               walked.phase() == crossed.phase() &&
               walked.ssg_inverted() == crossed.ssg_inverted();
      }
      REQUIRE(same);
    }
  }
}

TEST_CASE("an envelope is at rest where only a key write moves it") {
  const auto rests = [](OperatorParams op, int samples) {
    EgSimulator sim(op, kC4);
    sim.key_on();
    for (int i = 0; i < samples; ++i) {
      sim.step();
    }
    return sim.repeat().at_rest();
  };
  constexpr int kSecond = 53267;
  CHECK(rests(with(kPlain, &OperatorParams::sr, 0), kSecond));
  CHECK_FALSE(rests(kPlain, kSecond));
  CHECK(rests(with(kPlain, &OperatorParams::ar, 0), 10));
  for (int ssg = 8; ssg < 16; ++ssg) {
    CAPTURE(ssg);
    CHECK(rests(with(kLoop, &OperatorParams::ssg, ssg), kSecond) ==
          ((ssg & 1) != 0));
  }
  CHECK(EgSimulator(kPlain, kC4).repeat().at_rest());
}

TEST_CASE("a loop folds once a ramp, also out of a slow attack") {
  for (const int ssg : {8, 10, 12, 14}) {
    for (const int ar : {10, 31}) {
      CAPTURE(ssg);
      CAPTURE(ar);
      EgSimulator sim(
          with(with(kLoop, &OperatorParams::ssg, ssg), &OperatorParams::ar, ar),
          kC4);
      sim.key_on();
      int folds = 0;
      int attacks = 0;
      for (int i = 0; i < 200000; ++i) {
        sim.step();
        folds += (sim.events() & kFolded) != 0;
        attacks += (sim.events() & kAttackEnded) != 0;
      }
      CHECK(attacks > 3);
      // One more where the key goes down above the fold.
      CHECK(std::abs(folds - attacks) <= 1);
    }
  }
}
