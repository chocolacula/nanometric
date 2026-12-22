#include <gtest/gtest.h>

#include <string_view>

#include "nanometric/gauge.hpp"
#include "nanometric/unit.hpp"

namespace nanometric {

TEST(Values, Numbers) {
  auto check = [](std::string_view name, double value, Unit unit, std::string_view expected) {
    SCOPED_TRACE(name);
    EXPECT_EQ((gauge::Value{.unit = unit, .current = value}).format(), expected);
  };
  check("zero", 0.0, Unit::kNone, "0");
  check("small", 0.000123, Unit::kNone, "0.000123");
  check("rounds up a digit", 9.996, Unit::kNone, "10");
  check("hundreds", 123.4, Unit::kNone, "123");
  check("below the next unit", 999.4, Unit::kNone, "999");
  check("rounds to 1000 before scaling", 999.6, Unit::kNone, "1000");
  check("next unit", 1000.0, Unit::kNone, "1k");
  check("past the last unit", 5e12, Unit::kNs, "5000 s");
  check("single unit", 1500.0, Unit::kPct, "1500 %");
  check("negative", -2150.4, Unit::kMb, "-2.15 GB");
  check("celsius", 61.5, Unit::kC, "61.5 °C");
  check("bytes", 2500.0, Unit::kBytes, "2.5 kB");
}

}  // namespace nanometric
