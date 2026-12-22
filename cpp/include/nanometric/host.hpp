#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

#include "nanometric/registry.hpp"

namespace nanometric {

namespace host {

/// Totals of the machine and this process at one moment.
struct Reading {
  /// CPU time in any unit shared by the three.
  std::uint64_t cpu_busy;
  std::uint64_t cpu_total;
  std::uint64_t cpu_process;

  /// Bytes.
  std::uint64_t ram_total;
  std::uint64_t ram_used;
  std::uint64_t ram_process;
  std::uint64_t disk_read;
  std::uint64_t disk_written;
  std::uint64_t net_rx;
  std::uint64_t net_tx;

  /// Degrees Celsius.
  std::optional<double> temperature;

  bool operator==(const Reading&) const = default;
};

}  // namespace host

/// The host metrics of `README.md`, read from the operating system. The registry given
/// to a constructor must outlive the `Host`.
class Host {
 public:
  using Source = std::function<host::Reading()>;

 private:
  Source read_;
  host::Reading last_;
  Gauge& cpu_total_;
  Gauge& cpu_process_;

  /// Null without a sensor.
  Gauge* cpu_temp_;

  Gauge& ram_total_;
  Gauge& ram_used_;
  Gauge& ram_process_;
  Counter& disk_read_;
  Counter& disk_written_;
  Counter& net_rx_;
  Counter& net_tx_;

 public:
  /// Registers the host metrics, without the temperature when `sensor` is missing or empty.
  /// @throw std::invalid_argument if the sensor or the network interface is not on this
  /// machine, the message lists the names there are.
  Host(Registry& registry, std::optional<std::string_view> sensor, std::string_view interface);

  /// Takes the readings from `read`, the temperature only with `sensor`.
  Host(Registry& registry, Source read, bool sensor);

  /// Sets the gauges and adds to the counters. Usage is the average since the previous
  /// call, or since the `Host` was created. Blocks on system calls, keep it off latency-sensitive
  /// threads.
  void sample();
};

}  // namespace nanometric
