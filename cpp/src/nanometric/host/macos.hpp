#pragma once

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDEventSystemClient.h>
#include <IOKit/hidsystem/IOHIDServiceClient.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <unistd.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nanometric/host.hpp"

namespace nanometric::host::macos {

/// Owns one reference to a Core Foundation object.
template <typename T>
class Cf {
  T ref_ = nullptr;

 public:
  Cf() = default;

  /// Takes over a reference the caller owns, as one from a create or copy function.
  explicit Cf(T ref) : ref_(ref) {
  }

  Cf(const Cf&) = delete;
  Cf& operator=(const Cf&) = delete;

  Cf(Cf&& other) noexcept : ref_(std::exchange(other.ref_, nullptr)) {
  }

  Cf& operator=(Cf&& other) noexcept {
    std::swap(ref_, other.ref_);
    return *this;
  }

  ~Cf() {
    if (ref_ != nullptr) {
      CFRelease(ref_);
    }
  }

  /// Takes a reference of its own to an object the caller does not own.
  static Cf retain(T ref) {
    CFRetain(ref);
    return Cf(ref);
  }

  T get() const {
    return ref_;
  }

  explicit operator bool() const {
    return ref_ != nullptr;
  }
};

/// Owns one IOKit object.
class IoObject {
  io_object_t object_ = 0;

 public:
  IoObject() = default;

  explicit IoObject(io_object_t object) : object_(object) {
  }

  IoObject(const IoObject&) = delete;
  IoObject& operator=(const IoObject&) = delete;

  IoObject(IoObject&& other) noexcept : object_(std::exchange(other.object_, 0)) {
  }

  IoObject& operator=(IoObject&& other) noexcept {
    std::swap(object_, other.object_);
    return *this;
  }

  ~IoObject() {
    if (object_ != 0) {
      IOObjectRelease(object_);
    }
  }

  io_object_t get() const {
    return object_;
  }

  explicit operator bool() const {
    return object_ != 0;
  }
};

/// Owns a send right to the host port.
class HostPort {
  mach_port_t port_ = mach_host_self();

 public:
  HostPort() = default;
  HostPort(const HostPort&) = delete;
  HostPort& operator=(const HostPort&) = delete;

  ~HostPort() {
    mach_port_deallocate(mach_task_self(), port_);
  }

  mach_port_t get() const {
    return port_;
  }
};

/// The CPU time of the whole machine.
class Processor {
  HostPort host_;
  std::uint64_t tick_ns_;

 public:
  Processor();

  /// @throw std::runtime_error if the load cannot be read.
  void read(Reading& reading) const;
};

/// The CPU time and memory of this process.
class Process {
  pid_t pid_;
  mach_timebase_info_data_t timebase_;

 public:
  Process();

  /// @throw std::runtime_error if the process cannot be read.
  void read(Reading& reading) const;
};

/// The memory of the whole machine, used as Activity Monitor counts it.
class Memory {
  HostPort host_;
  std::uint64_t page_size_;
  std::uint64_t total_;

 public:
  Memory();

  /// @throw std::runtime_error if the memory cannot be read.
  void read(Reading& reading) const;
};

/// The disks of the local mounted volumes, each counted once.
class Disks {
  std::vector<IoObject> drivers_;

  /// Nothing when the volume has no driver.
  static IoObject driver(const std::string& bsd_name);

 public:
  Disks();

  void read(Reading& reading) const;
};

/// One network interface, with 64-bit counters.
class Network {
  unsigned index_;

 public:
  /// @throw std::invalid_argument if the interface is not on this machine, the message
  /// lists the names there are.
  explicit Network(std::string_view name);

  /// Sorted.
  static std::vector<std::string> names();

  /// Reads zero for an interface gone since.
  void read(Reading& reading) const;
};

/// One temperature sensor of Apple Silicon.
class TempSensor {
  Cf<IOHIDEventSystemClientRef> client_;
  Cf<IOHIDServiceClientRef> service_;

  TempSensor(Cf<IOHIDEventSystemClientRef> client, Cf<IOHIDServiceClientRef> service);

  /// The sensors by name, the first of a name only.
  static std::vector<std::pair<std::string, Cf<IOHIDServiceClientRef>>> all(
      IOHIDEventSystemClientRef client);

 public:
  /// Sorted, empty on an Intel Mac.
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

  /// @throw std::runtime_error if the operating system cannot be read.
  Reading read() const;
};

}  // namespace nanometric::host::macos
