#include "util/color-utils.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::ColorUtils;

namespace
{
    constexpr float EPS = 1e-5f;

    void ExpectVec3Near(const glm::vec3 &a, const glm::vec3 &b, float eps = EPS)
    {
        EXPECT_NEAR(a.x, b.x, eps);
        EXPECT_NEAR(a.y, b.y, eps);
        EXPECT_NEAR(a.z, b.z, eps);
    }
} // namespace

TEST(ColorUtilsTest, RgbToHsvOfPrimariesGivesKnownHues)
{
    // Arrange / Act / Assert
    ExpectVec3Near(RgbToHsv({1, 0, 0}), {0.0f, 1.0f, 1.0f});
    ExpectVec3Near(RgbToHsv({0, 1, 0}), {1.0f / 3.0f, 1.0f, 1.0f});
    ExpectVec3Near(RgbToHsv({0, 0, 1}), {2.0f / 3.0f, 1.0f, 1.0f});
}

TEST(ColorUtilsTest, RgbToHsvOfGreyHasZeroSaturationAndTheGreyAsValue)
{
    // Arrange / Act
    const glm::vec3 hsv = RgbToHsv({0.5f, 0.5f, 0.5f});

    // Assert
    // Hue of a grey is not documented, so it is not asserted.
    EXPECT_NEAR(hsv.y, 0.0f, EPS);
    EXPECT_NEAR(hsv.z, 0.5f, EPS);
}

TEST(ColorUtilsTest, HsvRoundTripPreservesColour)
{
    // Arrange
    const glm::vec3 colours[] = {{0.8f, 0.2f, 0.4f}, {0.1f, 0.9f, 0.5f}, {0.3f, 0.3f, 0.9f}, {1.0f, 1.0f, 0.0f}};

    // Act / Assert
    for (const glm::vec3 &c : colours)
    {
        ExpectVec3Near(HsvToRgb(RgbToHsv(c)), c, 1e-4f);
    }
}

TEST(ColorUtilsTest, HslRoundTripPreservesColour)
{
    // Arrange
    const glm::vec3 colours[] = {{0.8f, 0.2f, 0.4f}, {0.1f, 0.9f, 0.5f}, {0.3f, 0.3f, 0.9f}};

    // Act / Assert
    for (const glm::vec3 &c : colours)
    {
        ExpectVec3Near(HslToRgb(RgbToHsl(c)), c, 1e-4f);
    }
}

TEST(ColorUtilsTest, ToByteRoundsToNearestAndClamps)
{
    // Arrange / Act / Assert
    EXPECT_EQ(ToByte(0.0f), 0);
    EXPECT_EQ(ToByte(1.0f), 255);
    EXPECT_EQ(ToByte(0.5f), 128); // 127.5 + 0.5 rounds up
    EXPECT_EQ(ToByte(-1.0f), 0);
    EXPECT_EQ(ToByte(2.0f), 255);
}

TEST(ColorUtilsTest, BlendStopsRgbMidpointIsTheMeanAndAlphaIsLinear)
{
    // Arrange
    const glm::vec4 a(1, 0, 0, 0.0f);
    const glm::vec4 b(0, 0, 1, 1.0f);

    // Act
    const glm::vec4 mid = BlendStops(a, b, 0.5f, BlendSpace::RGB);

    // Assert
    EXPECT_NEAR(mid.r, 0.5f, EPS);
    EXPECT_NEAR(mid.b, 0.5f, EPS);
    EXPECT_NEAR(mid.a, 0.5f, EPS);
}

TEST(ColorUtilsTest, BlendStopsHsvTakesTheShortWayRoundTheHueWheel)
{
    // Arrange: hue 0.9 and 0.1 are 0.2 apart through 0/1, not 0.8 apart.
    const glm::vec4 a(HsvToRgb({0.9f, 1, 1}), 1);
    const glm::vec4 b(HsvToRgb({0.1f, 1, 1}), 1);

    // Act
    const glm::vec4 mid = BlendStops(a, b, 0.5f, BlendSpace::HSV);

    // Assert: midpoint hue is 0.0 (red), not 0.5 (cyan).
    const glm::vec3 hsv = RgbToHsv(glm::vec3(mid));
    EXPECT_TRUE(hsv.x < 0.01f || hsv.x > 0.99f) << "hue " << hsv.x;
}

TEST(ColorUtilsTest, BlendStopsHsvTowardWhiteKeepsTheChromaticHue)
{
    // Arrange: blue to white must not sweep through pink.
    const glm::vec4 blue(0, 0, 1, 1);
    const glm::vec4 white(1, 1, 1, 1);

    // Act
    const glm::vec4 mid = BlendStops(blue, white, 0.5f, BlendSpace::HSV);

    // Assert
    EXPECT_NEAR(RgbToHsv(glm::vec3(mid)).x, 2.0f / 3.0f, 1e-4f);
}

