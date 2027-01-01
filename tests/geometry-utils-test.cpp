#include "util/geometry-utils.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;
using namespace EdgeLighting::GeometryUtils;

namespace
{
    constexpr float EPS = 1e-3f;

    RectGeometry MakeRect(float w, float h, float r, Winding winding)
    {
        RectGeometry g;
        g.width = w;
        g.height = h;
        g.cornerRadius = r;
        g.winding = winding;
        return g;
    }

    void ExpectPoint(const glm::vec2 &p, float x, float y)
    {
        EXPECT_NEAR(p.x, x, EPS);
        EXPECT_NEAR(p.y, y, EPS);
    }
} // namespace

TEST(GeometryUtilsTest, EffectiveCornerRadiusPassesThroughAValidRadius)
{
    // Arrange / Act / Assert
    EXPECT_FLOAT_EQ(GetEffectiveCornerRadius(MakeRect(800, 600, 40, Winding::CLOCKWISE)), 40.0f);
}

TEST(GeometryUtilsTest, EffectiveCornerRadiusClampsToHalfTheShorterSide)
{
    // Arrange: 800x600 with radius 1080 (the demo slider's range).
    const RectGeometry g = MakeRect(800, 600, 1080, Winding::CLOCKWISE);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetEffectiveCornerRadius(g), 300.0f);
}

TEST(GeometryUtilsTest, EffectiveCornerRadiusClampsNegativeToZero)
{
    // Arrange / Act / Assert
    EXPECT_FLOAT_EQ(GetEffectiveCornerRadius(MakeRect(800, 600, -5, Winding::CLOCKWISE)), 0.0f);
}

TEST(GeometryUtilsTest, EffectiveCornerRadiusOfADegenerateRectIsZero)
{
    // Arrange / Act / Assert
    EXPECT_FLOAT_EQ(GetEffectiveCornerRadius(MakeRect(0, 600, 40, Winding::CLOCKWISE)), 0.0f);
}

TEST(GeometryUtilsTest, ClockwiseSharpRectStartsTopLeftAndVisitsCornersInOrder)
{
    // Arrange: 800x600, local space (origin centre, +Y up); perimeter 2800.
    const RectGeometry g = MakeRect(800, 600, 0, Winding::CLOCKWISE);

    // Act / Assert
    ExpectPoint(GetPointOnRectangle(0.0f, g), -400, 300);
    ExpectPoint(GetPointOnRectangle(800.0f / 2800.0f, g), 400, 300);
    ExpectPoint(GetPointOnRectangle(1400.0f / 2800.0f, g), 400, -300);
    ExpectPoint(GetPointOnRectangle(2200.0f / 2800.0f, g), -400, -300);
}

TEST(GeometryUtilsTest, CounterClockwiseSharpRectGoesDownTheLeftEdgeFirst)
{
    // Arrange
    const RectGeometry g = MakeRect(800, 600, 0, Winding::COUNTER_CLOCKWISE);

    // Act / Assert
    ExpectPoint(GetPointOnRectangle(0.0f, g), -400, 300);
    ExpectPoint(GetPointOnRectangle(600.0f / 2800.0f, g), -400, -300);
    ExpectPoint(GetPointOnRectangle(1400.0f / 2800.0f, g), 400, -300);
}

TEST(GeometryUtilsTest, ProgressIsCyclicSoOneLapLaterIsTheSamePoint)
{
    // Arrange
    const RectGeometry g = MakeRect(800, 600, 40, Winding::CLOCKWISE);

    // Act
    const glm::vec2 base = GetPointOnRectangle(0.3f, g);
    const glm::vec2 lapped = GetPointOnRectangle(1.3f, g);
    const glm::vec2 negative = GetPointOnRectangle(-0.7f, g);

    // Assert
    ExpectPoint(lapped, base.x, base.y);
    ExpectPoint(negative, base.x, base.y);
}

TEST(GeometryUtilsTest, RoundedRectStartsWhereTheTopStraightBegins)
{
    // Arrange
    const RectGeometry g = MakeRect(800, 600, 40, Winding::CLOCKWISE);

    // Act / Assert
    ExpectPoint(GetPointOnRectangle(0.0f, g), -360, 300);
}

