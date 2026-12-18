#include <benchmark/benchmark.h>

#include <array>
#include <atomic>
#include <cstdint>

#include "nanometric/registry.hpp"

namespace {

// Registered one after another at startup, as a program does, so the handles sit
// wherever the registry places them.
const std::array counters{
    &nanometric::registry().counter("bench_a", nanometric::Unit::kNone, {}),
    &nanometric::registry().counter("bench_b", nanometric::Unit::kNone, {}),
};

const std::array histograms{
    &nanometric::registry().histogram("bench_a_ns", nanometric::Unit::kNs, {}),
    &nanometric::registry().histogram("bench_b_ns", nanometric::Unit::kNs, {}),
};

// What a counter costs on a cache line of its own.
struct alignas(128) Padded {
  std::atomic<std::uint64_t> value;
};

void counter_add(benchmark::State& state) {
  auto& counter = *counters.at(state.thread_index());
  for (auto _ : state) {
    counter.add(1);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(counter_add)->Threads(1)->Threads(2)->UseRealTime();

void counter_add_shared(benchmark::State& state) {
  for (auto _ : state) {
    counters[0]->add(1);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(counter_add_shared)->Threads(2)->UseRealTime();

void padded_add(benchmark::State& state) {
  static std::array<Padded, 2> padded{};
  auto& value = padded.at(state.thread_index()).value;
  for (auto _ : state) {
    value.fetch_add(1, std::memory_order_relaxed);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(padded_add)->Threads(2)->UseRealTime();

void adjacent_add(benchmark::State& state) {
  // Two counters on one cache line.
  static std::array<std::atomic<std::uint64_t>, 2> adjacent{};
  auto& value = adjacent.at(state.thread_index());
  for (auto _ : state) {
    value.fetch_add(1, std::memory_order_relaxed);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(adjacent_add)->Threads(2)->UseRealTime();

void histogram_record(benchmark::State& state) {
  auto& histogram = *histograms.at(state.thread_index());
  std::uint64_t value = 1;
  for (auto _ : state) {
    histogram.record(value);
    value = (value * 1103515245 + 12345) & 0xFFFFF;
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK(histogram_record)->Threads(1)->Threads(2)->UseRealTime();

}  // namespace

BENCHMARK_MAIN();
