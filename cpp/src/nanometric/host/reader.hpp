#pragma once

#if defined(__linux__)
#include "nanometric/host/linux.hpp"
#elif defined(__APPLE__)
#include "nanometric/host/macos.hpp"
#endif

namespace nanometric::host {

#if defined(__linux__)
using Reader = linux::Reader;
#elif defined(__APPLE__)
using Reader = macos::Reader;
#endif

}  // namespace nanometric::host
