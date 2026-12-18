#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "nanometric/counter.hpp"
#include "nanometric/gauge.hpp"
#include "nanometric/histogram.hpp"
#include "nanometric/labels.hpp"

namespace nanometric {

class Registry;

template <typename ValueT>
struct Entry {
  std::string name;
  Labels labels;
  ValueT value;
};

/// The metrics of a registry, each kind in no specified order.
class Snapshot {
  /// The id of the registry that filled it, zero for none.
  std::uint64_t registry_ = 0;
  std::vector<Entry<counter::Value>> counters_;
  std::vector<Entry<gauge::Value>> gauges_;
  std::vector<Entry<histogram::Value>> histograms_;

  friend class Registry;

 public:
  std::span<const Entry<counter::Value>> counters() const {
    return counters_;
  }

  std::span<const Entry<gauge::Value>> gauges() const {
    return gauges_;
  }

  std::span<const Entry<histogram::Value>> histograms() const {
    return histograms_;
  }
};

}  // namespace nanometric
