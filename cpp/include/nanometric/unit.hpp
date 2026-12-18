#pragma once

#include <cstdint>

namespace nanometric {

enum class Unit : std::uint8_t {
  kNone,
  kNs,
  kMb,
  kBytes,
  kPct,
  kC,
};

}  // namespace nanometric
