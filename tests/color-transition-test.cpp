// The colour cross-fade as data (C3): EvaluateRing is a pure function of
// (transition, target ring, clock time). Expected values are worked out by
// hand. CPU only, no GL.

#include "core/color-transition.h"
#include "util/color-utils.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

using namespace EdgeLighting;

namespace
{
    constexpr float EPS = 1e-6f;
    constexpr float DURATION = 1.0f;
    constexpr size_t RING_FLOATS = 8; // two RGBA texels is enough for the math

    std::vector<float> Ring(float v)
    {
        return std::vector<float>(RING_FLOATS, v);
    }

    ColorTransition Fade(double start, bool chase)
    {
        ColorTransition t;
        t.from = Ring(0.0f);
        t.startTime = start;
        t.duration = DURATION;
        t.chase = chase;
        return t;
    }
} // namespace

TEST(ColorTransitionTest, SmoothstepIsFromBeforeStartAndExactlyToAtTheEnd)
{
    // Arrange
    const ColorTransition t = Fade(10.0, false);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act / Assert
    EXPECT_FALSE(EvaluateRing(t, to, 9.0, out));
    EXPECT_EQ(out, Ring(0.0f)) << "a seek back to before the start replays from";
    EXPECT_FALSE(EvaluateRing(t, to, 10.0, out));
    EXPECT_EQ(out, Ring(0.0f));
    EXPECT_TRUE(EvaluateRing(t, to, 11.0, out));
    EXPECT_EQ(out, to) << "landing is exact, not within a tolerance";
    EXPECT_TRUE(EvaluateRing(t, to, 50.0, out));
    EXPECT_EQ(out, to);
}

TEST(ColorTransitionTest, SmoothstepMidpointIsHalfWayAndMonotone)
{
    // Arrange
    const ColorTransition t = Fade(0.0, false);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act
    EvaluateRing(t, to, 0.5, out);

    // Assert: smoothstep(0.5) = 0.5
    EXPECT_NEAR(out[0], 0.5f, EPS);
    float previous = -1.0f;
    for (int i = 0; i <= 100; ++i)
    {
        EvaluateRing(t, to, i / 100.0, out);
        EXPECT_GE(out[0], previous);
        previous = out[0];
    }
}

TEST(ColorTransitionTest, ChaseEqualsTheProductOfPerFrameSteps)
{
    // Arrange: the renderer used to step display += (to - display) * k with
    // k = 1 - exp(-3 dt / D) every frame; the analytic form must agree for any dt.
    const ColorTransition t = Fade(0.0, true);
    const std::vector<float> to = Ring(1.0f);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> step(0.001f, 0.05f);
    float display = 0.0f;
    double clock = 0.0;
    std::vector<float> out;

    // 60 frames stop short of the landing threshold, where the two forms
    // legitimately differ by up to a quarter level.
    for (int i = 0; i < 60; ++i)
    {
        // Act
        const float dt = step(rng);
        display += (1.0f - display) * (1.0f - std::exp(-3.0f * dt / DURATION));
        clock += dt;
        EvaluateRing(t, to, clock, out);

        // Assert
        EXPECT_NEAR(out[0], display, 1e-5f) << "frame " << i;
    }
}

TEST(ColorTransitionTest, ChaseLandsWithinAQuarterLevelAndStaysLanded)
{
    // Arrange
    const ColorTransition t = Fade(0.0, true);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act / Assert: gap = exp(-3 e) < 0.25/255 at e > 2.3 s
    EXPECT_FALSE(EvaluateRing(t, to, 2.0, out));
    EXPECT_NE(out, to);
    EXPECT_TRUE(EvaluateRing(t, to, 2.5, out));
    EXPECT_EQ(out, to);
    EXPECT_TRUE(EvaluateRing(t, to, 100.0, out));
}

TEST(ColorTransitionTest, ADoubleStartTimeFarFromZeroKeepsTheFadeExact)
{
    // Arrange: 870400 s (~10 days) is far past 2^19, where a float has a
    // 0.06 s step; the elapsed time must still be the 0.5 s asked for
    // (a float start would be off by up to 0.03 s here).
    const double start = 870400.01; // not representable as a float
    const ColorTransition t = Fade(start, false);
    std::vector<float> out;

    // Act
    EvaluateRing(t, Ring(1.0f), start + 0.5, out);

    // Assert
    EXPECT_NEAR(out[0], 0.5f, EPS);
}

TEST(ColorTransitionTest, InactiveMismatchedOrZeroDurationGiveTheTarget)
{
    // Arrange
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;
    ColorTransition none;
    ColorTransition wrongSize = Fade(0.0, false);
    wrongSize.from.resize(4);
    ColorTransition zero = Fade(0.0, false);
    zero.duration = 0.0f;

    // Act / Assert
    EXPECT_TRUE(EvaluateRing(none, to, 0.0, out));
    EXPECT_EQ(out, to);
    EXPECT_TRUE(EvaluateRing(wrongSize, to, 0.1, out));
    EXPECT_EQ(out, to);
    EXPECT_TRUE(EvaluateRing(zero, to, 0.1, out));
    EXPECT_EQ(out, to);
}

TEST(ColorTransitionTest, EqualityComparesEveryField)
{
    // Arrange
    const ColorTransition a = Fade(1.0, false);

    // Act / Assert
    EXPECT_EQ(a, Fade(1.0, false));
    EXPECT_NE(a, Fade(2.0, false));
    EXPECT_NE(a, Fade(1.0, true));
    ColorTransition longer = a;
    longer.duration = 2.0f;
    EXPECT_NE(a, longer);
    ColorTransition other = a;
    other.from[3] = 0.25f;
    EXPECT_NE(a, other);
}

TEST(ColorTransitionTest, BakeRingSamplesTheSortedStopsAtIOverSize)
{
    // Arrange: unsorted stops, so a missing sort bakes a wrong ring.
    std::vector<ColorStop> stops(2);
    stops[0].position = 0.5f;
    stops[0].color = glm::vec4(0, 0, 1, 1);
    stops[1].position = 0.0f;
    stops[1].color = glm::vec4(1, 0, 0, 1);
    const int size = 16;

    // Act
    const std::vector<float> ring = ColorUtils::BakeRing(stops, BlendSpace::RGB, size);

    // Assert
    ASSERT_EQ(ring.size(), static_cast<size_t>(size) * 4);
    const std::vector<ColorStop> sorted = ColorUtils::SortStops(stops);
    for (int i = 0; i < size; ++i)
    {
        const glm::vec4 c = ColorUtils::SampleRing(static_cast<float>(i) / size, sorted, BlendSpace::RGB);
        EXPECT_EQ(ring[i * 4 + 0], c.r);
        EXPECT_EQ(ring[i * 4 + 2], c.b);
        EXPECT_EQ(ring[i * 4 + 3], c.a);
    }
    EXPECT_EQ(ColorUtils::BakeRing(stops, BlendSpace::RGB, 1).size(), 16u) << "size clamps to 4 texels";
}
