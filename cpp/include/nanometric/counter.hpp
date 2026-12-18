#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "nanometric/labels.hpp"
#include "nanometric/padded.hpp"
#include "nanometric/unit.hpp"

namespace nanometric {

class Registry;

/// The time a counter's rate is counted per, none for a counter without a rate.
enum class Per : std::uint8_t { kNone, kSecond, kMinute };

namespace counter {

struct Value {
  Unit unit = Unit::kNone;
  Per per = Per::kNone;

  /// Since start.
  std::uint64_t total = 0;

  /// Added per `per` over the interval, zero without `per`.
  double rate = 0;

  void format_to(std::string& text) const;
  std::string format() const;
};

}  // namespace counter

/// An unsigned total that only grows.
class Counter {
  std::string name_;
  Labels labels_;
  Unit unit_;
  Per per_;
  Padded<std::uint64_t> total_{};
  std::uint64_t at_interval_start_ = 0;

  void start_interval() {
    at_interval_start_ = total_.load(std::memory_order_relaxed);
  }

  counter::Value value(double seconds) const {
    const std::uint64_t total = total_.load(std::memory_order_relaxed);
    counter::Value value{.unit = unit_, .per = per_, .total = total};
    if (per_ != Per::kNone && seconds > 0) {
      const double per_seconds = per_ == Per::kMinute ? 60 : 1;
      value.rate = static_cast<double>(total - at_interval_start_) / seconds * per_seconds;
    }
    return value;
  }

  friend class Registry;

 public:
  Counter(std::string_view name, Unit unit, Per per, std::span<const Label> labels) :
      name_(name), labels_(labels), unit_(unit), per_(per) {
  }

  void add(std::uint64_t n) {
    total_.fetch_add(n, std::memory_order_relaxed);
  }
};

}  // namespace nanometric
