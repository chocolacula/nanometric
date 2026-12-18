#include "nanometric/host.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "nanometric/host/reader.hpp"

namespace nanometric {
namespace {

constexpr double kBytesPerMb = 1'000'000.0;

Host::Source open([[maybe_unused]] std::optional<std::string_view> sensor,
                  [[maybe_unused]] std::string_view interface) {
#if defined(__linux__) || defined(__APPLE__)
  return
      [reader = std::make_shared<const host::Reader>(sensor, interface)] { return reader->read(); };
#else
  throw std::runtime_error("host metrics are not read on this operating system");
#endif
}

/// An empty name means no sensor.
std::optional<std::string_view> named(std::optional<std::string_view> sensor) {
  return sensor && !sensor->empty() ? sensor : std::nullopt;
}

/// Zero when a total went back, as a counter of a recreated interface does.
std::uint64_t since(std::uint64_t now, std::uint64_t before) {
  return now > before ? now - before : 0;
}

}  // namespace

Host::Host(Registry& registry, std::optional<std::string_view> sensor, std::string_view interface) :
    Host(registry, open(named(sensor), interface), named(sensor).has_value()) {
}

Host::Host(Registry& registry, Source read, bool sensor) :
    read_(std::move(read)),
    last_(read_()),
    cpu_total_(registry.gauge("sys_cpu_total_pct", Unit::kPct, {})),
    cpu_process_(registry.gauge("sys_cpu_process_pct", Unit::kPct, {})),
    cpu_temp_(sensor ? &registry.gauge("sys_cpu_temp_c", Unit::kC, {}) : nullptr),
    ram_total_(registry.gauge("sys_ram_total_mb", Unit::kMb, {})),
    ram_used_(registry.gauge("sys_ram_used_mb", Unit::kMb, {})),
    ram_process_(registry.gauge("sys_ram_process_mb", Unit::kMb, {})),
    disk_read_(registry.counter("sys_disk_read_bytes", Unit::kBytes, {}, Per::kSecond)),
    disk_written_(registry.counter("sys_disk_written_bytes", Unit::kBytes, {}, Per::kSecond)),
    net_rx_(registry.counter("sys_net_rx_bytes", Unit::kBytes, {}, Per::kSecond)),
    net_tx_(registry.counter("sys_net_tx_bytes", Unit::kBytes, {}, Per::kSecond)) {
}

void Host::sample() {
  const host::Reading now = read_();
  const std::uint64_t cpu = since(now.cpu_total, last_.cpu_total);
  auto pct = [&](std::uint64_t time) {
    return cpu > 0 ? std::min(100.0 * static_cast<double>(time) / static_cast<double>(cpu), 100.0)
                   : 0.0;
  };
  auto mb = [](std::uint64_t bytes) { return static_cast<double>(bytes) / kBytesPerMb; };

  cpu_total_.set(pct(since(now.cpu_busy, last_.cpu_busy)));
  cpu_process_.set(pct(since(now.cpu_process, last_.cpu_process)));
  if (cpu_temp_ != nullptr && now.temperature) {
    cpu_temp_->set(*now.temperature);
  }
  ram_total_.set(mb(now.ram_total));
  ram_used_.set(mb(now.ram_used));
  ram_process_.set(mb(now.ram_process));
  disk_read_.add(since(now.disk_read, last_.disk_read));
  disk_written_.add(since(now.disk_written, last_.disk_written));
  net_rx_.add(since(now.net_rx, last_.net_rx));
  net_tx_.add(since(now.net_tx, last_.net_tx));
  last_ = now;
}

}  // namespace nanometric
