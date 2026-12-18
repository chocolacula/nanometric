#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "nanometric/labels.hpp"
#include "nanometric/padded.hpp"
#include "nanometric/unit.hpp"

namespace nanometric {

class Registry;

namespace histogram {

/// Of the samples recorded in the interval only.
struct Value {
  Unit unit = Unit::kNone;
  std::uint64_t count = 0;
  double avg = 0;
  std::uint64_t p50 = 0;
  std::uint64_t p90 = 0;
  std::uint64_t p99 = 0;
  std::uint64_t max = 0;

  void format_to(std::string& text) const;
  std::string format() const;
};

}  // namespace histogram

/// Unsigned samples in H2 buckets, as `README.md` specifies.
class alignas(kCacheLine) Histogram {
  static constexpr unsigned kPower = 4;

  /// Values below it have a bucket each.
  static constexpr std::uint64_t kExact = std::uint64_t{2} << kPower;
  static constexpr std::size_t kBuckets = 976;

  std::string name_;
  Labels labels_;
  Unit unit_;
  alignas(kCacheLine) std::array<std::atomic<std::uint64_t>, kBuckets> buckets_{};
  std::atomic<std::uint64_t> sum_{0};
  std::atomic<std::uint64_t> max_{0};

  static constexpr std::size_t index(std::uint64_t value) {
    if (value < kExact) {
      return value;
    }
    const auto shift = static_cast<unsigned>(std::bit_width(value)) - 1 - kPower;
    return (std::size_t{shift} << kPower) + (value >> shift);
  }

  /// @return the largest value of bucket `i`.
  static constexpr std::uint64_t upper(std::size_t i) {
    if (i < kExact) {
      return i;
    }
    const auto group = i >> kPower;
    const std::uint64_t step = std::uint64_t{1} << (group - 1);
    const std::uint64_t lower = (std::uint64_t{1} << (group + 3)) + ((i & 15) * step);
    return lower + (step - 1);
  }

  /// A value recorded during the call may be counted in part.
  void start_interval() {
    for (auto& bucket : buckets_) {
      bucket.store(0, std::memory_order_relaxed);
    }
    sum_.store(0, std::memory_order_relaxed);
    max_.store(0, std::memory_order_relaxed);
  }

  histogram::Value value() const {
    std::array<std::uint64_t, kBuckets> counts{};

    // The count is taken from the buckets read, so a record racing this read cannot
    // push a quantile past the last bucket.
    std::uint64_t n = 0;
    for (std::size_t i = 0; i < kBuckets; ++i) {
      counts[i] = buckets_[i].load(std::memory_order_relaxed);
      n += counts[i];
    }
    const std::uint64_t sum = sum_.load(std::memory_order_relaxed);
    const std::uint64_t max = max_.load(std::memory_order_relaxed);
    auto quantile = [&](double q) -> std::uint64_t {
      const auto rank = static_cast<std::uint64_t>(q * static_cast<double>(n));
      std::uint64_t cumulative = 0;
      for (std::size_t i = 0; i < kBuckets; ++i) {
        cumulative += counts[i];
        if (cumulative > rank) {
          return std::min(upper(i), max);
        }
      }
      return 0;
    };
    return histogram::Value{
        .unit = unit_,
        .count = n,
        .avg = n == 0 ? 0.0 : static_cast<double>(sum) / static_cast<double>(n),
        .p50 = quantile(0.5),
        .p90 = quantile(0.9),
        .p99 = quantile(0.99),
        .max = max,
    };
  }

  friend class Registry;
  friend class Histogram_Buckets_Test;
  friend class Histogram_BoundsMeet_Test;

 public:
  Histogram(std::string_view name, Unit unit, std::span<const Label> labels) :
      name_(name), labels_(labels), unit_(unit) {
  }

  /// Safe from any thread, never locks.
  void record(std::uint64_t value) {
    buckets_[index(value)].fetch_add(1, std::memory_order_relaxed);
    sum_.fetch_add(value, std::memory_order_relaxed);
    std::uint64_t max = max_.load(std::memory_order_relaxed);
    while (value > max && !max_.compare_exchange_weak(max, value, std::memory_order_relaxed)) {
    }
  }
};

}  // namespace nanometric
