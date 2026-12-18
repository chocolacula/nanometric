#include <gtest/gtest.h>

#include <string_view>

#include "nanometric/registry.hpp"

namespace nanometric {

TEST(Values, Numbers) {
  struct Case {
    std::string_view name;
    double value;
    Unit unit;
    std::string_view expected;
  };
  const Case cases[] = {
      {"zero", 0.0, Unit::kNone, "0"},
      {"small", 0.000123, Unit::kNone, "0.000123"},
      {"rounds up a digit", 9.996, Unit::kNone, "10"},
      {"hundreds", 123.4, Unit::kNone, "123"},
      {"below the next unit", 999.4, Unit::kNone, "999"},
      {"rounds to 1000 before scaling", 999.6, Unit::kNone, "1000"},
      {"next unit", 1000.0, Unit::kNone, "1k"},
      {"past the last unit", 5e12, Unit::kNs, "5000 s"},
      {"single unit", 1500.0, Unit::kPct, "1500 %"},
      {"negative", -2150.4, Unit::kMb, "-2.15 GB"},
      {"celsius", 61.5, Unit::kC, "61.5 °C"},
      {"bytes", 2500.0, Unit::kBytes, "2.5 kB"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    Registry registry;
    registry.gauge("g", c.unit, {}).set(c.value);
    Snapshot snapshot;
    registry.write_to(snapshot);
    EXPECT_EQ(snapshot.gauges()[0].value.format(), c.expected);
  }
}

}  // namespace nanometric
