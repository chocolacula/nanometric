#include "nanometric/host/linux.hpp"

#include <unistd.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "nanometric/host/unknown.hpp"

namespace nanometric::host::linux {
namespace {

constexpr std::uint64_t kSectorBytes = 512;
constexpr std::uint64_t kKibibyte = 1024;

/// File systems without a block device of their own, or that may hang when read.
constexpr std::string_view kSkippedTypes[] = {
    "rootfs",
    "sysfs",
    "proc",
    "devtmpfs",
    "cgroup",
    "cgroup2",
    "pstore",
    "squashfs",
    "rpc_pipefs",
    "iso9660",
    "devpts",
    "hugetlbfs",
    "mqueue",
    "tmpfs",
    "cifs",
    "nfs",
    "nfs4",
    "autofs",
};

}  // namespace

Fields::Fields(std::string_view line) {
  constexpr std::string_view kSeparators = " \t";
  std::size_t start = line.find_first_not_of(kSeparators);
  while (start != std::string_view::npos) {
    const std::size_t end = line.find_first_of(kSeparators, start);
    items_.push_back(line.substr(start, end - start));
    start = line.find_first_not_of(kSeparators, end);
  }
}

std::size_t Fields::size() const {
  return items_.size();
}

std::string_view Fields::operator[](std::size_t i) const {
  return items_[i];
}

std::uint64_t Fields::number(std::size_t i) const {
  std::uint64_t value = 0;
  if (i < items_.size()) {
    std::from_chars(items_[i].data(), items_[i].data() + items_[i].size(), value);
  }
  return value;
}

File::File(std::string content) : content_(std::move(content)) {
}

std::optional<File> File::read(const std::filesystem::path& path) {
  std::ifstream file(path);
  if (!file) {
    return std::nullopt;
  }
  std::ostringstream content;
  content << file.rdbuf();
  return File(std::move(content).str());
}

File File::required(const std::filesystem::path& path) {
  auto file = read(path);
  if (!file) {
    throw std::runtime_error("cannot read " + path.string());
  }
  return *std::move(file);
}

std::string_view File::trimmed() const {
  const std::string_view content(content_);
  return content.substr(0, content.find_last_not_of(" \t\r\n") + 1);
}

std::vector<Fields> File::lines() const {
  std::vector<Fields> result;
  for (const auto line : std::views::split(content_, '\n')) {
    const std::string_view text(line.begin(), line.end());
    if (!text.empty()) {
      result.emplace_back(text);
    }
  }
  return result;
}

Mount::Mount(std::string_view device, std::string_view point, std::string_view type) :
    device_(device), point_(point), type_(type) {
}

bool Mount::counted() const {
  if (std::ranges::find(kSkippedTypes, type_) != std::end(kSkippedTypes)) {
    return false;
  }
  const bool run = point_.starts_with("/run") && !point_.starts_with("/run/media");
  return !(point_.starts_with("/sys") || point_.starts_with("/proc") || run ||
           device_.starts_with("sunrpc"));
}

std::string Mount::disk() const {
  std::error_code error;
  const auto path = std::filesystem::canonical(device_, error);
  const auto relative = path.lexically_relative("/dev");
  if (!error && !relative.empty() && *relative.begin() != "..") {
    return relative.string();
  }
  return std::string(device_);
}

void Processor::read(Reading& reading) const {
  const auto stat = File::required("/proc/stat");
  for (const auto& cpu : stat.lines()) {
    if (cpu.size() > 0 && cpu[0] == "cpu") {
      // user, nice, system, idle, iowait, irq, softirq, steal. Guest time is in user.
      const std::uint64_t idle = cpu.number(4) + cpu.number(5);
      reading.cpu_busy = cpu.number(1) + cpu.number(2) + cpu.number(3) + cpu.number(6) +
                         cpu.number(7) + cpu.number(8);
      reading.cpu_total = reading.cpu_busy + idle;
      return;
    }
  }
}

Process::Process() : page_size_(static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE))) {
}

void Process::read(Reading& reading) const {
  // The name in parentheses may hold spaces and parentheses, the fields follow the last.
  const auto stat = File::required("/proc/self/stat");
  const auto text = stat.trimmed();
  const Fields process(text.substr(text.rfind(')') + 1));
  reading.cpu_process = process.number(11) + process.number(12);

  const auto statm = File::required("/proc/self/statm");
  reading.ram_process = Fields(statm.trimmed()).number(1) * page_size_;
}

void Memory::read(Reading& reading) const {
  std::uint64_t available = 0;
  const auto meminfo = File::required("/proc/meminfo");
  for (const auto& memory : meminfo.lines()) {
    if (memory.size() > 0 && memory[0] == "MemTotal:") {
      reading.ram_total = memory.number(1) * kKibibyte;
    } else if (memory.size() > 0 && memory[0] == "MemAvailable:") {
      available = memory.number(1) * kKibibyte;
    }
  }
  reading.ram_used = reading.ram_total > available ? reading.ram_total - available : 0;
}

Disks::Disks() {
  const auto mounts = File::required("/proc/mounts");
  for (const auto& fields : mounts.lines()) {
    if (fields.size() < 3) {
      continue;
    }
    const Mount mount(fields[0], fields[1], fields[2]);
    if (!mount.counted()) {
      continue;
    }
    auto disk = mount.disk();
    if (std::ranges::find(names_, disk) == names_.end()) {
      names_.push_back(std::move(disk));
    }
  }
}

