#include "neon-test-helpers.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::NeonGeometry;

namespace
{
    typedef struct SweepCase
    {
        glm::vec2 center;
        glm::vec2 outer;
        glm::vec2 hole;
        int width;
        int height;
    } SweepCase;

    // Rings from the cases the packing is easiest to get wrong: half-integer
    // and quarter centres, holes whose edges land exactly on a pixel centre
    // (V24), odd viewports, holes of about a pixel, a ring clipped by each
    // viewport edge, and a ring off screen.
    std::vector<SweepCase> MakeSweep()
    {
        std::vector<SweepCase> cases;
        const int viewports[][2] = {{200, 120}, {201, 121}};
        const glm::vec2 centers[] = {{100.0f, 60.0f}, {100.5f, 60.5f}, {100.25f, 60.75f}, {3.5f, 4.0f},
                                     {196.5f, 118.0f}, {-80.0f, 60.0f}, {100.0f, 400.0f}};
        const glm::vec2 outers[] = {{50.0f, 30.0f}, {50.5f, 30.5f}, {33.0f, 17.0f}, {400.0f, 300.0f}};
        const glm::vec2 holes[] = {{0.0f, 0.0f},   {1.0f, 1.0f},  {1.5f, 1.5f},   {20.0f, 10.0f},
                                   {20.5f, 10.5f}, {21.0f, 11.0f}, {49.5f, 29.5f}, {30.0f, 1.2f},
                                   {1.2f, 30.0f},  {16.0f, 8.0f}};
        for (const auto &vp : viewports)
        {
            for (const glm::vec2 &c : centers)
            {
                for (const glm::vec2 &o : outers)
                {
                    for (const glm::vec2 &h : holes)
                    {
                        cases.push_back({c, o, h, vp[0], vp[1]});
                    }
                }
            }
        }
        return cases;
    }

    int HoleWidth(const RingFieldLayout &l) { return l.hole.z - l.hole.x; }
    int HoleHeight(const RingFieldLayout &l) { return l.hole.w - l.hole.y; }
}

// ---------------------------------------------------------------------------
// One ring worked by hand
// ---------------------------------------------------------------------------

