#include "nanometric/host/macos.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDEventSystemClient.h>
#include <IOKit/hidsystem/IOHIDServiceClient.h>
#include <IOKit/storage/IOBlockStorageDriver.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <net/if.h>
#include <net/if_mib.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "nanometric/host/unknown.hpp"

// Private to IOKit. The public simple client lists the sensors but reads none of them.
// NOLINTBEGIN(readability-identifier-naming, bugprone-reserved-identifier)
extern "C" {
using IOHIDEventRef = struct __IOHIDEvent*;
IOHIDEventSystemClientRef IOHIDEventSystemClientCreate(CFAllocatorRef allocator);
IOHIDEventRef IOHIDServiceClientCopyEvent(IOHIDServiceClientRef service,
                                          std::int64_t type,
                                          std::int32_t options,
                                          std::int64_t timestamp);
double IOHIDEventGetFloatValue(IOHIDEventRef event, std::uint32_t field);
}
// NOLINTEND(readability-identifier-naming, bugprone-reserved-identifier)

namespace nanometric::host::macos {
namespace {

constexpr std::int64_t kTemperatureEvent = 15;
constexpr std::uint32_t kTemperatureField = kTemperatureEvent << 16;
constexpr std::uint32_t kAppleVendorPage = 0xff00;
constexpr std::uint32_t kTemperatureUsage = 5;
constexpr std::uint64_t kNsPerSecond = 1'000'000'000;

std::string text(CFStringRef string) {
  const CFIndex size =
      CFStringGetMaximumSizeForEncoding(CFStringGetLength(string), kCFStringEncodingUTF8) + 1;
  std::string result(static_cast<std::size_t>(size), '\0');
  if (CFStringGetCString(string, result.data(), size, kCFStringEncodingUTF8) == 0) {
    return {};
  }
  result.resize(std::char_traits<char>::length(result.c_str()));
  return result;
}

std::uint64_t number(CFDictionaryRef dictionary, CFStringRef key) {
  const auto* const value = static_cast<CFNumberRef>(CFDictionaryGetValue(dictionary, key));
  std::int64_t result = 0;
  if (value != nullptr && CFGetTypeID(value) == CFNumberGetTypeID()) {
    CFNumberGetValue(value, kCFNumberSInt64Type, &result);
  }
  return static_cast<std::uint64_t>(result);
}

}  // namespace

Processor::Processor() : tick_ns_(kNsPerSecond / static_cast<std::uint64_t>(sysconf(_SC_CLK_TCK))) {
}

void Processor::read(Reading& reading) const {
  natural_t count = 0;
  processor_info_array_t info = nullptr;
  mach_msg_type_number_t size = 0;
  if (host_processor_info(host_.get(), PROCESSOR_CPU_LOAD_INFO, &count, &info, &size) !=
      KERN_SUCCESS) {
    throw std::runtime_error("cannot read the processor load");
  }
  const auto* load = reinterpret_cast<const processor_cpu_load_info_data_t*>(info);
  std::uint64_t busy = 0;
  std::uint64_t idle = 0;
  for (natural_t cpu = 0; cpu < count; ++cpu) {
    const auto& ticks = load[cpu].cpu_ticks;
    busy += std::uint64_t{ticks[CPU_STATE_USER]} + ticks[CPU_STATE_SYSTEM] + ticks[CPU_STATE_NICE];
    idle += ticks[CPU_STATE_IDLE];
  }
  vm_deallocate(mach_task_self(),
                reinterpret_cast<vm_address_t>(info),
                static_cast<vm_size_t>(size) * sizeof(integer_t));
  reading.cpu_busy = busy * tick_ns_;
  reading.cpu_total = (busy + idle) * tick_ns_;
}

Process::Process() : pid_(getpid()), timebase_{} {
  mach_timebase_info(&timebase_);
}

void Process::read(Reading& reading) const {
  proc_taskinfo info{};
  if (proc_pidinfo(pid_, PROC_PIDTASKINFO, 0, &info, sizeof(info)) != sizeof(info)) {
    throw std::runtime_error("cannot read the process");
  }
  // Mach time units, not nanoseconds.
  const std::uint64_t time = info.pti_total_user + info.pti_total_system;
  reading.cpu_process = (time / timebase_.denom * timebase_.numer) +
                        (time % timebase_.denom * timebase_.numer / timebase_.denom);
  reading.ram_process = info.pti_resident_size;
}

Memory::Memory() : page_size_(static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE))), total_(0) {
  std::size_t size = sizeof(total_);
  if (sysctlbyname("hw.memsize", &total_, &size, nullptr, 0) != 0) {
    throw std::runtime_error("cannot read the memory size");
  }
}

void Memory::read(Reading& reading) const {
  vm_statistics64_data_t stat{};
  mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
  if (host_statistics64(
          host_.get(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stat), &count) !=
      KERN_SUCCESS) {
    throw std::runtime_error("cannot read the memory");
  }
  // App memory, wired and compressed, as Activity Monitor shows it.
  const std::uint64_t internal = stat.internal_page_count > stat.purgeable_count
                                     ? stat.internal_page_count - stat.purgeable_count
                                     : 0;
  reading.ram_total = total_;
  reading.ram_used = (internal + stat.wire_count + stat.compressor_page_count) * page_size_;
}

