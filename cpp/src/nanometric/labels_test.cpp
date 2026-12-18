#include "nanometric/labels.hpp"

#include <gtest/gtest.h>

#include <string_view>

namespace nanometric {

TEST(Labels, Format) {
  struct Case {
    std::string_view name;
    Labels labels;
    std::string_view expected;
  };
  const Case cases[] = {
      {"none", {}, ""},
      {"one", {{"venue", "okx"}}, "venue=okx"},
      {"registration order", {{"venue", "okx"}, {"conn", "1"}}, "venue=okx conn=1"},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.name);
    EXPECT_EQ(c.labels.format(), c.expected);
  }
}

}  // namespace nanometric
