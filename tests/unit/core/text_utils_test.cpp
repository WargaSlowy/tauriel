#include "tauriel/core/text_utils.hpp"

#include <gtest/gtest.h>

namespace {

using tauriel::PathBase;

TEST(PathBase, BasenameExtraction) {
  EXPECT_EQ(PathBase("../../../../bus/pci/drivers/rtw89_8852be"),
            "rtw89_8852be");
  EXPECT_EQ(PathBase("../../../0000:02:00.0"), "0000:02:00.0");
  EXPECT_EQ(PathBase("eth0"), "eth0");
  EXPECT_EQ(PathBase(""), "");
  EXPECT_EQ(PathBase("/"), "");
}

}  // namespace
