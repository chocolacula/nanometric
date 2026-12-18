#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

#include "nanometric/counter.hpp"
#include "nanometric/gauge.hpp"
#include "nanometric/histogram.hpp"
#include "nanometric/labels.hpp"
#include "nanometric/snapshot.hpp"
#include "nanometric/unit.hpp"

/// Counters, gauges and histograms kept in memory, as `README.md` specifies.
namespace nanometric {

/// Holds metrics and their current interval.
/// A registered metric stays at its address while the registry lives, and
/// recording into it never locks.
class Registry {
  std::function<std::chrono::nanoseconds()> clock_;

  /// Unique in the process, never zero.
  std::uint64_t id_;
  mutable std::mutex mutex_;
  std::chrono::nanoseconds interval_start_;
  std::deque<Counter> counters_;
  std::deque<Gauge> gauges_;
  std::deque<Histogram> histograms_;

  /// The metric of `metrics`, added if no metric has the name and labels.
  template <typename T>
  T& add(std::deque<T>& metrics, std::string_view name, Unit unit, std::span<const Label> labels);

  bool has(std::string_view name, std::span<const Label> labels) const;

  /// Writes the values of `metrics` into `entries`, adding an entry for each metric
  /// registered since.
  template <typename T, typename ValueT>
  static void write(const std::deque<T>& metrics, std::vector<Entry<ValueT>>& entries);

  /// Writes the values of `metrics` over an interval of `seconds` into `entries`, adding an entry
  /// for each metric registered since.
  template <typename T>
  static void write(const std::deque<T>& metrics,
                    std::vector<Entry<counter::Value>>& entries,
                    std::chrono::duration<double> seconds);

 public:
  Registry();

  /// `clock` returns the time since any fixed moment, interval lengths are measured with it.
  explicit Registry(std::function<std::chrono::nanoseconds()> clock);

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the reference, never per event.
  /// @throw std::logic_error if the name and labels are registered with another type, unit or
  /// `per`.
  Counter& counter(std::string_view name,
                   Unit unit,
                   std::initializer_list<Label> labels,
                   Per per = Per::kNone);
  Counter& counter(std::string_view name,
                   Unit unit,
                   std::span<const Label> labels,
                   Per per = Per::kNone);

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the reference, never per event.
  /// @throw std::logic_error if the name and labels are registered with another type or unit.
  Gauge& gauge(std::string_view name, Unit unit, std::initializer_list<Label> labels);
  Gauge& gauge(std::string_view name, Unit unit, std::span<const Label> labels);

  /// Searches every metric under a lock, slow with many metrics. Register once and keep
  /// the reference, never per event.
  /// @throw std::logic_error if the name and labels are registered with another type or unit.
  Histogram& histogram(std::string_view name, Unit unit, std::initializer_list<Label> labels);
  Histogram& histogram(std::string_view name, Unit unit, std::span<const Label> labels);

  /// Fills `snapshot` with every metric and its value over the current interval. A
  /// snapshot this registry filled before only gets new values and the metrics
  /// registered since.
  void write_to(Snapshot& snapshot) const;

  /// Ends the current interval and starts the next one.
  void start_interval();
};

/// The registry of the process, created on first use.
Registry& registry();

}  // namespace nanometric
