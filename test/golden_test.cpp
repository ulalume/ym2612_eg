// Replays golden/*.json, recorded by tools/golden_gen, sample by sample.

#include "golden_common.hpp"
#include "test.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace test;

namespace {

/// A list of [sample, value, ...] changes as a value for every sample.
std::vector<int> expand(const std::vector<int> &changes, std::size_t samples) {
  std::vector<int> values(samples, 0);
  for (std::size_t k = 0; k + 1 < changes.size(); k += 2) {
    std::fill(values.begin() + changes[k], values.end(), changes[k + 1]);
  }
  return values;
}

void replay(const nlohmann::json &recorded) {
  const auto reg = [&](const char *name) {
    return recorded.at(name).get<uint8_t>();
  };
  const auto trace = [&](const char *name) {
    return expand(recorded.at(name), recorded.at("samples"));
  };
  const OperatorParams op{reg("ar"), reg("dr"), reg("sr"), reg("rr"),
                          reg("sl"), reg("tl"), reg("ks"), reg("ssg")};
  const std::vector<int> level = trace("level");
  const std::vector<int> state = trace("state");
  const std::vector<int> gate = trace("gate");
  // `out` is left out where it is the level itself.
  const std::vector<int> output =
      recorded.contains("out") ? trace("out") : level;

  EgSimulator sim(op, {recorded.at("fnum"), recorded.at("block")});
  sim.reset(recorded.at("counter_phase"));
  for (std::size_t i = 0; i < level.size(); ++i) {
    gate[i] != 0 ? sim.key_on() : sim.key_off();
    sim.step();
    const bool heard = golden::output_comparable(op) &&
                       i + golden::kOutputLagSamples < level.size();
    if (sim.attenuation() != level[i] ||
        static_cast<int>(sim.phase()) != state[i] ||
        (heard && sim.output() != output[i])) {
      FAIL("sample " << i << ": " << sim.attenuation() << " for " << level[i]
                     << ", state " << static_cast<int>(sim.phase()) << " for "
                     << state[i] << ", output " << sim.output() << " for "
                     << output[i]);
    }
  }
}

} // namespace

TEST_CASE("the simulator is the chip, sample by sample") {
  int cases = 0;
  for (const auto &file : std::filesystem::directory_iterator(GOLDEN_DIR)) {
    if (file.path().extension() != ".json") {
      continue;
    }
    const auto recorded = nlohmann::json::parse(std::ifstream(file.path()));
    CAPTURE(file.path().filename().string());
    CHECK(recorded.at("source") ==
          std::string("Nuked-OPN2 ym3438.c @ ") + golden::kNukedCommit);
    for (const auto &one : recorded.at("cases")) {
      CAPTURE(one.at("name").get<std::string>());
      replay(one);
      ++cases;
    }
  }
  CHECK(cases == 190);
}