TEST(ColorUtilsTest, SortStopsOrdersByPositionAndIsStableForTies)
{
    // Arrange
    const std::vector<ColorStop> stops = {
        {0.8f, {1, 0, 0, 1}}, {0.2f, {0, 1, 0, 1}}, {0.2f, {0, 0, 1, 1}}};

    // Act
    const std::vector<ColorStop> sorted = SortStops(stops);

    // Assert
    ASSERT_EQ(sorted.size(), 3u);
    EXPECT_FLOAT_EQ(sorted[0].position, 0.2f);
    EXPECT_FLOAT_EQ(sorted[0].color.g, 1.0f); // authored first of the tie
    EXPECT_FLOAT_EQ(sorted[1].color.b, 1.0f);
    EXPECT_FLOAT_EQ(sorted[2].position, 0.8f);
}

TEST(ColorUtilsTest, SampleRingWithNoStopsIsWhiteAndWithOneStopIsThatStop)
{
    // Arrange
    const std::vector<ColorStop> none;
    const std::vector<ColorStop> one = {{0.3f, {0.1f, 0.2f, 0.3f, 0.4f}}};

    // Act / Assert
    EXPECT_EQ(SampleRing(0.5f, none, BlendSpace::RGB), glm::vec4(1.0f));
    EXPECT_EQ(SampleRing(0.9f, one, BlendSpace::RGB), glm::vec4(0.1f, 0.2f, 0.3f, 0.4f));
}

TEST(ColorUtilsTest, SampleRingWrapsPastTheLastStopBackToTheFirst)
{
    // Arrange: red at 0, blue at 0.5; position 0.75 is halfway from blue back to red.
    const std::vector<ColorStop> stops = {{0.0f, {1, 0, 0, 1}}, {0.5f, {0, 0, 1, 1}}};

    // Act
    const glm::vec4 c = SampleRing(0.75f, stops, BlendSpace::RGB);

    // Assert
    EXPECT_NEAR(c.r, 0.5f, 1e-4f);
    EXPECT_NEAR(c.b, 0.5f, 1e-4f);
}

TEST(ColorUtilsTest, SampleSpanHoldsTheEndColoursOutsideTheStops)
{
    // Arrange: stops at 0.2 and 0.8, inside both ends.
    const std::vector<ColorStop> stops = {{0.2f, {1, 0, 0, 1}}, {0.8f, {0, 0, 1, 1}}};

    // Act
    const glm::vec4 head = SampleSpan(0.0f, stops, BlendSpace::RGB);
    const glm::vec4 tail = SampleSpan(1.0f, stops, BlendSpace::RGB);
    const glm::vec4 mid = SampleSpan(0.5f, stops, BlendSpace::RGB);

    // Assert
    EXPECT_EQ(head, glm::vec4(1, 0, 0, 1));
    EXPECT_EQ(tail, glm::vec4(0, 0, 1, 1));
    EXPECT_NEAR(mid.r, 0.5f, 1e-4f);
}

TEST(ColorUtilsTest, SampleRingBlendsAcrossTheWrapWhereSampleSpanHolds)
{
    // Arrange
    const std::vector<ColorStop> stops = {{0.2f, {1, 0, 0, 1}}, {0.8f, {0, 0, 1, 1}}};

    // Act
    const glm::vec4 ring = SampleRing(0.0f, stops, BlendSpace::RGB);
    const glm::vec4 span = SampleSpan(0.0f, stops, BlendSpace::RGB);

    // Assert: the ring is halfway round the wrap, a purple; the span is red.
    EXPECT_NE(ring, span);
    EXPECT_NEAR(ring.r, 0.5f, 1e-4f);
    EXPECT_NEAR(ring.b, 0.5f, 1e-4f);
}

TEST(ColorUtilsTest, BakeRingWrapsAStopWholeLapsAway)
{
    // Arrange: binary fractions, so a lap adds no rounding.
    const std::vector<ColorStop> inRange = {{0.125f, {1, 0, 0, 1}}, {0.5f, {0, 0, 1, 1}}, {0.75f, {0, 1, 0, 1}}};
    const std::vector<float> expected = BakeRing(inRange, BlendSpace::RGB, 64);

    for (const float laps : {-3.0f, -1.0f, 1.0f, 2.0f})
    {
        // Act: only the middle stop moves, so the order in the list changes too.
        std::vector<ColorStop> moved = inRange;
        moved[1].position += laps;

        // Assert
        EXPECT_EQ(BakeRing(moved, BlendSpace::RGB, 64), expected) << laps << " laps";
    }
}

