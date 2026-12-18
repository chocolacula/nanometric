#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "nanometric/counter.hpp"
#include "nanometric/gauge.hpp"
#include "nanometric/histogram.hpp"
#include "nanometric/unit.hpp"

namespace nanometric {

namespace {

/// Each name is 1000 times the previous one. A leading space separates a named unit.
std::span<const std::string_view> names(Unit unit) {
  static constexpr std::string_view kNone[] = {"", "k", "M", "G"};
  static constexpr std::string_view kNs[] = {" ns", " µs", " ms", " s"};
  static constexpr std::string_view kMb[] = {" MB", " GB", " TB"};
  static constexpr std::string_view kBytes[] = {" B", " kB", " MB", " GB", " TB"};
  static constexpr std::string_view kPct[] = {" %"};
  static constexpr std::string_view kC[] = {" °C"};
  switch (unit) {
    case Unit::kNone:
      return kNone;
    case Unit::kNs:
      return kNs;
    case Unit::kMb:
      return kMb;
    case Unit::kBytes:
      return kBytes;
    case Unit::kPct:
      return kPct;
    case Unit::kC:
      return kC;
  }
  std::unreachable();
}

/// Appends `x` scaled and rounded, followed by the name of its scale.
void append_number(std::string& text, double x, Unit unit) {
  const auto unit_names = names(unit);
  std::size_t scale = 0;
  while (scale + 1 < unit_names.size() && std::abs(x) >= 1000.0) {
    x /= 1000.0;
    ++scale;
  }

  // 3 significant digits without trailing zeros, no decimals from 100, ties to even.
  if (x == 0.0) {
    text += '0';
  } else {
    const auto digits = static_cast<int>(std::floor(std::log10(std::abs(x))));
    const int decimals = std::max(2 - digits, 0);
    // Enough for any double in fixed notation.
    std::array<char, 400> buffer{};

    auto* const end =
        std::to_chars(buffer.begin(), buffer.end(), x, std::chars_format::fixed, decimals).ptr;
    std::string_view number(buffer.begin(), end);
    if (number.contains('.')) {
      number.remove_suffix(number.size() - number.find_last_not_of('0') - 1);
      if (number.ends_with('.')) {
        number.remove_suffix(1);
      }
    }
    text += number;
  }
  text += unit_names[scale];
}

}  // namespace

void counter::Value::format_to(std::string& text) const {
  append_number(text, static_cast<double>(total), unit);
  if (per != Per::kNone) {
    text += " · ";
    append_number(text, rate, unit);
    text += per == Per::kSecond ? "/s" : "/min";
  }
}

std::string counter::Value::format() const {
  std::string text;
  format_to(text);
  return text;
}

void gauge::Value::format_to(std::string& text) const {
  append_number(text, current, unit);
}

std::string gauge::Value::format() const {
  std::string text;
  format_to(text);
  return text;
}

void histogram::Value::format_to(std::string& text) const {
  text += "n ";
  append_number(text, static_cast<double>(count), Unit::kNone);
  if (count == 0) {
    return;
  }
  const std::pair<std::string_view, double> quantities[] = {
      {"avg", avg},
      {"p50", static_cast<double>(p50)},
      {"p90", static_cast<double>(p90)},
      {"p99", static_cast<double>(p99)},
      {"max", static_cast<double>(max)},
  };
  for (const auto& [name, x] : quantities) {
    text += " · ";
    text += name;
    text += ' ';
    append_number(text, x, unit);
  }
}

std::string histogram::Value::format() const {
  std::string text;
  format_to(text);
  return text;
}

}  // namespace nanometric
