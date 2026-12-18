#include <gtest/gtest.h>
#include <simdjson.h>

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstdint>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nanometric/host.hpp"
#include "nanometric/host/reader.hpp"
#include "nanometric/registry.hpp"

namespace nanometric {

namespace {

/// One metric as text.
struct Row {
  std::string name;
  std::string labels;
  std::string value;

  auto operator<=>(const Row&) const = default;
};

void PrintTo(const Row& row, std::ostream* os) {
  *os << row.name << " {" << row.labels << "} " << row.value;
}

/// Every metric as text, sorted.
std::vector<Row> rows(const Registry& registry) {
  Snapshot snapshot;
  registry.write_to(snapshot);
  std::vector<Row> result;
  auto add = [&](const auto& entry) {
    result.push_back(
        Row{.name = entry.name, .labels = entry.labels.format(), .value = entry.value.format()});
  };
  for (const auto& entry : snapshot.counters()) {
    add(entry);
  }
  for (const auto& entry : snapshot.gauges()) {
    add(entry);
  }
  for (const auto& entry : snapshot.histograms()) {
    add(entry);
  }
  std::ranges::sort(result);
  return result;
}

Unit unit(std::string_view name) {
  constexpr std::pair<std::string_view, Unit> kUnits[] = {
      {"none", Unit::kNone},
      {"ns", Unit::kNs},
      {"mb", Unit::kMb},
      {"bytes", Unit::kBytes},
      {"pct", Unit::kPct},
      {"c", Unit::kC},
  };
  for (const auto& [text, value] : kUnits) {
    if (text == name) {
      return value;
    }
  }
  throw std::invalid_argument("unknown unit " + std::string(name));
}

Per per(std::string_view name) {
  if (name == "second") {
    return Per::kSecond;
  }
  if (name == "minute") {
    return Per::kMinute;
  }
  throw std::invalid_argument("unknown per " + std::string(name));
}

std::string text(simdjson::simdjson_result<simdjson::dom::element> value) {
  return std::string(value.get_string().value());
}

/// Applies one operation of a scenario to the registry.
void apply(Registry& registry, simdjson::dom::object op) {
  std::vector<Label> labels;
  for (const auto [key, value] : simdjson::dom::object(op["labels"])) {
    labels.push_back(
        Label{.key = std::string(key), .value = std::string(value.get_string().value())});
  }
  const Unit metric_unit = unit(op["unit"].get_string().value());
  std::string_view name;
  if (op["counter"].get(name) == simdjson::SUCCESS) {
    std::string_view per_name;
    const Per counter_per =
        op["per"].get(per_name) == simdjson::SUCCESS ? per(per_name) : Per::kNone;
    registry.counter(name, metric_unit, labels, counter_per).add(op["add"].get_uint64().value());
  } else if (op["gauge"].get(name) == simdjson::SUCCESS) {
    registry.gauge(name, metric_unit, labels).set(op["set"].get_double().value());
  } else if (op["histogram"].get(name) == simdjson::SUCCESS) {
    auto& histogram = registry.histogram(name, metric_unit, labels);
    for (const simdjson::dom::element value : simdjson::dom::array(op["record"])) {
      histogram.record(value.get_uint64().value());
    }
  } else {
    throw std::invalid_argument("unknown operation " + simdjson::to_string(op));
  }
}

}  // namespace

TEST(Specs, Scenarios) {
  simdjson::dom::parser parser;
  const simdjson::dom::element specs = parser.load(TEST_DATA "/specs.json");
  const std::chrono::seconds interval{specs["interval_s"].get_int64().value()};

  for (const simdjson::dom::object scenario : simdjson::dom::array(specs["scenarios"])) {
    SCOPED_TRACE(text(scenario["name"]));
    std::chrono::nanoseconds now{0};
    Registry registry([&now] { return now; });

    bool first = true;
    for (const simdjson::dom::array step : simdjson::dom::array(scenario["steps"])) {
      if (!first) {
        registry.start_interval();
      }
      first = false;
      for (const simdjson::dom::object op : step) {
        apply(registry, op);
      }
      now += interval;
    }

    std::vector<Row> expected;
    for (const simdjson::dom::object row : simdjson::dom::array(scenario["expected"])) {
      expected.push_back(Row{
          .name = text(row["name"]), .labels = text(row["labels"]), .value = text(row["value"])});
    }
    std::ranges::sort(expected);
    EXPECT_EQ(rows(registry), expected);
  }
}

TEST(Specs, Host) {
  simdjson::dom::parser parser;
  const simdjson::dom::element specs = parser.load(TEST_DATA "/specs.json");
  const auto sensors = host::Reader::sensors();
  const std::optional<std::string> sensor =
      sensors.empty() ? std::nullopt : std::optional(sensors.front());
  Registry registry;
  const Host host(registry, sensor, host::Reader::interfaces().at(0));

  std::vector<std::string> actual;
  for (const auto& row : rows(registry)) {
    actual.push_back(row.name);
  }
  // A machine without sensors has no temperature.
  std::vector<std::string> expected;
  for (const simdjson::dom::element name : simdjson::dom::array(specs["host"])) {
    if (sensor || name.get_string().value() != "sys_cpu_temp_c") {
      expected.emplace_back(name.get_string().value());
    }
  }
  std::ranges::sort(expected);
  EXPECT_EQ(actual, expected);
}

}  // namespace nanometric