TEST(ColorUtilsTest, BakeRingKeepsAStopAtOneAfterTheOthers)
{
    // Arrange: 1 is the ring's end, not its start: moved to 0 it would tie with the
    // first stop and turn the ramp into a hard edge.
    const std::vector<ColorStop> stops = {{0.0f, {1, 0, 0, 1}}, {1.0f, {0, 0, 1, 1}}};

    // Act
    const std::vector<float> ring = BakeRing(stops, BlendSpace::RGB, 4);

    // Assert: red at 0, halfway to blue at 0.5.
    EXPECT_NEAR(ring[0], 1.0f, EPS);
    EXPECT_NEAR(ring[2 * 4 + 0], 0.5f, EPS);
    EXPECT_NEAR(ring[2 * 4 + 2], 0.5f, EPS);
}

TEST(ColorUtilsTest, BakeRingIsFiniteForTheLargestPositions)
{
    // Arrange: what SetConfig turns an infinite position into.
    const float huge = std::numeric_limits<float>::max();
    for (const float position : {huge, -huge})
    {
        const std::vector<ColorStop> stops = {{position, {1, 0, 0, 1}}, {0.5f, {0, 0, 1, 1}}};

        // Act / Assert
        for (const float channel : BakeRing(stops, BlendSpace::RGB, 64))
        {
            ASSERT_TRUE(std::isfinite(channel)) << position;
        }
    }
}

TEST(ColorUtilsTest, BlendStopsHslRedToGreenMidpointIsYellow)
{
    // Arrange: hues 0 and 1/3 at full saturation, lightness 0.5.
    const glm::vec4 red(1, 0, 0, 1);
    const glm::vec4 green(0, 1, 0, 1);

    // Act
    const glm::vec4 mid = BlendStops(red, green, 0.5f, BlendSpace::HSL);

    // Assert: hue 1/6 is yellow.
    EXPECT_NEAR(mid.r, 1.0f, 1e-4f);
    EXPECT_NEAR(mid.g, 1.0f, 1e-4f);
    EXPECT_NEAR(mid.b, 0.0f, 1e-4f);
}

TEST(ColorUtilsTest, HsvToRgbTakesAHueJustBelowZeroAsRed)
{
    // Arrange: so small that hue - floor(hue) rounds to exactly 1
    const float hue = -1e-9f;

    // Act / Assert
    ExpectVec3Near(HsvToRgb({hue, 1.0f, 1.0f}), {1.0f, 0.0f, 0.0f});
}

TEST(ColorUtilsTest, BakeRingHsvBlendAcrossRedStaysRed)
{
    // Arrange: hues g/6 either side of 0, so the midpoint of each ramp is red
    for (int i = 1; i < 256; ++i)
    {
        const float g = static_cast<float>(i) / 255.0f * 0.5f;
        const std::vector<ColorStop> stops = {{0.0f, {1, g, 0, 1}}, {0.5f, {1, 0, g, 1}}};

        // Act
        const std::vector<float> ring = BakeRing(stops, BlendSpace::HSV, 256);

        // Assert
        EXPECT_NEAR(ring[64 * 4 + 0], 1.0f, EPS) << "g = " << g;
        EXPECT_NEAR(ring[64 * 4 + 1], 0.0f, EPS) << "g = " << g;
        EXPECT_NEAR(ring[64 * 4 + 2], 0.0f, EPS) << "g = " << g;
    }
}

TEST(ColorUtilsTest, BlendStopsHslTakesAColourOutsideTheRangeAsItsClampedSelf)
{
    // Arrange: what an ADD animation can write; max + min is 2, above 2, 0 and below 0
    const glm::vec4 blue(0.0f, 0.0f, 1.0f, 1.0f);
    const std::vector<glm::vec4> colours = {
        {1.5f, 0.5f, 0.5f, 1.0f}, {1.5f, 0.6f, 0.6f, 1.0f}, {0.5f, -0.5f, 0.0f, 1.0f}, {0.2f, -0.6f, 0.0f, 1.0f}};

    for (const glm::vec4 &colour : colours)
    {
        const glm::vec4 clamped = glm::clamp(colour, 0.0f, 1.0f);
        for (const float t : {0.0f, 0.25f, 0.5f, 1.0f})
        {
            // Act
            const glm::vec4 mixed = BlendStops(colour, blue, t, BlendSpace::HSL);

            // Assert
            ExpectVec3Near(glm::vec3(mixed), glm::vec3(BlendStops(clamped, blue, t, BlendSpace::HSL)), EPS);
        }
        ExpectVec3Near(glm::vec3(BlendStops(colour, blue, 0.0f, BlendSpace::HSL)), glm::vec3(clamped), 1e-4f);
    }
}
