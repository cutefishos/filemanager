// SPDX-License-Identifier: BSD-3-Clause

#include "views/detailslayout.h"

#include <gtest/gtest.h>

using namespace fm::detailslayout;

TEST(DetailsLayoutTest, TwoColumnsAtNormalWidth)
{
    const auto c = columns(310 - 2 * kMargin, 105, 12);
    EXPECT_FALSE(c.stacked);
    EXPECT_EQ(c.caption, 105);
    EXPECT_EQ(c.caption + c.value + kColumnGap, 310 - 2 * kMargin);
    EXPECT_GE(c.value, 96);
}

TEST(DetailsLayoutTest, NarrowAndLargeTypeStackWithoutOverflow)
{
    for (const auto& c : {columns(180 - 2 * kMargin, 105, 12),
                          columns(310 - 2 * kMargin, 180, 12),
                          columns(310 - 2 * kMargin, 110, 24)}) {
        EXPECT_TRUE(c.stacked);
        EXPECT_EQ(c.caption, c.value);
    }

    for (int width = 180; width <= 420; ++width) {
        const double inner = width - 2 * kMargin;
        for (int caption : {50, 105, 190}) {
            for (double font : {10, 12, 16, 24}) {
                const auto c = columns(inner, caption, font);
                EXPECT_GT(c.caption, 0);
                EXPECT_GT(c.value, 0);
                if (c.stacked) {
                    EXPECT_EQ(c.caption, inner);
                    EXPECT_EQ(c.value, inner);
                } else {
                    EXPECT_LE(c.caption + c.value + kColumnGap, inner);
                    EXPECT_GE(c.caption, caption);
                    EXPECT_GE(c.value, font * 8);
                }
            }
        }
    }
}

TEST(DetailsLayoutTest, PreviewRespondsToAspectAndWidth)
{
    EXPECT_DOUBLE_EQ(previewHeight(274, true, 16.0 / 9), 154.125);
    EXPECT_GT(previewHeight(274, true, 0.75), previewHeight(274, true, 2.0));
    EXPECT_GT(previewHeight(274, true, 1.5), previewHeight(144, true, 1.5));
    EXPECT_DOUBLE_EQ(previewHeight(384, true, 0.1), 280);
    EXPECT_DOUBLE_EQ(previewHeight(144, true, 5), 100);
    EXPECT_DOUBLE_EQ(previewHeight(384, false, 1.5), 116);
}
