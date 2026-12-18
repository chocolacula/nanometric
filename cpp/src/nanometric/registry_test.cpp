#include "nanometric/registry.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace nanometric {

namespace {

/// The totals of the counters, sorted.
std::vector<std::uint64_t> totals(const Registry& registry) {
  Snapshot snapshot;
  registry.write_to(snapshot);
  std::vector<std::uint64_t> result;
  for (const auto& counter : snapshot.counters()) {
    result.push_back(counter.value.total);
  }
  std::ranges::sort(result);
  return result;
}

}  // namespace

TEST(Registry, RegisteredAgain) {
  Registry registry;
  auto& first = registry.counter("gw_messages", Unit::kNone, {{"venue", "okx"}, {"conn", "1"}});
  auto& again = registry.counter("gw_messages", Unit::kNone, {{"venue", "okx"}, {"conn", "1"}});
  auto& reordered = registry.counter("gw_messages", Unit::kNone, {{"conn", "1"}, {"venue", "okx"}});
  auto& other = registry.counter("gw_messages", Unit::kNone, {{"venue", "binance"}});
  first.add(1);
  again.add(2);
  reordered.add(4);
  other.add(5);

  // Same name and labels in the same order is one metric, in another order another one.
  EXPECT_EQ(&first, &again);
  EXPECT_EQ(totals(registry), (std::vector<std::uint64_t>{3, 4, 5}));
}

TEST(Registry, Process) {
  EXPECT_EQ(&registry(), &registry());
}

TEST(Registry, Mismatch) {
  Registry registry;
  registry.counter("gw_messages", Unit::kNone, {});
  registry.gauge("gw_queue_depth", Unit::kNone, {});
  auto check = [](std::string_view name, const std::function<void()>& register_again) {
    SCOPED_TRACE(name);
    EXPECT_THROW(register_again(), std::logic_error);
  };
  check("gauge over a counter", [&] { registry.gauge("gw_messages", Unit::kNone, {}); });
  check("histogram over a counter", [&] { registry.histogram("gw_messages", Unit::kNone, {}); });
  check("counter over a gauge", [&] { registry.counter("gw_queue_depth", Unit::kNone, {}); });
  check("another unit", [&] { registry.counter("gw_messages", Unit::kNs, {}); });
  check("another per", [&] { registry.counter("gw_messages", Unit::kNone, {}, Per::kSecond); });
}

TEST(Registry, WriteTo) {
  Registry registry;
  registry.gauge("sys_cpu_total_pct", Unit::kPct, {{"host", "a"}, {"core", "0"}}).set(34.0);
  Snapshot snapshot;
  registry.write_to(snapshot);
  ASSERT_EQ(snapshot.gauges().size(), 1);
  const auto& gauge = snapshot.gauges()[0];
  EXPECT_EQ(gauge.name, "sys_cpu_total_pct");
  EXPECT_EQ(gauge.labels, (Labels{{"host", "a"}, {"core", "0"}}));
  EXPECT_EQ(gauge.value.unit, Unit::kPct);
  EXPECT_EQ(gauge.value.current, 34.0);
  EXPECT_TRUE(snapshot.counters().empty());
  EXPECT_TRUE(snapshot.histograms().empty());

  // New values, with a metric registered since.
  registry.gauge("sys_cpu_total_pct", Unit::kPct, {{"host", "a"}, {"core", "0"}}).set(50.0);
  registry.counter("gw_messages", Unit::kNone, {}).add(7);
  registry.write_to(snapshot);
  ASSERT_EQ(snapshot.gauges().size(), 1);
  EXPECT_EQ(snapshot.gauges()[0].name, "sys_cpu_total_pct");
  EXPECT_EQ(snapshot.gauges()[0].value.current, 50.0);
  ASSERT_EQ(snapshot.counters().size(), 1);
  EXPECT_EQ(snapshot.counters()[0].name, "gw_messages");
  EXPECT_EQ(snapshot.counters()[0].value.total, 7);
}

TEST(Registry, WriteToFromAnotherRegistry) {
  Registry first;
  first.gauge("sys_cpu_total_pct", Unit::kPct, {}).set(34.0);
  first.counter("gw_messages", Unit::kNone, {}).add(7);
  Registry second;
  second.gauge("sys_ram_used_mb", Unit::kMb, {{"host", "b"}}).set(12000.0);

  Snapshot snapshot;
  first.write_to(snapshot);
  second.write_to(snapshot);
  ASSERT_EQ(snapshot.gauges().size(), 1);
  EXPECT_EQ(snapshot.gauges()[0].name, "sys_ram_used_mb");
  EXPECT_EQ(snapshot.gauges()[0].labels, (Labels{{"host", "b"}}));
  EXPECT_EQ(snapshot.gauges()[0].value.unit, Unit::kMb);
  EXPECT_EQ(snapshot.gauges()[0].value.current, 12000.0);
  EXPECT_TRUE(snapshot.counters().empty());
}

TEST(Registry, GaugeKeepsItsValue) {
  Registry registry;
  registry.gauge("sys_cpu_total_pct", Unit::kPct, {}).set(34.0);
  registry.start_interval();

  Snapshot snapshot;
  registry.write_to(snapshot);
  EXPECT_EQ(snapshot.gauges()[0].value.current, 34.0);
}

TEST(Registry, HistogramCoversTheInterval) {
  Registry registry;
  auto& latency = registry.histogram("gw_wakeup_to_publish_ns", Unit::kNs, {});
  latency.record(1'000'000);
  registry.start_interval();
  latency.record(1000);

  Snapshot snapshot;
  registry.write_to(snapshot);
  EXPECT_EQ(snapshot.histograms()[0].value.count, 1);
  EXPECT_EQ(snapshot.histograms()[0].value.max, 1000);
}

TEST(Registry, Threads) {
  Registry registry;
  auto& messages = registry.counter("gw_messages", Unit::kNone, {});
  auto& latency = registry.histogram("gw_wakeup_to_publish_ns", Unit::kNs, {});
  {
    std::vector<std::jthread> threads;
    for (std::uint64_t t = 0; t < 4; ++t) {
      threads.emplace_back([&messages, &latency, t] {
        for (std::uint64_t v = 0; v < 10'000; ++v) {
          messages.add(1);
          latency.record((t * 10'000) + v);
        }
      });
    }
  }
  Snapshot snapshot;
  registry.write_to(snapshot);
  EXPECT_EQ(snapshot.counters()[0].value.total, 40'000);
  EXPECT_EQ(snapshot.histograms()[0].value.count, 40'000);
  EXPECT_EQ(snapshot.histograms()[0].value.max, 39'999);
}

}  // namespace nanometric
