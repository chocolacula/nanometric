#include "nanometric/registry.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nanometric/counter.hpp"

namespace nanometric {

namespace {

std::uint64_t next_id() {
  static std::atomic<std::uint64_t> last{0};
  return last.fetch_add(1, std::memory_order_relaxed) + 1;
}

[[noreturn]] void mismatch(std::string_view name) {
  throw std::logic_error("metric " + std::string(name) +
                         " is already registered with another type, unit or per");
}

}  // namespace

Registry::Registry() :
    Registry([start = std::chrono::steady_clock::now()] {
      return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() -
                                                                  start);
    }) {
}

Registry::Registry(std::function<std::chrono::nanoseconds()> clock) :
    clock_(std::move(clock)), id_(next_id()), interval_start_(clock_()) {
}

Counter& Registry::counter(std::string_view name,
                           Unit unit,
                           std::initializer_list<Label> labels,
                           Per per) {
  return counter(name, unit, std::span(labels.begin(), labels.size()), per);
}

Counter& Registry::counter(std::string_view name,
                           Unit unit,
                           std::span<const Label> labels,
                           Per per) {
  const std::scoped_lock lock(mutex_);
  const auto it = std::ranges::find_if(
      counters_, [&](const Counter& c) { return c.name_ == name && c.labels_ == labels; });
  if (it != counters_.end() && it->unit_ == unit && it->per_ == per) {
    return *it;
  }
  if (it != counters_.end() || has(name, labels)) {
    mismatch(name);
  }
  return counters_.emplace_back(name, unit, per, labels);
}

Gauge& Registry::gauge(std::string_view name, Unit unit, std::initializer_list<Label> labels) {
  return gauge(name, unit, std::span(labels.begin(), labels.size()));
}

Gauge& Registry::gauge(std::string_view name, Unit unit, std::span<const Label> labels) {
  return add(gauges_, name, unit, labels);
}

Histogram& Registry::histogram(std::string_view name,
                               Unit unit,
                               std::initializer_list<Label> labels) {
  return histogram(name, unit, std::span(labels.begin(), labels.size()));
}

Histogram& Registry::histogram(std::string_view name, Unit unit, std::span<const Label> labels) {
  return add(histograms_, name, unit, labels);
}

void Registry::write_to(Snapshot& snapshot) const {
  const std::scoped_lock lock(mutex_);
  if (snapshot.registry_ != id_) {
    snapshot = Snapshot();
    snapshot.registry_ = id_;
  }
  const auto seconds = clock_() - interval_start_;
  write(counters_, snapshot.counters_, seconds);
  write(gauges_, snapshot.gauges_);
  write(histograms_, snapshot.histograms_);
}

void Registry::start_interval() {
  const std::scoped_lock lock(mutex_);
  interval_start_ = clock_();
  for (auto& counter : counters_) {
    counter.start_interval();
  }
  for (auto& histogram : histograms_) {
    histogram.start_interval();
  }
}

template <typename T>
T& Registry::add(std::deque<T>& metrics,
                 std::string_view name,
                 Unit unit,
                 std::span<const Label> labels) {
  const std::scoped_lock lock(mutex_);
  const auto it = std::ranges::find_if(
      metrics, [&](const T& m) { return m.name_ == name && m.labels_ == labels; });
  if (it != metrics.end() && it->unit_ == unit) {
    return *it;
  }
  if (it != metrics.end() || has(name, labels)) {
    mismatch(name);
  }
  return metrics.emplace_back(name, unit, labels);
}

bool Registry::has(std::string_view name, std::span<const Label> labels) const {
  auto is = [&](const auto& m) { return m.name_ == name && m.labels_ == labels; };
  return std::ranges::any_of(counters_, is) || std::ranges::any_of(gauges_, is) ||
         std::ranges::any_of(histograms_, is);
}

template <typename T, typename ValueT>
void Registry::write(const std::deque<T>& metrics, std::vector<Entry<ValueT>>& entries) {
  for (std::size_t i = 0; i < metrics.size(); ++i) {
    if (i < entries.size()) {
      entries[i].value = metrics[i].value();
    } else {
      entries.push_back({//
                         .name = metrics[i].name_,
                         .labels = metrics[i].labels_,
                         .value = metrics[i].value()});
    }
  }
}

template <typename T>
void Registry::write(const std::deque<T>& metrics,
                     std::vector<Entry<counter::Value>>& entries,
                     std::chrono::duration<double> seconds) {
  for (std::size_t i = 0; i < metrics.size(); ++i) {
    if (i < entries.size()) {
      entries[i].value = metrics[i].value(seconds.count());
    } else {
      entries.push_back({//
                         .name = metrics[i].name_,
                         .labels = metrics[i].labels_,
                         .value = metrics[i].value(seconds.count())});
    }
  }
}

Registry& registry() {
  // Never deleted, so threads and static objects may record until the process ends.
  static Registry& instance = *new Registry();  // NOLINT(cppcoreguidelines-owning-memory)
  return instance;
}

}  // namespace nanometric
