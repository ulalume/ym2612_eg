// Times building a curve, and what a frame does with one that is built: six
// cursors, a path and the handles.

#include <ym2612_eg/handles.hpp>
#include <ym2612_eg/ym2612_eg.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

using namespace ym2612_eg;
using namespace ym2612_eg::graph;

namespace {

/// The fastest of `runs` calls, in microseconds.
template <typename Work> double best_us(int runs, const Work &work) {
  double best = 1e12;
  for (int i = 0; i < runs; ++i) {
    const auto start = std::chrono::steady_clock::now();
    work();
    const std::chrono::duration<double, std::micro> took =
        std::chrono::steady_clock::now() - start;
    best = std::min(best, took.count());
  }
  return best;
}

} // namespace

int main() {
  const struct {
    const char *name;
    OperatorParams op;
    double axis_ms;
  } rows[] = {
      {"plain", {31, 10, 5, 7, 2, 0, 0, 0}, 0},
      {"slow attack", {8, 10, 5, 7, 2, 0, 0, 0}, 0},
      {"loop", {31, 15, 10, 7, 4, 0, 0, 8}, 0},
      {"loop, widest axis", {31, 15, 10, 7, 4, 0, 0, 8}, kMaxSpanMs},
      {"fast loop, widest axis", {31, 28, 28, 7, 4, 0, 0, 8}, kMaxSpanMs},
      {"alternating, slow attack", {8, 20, 14, 7, 4, 0, 0, 10}, 0},
      {"the key-on decides", {31, 28, 0, 7, 4, 0, 0, 9}, 0},
  };
  const NotePitch pitch = NotePitch::from_midi(60);
  std::printf("%-26s %10s %10s %8s\n", "us", "build", "frame", "points");
  for (const auto &row : rows) {
    EnvelopeCurve curve;
    const double build = best_us(
        20, [&] { curve = build_envelope_curve(row.op, pitch, row.axis_ms); });
    std::vector<TraceVertex> path;
    double sum = 0.0;
    const double frame = best_us(200, [&] {
      for (int voice = 0; voice < 6; ++voice) {
        sum += cursor_for_voice(curve, 100.0 * voice, -1.0, curve.span_ms).ms;
      }
      build_trace_path(path, curve.held, curve.held_tail_slope, curve.span_ms);
      const PlotArea plot{{0, 0}, {400, 100}, curve.span_ms};
      sum += handle_layout(curve, plot, {}).items[0].at_ms;
    });
    std::printf("%-26s %10.1f %10.2f %8zu%s\n", row.name, build, frame,
                curve.held.points.size(), sum < 0.0 ? "!" : "");
  }
}
