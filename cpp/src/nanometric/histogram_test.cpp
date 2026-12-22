#include "nanometric/histogram.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <ostream>
#include <string_view>
#include <vector>

#include "nanometric/registry.hpp"

namespace nanometric {

namespace {

struct Samples {
  std::uint64_t count;
  double avg;
  std::uint64_t p50;
  std::uint64_t p90;
  std::uint64_t p99;
  std::uint64_t max;

  bool operator==(const Samples&) const = default;
};

void PrintTo(const Samples& samples, std::ostream* os) {
  *os << "count " << samples.count << " avg " << samples.avg << " p50 " << samples.p50 << " p90 "
      << samples.p90 << " p99 " << samples.p99 << " max " << samples.max;
}

}  // namespace

TEST(Histogram, Buckets) {
  auto check =
      [](std::string_view name, std::uint64_t value, std::size_t index, std::uint64_t upper) {
        SCOPED_TRACE(name);
        EXPECT_EQ(Histogram::index(value), index);
        EXPECT_EQ(Histogram::upper(Histogram::index(value)), upper);
      };
  check("zero", 0, 0, 0);
  check("last exact", 31, 31, 31);
  check("first shared", 32, 32, 33);
  check("shares with 32", 33, 32, 33);
  check("next after 32", 34, 33, 35);
  check("power of two", 1024, 112, 1087);
  check("max",
        std::numeric_limits<std::uint64_t>::max(),
        Histogram::kBuckets - 1,
        std::numeric_limits<std::uint64_t>::max());
}

TEST(Histogram, BoundsMeet) {
  for (std::size_t i = 1; i < Histogram::kBuckets; ++i) {
    EXPECT_EQ(Histogram::index(Histogram::upper(i - 1) + 1), i) << "bucket " << i;
  }
}

// The formatted rows of the specs hide exact values and the quantiles of an empty interval.
TEST(Histogram, Values) {
  auto check =
      [](std::string_view name, const std::vector<std::uint64_t>& values, const Samples& expected) {
        SCOPED_TRACE(name);
        Registry registry;
        auto& histogram = registry.histogram("gw_batch", Unit::kNone, {});
        for (const auto value : values) {
          histogram.record(value);
        }
        Snapshot snapshot;
        registry.write_to(snapshot);
        ASSERT_EQ(snapshot.histograms().size(), 1U);
        const auto& v = snapshot.histograms()[0].value;
        EXPECT_EQ((Samples{v.count, v.avg, v.p50, v.p90, v.p99, v.max}), expected);
      };
  check("empty", {}, {.count = 0, .avg = 0, .p50 = 0, .p90 = 0, .p99 = 0, .max = 0});
  check("one", {5}, {.count = 1, .avg = 5, .p50 = 5, .p90 = 5, .p99 = 5, .max = 5});
}

}  // namespace nanometric