void Disks::read(Reading& reading) const {
  const auto diskstats = File::required("/proc/diskstats");
  for (const auto& disk : diskstats.lines()) {
    if (disk.size() > 9 && std::ranges::find(names_, disk[2]) != names_.end()) {
      reading.disk_read += disk.number(5) * kSectorBytes;
      reading.disk_written += disk.number(9) * kSectorBytes;
    }
  }
}

Network::Network(std::string_view name) : name_(name) {
  const auto known = names();
  if (std::ranges::find(known, name) == known.end()) {
    throw std::invalid_argument(unknown("network interface", name, known));
  }
}

std::vector<std::string> Network::names() {
  std::vector<std::string> result;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator("/sys/class/net", error)) {
    result.push_back(entry.path().filename().string());
  }
  std::ranges::sort(result);
  return result;
}

std::uint64_t Network::counter(std::string_view name) const {
  const auto file =
      File::read(std::filesystem::path("/sys/class/net") / name_ / "statistics" / name);
  return file ? Fields(file->trimmed()).number(0) : 0;
}

void Network::read(Reading& reading) const {
  reading.net_rx = counter("rx_bytes");
  reading.net_tx = counter("tx_bytes");
}

TempSensor::TempSensor(std::filesystem::path file) : file_(std::move(file)) {
}

std::map<std::string, std::filesystem::path, std::less<>> TempSensor::all() {
  auto trimmed = [](const std::filesystem::path& path) -> std::optional<std::string> {
    const auto file = File::read(path);
    if (!file) {
      return std::nullopt;
    }
    return std::string(file->trimmed());
  };

  std::map<std::string, std::filesystem::path, std::less<>> result;
  std::error_code error;
  for (const auto& hwmon : std::filesystem::directory_iterator("/sys/class/hwmon", error)) {
    if (!hwmon.path().filename().string().starts_with("hwmon") || hwmon.is_regular_file()) {
      continue;
    }
    // Channels with a temperature, `tempN_input` files.
    std::set<unsigned> channels;
    for (const auto& file : std::filesystem::directory_iterator(hwmon.path(), error)) {
      const std::string name = file.path().filename().string();
      if (name.starts_with("temp") && name.ends_with("_input")) {
        const std::string_view digits(name.begin() + 4, name.end() - 6);
        unsigned channel = 0;
        const char* end = digits.data() + digits.size();
        const auto parsed = std::from_chars(digits.data(), end, channel);
        if (parsed.ec == std::errc() && parsed.ptr == end) {
          channels.insert(channel);
        }
      }
    }

    const std::string name = trimmed(hwmon.path() / "name").value_or("");
    const auto model = trimmed(hwmon.path() / "device/model");
    for (const unsigned channel : channels) {
      const auto label = trimmed(hwmon.path() / std::format("temp{}_label", channel)).value_or("");
      std::string full = name;
      if (!label.empty()) {
        full += " " + label;
      }
      if (model) {
        full += " " + *model;
      }
      if (label.empty() && !model) {
        full += std::format(" temp{}", channel);
      }
      result.insert_or_assign(std::move(full), hwmon.path() / std::format("temp{}_input", channel));
    }
  }
  if (!result.empty()) {
    return result;
  }

  // Without hwmon the thermal zones, as on a Raspberry Pi, named by their type.
  for (const auto& zone : std::filesystem::directory_iterator("/sys/class/thermal", error)) {
    if (!zone.path().filename().string().starts_with("thermal_") || zone.is_regular_file() ||
        !std::filesystem::exists(zone.path() / "temp")) {
      continue;
    }
    auto type = trimmed(zone.path() / "type");
    if (type && !type->empty()) {
      result.insert_or_assign(*std::move(type), zone.path() / "temp");
    }
  }
  return result;
}

std::vector<std::string> TempSensor::names() {
  std::vector<std::string> result;
  for (const auto& [name, file] : all()) {
    result.push_back(name);
  }
  return result;
}

std::optional<TempSensor> TempSensor::find(std::string_view name) {
  const auto files = all();
  const auto found = files.find(name);
  if (found == files.end()) {
    return std::nullopt;
  }
  return TempSensor(found->second);
}

std::optional<double> TempSensor::temperature() const {
  const auto file = File::read(file_);
  if (!file) {
    return std::nullopt;
  }
  const auto millidegrees = file->trimmed();
  std::int64_t value = 0;
  if (std::from_chars(millidegrees.data(), millidegrees.data() + millidegrees.size(), value).ec !=
      std::errc()) {
    return std::nullopt;
  }
  return static_cast<double>(value) / 1000.0;
}

Reader::Reader(std::optional<std::string_view> sensor, std::string_view interface) :
    network_(interface) {
  if (sensor) {
    sensor_ = TempSensor::find(*sensor);
    if (!sensor_) {
      throw std::invalid_argument(unknown("sensor", *sensor, sensors()));
    }
  }
}

std::vector<std::string> Reader::sensors() {
  return TempSensor::names();
}

std::vector<std::string> Reader::interfaces() {
  return Network::names();
}

Reading Reader::read() const {
  Reading reading{};
  processor_.read(reading);
  process_.read(reading);
  memory_.read(reading);
  disks_.read(reading);
  network_.read(reading);
  if (sensor_) {
    reading.temperature = sensor_->temperature();
  }
  return reading;
}

}  // namespace nanometric::host::linux
