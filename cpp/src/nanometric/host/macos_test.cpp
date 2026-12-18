#include "nanometric/host/macos.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nanometric::host::macos {
namespace {

std::string joined(const std::vector<std::string>& names) {
  std::string result;
  for (const auto& name : names) {
    result += result.empty() ? name : ", " + name;
  }
  return result;
}

TEST(Macos, Unknown) {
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
  check("sensor", "cpu", "lo0", "no sensor \"cpu\", there are: " + joined(Reader::sensors()));
  check("interface",
        std::nullopt,
        "wlan0",
        "no network interface \"wlan0\", there are: " + joined(Reader::interfaces()));
}

TEST(Macos, Read) {
  const Reader reader(std::nullopt, "lo0");
  const Reading before = reader.read();
  const Reading after = reader.read();

  EXPECT_LE(before.cpu_busy, before.cpu_total);
  EXPECT_GT(before.cpu_process, 0);
  EXPECT_GT(before.ram_used, 0);
  EXPECT_LE(before.ram_used, before.ram_total);
  EXPECT_GT(before.ram_process, 0);
  EXPECT_GT(before.disk_read, 0);
  EXPECT_EQ(before.temperature, std::nullopt);

  EXPECT_LE(before.cpu_total, after.cpu_total);
  EXPECT_LE(before.cpu_process, after.cpu_process);
  EXPECT_EQ(before.ram_total, after.ram_total);
  EXPECT_LE(before.disk_read, after.disk_read);
  EXPECT_LE(before.disk_written, after.disk_written);
  EXPECT_LE(before.net_rx, after.net_rx);
  EXPECT_LE(before.net_tx, after.net_tx);
}

TEST(Macos, Temperature) {
  // Some sensors report nothing, as the ambient light one.
  int read = 0;
  for (const auto& sensor : Reader::sensors()) {
    SCOPED_TRACE(sensor);
    const auto temperature = Reader(sensor, "lo0").read().temperature;
    if (temperature) {
      ++read;
      EXPECT_GT(*temperature, -50);
      EXPECT_LT(*temperature, 150);
    }
  }
  if (!Reader::sensors().empty()) {
    EXPECT_GT(read, 0);
  }
}

}  // namespace
}  // namespace nanometric::host::macos
