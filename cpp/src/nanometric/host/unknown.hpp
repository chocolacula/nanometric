#pragma once

#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace nanometric::host {

/// The message for a sensor or network interface that is not on the machine.
inline std::string unknown(std::string_view what,
                           std::string_view name,
                           const std::vector<std::string>& known) {
  std::string list;
  for (const auto& item : known) {
    list += list.empty() ? item : ", " + item;
  }
  return std::format("no {} \"{}\", there are: {}", what, name, list);
}

}  // namespace nanometric::host
