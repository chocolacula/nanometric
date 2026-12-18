#pragma once

#include <atomic>
#include <cstddef>

namespace nanometric {

/// The pair of 64-byte cache lines x86 fetches together.
inline constexpr std::size_t kCacheLine = 128;

/// An atomic on cache lines of its own, so threads writing its neighbors do not slow
/// each other down.
template <typename T>
struct alignas(kCacheLine) Padded : std::atomic<T> {};

}  // namespace nanometric
