#include "config/config.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

TEST(ConfigTest, GetNeonRectReturnsTheRectAtAValidIndex)
{
    // Arrange
    Config config;
    config.neon.rects.resize(2);
    config.neon.rects[1].intensity = 3.0f;

    // Act
    NeonRectConfig *rect = config.GetNeonRect(1);

    // Assert
    ASSERT_NE(rect, nullptr);
    EXPECT_EQ(rect, &config.neon.rects[1]);
}

TEST(ConfigTest, GetNeonRectIsNullPastTheGroupAndForNegativeIndices)
{
    // Arrange
    Config config; // one default rect

    // Act / Assert
    EXPECT_EQ(config.GetNeonRect(1), nullptr);
    EXPECT_EQ(config.GetNeonRect(100), nullptr);
    EXPECT_EQ(config.GetNeonRect(-1), nullptr);
}

TEST(ConfigTest, ConstGetNeonRectIsNullPastTheGroup)
{
    // Arrange
    const Config config;

    // Act / Assert
    EXPECT_NE(config.GetNeonRect(0), nullptr);
    EXPECT_EQ(config.GetNeonRect(1), nullptr);
}

TEST(ConfigTest, GetNeonRectOrDefaultFallsBackToADefaultRect)
{
    // Arrange
    Config config;
    config.neon.rects[0].intensity = 7.0f;
    const NeonRectConfig defaults;

    // Act / Assert
    EXPECT_FLOAT_EQ(config.GetNeonRectOrDefault(0).intensity, 7.0f);
    EXPECT_EQ(config.GetNeonRectOrDefault(5), defaults);
    EXPECT_EQ(config.GetNeonRectOrDefault(-3), defaults);
}

TEST(ConfigTest, EmptyRectsGroupIsSafeToRead)
{
    // Arrange
    Config config;
    config.neon.rects.clear();

    // Act / Assert
    EXPECT_EQ(config.GetNeonRect(0), nullptr);
    EXPECT_EQ(config.GetShapeOf(NeonRectConfig()).geometry, RectGeometry());
    EXPECT_EQ(config.GetDrawnNeonRectCount(), 0);
}

TEST(ConfigTest, ShapeOfARectIsTheFirstShapeByDefault)
{
    // Arrange
    Config config;
    config.shapes[0].geometry.width = 123.0f;

    // Act / Assert
    EXPECT_FLOAT_EQ(config.GetShapeOf(config.neon.rects[0]).geometry.width, 123.0f);
}

TEST(ConfigTest, DrawnNeonRectCountCapsAtMaxNeonRects)
{
    // Arrange
    Config config;
    config.neon.rects.resize(MAX_NEON_RECTS + 3);

    // Act / Assert
    EXPECT_EQ(config.GetDrawnNeonRectCount(), MAX_NEON_RECTS);
    config.neon.rects.resize(2);
    EXPECT_EQ(config.GetDrawnNeonRectCount(), 2);
}

TEST(ConfigTest, IsAnyNeonEnabledIsFalseWhenTheLayerIsOff)
{
    // Arrange
    Config config;
    config.neon.enable = false;

    // Act / Assert
    EXPECT_FALSE(config.IsAnyNeonEnabled());
}

TEST(ConfigTest, IsAnyNeonEnabledIsFalseWhenEveryRectIsOff)
{
    // Arrange
    Config config;
    config.neon.enable = true;
    config.neon.rects.resize(2);
    config.neon.rects[0].enable = false;
    config.neon.rects[1].enable = false;

    // Act / Assert
    EXPECT_FALSE(config.IsAnyNeonEnabled());
}

TEST(ConfigTest, IsAnyNeonEnabledIsTrueWithOneRectOn)
{
    // Arrange
    Config config;
    config.neon.enable = true;
    config.neon.rects.resize(2);
    config.neon.rects[0].enable = false;
    config.neon.rects[1].enable = true;

    // Act / Assert
    EXPECT_TRUE(config.IsAnyNeonEnabled());
}

TEST(ConfigTest, IsAnyNeonEnabledIgnoresRectsPastTheCap)
{
    // Arrange: only a rect past MAX_NEON_RECTS is on, and it is not drawn.
    Config config;
    config.neon.enable = true;
    config.neon.rects.resize(MAX_NEON_RECTS + 1);
    for (auto &rect : config.neon.rects)
    {
        rect.enable = false;
    }
    config.neon.rects.back().enable = true;

    // Act / Assert
    EXPECT_FALSE(config.IsAnyNeonEnabled());
}

TEST(ConfigTest, EqualityHoldsForCopiesAndSeesATopLevelChange)
{
    // Arrange
    Config a;
    Config b = a;

    // Act / Assert
    EXPECT_EQ(a, b);
    b.neon.rects[0].intensity += 1.0f;
    EXPECT_NE(a, b);
}

TEST(ConfigTest, EqualityNoticesAChangeToAnArcsColourStop)
{
    // Arrange
    Config a;
    a.neon.rects[0].arcs[0].colorStops = {{0.0f, {1, 0, 0, 1}}, {1.0f, {0, 0, 1, 1}}};
    Config b = a;
    ASSERT_EQ(a, b);

    // Act
    b.neon.rects[0].arcs[0].colorStops[1].color.g = 0.5f;

    // Assert
    EXPECT_NE(a, b);
}

TEST(ConfigTest, EqualityNoticesAddingARect)
{
    // Arrange
    Config a;
    Config b = a;

    // Act
    b.neon.rects.emplace_back();

    // Assert
    EXPECT_NE(a, b);
}

TEST(ConfigTest, EqualityNoticesAChangeToASegmentsColourStop)
{
    // Arrange
    Config a;
    SegmentBoost s;
    s.colorStops = {{0.0f, {1, 1, 1, 1}}};
    a.neon.rects[0].segmentBoosts.push_back(s);
    Config b = a;

    // Act
    b.neon.rects[0].segmentBoosts[0].colorStops[0].position = 0.25f;

    // Assert
    EXPECT_NE(a, b);
}

TEST(ConfigTest, EqualityNoticesAChangeToEachTopLevelMember)
{
    // Arrange
    const Config base;

    // Act
    Config neonEnable = base;
    neonEnable.neon.enable = !neonEnable.neon.enable;
    Config neonScale = base;
    neonScale.neon.resolutionScale = 0.25f;
    Config debug = base;
    debug.debug.enable = !debug.debug.enable;
    Config droplets = base;
    droplets.droplets.amount += 0.1f;
    Config flare = base;
    flare.lensFlare.perimeterOffset += 5.0f;
    Config spot = base;
    spot.spotlight.enable = !spot.spotlight.enable;

    // Assert
    EXPECT_NE(base, neonEnable);
    EXPECT_NE(base, neonScale);
    EXPECT_NE(base, debug);
    EXPECT_NE(base, droplets);
    EXPECT_NE(base, flare);
    EXPECT_NE(base, spot);
}

TEST(ConfigTest, EqualityNoticesDifferentRectCounts)
{
    // Arrange
    Config one;
    Config two;
    two.neon.rects.resize(2);

    // Act / Assert
    EXPECT_NE(one, two);
    EXPECT_FALSE(one == two);
}