TEST(RingFieldLayoutTest, HandComputedRingAt1080p)
{
    // Arrange: centre (960, 540), outer box +-(500, 300), hole +-(480, 280).
    // Box: floor(460, 240) - 1 = (459, 239) to ceil(1460, 840) + 1 = (1461, 841),
    // so 1002 x 602 px, its corner at (-501, -301) from the centre.
    // Hole: pixel centres more than a pixel inside (480, 260)..(1440, 820), that
    // is box px 22..980 by 22..580. Strips: bottom 22 rows, top 22, left 22,
    // right 22.
    const Annulus ring{glm::vec2(500.0f, 300.0f), glm::vec2(480.0f, 280.0f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(960.0f, 540.0f), 1920, 1080);

    // Assert
    EXPECT_EQ(l.size, glm::ivec2(1002, 602));
    EXPECT_EQ(l.origin, glm::vec2(-501.0f, -301.0f));
    EXPECT_EQ(l.hole, glm::ivec4(22, 22, 980, 580));
    EXPECT_EQ(l.rows, glm::ivec2(44, 66));
    EXPECT_EQ(l.atlas, glm::ivec2(1002, 88));
}

TEST(RingFieldLayoutTest, NoHoleMakesTheBottomStripTheWholeBox)
{
    // Arrange: a hole of a pixel or less on an axis means no hole. Box: floor
    // (70, 45) - 1 = (69, 44) to ceil(130, 75) + 1 = (131, 76): 62 x 32.
    const Annulus ring{glm::vec2(30.0f, 15.0f), glm::vec2(1.0f, 1.0f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(100.0f, 60.0f), 200, 120);

    // Assert
    EXPECT_EQ(l.size, glm::ivec2(62, 32));
    EXPECT_EQ(HoleWidth(l) * HoleHeight(l), 0);
    EXPECT_EQ(l.hole.y, 32) << "the bottom strip must span every row";
    EXPECT_EQ(l.rows, glm::ivec2(32, 32));
    EXPECT_EQ(l.atlas, glm::ivec2(62, 32));
}

TEST(RingFieldLayoutTest, HoleOfAPixelOnOneAxisIsNoHole)
{
    // Arrange: wide on x but 1.0 on y.
    const Annulus ring{glm::vec2(50.0f, 30.0f), glm::vec2(40.0f, 1.0f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(100.0f, 60.0f), 200, 120);

    // Assert
    EXPECT_EQ(l.atlas.y, l.size.y);
    EXPECT_EQ(l.atlas.x, l.size.x);
}

TEST(RingFieldLayoutTest, HoleOfAPixelOrLessOnEitherAxisIsNoHoleAtAHalfIntegerCentre)
{
    // Arrange: at a half-integer centre the centre pixel's own centre is exactly
    // on the line, which a looser "hole > 0" test would store as a 1 px hole.
    const glm::vec2 center(100.5f, 60.5f);

    // Act
    const RingFieldLayout wide =
        ComputeRingFieldLayout(Annulus{glm::vec2(50.0f, 30.0f), glm::vec2(1.0f, 20.0f)}, center, 200, 120);
    const RingFieldLayout tall =
        ComputeRingFieldLayout(Annulus{glm::vec2(50.0f, 30.0f), glm::vec2(30.0f, 1.0f)}, center, 200, 120);

    // Assert
    EXPECT_EQ(HoleWidth(wide) * HoleHeight(wide), 0);
    EXPECT_EQ(wide.atlas.y, wide.size.y);
    EXPECT_EQ(HoleWidth(tall) * HoleHeight(tall), 0);
    EXPECT_EQ(tall.atlas.y, tall.size.y);
}

TEST(RingFieldLayoutTest, AtlasIsAsWideAsTheHoleIsTallWhenTheBoxIsNarrow)
{
    // Arrange: a tall thin ring. Box: floor(190, 100) - 1 = (189, 99) to
    // ceil(210, 700) + 1 = (211, 701): 22 x 602. Hole y: 100 + 20.5 .. : the
    // side strips are 558 texels long, so the atlas must be 558 wide.
    const Annulus ring{glm::vec2(10.0f, 300.0f), glm::vec2(5.0f, 280.0f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(200.0f, 400.0f), 400, 800);

    // Assert
    EXPECT_EQ(l.size, glm::ivec2(22, 602));
    EXPECT_EQ(HoleHeight(l), 558);
    EXPECT_EQ(l.atlas.x, 558);
}

TEST(RingFieldLayoutTest, HoleCollapsingOnOneAxisAfterTheSlackIsNoHole)
{
    // Arrange: hole.y 1.2 passes the "more than a pixel" test, but the pixels
    // whose centre lies 1.2 - 1 = 0.2 px either side of the centre line (y = 60)
    // hold none (centres are at 59.5 and 60.5), so the hole is empty on y.
    const Annulus ring{glm::vec2(50.0f, 30.0f), glm::vec2(30.0f, 1.2f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(100.0f, 60.0f), 200, 120);

    // Assert
    EXPECT_EQ(HoleWidth(l) * HoleHeight(l), 0);
    EXPECT_EQ(l.atlas.y, l.size.y) << "no hole, so only the bottom strip";
}

TEST(RingFieldLayoutTest, RingClippedAtTheViewportOriginKeepsOriginAtMinusCentre)
{
    // Arrange: centre (5, 5) with half extents (50, 30) reaches below 0.
    const Annulus ring{glm::vec2(50.0f, 30.0f), glm::vec2(20.0f, 10.0f)};
    const glm::vec2 center(5.0f, 5.0f);

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, center, 200, 120);

    // Assert: the box starts at pixel (0, 0) and ends at ceil(55, 35) + 1.
    EXPECT_EQ(l.origin, -center);
    EXPECT_EQ(l.size, glm::ivec2(56, 36));
}

TEST(RingFieldLayoutTest, RingClippedAtTheFarViewportEdgeEndsThere)
{
    // Arrange: centre (190, 110) with half extents (50, 30) passes (200, 120).
    const Annulus ring{glm::vec2(50.0f, 30.0f), glm::vec2(20.0f, 10.0f)};

    // Act
    const RingFieldLayout l = ComputeRingFieldLayout(ring, glm::vec2(190.0f, 110.0f), 200, 120);

    // Assert: from floor(140, 80) - 1 = (139, 79) to the viewport.
    EXPECT_EQ(l.size, glm::ivec2(61, 41));
    EXPECT_EQ(l.origin, glm::vec2(139.0f - 190.0f, 79.0f - 110.0f));
}

TEST(RingFieldLayoutTest, RingEntirelyOffScreenHasAnZeroWidthLayout)
{
    // Arrange / Act: left of the viewport, so the box has no width (its height
    // is whatever the ring spans on y; nothing is drawn with 0 columns).
    const RingFieldLayout l =
        ComputeRingFieldLayout(Annulus{glm::vec2(10.0f), glm::vec2(5.0f)}, glm::vec2(-500.0f, 50.0f), 200, 120);

    // Assert
    EXPECT_EQ(l.size.x, 0);
    EXPECT_EQ(l.atlas.x, 0);
}

// ---------------------------------------------------------------------------
// Invariants over a sweep
// ---------------------------------------------------------------------------

TEST(RingFieldLayoutTest, BoxLiesInsideTheViewport)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Act
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);
        const glm::vec2 lo = l.origin + c.center;

        // Assert
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y << " hole " << c.hole.x << "," << c.hole.y);
        EXPECT_GE(l.size.x, 0);
        EXPECT_GE(l.size.y, 0);
        if (l.size.x > 0 && l.size.y > 0)
        {
            EXPECT_GE(lo.x, 0.0f);
            EXPECT_GE(lo.y, 0.0f);
            EXPECT_LE(lo.x + static_cast<float>(l.size.x), static_cast<float>(c.width));
            EXPECT_LE(lo.y + static_cast<float>(l.size.y), static_cast<float>(c.height));
            EXPECT_EQ(lo, glm::floor(lo)) << "the box corner is a whole viewport pixel";
        }
    }
}