TEST(GeometryUtilsTest, CircleLikeRectHasQuarterPointsOnTheCircle)
{
    // Arrange: a 100x100 rect with radius 50 is a circle of radius 50.
    const RectGeometry g = MakeRect(100, 100, 50, Winding::CLOCKWISE);

    // Act / Assert: clockwise from top, each quarter of the lap is a quarter turn.
    ExpectPoint(GetPointOnRectangle(0.0f, g), 0, 50);
    ExpectPoint(GetPointOnRectangle(0.25f, g), 50, 0);
    ExpectPoint(GetPointOnRectangle(0.5f, g), 0, -50);
    ExpectPoint(GetPointOnRectangle(0.75f, g), -50, 0);
}

TEST(GeometryUtilsTest, CircleLikeRectPointsStayOnTheCircleAtEveryProgress)
{
    // Arrange
    const RectGeometry g = MakeRect(100, 100, 50, Winding::COUNTER_CLOCKWISE);

    // Act / Assert
    for (int i = 0; i < 40; ++i)
    {
        const glm::vec2 p = GetPointOnRectangle(static_cast<float>(i) / 40.0f, g);
        EXPECT_NEAR(glm::length(p), 50.0f, 1e-2f) << "i = " << i;
    }
}

TEST(GeometryUtilsTest, ZeroSizedRectNeverProducesNaN)
{
    // Arrange
    const RectGeometry g = MakeRect(0, 0, 0, Winding::CLOCKWISE);

    // Act
    const glm::vec2 p = GetPointOnRectangle(0.5f, g);

    // Assert
    EXPECT_FALSE(std::isnan(p.x));
    EXPECT_FALSE(std::isnan(p.y));
}

TEST(GeometryUtilsTest, AppToLocalMapsTopLeftAndCentre)
{
    // Arrange
    const RectGeometry g = MakeRect(800, 600, 0, Winding::CLOCKWISE);

    // Act / Assert
    ExpectPoint(AppToLocal(glm::vec2(0, 0), g), -400, 300);
    ExpectPoint(AppToLocal(glm::vec2(400, 300), g), 0, 0);
    ExpectPoint(AppToLocal(glm::vec2(800, 600), g), 400, -300);
}

TEST(GeometryUtilsTest, OversizedRadiusPerimeterMatchesTheClampedRadius)
{
    // Arrange: 100x60 with radius 500 clamps to 30, as GetEffectiveCornerRadius says.
    for (Winding w : {Winding::CLOCKWISE, Winding::COUNTER_CLOCKWISE})
    {
        const RectGeometry big = MakeRect(100, 60, 500, w);
        const RectGeometry clamped = MakeRect(100, 60, GetEffectiveCornerRadius(big), w);
        ASSERT_FLOAT_EQ(clamped.cornerRadius, 30.0f);

        // Act / Assert
        for (float t : {0.0f, 0.1f, 0.33f, 0.5f, 0.77f, 0.99f})
        {
            const glm::vec2 a = GetPointOnRectangle(t, big);
            const glm::vec2 b = GetPointOnRectangle(t, clamped);
            ExpectPoint(a, b.x, b.y);
        }
    }
}

TEST(GeometryUtilsTest, RoundedRectCounterClockwiseStartsOnTheLeftStraightHeadingDown)
{
    // Arrange: 800x600, r = 40; the left straight spans y = 260 down to -260.
    const RectGeometry g = MakeRect(800, 600, 40, Winding::COUNTER_CLOCKWISE);
    const float peri = 2.0f * 720 + 2.0f * 520 + 4.0f * (PI * 40.0f * 0.5f);

    // Act / Assert
    ExpectPoint(GetPointOnRectangle(0.0f, g), -400, 260);
    ExpectPoint(GetPointOnRectangle(260.0f / peri, g), -400, 0);
    ExpectPoint(GetPointOnRectangle(520.0f / peri, g), -400, -260);
}

TEST(GeometryUtilsTest, RoundedRectClockwiseTopRightArcMidpointIsOnTheDiagonal)
{
    // Arrange: arc centre (360, 260), radius 40; the midpoint is 45 degrees out.
    const RectGeometry g = MakeRect(800, 600, 40, Winding::CLOCKWISE);
    const float arcLen = PI * 40.0f * 0.5f;
    const float peri = 2.0f * 720 + 2.0f * 520 + 4.0f * arcLen;

    // Act
    const glm::vec2 p = GetPointOnRectangle((720.0f + arcLen * 0.5f) / peri, g);

    // Assert
    const float d = 40.0f * std::sqrt(0.5f);
    ExpectPoint(p, 360 + d, 260 + d);
}

