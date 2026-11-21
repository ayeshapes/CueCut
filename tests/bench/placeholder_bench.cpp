#include <benchmark/benchmark.h>

#include <cstdint>

#include "cuecut/engine/logger.hpp"
#include "cuecut/engine/scene_end.hpp"

// PLACEHOLDER (M0-10): proves the bench target builds, links the engine and runs.
// Replace with real benchmarks (see docs/specs/benchmarks.md).
static void BM_SceneEndMinute(benchmark::State& state) {
    constexpr std::int32_t kStartMinute = 480;
    constexpr std::int32_t kDurationMinutes = 90;
    for (auto _ : state) {
        auto result = cuecut::engine::scene_end_minute(kStartMinute, kDurationMinutes,
                                                       cuecut::engine::null_logger());
        benchmark::DoNotOptimize(result);
    }
}
BENCHMARK(BM_SceneEndMinute);
