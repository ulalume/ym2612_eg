# ym2612_eg

Sample-accurate YM2612 (OPN2) envelope generator for drawing envelopes.
Header-only C++20, no dependencies. Not an audio emulator.

## Usage

```cpp
#include <ym2612_eg/ym2612_eg.hpp>
using namespace ym2612_eg;
using namespace ym2612_eg::graph;

const OperatorParams op{.ar = 31, .dr = 10, .sr = 5, .rr = 7, .sl = 2};
const EnvelopeCurve curve = build_envelope_curve(op, NotePitch::from_midi(60));

std::vector<TraceVertex> path; // ms across, attenuation down
build_trace_path(path, curve.held, curve.held_tail_slope, curve.span_ms);

const VoiceCursor cursor =
    cursor_for_voice(curve, since_key_on_ms, since_key_off_ms, curve.span_ms);
```

## CMake

```cmake
include(FetchContent)
FetchContent_Declare(ym2612_eg
  GIT_REPOSITORY https://github.com/ulalume/ym2612_eg.git
  GIT_TAG v0.10.0)
FetchContent_MakeAvailable(ym2612_eg)
target_link_libraries(your_target PRIVATE ym2612_eg)
```

Tests: `cmake -B build -DYM2612_EG_BUILD_TESTS=ON && cmake --build build && ctest --test-dir build`

## License

MIT. `tools/golden_gen` links Nuked-OPN2 (LGPL 2.1); it is a development tool
built only with `YM2612_EG_BUILD_GOLDEN_GEN=ON`, and no part of it is in the library.
