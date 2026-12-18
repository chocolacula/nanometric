#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nanometric/host.hpp"

namespace nanometric::host::linux {

/// A line split on spaces and tabs.
class Fields {
  std::vector<std::string_view> items_;

 public:
  explicit Fields(std::string_view line);

  std::size_t size() const;

  std::string_view operator[](std::size_t i) const;

  /// Zero when the field is missing or not a number.
  std::uint64_t number(std::size_t i) const;
};

/// The text of a file.
class File {
  std::string content_;

  explicit File(std::string content);

 public:
  /// Nothing when the file cannot be read.
  static std::optional<File> read(const std::filesystem::path& path);

  /// @throw std::runtime_error if the file cannot be read.
  static File required(const std::filesystem::path& path);

  /// The content without trailing whitespace.
  std::string_view trimmed() const;

  /// The non-empty lines, each split into fields.
  std::vector<Fields> lines() const;
};

/// One file system of `/proc/mounts`.
class Mount {
  std::string_view device_;
  std::string_view point_;
  std::string_view type_;

 public:
  Mount(std::string_view device, std::string_view point, std::string_view type);

  /// Whether the file system lives on a disk of this machine.
  bool counted() const;

  /// The name of the disk in `/proc/diskstats`, or the device as written when it does
  /// not resolve to a file under `/dev`.
  std::string disk() const;
};

/// The CPU time of the whole machine.
class Processor {
 public:
  /// @throw std::runtime_error if `/proc/stat` cannot be read.
  void read(Reading& reading) const;
};

/// The CPU time and memory of this process.
class Process {
  std::uint64_t page_size_;

 public:
  Process();

  /// @throw std::runtime_error if `/proc/self` cannot be read.
  void read(Reading& reading) const;
};

/// The memory of the whole machine.
class Memory {
 public:
  /// @throw std::runtime_error if `/proc/meminfo` cannot be read.
  void read(Reading& reading) const;
};

/// The disks of the mounted file systems, each counted once.
class Disks {
  std::vector<std::string> names_;

 public:
  /// @throw std::runtime_error if `/proc/mounts` cannot be read.
  Disks();

  /// @throw std::runtime_error if `/proc/diskstats` cannot be read.
  void read(Reading& reading) const;
};

class Network {
  std::string name_;

  /// Zero when the counter cannot be read.
  std::uint64_t counter(std::string_view name) const;

 public:
  /// @throw std::invalid_argument if the interface is not on this machine, the message
  /// lists the names there are.
  explicit Network(std::string_view name);

  /// Sorted.
  static std::vector<std::string> names();

  /// Reads zero for an interface gone since, the counters of a recreated one start
  /// from zero.
  void read(Reading& reading) const;
};

class TempSensor {
  std::filesystem::path file_;

  explicit TempSensor(std::filesystem::path file);

  /// The temperature files by sensor name.
  static std::map<std::string, std::filesystem::path, std::less<>> all();

 public:
  /// Sorted.
  static std::vector<std::string> names();

  /// Nothing when no sensor has the name.
  static std::optional<TempSensor> find(std::string_view name);

  /// Degrees Celsius, nothing when the sensor cannot be read.
  std::optional<double> temperature() const;
};

class Reader {
  Processor processor_;
  Process process_;
  Memory memory_;
  Disks disks_;
  Network network_;
  std::optional<TempSensor> sensor_;

 public:
  /// @throw std::invalid_argument if the sensor or the network interface is not on this
  /// machine, the message lists the names there are.
  Reader(std::optional<std::string_view> sensor, std::string_view interface);

  /// Sorted.
  static std::vector<std::string> sensors();

  /// Sorted.
  static std::vector<std::string> interfaces();

  /// @throw std::runtime_error if a file of `/proc` cannot be read.
  Reading read() const;
};

}  // namespace nanometric::host::linux
