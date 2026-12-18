#pragma once

#include <atomic>
#include <span>
#include <string>
#include <string_view>

#include "nanometric/labels.hpp"
#include "nanometric/padded.hpp"
#include "nanometric/unit.hpp"

namespace nanometric {

class Registry;

namespace gauge {

struct Value {
  Unit unit = Unit::kNone;
  double current = 0;

  void format_to(std::string& text) const;
  std::string format() const;
};

}  // namespace gauge

/// The last value set.
class Gauge {
  std::string name_;
  Labels labels_;
  Unit unit_;
  Padded<double> value_{};

  gauge::Value value() const {
    return gauge::Value{.unit = unit_, .current = value_.load(std::memory_order_relaxed)};
  }

  friend class Registry;

 public:
  Gauge(std::string_view name, Unit unit, std::span<const Label> labels) :
      name_(name), labels_(labels), unit_(unit) {
  }

  void set(double value) {
    value_.store(value, std::memory_order_relaxed);
  }
};

}  // namespace nanometric
