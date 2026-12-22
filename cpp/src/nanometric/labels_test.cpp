#include "nanometric/labels.hpp"

#include <gtest/gtest.h>

#include <string_view>

namespace nanometric {

TEST(Labels, Format) {
  auto check = [](std::string_view name, const Labels& labels, std::string_view expected) {
    SCOPED_TRACE(name);
    EXPECT_EQ(labels.format(), expected);
  };
  check("none", {}, "");
  check("one", {{"venue", "okx"}}, "venue=okx");
  check("registration order", {{"venue", "okx"}, {"conn", "1"}}, "venue=okx conn=1");
}

}  // namespace nanometric
