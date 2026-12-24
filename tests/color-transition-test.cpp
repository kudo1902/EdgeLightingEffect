// The colour cross-fade as data (C3): EvaluateRing is a pure function of
// (transition, target ring, clock time). Expected values are worked out by
// hand. CPU only, no GL.

#include "config/color-transition.h"
#include "util/color-utils.h"

#include <gtest/gtest.h>

#include <limits>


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

TEST(ColorTransitionTest, SmoothstepHandComputedPoints)
{
    // Arrange: 3x^2 - 2x^3 worked out on paper, not read back from the code.
    const ColorTransition t = Fade(0.0, false);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act / Assert
    EvaluateRing(t, to, 0.25, out);
    EXPECT_NEAR(out[0], 0.15625f, EPS); // 3/16 - 2/64
    EvaluateRing(t, to, 0.75, out);
    EXPECT_NEAR(out[0], 0.84375f, EPS); // 27/16 - 54/64 + ... = 1 - 0.15625 by symmetry
}

TEST(ColorTransitionTest, ChaseHandComputedPoints)
{
    // Arrange: the gap to the target shrinks as exp(-3 e / D): after a third
    // of the duration 1 - e^-1, after half 1 - e^-1.5, after all of it 1 - e^-3.
    const ColorTransition t = Fade(0.0, true);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act / Assert
    EvaluateRing(t, to, 1.0 / 3.0, out);
    EXPECT_NEAR(out[0], 0.6321206f, 1e-5f);
    EvaluateRing(t, to, 0.5, out);
    EXPECT_NEAR(out[0], 0.7768698f, 1e-5f);
    EvaluateRing(t, to, 1.0, out);
    EXPECT_NEAR(out[0], 0.9502130f, 1e-5f);
}

TEST(ColorTransitionTest, ChaseStartsExactlyAtFromIsMonotoneAndBounded)
{
    // Arrange
    const ColorTransition t = Fade(3.0, true);
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;

    // Act / Assert: exactly the from ring at the start
    EvaluateRing(t, to, 3.0, out);
    EXPECT_EQ(out, Ring(0.0f));
    float previous = 0.0f;
    for (int i = 1; i <= 200; ++i)
    {
        EvaluateRing(t, to, 3.0 + i * 0.01, out);
        EXPECT_GE(out[0], previous) << "step " << i;
        EXPECT_LE(out[0], 1.0f) << "step " << i;
        previous = out[0];
    }
}

TEST(ColorTransitionTest, ChaseIsFrameRateIndependent)
{
    // Arrange: a chase is memoryless. Stopping at t = 0.3, taking the ring shown
    // there as a new "from" and chasing on must land where one uninterrupted
    // chase does, whatever the frame steps were.
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> straight;
    std::vector<float> mid;
    std::vector<float> resumed;
    EvaluateRing(Fade(0.0, true), to, 0.3, mid);

    ColorTransition second = Fade(0.3, true);
    second.from = mid;

    // Act
    EvaluateRing(Fade(0.0, true), to, 0.9, straight);
    EvaluateRing(second, to, 0.9, resumed);

    // Assert
    EXPECT_NEAR(resumed[0], straight[0], 1e-5f);
    EXPECT_GT(straight[0], mid[0]);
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

TEST(ColorTransitionTest, ANonFiniteTimeShowsTheTargetNotNaN)
{
    // Arrange
    const std::vector<float> to = Ring(1.0f);
    std::vector<float> out;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    // Act / Assert (both fade kinds)
    for (const bool chase : {false, true})
    {
        const ColorTransition t = Fade(10.0, chase);
        EXPECT_TRUE(EvaluateRing(t, to, nan, out));
        EXPECT_EQ(out, to);
        EXPECT_TRUE(EvaluateRing(t, to, inf, out));
        EXPECT_EQ(out, to);
        EXPECT_TRUE(EvaluateRing(t, to, -inf, out));
        EXPECT_EQ(out, to);
    }
}
