#include "nanometric/histogram.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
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

}  // namespace

TEST(Histogram, Buckets) {
  struct Case {
    std::string_view name;
    std::uint64_t value;
    std::size_t index;
    std::uint64_t upper;
  };
  const Case cases[] = {
      {"zero", 0, 0, 0},
      {"last exact", 31, 31, 31},
      {"first shared", 32, 32, 33},
      {"shares with 32", 33, 32, 33},
      {"next after 32", 34, 33, 35},
      {"power of two", 1024, 112, 1087},
      {"max",
       std::numeric_limits<std::uint64_t>::max(),
       Histogram::kBuckets - 1,
       std::numeric_limits<std::uint64_t>::max()},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    EXPECT_EQ(Histogram::index(c.value), c.index);
    EXPECT_EQ(Histogram::upper(Histogram::index(c.value)), c.upper);
  }
}

TEST(Histogram, BoundsMeet) {
  for (std::size_t i = 1; i < Histogram::kBuckets; ++i) {
    EXPECT_EQ(Histogram::index(Histogram::upper(i - 1) + 1), i)
        << "bucket " << i << " starts after " << i - 1;
  }
}

TEST(Histogram, Values) {
  struct Case {
    std::string_view name;
    std::vector<std::uint64_t> values;
    Samples expected;
  };
  const Case cases[] = {
      {"empty", {}, {.count = 0, .avg = 0, .p50 = 0, .p90 = 0, .p99 = 0, .max = 0}},
      {"one", {5}, {.count = 1, .avg = 5, .p50 = 5, .p90 = 5, .p99 = 5, .max = 5}},
      {"clamped to the max",  // 32 shares its bucket with 33, the bound is clamped to the max.
       {32},
       {.count = 1, .avg = 32, .p50 = 32, .p90 = 32, .p99 = 32, .max = 32}},
      {"upper bound of the bucket",  // 2000 falls in the bucket of 1984 to 2047.
       {1000, 2000, 50000},
       {.count = 3, .avg = 53000.0 / 3, .p50 = 2047, .p90 = 50000, .p99 = 50000, .max = 50000}},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    Registry registry;
    auto& histogram = registry.histogram("gw_batch", Unit::kNone, {});
    for (const auto value : c.values) {
      histogram.record(value);
    }
    Snapshot snapshot;
    registry.write_to(snapshot);
    const auto& v = snapshot.histograms()[0].value;
    EXPECT_EQ((Samples{v.count, v.avg, v.p50, v.p90, v.p99, v.max}), c.expected);
  }
}

}  // namespace nanometric
