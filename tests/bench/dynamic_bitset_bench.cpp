#include <benchmark/benchmark.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include "cuecut/engine/dynamic_bitset.hpp"

// DynamicBitset against std::vector<bool> for AND and popcount (M1-10).
// 366 bits is a year of days; 10000 bits is the large case. Inputs are random
// with a fixed seed (ADR 0004); about half the bits are set.
namespace {

using cuecut::engine::DynamicBitset;

constexpr std::uint64_t kSeed = 42;

std::vector<bool> random_bools(std::size_t size, std::uint64_t seed) {
    std::mt19937_64 engine(seed);
    std::vector<bool> out(size);
    for (std::size_t i = 0; i < size; ++i) {
        out[i] = (engine() & 1U) != 0;
    }
    return out;
}

DynamicBitset to_bitset(const std::vector<bool>& bools) {
    DynamicBitset bits(bools.size());
    for (std::size_t i = 0; i < bools.size(); ++i) {
        if (bools[i]) {
            bits.set(i);
        }
    }
    return bits;
}

}  // namespace

// AND: `a &= b`. vector<bool> has no bulk AND, so it is the element loop a caller would write.
static void BM_DynamicBitset_And(benchmark::State& state) {
    const auto size = static_cast<std::size_t>(state.range(0));
    DynamicBitset a = to_bitset(random_bools(size, kSeed));
    const DynamicBitset b = to_bitset(random_bools(size, kSeed + 1));
    for (auto _ : state) {
        a &= b;
        benchmark::DoNotOptimize(a);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_DynamicBitset_And)->Arg(366)->Arg(10000);

static void BM_VectorBool_And(benchmark::State& state) {
    const auto size = static_cast<std::size_t>(state.range(0));
    std::vector<bool> a = random_bools(size, kSeed);
    const std::vector<bool> b = random_bools(size, kSeed + 1);
    for (auto _ : state) {
        for (std::size_t i = 0; i < size; ++i) {
            a[i] = a[i] && b[i];
        }
        benchmark::DoNotOptimize(a);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_VectorBool_And)->Arg(366)->Arg(10000);

static void BM_DynamicBitset_Popcount(benchmark::State& state) {
    const DynamicBitset bits =
        to_bitset(random_bools(static_cast<std::size_t>(state.range(0)), kSeed));
    for (auto _ : state) {
        std::size_t count = bits.count();
        benchmark::DoNotOptimize(count);
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_DynamicBitset_Popcount)->Arg(366)->Arg(10000);

static void BM_VectorBool_Popcount(benchmark::State& state) {
    const std::vector<bool> bools = random_bools(static_cast<std::size_t>(state.range(0)), kSeed);
    for (auto _ : state) {
        auto count = std::count(bools.begin(), bools.end(), true);
        benchmark::DoNotOptimize(count);
    }
    state.SetItemsProcessed(state.iterations() * state.range(0));
}
BENCHMARK(BM_VectorBool_Popcount)->Arg(366)->Arg(10000);