Disks::Disks() {
  const int count = getfsstat(nullptr, 0, MNT_NOWAIT);
  std::vector<struct statfs> volumes(static_cast<std::size_t>(std::max(count, 0)));
  const int read = getfsstat(
      volumes.data(), static_cast<int>(volumes.size() * sizeof(struct statfs)), MNT_NOWAIT);
  volumes.resize(static_cast<std::size_t>(std::max(read, 0)));

  std::vector<std::uint64_t> ids;
  for (const auto& volume : volumes) {
    const std::string_view device = volume.f_mntfromname;
    if ((volume.f_flags & MNT_LOCAL) == 0 || !device.starts_with("/dev/")) {
      continue;
    }
    IoObject found = driver(std::string(device.substr(5)));
    std::uint64_t id = 0;
    if (!found || IORegistryEntryGetRegistryEntryID(found.get(), &id) != KERN_SUCCESS ||
        std::ranges::find(ids, id) != ids.end()) {
      continue;
    }
    ids.push_back(id);
    drivers_.push_back(std::move(found));
  }
}

IoObject Disks::driver(const std::string& bsd_name) {
  // Takes the matching dictionary.
  IoObject entry(IOServiceGetMatchingService(
      kIOMainPortDefault, IOBSDNameMatching(kIOMainPortDefault, 0, bsd_name.c_str())));
  while (entry && IOObjectConformsTo(entry.get(), kIOBlockStorageDriverClass) == 0) {
    io_registry_entry_t parent = 0;
    if (IORegistryEntryGetParentEntry(entry.get(), kIOServicePlane, &parent) != KERN_SUCCESS) {
      return {};
    }
    entry = IoObject(parent);
  }
  return entry;
}

void Disks::read(Reading& reading) const {
  for (const auto& found : drivers_) {
    const Cf statistics(static_cast<CFDictionaryRef>(IORegistryEntryCreateCFProperty(
        found.get(), CFSTR(kIOBlockStorageDriverStatisticsKey), kCFAllocatorDefault, 0)));
    if (!statistics || CFGetTypeID(statistics.get()) != CFDictionaryGetTypeID()) {
      continue;
    }
    reading.disk_read +=
        number(statistics.get(), CFSTR(kIOBlockStorageDriverStatisticsBytesReadKey));
    reading.disk_written +=
        number(statistics.get(), CFSTR(kIOBlockStorageDriverStatisticsBytesWrittenKey));
  }
}

Network::Network(std::string_view name) : index_(if_nametoindex(std::string(name).c_str())) {
  if (index_ == 0) {
    throw std::invalid_argument(unknown("network interface", name, names()));
  }
}

std::vector<std::string> Network::names() {
  std::vector<std::string> result;
  struct if_nameindex* all = if_nameindex();
  if (all == nullptr) {
    return result;
  }
  for (const struct if_nameindex* item = all; item->if_index != 0; ++item) {
    result.emplace_back(item->if_name);
  }
  if_freenameindex(all);
  std::ranges::sort(result);
  result.erase(std::ranges::unique(result).begin(), result.end());
  return result;
}

void Network::read(Reading& reading) const {
  int name[] = {
      CTL_NET, PF_LINK, NETLINK_GENERIC, IFMIB_IFDATA, static_cast<int>(index_), IFDATA_GENERAL};
  ifmibdata data{};
  std::size_t size = sizeof(data);
  if (sysctl(name, std::size(name), &data, &size, nullptr, 0) == 0) {
    reading.net_rx = data.ifmd_data.ifi_ibytes;
    reading.net_tx = data.ifmd_data.ifi_obytes;
  }
}

TempSensor::TempSensor(Cf<IOHIDEventSystemClientRef> client, Cf<IOHIDServiceClientRef> service) :
    client_(std::move(client)), service_(std::move(service)) {
}

std::vector<std::pair<std::string, Cf<IOHIDServiceClientRef>>> TempSensor::all(
    IOHIDEventSystemClientRef client) {
  std::vector<std::pair<std::string, Cf<IOHIDServiceClientRef>>> result;
  const Cf services(IOHIDEventSystemClientCopyServices(client));
  if (!services) {
    return result;
  }
  for (CFIndex i = 0; i < CFArrayGetCount(services.get()); ++i) {
    // CFArray hands out every element as const void*, whatever its type.
    auto* const service = static_cast<IOHIDServiceClientRef>(
        const_cast<void*>(  // NOLINT(cppcoreguidelines-pro-type-const-cast)
            CFArrayGetValueAtIndex(services.get(), i)));
    if (IOHIDServiceClientConformsTo(service, kAppleVendorPage, kTemperatureUsage) == 0) {
      continue;
    }
    const Cf product(IOHIDServiceClientCopyProperty(service, CFSTR("Product")));
    if (!product || CFGetTypeID(product.get()) != CFStringGetTypeID()) {
      continue;
    }
    std::string name = text(static_cast<CFStringRef>(product.get()));
    if (!name.empty() &&
        std::ranges::find(result, name, &decltype(result)::value_type::first) == result.end()) {
      result.emplace_back(std::move(name), Cf<IOHIDServiceClientRef>::retain(service));
    }
  }
  return result;
}

std::vector<std::string> TempSensor::names() {
  const Cf client(IOHIDEventSystemClientCreate(kCFAllocatorDefault));
  std::vector<std::string> result;
  if (!client) {
    return result;
  }
  for (auto& [name, service] : all(client.get())) {
    result.push_back(std::move(name));
  }
  std::ranges::sort(result);
  return result;
}

std::optional<TempSensor> TempSensor::find(std::string_view name) {
  Cf client(IOHIDEventSystemClientCreate(kCFAllocatorDefault));
  if (!client) {
    return std::nullopt;
  }
  for (auto& [found, service] : all(client.get())) {
    if (found == name) {
      return TempSensor(std::move(client), std::move(service));
    }
  }
  return std::nullopt;
}

std::optional<double> TempSensor::temperature() const {
  const Cf event(IOHIDServiceClientCopyEvent(service_.get(), kTemperatureEvent, 0, 0));
  if (!event) {
    return std::nullopt;
  }
  return IOHIDEventGetFloatValue(event.get(), kTemperatureField);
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

}  // namespace nanometric::host::macos