TEST(RingFieldLayoutTest, BoxCoversEveryPixelCentreTheOuterBoxReaches)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Arrange
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);
        const glm::vec2 lo = l.origin + c.center;

        // Assert: each viewport pixel whose centre lies in the outer box is in
        // the layout's box.
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y);
        for (int y = 0; y < c.height; ++y)
        {
            for (int x = 0; x < c.width; ++x)
            {
                const glm::vec2 d = glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - c.center;
                if (std::abs(d.x) > c.outer.x || std::abs(d.y) > c.outer.y)
                {
                    continue;
                }
                const bool inBox = static_cast<float>(x) >= lo.x && static_cast<float>(x) < lo.x + l.size.x &&
                                   static_cast<float>(y) >= lo.y && static_cast<float>(y) < lo.y + l.size.y;
                ASSERT_TRUE(inBox) << "pixel " << x << "," << y;
            }
        }
    }
}

TEST(RingFieldLayoutTest, HoleLiesInsideTheBox)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Act
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);

        // Assert
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y << " hole " << c.hole.x << "," << c.hole.y);
        EXPECT_GE(l.hole.x, 0);
        EXPECT_GE(l.hole.y, 0);
        EXPECT_LE(l.hole.z, l.size.x);
        EXPECT_LE(l.hole.w, l.size.y);
        EXPECT_GE(HoleWidth(l), 0);
        EXPECT_GE(HoleHeight(l), 0);
    }
}