TEST(GeometryUtilsTest, SunPositionOnASharpRectFlipsYIntoFragCoord)
{
    // Arrange: 800x600 at (100, 50), viewport height 800, clockwise.
    RectGeometry g = MakeRect(800, 600, 0, Winding::CLOCKWISE);
    g.position = glm::vec2(100, 50);
    LensFlareConfig flare;
    flare.perimeterOffset = 0.0f;

    // Act: t = 0 is the top-left corner, t = 800/2800 the top-right.
    flare.perimeterPosition = 0.0f;
    const glm::vec2 topLeft = GetSunFragPosition(flare, g, 1000, 800);
    flare.perimeterPosition = 800.0f / 2800.0f;
    const glm::vec2 topRight = GetSunFragPosition(flare, g, 1000, 800);

    // Assert: app (100, 50) -> frag (100, 750); app (900, 50) -> frag (900, 750).
    ExpectPoint(topLeft, 100, 750);
    ExpectPoint(topRight, 900, 750);
}

TEST(GeometryUtilsTest, SunStaysOnTheLineLeftWhenOneSideCollapses)
{
    // Arrange: a 600x100 bar whose offset rect goes from a sliver (-49.99) to a
    // line 500 px long (-50), and a bar whose own height is 0, as an animated size
    // that overshoots is. Either is a line the sun can ride, not a point.
    RectGeometry bar = MakeRect(600, 100, 0, Winding::CLOCKWISE);
    RectGeometry sliver = MakeRect(600, 0.01f, 0, Winding::CLOCKWISE);
    RectGeometry line = MakeRect(600, 0, 0, Winding::CLOCKWISE);
    LensFlareConfig before;
    before.perimeterOffset = -49.99f;
    LensFlareConfig after;
    after.perimeterOffset = -50.0f;
    LensFlareConfig onEdge;

    for (const float position : {0.0f, 0.1f, 0.3f, 0.6f, 0.9f})
    {
        before.perimeterPosition = after.perimeterPosition = onEdge.perimeterPosition = position;

        // Act
        const glm::vec2 byOffset = GetSunFragPosition(after, bar, 800, 400) - GetSunFragPosition(before, bar, 800, 400);
        const glm::vec2 bySize = GetSunFragPosition(onEdge, line, 800, 400) - GetSunFragPosition(onEdge, sliver, 800, 400);

        // Assert: a hundredth of a px of change moves the sun by about as much.
        EXPECT_LT(glm::length(byOffset), 0.1f) << "offset -49.99 to -50, position " << position;
        EXPECT_LT(glm::length(bySize), 0.1f) << "height 0.01 to 0, position " << position;
    }
}

TEST(GeometryUtilsTest, SunPositionOfACollapsedRectIsItsCentreWithoutNaN)
{
    // Arrange: an offset of -500 collapses 800x600 to nothing.
    RectGeometry g = MakeRect(800, 600, 40, Winding::CLOCKWISE);
    g.position = glm::vec2(100, 50);
    LensFlareConfig flare;
    flare.perimeterOffset = -500.0f;
    flare.perimeterPosition = 0.37f;

    // Act
    const glm::vec2 p = GetSunFragPosition(flare, g, 1000, 800);

    // Assert: centre app (500, 350) -> frag (500, 450).
    ExpectPoint(p, 500, 450);
}

TEST(GeometryUtilsTest, AppToLocalVectorOverloadsMapEachPoint)
{
    // Arrange
    const std::vector<glm::vec2> pts = {{0, 0}, {400, 300}};
    const RectGeometry g = MakeRect(800, 600, 0, Winding::CLOCKWISE);

    // Act
    const std::vector<glm::vec2> viaHalves = AppToLocal(pts, 400.0f, 300.0f);
    const std::vector<glm::vec2> viaGeom = AppToLocal(pts, g);

    // Assert
    ASSERT_EQ(viaHalves.size(), 2u);
    ExpectPoint(viaHalves[0], -400, 300);
    ExpectPoint(viaHalves[1], 0, 0);
    ExpectPoint(viaGeom[0], -400, 300);
    ExpectPoint(viaGeom[1], 0, 0);
}
