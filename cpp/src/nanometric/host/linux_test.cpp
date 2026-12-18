#include "nanometric/host/linux.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nanometric::host::linux {
namespace {

std::string joined(const std::vector<std::string>& names) {
  std::string result;
  for (const auto& name : names) {
    result += result.empty() ? name : ", " + name;
  }
  return result;
}

TEST(Linux, Unknown) {
  auto check = [](std::string_view name,
                  std::optional<std::string_view> sensor,
                  std::string_view interface,
                  const std::string& expected) {
    SCOPED_TRACE(name);
    try {
      const Reader reader(sensor, interface);
      ADD_FAILURE() << "no exception";
    } catch (const std::invalid_argument& error) {
      EXPECT_EQ(error.what(), expected);
    }
  };
  check("sensor", "cpu", "lo", "no sensor \"cpu\", there are: " + joined(Reader::sensors()));
  check("interface",
        std::nullopt,
        "wlan9",
        "no network interface \"wlan9\", there are: " + joined(Reader::interfaces()));
}

TEST(Linux, Read) {
  const Reader reader(std::nullopt, "lo");
  const Reading before = reader.read();
  const Reading after = reader.read();

  EXPECT_LE(before.cpu_busy, before.cpu_total);
  EXPECT_GT(before.ram_used, 0);
  EXPECT_LE(before.ram_used, before.ram_total);
  EXPECT_GT(before.ram_process, 0);
  EXPECT_EQ(before.temperature, std::nullopt);

  EXPECT_LE(before.cpu_total, after.cpu_total);
  EXPECT_LE(before.cpu_process, after.cpu_process);
  EXPECT_EQ(before.ram_total, after.ram_total);
  EXPECT_LE(before.disk_read, after.disk_read);
  EXPECT_LE(before.disk_written, after.disk_written);
  EXPECT_LE(before.net_rx, after.net_rx);
  EXPECT_LE(before.net_tx, after.net_tx);
}

TEST(Linux, Temperature) {
  // A container or a virtual machine has no sensors.
  for (const auto& sensor : Reader::sensors()) {
    SCOPED_TRACE(sensor);
    const auto temperature = Reader(sensor, "lo").read().temperature;
    ASSERT_TRUE(temperature.has_value());
    EXPECT_GT(*temperature, -50);
    EXPECT_LT(*temperature, 150);
  }
}

}  // namespace
}  // namespace nanometric::host::linux