TEST(RingFieldLayoutTest, StripsHoldExactlyTheBoxMinusTheHole)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Arrange
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);
        const int mid = HoleHeight(l);
        const int bottomRows = l.hole.y;
        const int topRows = l.size.y - l.hole.w;
        const int leftRows = l.rows.y - l.rows.x;
        const int rightRows = l.atlas.y - l.rows.y;

        // Assert: bottom and top are full box rows; left and right each run
        // along the hole's height.
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y << " hole " << c.hole.x << "," << c.hole.y);
        EXPECT_EQ(l.rows.x, bottomRows + topRows);
        const int texels = (bottomRows + topRows) * l.size.x + (leftRows + rightRows) * mid;
        const int holeArea = HoleWidth(l) * HoleHeight(l);
        EXPECT_EQ(texels, l.size.x * l.size.y - holeArea);
        if (mid > 0)
        {
            EXPECT_EQ(leftRows, l.hole.x) << "one row per box column left of the hole";
            EXPECT_EQ(rightRows, l.size.x - l.hole.z) << "one row per box column right of the hole";
        }
    }
}

TEST(RingFieldLayoutTest, AtlasIsWideAndTallEnoughForEveryStrip)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Act
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);

        // Assert
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y << " hole " << c.hole.x << "," << c.hole.y);
        EXPECT_GE(l.atlas.x, l.size.x) << "bottom and top strips run the box's width";
        EXPECT_GE(l.atlas.x, HoleHeight(l)) << "side strips run the hole's height";
        EXPECT_GE(l.atlas.y, l.rows.y);
        EXPECT_GE(l.rows.y, l.rows.x);
        EXPECT_GE(l.rows.x, 0);
    }
}

TEST(RingFieldLayoutTest, EveryRingPixelFallsOutsideTheStoredHole)
{
    for (const SweepCase &c : MakeSweep())
    {
        // Arrange
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);
        const glm::vec2 lo = l.origin + c.center;

        // Assert: a pixel the ring can draw - its centre in the outer box and
        // more than a pixel from the centre line past the hole's edge on some
        // axis (d > hole - 1) - is in a strip. A pixel at exactly d == hole - 1
        // is the stored hole's own edge.
        SCOPED_TRACE(testing::Message() << "centre " << c.center.x << "," << c.center.y << " outer " << c.outer.x << ","
                                        << c.outer.y << " hole " << c.hole.x << "," << c.hole.y);
        for (int qy = 0; qy < l.size.y; ++qy)
        {
            for (int qx = 0; qx < l.size.x; ++qx)
            {
                const glm::vec2 centre = lo + glm::vec2(static_cast<float>(qx) + 0.5f, static_cast<float>(qy) + 0.5f);
                const glm::vec2 d = glm::abs(centre - c.center);
                const bool inOuter = d.x <= c.outer.x && d.y <= c.outer.y;
                const bool insideHoleByAPixel = d.x <= c.hole.x - 1.0f && d.y <= c.hole.y - 1.0f;
                const bool inStoredHole = qx >= l.hole.x && qx < l.hole.z && qy >= l.hole.y && qy < l.hole.w;
                if (inOuter && !insideHoleByAPixel)
                {
                    ASSERT_FALSE(inStoredHole) << "box px " << qx << "," << qy;
                }
            }
        }
    }
}

TEST(RingFieldLayoutTest, StoredHolePixelsAreAllWellInsideTheRingsHole)
{
    // The other half of the contract: nothing the ring could draw is dropped,
    // and the hole is not needlessly small - every stored hole pixel centre is
    // within the hole, so skipping it loses nothing.
    for (const SweepCase &c : MakeSweep())
    {
        // Arrange
        const RingFieldLayout l = ComputeRingFieldLayout(Annulus{c.outer, c.hole}, c.center, c.width, c.height);
        const glm::vec2 lo = l.origin + c.center;

        // Assert
        for (int qy = l.hole.y; qy < l.hole.w; ++qy)
        {
            for (int qx = l.hole.x; qx < l.hole.z; ++qx)
            {
                const glm::vec2 centre = lo + glm::vec2(static_cast<float>(qx) + 0.5f, static_cast<float>(qy) + 0.5f);
                const glm::vec2 d = glm::abs(centre - c.center);
                ASSERT_LE(d.x, c.hole.x) << "box px " << qx << "," << qy;
                ASSERT_LE(d.y, c.hole.y) << "box px " << qx << "," << qy;
            }
        }
    }
}
