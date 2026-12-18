#include "nanometric/host.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "nanometric/host/reader.hpp"
#include "nanometric/registry.hpp"

namespace nanometric {
namespace {

/// The value of each gauge and the total of each counter, by name.
using Values = std::map<std::string, double, std::less<>>;

Values values(const Registry& registry) {
  Snapshot snapshot;
  registry.write_to(snapshot);
  Values result;
  for (const auto& gauge : snapshot.gauges()) {
    result.emplace(gauge.name, gauge.value.current);
  }
  for (const auto& counter : snapshot.counters()) {
    result.emplace(counter.name, static_cast<double>(counter.value.total));
  }
  return result;
}

constexpr host::Reading kBefore{
    .cpu_busy = 100,
    .cpu_total = 1000,
    .cpu_process = 10,
    .ram_total = 16'000'000'000,
    .ram_used = 12'000'000'000,
    .ram_process = 300'000'000,
    .disk_read = 1'000'000,
    .disk_written = 1'000'000,
    .net_rx = 50'000'000,
    .net_tx = 1'000'000,
    .temperature = 50.0,
};

}  // namespace

TEST(Host, Sample) {
  host::Reading two_seconds = kBefore;
  two_seconds.cpu_busy += 300;
  two_seconds.cpu_total += 1000;
  two_seconds.cpu_process += 50;
  two_seconds.disk_read += 4'000'000;
  two_seconds.disk_written += 2'000'000;
  two_seconds.net_rx += 10'000'000;
  two_seconds.net_tx += 1'000'000;
  two_seconds.temperature = 61.5;

  host::Reading counters_back = two_seconds;
  counters_back.net_rx = 0;

  host::Reading no_temperature = two_seconds;
  no_temperature.temperature = std::nullopt;

  const Values expected = {
      {"sys_cpu_total_pct", 30},
      {"sys_cpu_process_pct", 5},
      {"sys_cpu_temp_c", 61.5},
      {"sys_ram_total_mb", 16000},
      {"sys_ram_used_mb", 12000},
      {"sys_ram_process_mb", 300},
      {"sys_disk_read_bytes", 4'000'000},
      {"sys_disk_written_bytes", 2'000'000},
      {"sys_net_rx_bytes", 10'000'000},
      {"sys_net_tx_bytes", 1'000'000},
  };
  auto with = [&](const std::string& name, double value) {
    Values result = expected;
    result.at(name) = value;
    return result;
  };
  auto without_temperature = [&] {
    Values result = expected;
    result.erase("sys_cpu_temp_c");
    return result;
  };
  const Values idle = {
      {"sys_cpu_total_pct", 0},
      {"sys_cpu_process_pct", 0},
      {"sys_cpu_temp_c", 50},
      {"sys_ram_total_mb", 16000},
      {"sys_ram_used_mb", 12000},
      {"sys_ram_process_mb", 300},
      {"sys_disk_read_bytes", 0},
      {"sys_disk_written_bytes", 0},
      {"sys_net_rx_bytes", 0},
      {"sys_net_tx_bytes", 0},
  };

  struct Case {
    std::string_view name;
    host::Reading after;
    bool sensor;
    Values expected;
  };
  const Case cases[] = {
      {"two seconds", two_seconds, true, expected},
      {"nothing changed", kBefore, true, idle},
      {"counters went back", counters_back, true, with("sys_net_rx_bytes", 0)},
      {"no temperature keeps the last", no_temperature, true, with("sys_cpu_temp_c", 0)},
      {"without sensor", two_seconds, false, without_temperature()},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    Registry registry;
    std::vector<host::Reading> readings = {kBefore, c.after};
    Host host(
        registry, [&, next = std::size_t{0}]() mutable { return readings.at(next++); }, c.sensor);
    host.sample();

    EXPECT_EQ(values(registry), c.expected);
  }
}

TEST(Host, EmptySensor) {
  Registry registry;
  const Host host(registry, "", host::Reader::interfaces().at(0));
  EXPECT_FALSE(values(registry).contains("sys_cpu_temp_c"));
}

TEST(Host, Machine) {
  const auto sensors = host::Reader::sensors();
  const std::optional<std::string> sensor =
      sensors.empty() ? std::nullopt : std::optional(sensors.front());
  Registry registry;
  Host host(registry, sensor, host::Reader::interfaces().at(0));
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  host.sample();

  Snapshot snapshot;
  registry.write_to(snapshot);
  for (const auto& gauge : snapshot.gauges()) {
    SCOPED_TRACE(gauge.name);
    EXPECT_GE(gauge.value.current, 0);
    if (gauge.value.unit == Unit::kPct) {
      EXPECT_LE(gauge.value.current, 100);
    }
  }
  const Values actual = values(registry);
  EXPECT_GT(actual.at("sys_ram_used_mb"), 0);
  EXPECT_GT(actual.at("sys_ram_process_mb"), 0);
  EXPECT_LE(actual.at("sys_ram_used_mb"), actual.at("sys_ram_total_mb"));
}

}  // namespace nanometric
