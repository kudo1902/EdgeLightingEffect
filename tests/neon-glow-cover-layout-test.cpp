#include "neon-test-helpers.h"
#include "renderer/neon/neon-glow-cover-layout.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::NeonGeometry;
using NeonTest::MakeArc;
using NeonTest::MakeConfig;
using NeonTest::MakeSegment;

namespace
{
    size_t PopCount(uint32_t mask)
    {
        return std::bitset<GLOW_COVER_PIECES>(mask).count();
    }

    // The piece's lower end on the perimeter, wrapped into [0, 1).
    float LowerEnd(const GlowCoverPieceSpan &span)
    {
        const float p0 = (span.sign > 0.0f) ? span.start : span.start - span.length;
        return p0 - std::floor(p0);
    }

    // Whether the point x (perimeter fraction) lies on the piece, one lap either way.
    bool PieceContains(const GlowCoverPieceSpan &span, float x)
    {
        const float p0 = LowerEnd(span);
        for (int lap = -1; lap <= 1; ++lap)
        {
            const float p = x + static_cast<float>(lap);
            if (p >= p0 && p <= p0 + span.length)
            {
                return true;
            }
        }
        return false;
    }


    // A clockwise config, so perimeter fractions read in the shader's own order.
    InstanceConfig MakeClockwise(float width, float height, float radius = 0.0f)
    {
        InstanceConfig config = MakeConfig(width, height, radius);
        config.geometry.winding = Winding::CLOCKWISE;
        return config;
    }

    uint32_t Pieces(std::initializer_list<int> pieces)
    {
        uint32_t mask = 0;
        for (int piece : pieces)
        {
            mask |= 1u << piece;
        }
        return mask;
    }

    // a and b equal as perimeter fractions (mod 1).
    bool SameFraction(float a, float b, float tolerance = 1e-5f)
    {
        float d = a - b;
        d -= std::round(d);
        return std::abs(d) < tolerance;
    }

    ArcBlockData PackArcs(const InstanceConfig &config)
    {
        return PackArcBlock(config.neon.arcs, GetPerimeter(config));
    }

    // Every config shape the span tests run over: sharp, rounded, stadium, circle, thin.
    std::vector<InstanceConfig> SpanConfigs()
    {
        std::vector<InstanceConfig> configs;
        for (Winding winding : {Winding::CLOCKWISE, Winding::COUNTER_CLOCKWISE})
        {
            for (const auto &shape : {std::array<float, 3>{800, 600, 0}, std::array<float, 3>{800, 600, 40},
                                      std::array<float, 3>{400, 100, 50}, std::array<float, 3>{200, 200, 100},
                                      std::array<float, 3>{1900, 40, 12}})
            {
                InstanceConfig config = MakeConfig(shape[0], shape[1], shape[2]);
                config.geometry.winding = winding;
                configs.push_back(config);
            }
        }
        return configs;
    }
}

// ---------------------------------------------------------------------------
// Layout construction and width
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, MainLayoutWidthClampsToTheTableBounds)
{
    // Arrange / Act / Assert
    EXPECT_EQ(MakeGlowCoverLayout(0).width, int(GLOW_COVER_MIN_WIDTH));
    EXPECT_EQ(MakeGlowCoverLayout(100000).width, int(GLOW_COVER_MAX_WIDTH));
    EXPECT_EQ(MakeGlowCoverLayout(512).width, 512);
}

TEST(NeonGlowCoverLayoutTest, SharedColumnsAreTheWidthLessOverhangsAndGuards)
{
    // Arrange
    const GlowCoverLayout layout = MakeGlowCoverLayout(512);

    // Act / Assert: width - 2 guards - 2 overhangs - 2 corner overhangs
    EXPECT_EQ(layout.Shared(), 512 - 2 - 2 * int(GLOW_COVER_OVERHANG) - 2 * int(GLOW_COVER_CORNER_OVERHANG));
    EXPECT_FLOAT_EQ(layout.AsUniform().x, 512.0f);
    EXPECT_FLOAT_EQ(layout.AsUniform().w, static_cast<float>(layout.Shared()));
}

TEST(NeonGlowCoverLayoutTest, EveryLayoutLeavesBothPiecesOfABandTheirMinimumInterior)
{
    // Arrange / Act / Assert
    for (int width = 0; width <= 1200; width += 37)
    {
        EXPECT_GE(MakeGlowCoverLayout(width).Shared(), 2 * int(GLOW_COVER_MIN_INTERIOR)) << "width " << width;
        EXPECT_GE(MakeGlowCoverSegmentLayout(width).Shared(), 2 * int(GLOW_COVER_MIN_INTERIOR)) << "width " << width;
    }
}

TEST(NeonGlowCoverLayoutTest, SegmentLayoutUsesTheSegmentOverhangsAndFloor)
{
    // Arrange / Act
    const GlowCoverLayout layout = MakeGlowCoverSegmentLayout(0);

    // Assert
    EXPECT_EQ(layout.width, int(GLOW_COVER_SEG_MIN_WIDTH));
    EXPECT_EQ(layout.overhang, int(GLOW_COVER_SEG_OVERHANG));
    EXPECT_EQ(layout.cornerOverhang, int(GLOW_COVER_SEG_CORNER_OVERHANG));
}

TEST(NeonGlowCoverLayoutTest, TableWidthIsAWholeStepWithinTheBoundsForAnyRect)
{
    // Arrange / Act / Assert
    for (float w : {1.0f, 64.0f, 400.0f, 1920.0f, 3840.0f, 20000.0f})
    {
        for (float h : {1.0f, 50.0f, 1080.0f, 2160.0f})
        {
            for (float glow : {0.0f, 1.0f, 5.0f, 40.0f, 500.0f})
            {
                InstanceConfig config = MakeConfig(w, h, std::min(w, h) * 0.1f);
                config.neon.glowRadius = glow;

                const int width = GetGlowCoverWidth(config);

                EXPECT_GE(width, int(GLOW_COVER_MIN_WIDTH));
                EXPECT_LE(width, int(GLOW_COVER_MAX_WIDTH));
                EXPECT_EQ(width % int(GLOW_COVER_WIDTH_STEP), 0) << w << "x" << h << " glow " << glow;
            }
        }
    }
}

TEST(NeonGlowCoverLayoutTest, TableWidthGrowsWithTheRect)
{
    // Arrange
    int previous = 0;
    for (float w : {100.0f, 400.0f, 800.0f, 1200.0f, 1800.0f, 2600.0f, 4000.0f})
    {
        InstanceConfig config = MakeConfig(w, 300.0f, 20.0f);

        // Act
        const int width = GetGlowCoverWidth(config);

        // Assert
        EXPECT_GE(width, previous) << "width " << w;
        previous = width;
    }
    EXPECT_EQ(GetGlowCoverWidth(MakeConfig(100, 100, 0)), int(GLOW_COVER_MIN_WIDTH));
    EXPECT_EQ(GetGlowCoverWidth(MakeConfig(8000, 4000, 0)), int(GLOW_COVER_MAX_WIDTH));
}

TEST(NeonGlowCoverLayoutTest, TableWidthDoesNotGrowWithAWiderGlow)
{
    // Arrange: a wider halo needs fewer columns per px
    int previous = int(GLOW_COVER_MAX_WIDTH);
    for (float glow : {0.5f, 2.0f, 5.0f, 10.0f, 30.0f, 100.0f})
    {
        InstanceConfig config = MakeConfig(1500.0f, 800.0f, 30.0f);
        config.neon.glowRadius = glow;

        // Act
        const int width = GetGlowCoverWidth(config);

        // Assert
        EXPECT_LE(width, previous) << "glowRadius " << glow;
        previous = width;
    }
}

TEST(NeonGlowCoverLayoutTest, TableWidthMatchesTheDocumentedExamples)
{
    // Arrange: the examples table of docs/design/neon-glow-cover-resolution-plan.md
    // (section 3) and docs/guides/internals.md. By hand, at kh = 5:
    // spacing = clamp(0.8 * 5, 1.6, 5) = 4 px per column;
    // longest band = (long side - 2 r) + pi / 2 r.
    //  960 x 540, r 40:  880 + 62.8 = 943 px -> ceil(943 / 4) = 236 columns;
    //                    2 + 128 + 64 + 236 = 430 -> next multiple of 64 = 448.
    //  1840 x 1000, r 40: 1760 + 62.8 = 1823 px -> 456 columns; 650 -> 704.
    //  200 x 120 : ~180 px -> 45 columns; 239 -> 256 (also the floor).
    //  1840 x 1000 at kh 2: spacing = clamp(1.6, 1.6, 5) = 1.6; 1139 columns -> clamped to 1024.
    InstanceConfig small = MakeConfig(960, 540, 40);
    InstanceConfig band = MakeConfig(1840, 1000, 40);
    InstanceConfig thumb = MakeConfig(200, 120, 0);
    InstanceConfig thin = MakeConfig(1840, 1000, 40);
    thin.neon.glowRadius = 2.0f;
    small.neon.glowRadius = band.neon.glowRadius = thumb.neon.glowRadius = 5.0f;

    // Act / Assert
    EXPECT_EQ(GetGlowCoverWidth(small), 448);
    EXPECT_EQ(GetGlowCoverWidth(band), 704);
    EXPECT_EQ(GetGlowCoverWidth(thumb), 256);
    EXPECT_EQ(GetGlowCoverWidth(thin), 1024);
}

TEST(NeonGlowCoverLayoutTest, ANarrowGlowOnALargeRectStillGetsTheWholeMaximumWidth)
{
    // Arrange: a thin glow on a 4K rect needs every column
    InstanceConfig config = MakeConfig(3840.0f, 2160.0f, 40.0f);
    config.neon.glowRadius = 1.0f;

    // Act / Assert
    EXPECT_EQ(GetGlowCoverWidth(config), int(GLOW_COVER_MAX_WIDTH));
}

TEST(NeonGlowCoverLayoutTest, SegmentTableWithNoSegmentsIsTheFloor)
{
    // Arrange
    InstanceConfig config = MakeConfig(1920, 1080, 30);

    // Act / Assert
    EXPECT_EQ(GetGlowCoverSegmentWidth(PackSegmentBlock({}), config, 1024), int(GLOW_COVER_SEG_MIN_WIDTH));
}

TEST(NeonGlowCoverLayoutTest, SegmentTableIsNeverWiderThanTheMainTableNorNarrowerThanItsFloor)
{
    // Arrange
    InstanceConfig config = MakeConfig(3840, 2160, 30);
    for (float length : {0.001f, 0.005f, 0.02f, 0.1f, 0.5f})
    {
        const SegmentBlockData block = PackSegmentBlock({MakeSegment(0.3f, length)});

        // Act
        const int width = GetGlowCoverSegmentWidth(block, config, 512);

        // Assert
        EXPECT_GE(width, int(GLOW_COVER_SEG_MIN_WIDTH)) << "length " << length;
        EXPECT_LE(width, 512) << "length " << length;
        EXPECT_EQ(width % int(GLOW_COVER_WIDTH_STEP), 0) << "length " << length;
    }
}

TEST(NeonGlowCoverLayoutTest, SegmentTableWantsMoreColumnsForANarrowerBell)
{
    // Arrange
    InstanceConfig config = MakeConfig(3840, 2160, 30);
    const SegmentBlockData wide = PackSegmentBlock({MakeSegment(0.3f, 0.2f)});
    const SegmentBlockData narrow = PackSegmentBlock({MakeSegment(0.3f, 0.01f)});

    // Act / Assert
    EXPECT_GT(GetGlowCoverSegmentWidth(narrow, config, 1024), GetGlowCoverSegmentWidth(wide, config, 1024));
}

// ---------------------------------------------------------------------------
// GetGlowCoverSplit
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, SplitGivesWholeColumnsWithinEachPiecesMinimum)
{
    // Arrange / Act / Assert
    for (const InstanceConfig &config : SpanConfigs())
    {
        for (int width : {256, 448, 704, 1024})
        {
            const GlowCoverLayout layout = MakeGlowCoverLayout(width);
            const glm::vec2 split = GetGlowCoverSplit(config, layout);
            const float shared = static_cast<float>(layout.Shared());
            const float minInterior = static_cast<float>(layout.minInterior);

            for (int axis = 0; axis < 2; ++axis)
            {
                EXPECT_FLOAT_EQ(split[axis], std::round(split[axis]));
                // The straight keeps its minimum, and so does the corner (the remainder).
                EXPECT_GE(split[axis], minInterior);
                EXPECT_GE(shared - split[axis], minInterior);
            }
        }
    }
}

TEST(NeonGlowCoverLayoutTest, SplitOfASharpRectGivesTheStraightEverythingButTheCornersMinimum)
{
    // Arrange: no arc, so no columns are wanted for the corner
    InstanceConfig config = MakeConfig(800, 600, 0);
    const GlowCoverLayout layout = MakeGlowCoverLayout(512);

    // Act
    const glm::vec2 split = GetGlowCoverSplit(config, layout);

    // Assert
    const float expected = static_cast<float>(layout.Shared() - layout.minInterior);
    EXPECT_FLOAT_EQ(split.x, expected);
    EXPECT_FLOAT_EQ(split.y, expected);
}

TEST(NeonGlowCoverLayoutTest, SplitOfACircleGivesTheStraightItsMinimumOnly)
{
    // Arrange: no straight run at all
    InstanceConfig config = MakeConfig(200, 200, 100);
    const GlowCoverLayout layout = MakeGlowCoverLayout(512);

    // Act
    const glm::vec2 split = GetGlowCoverSplit(config, layout);

    // Assert
    EXPECT_FLOAT_EQ(split.x, static_cast<float>(layout.minInterior));
    EXPECT_FLOAT_EQ(split.y, static_cast<float>(layout.minInterior));
}

TEST(NeonGlowCoverLayoutTest, SplitIsProportionalToTheStraightAndTheQuarterArc)
{
    // Arrange: a straight exactly as long as the quarter arc (pi / 2 * r)
    const float radius = 100.0f;
    const float side = 2.0f * radius + glm::half_pi<float>() * radius;
    InstanceConfig config = MakeConfig(side, side, radius);
    const GlowCoverLayout layout = MakeGlowCoverLayout(512);

    // Act
    const glm::vec2 split = GetGlowCoverSplit(config, layout);

    // Assert: half the shared columns each
    EXPECT_FLOAT_EQ(split.x, std::round(static_cast<float>(layout.Shared()) * 0.5f));
    EXPECT_FLOAT_EQ(split.y, split.x);
}

TEST(NeonGlowCoverLayoutTest, SplitGivesTheLongerStraightMoreColumns)
{
    // Arrange: wide and short; .x is the vertical straights', .y the horizontal ones'
    InstanceConfig config = MakeConfig(1000, 100, 40);
    const GlowCoverLayout layout = MakeGlowCoverLayout(512);

    // Act
    const glm::vec2 split = GetGlowCoverSplit(config, layout);

    // Assert
    EXPECT_GT(split.y, split.x);
}

// ---------------------------------------------------------------------------
// Piece spans
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, PieceCountAndAllPiecesMaskAgree)
{
    // Arrange / Act / Assert
    EXPECT_EQ(GLOW_COVER_PIECES, 8);
    EXPECT_EQ(PopCount(GLOW_COVER_ALL_PIECES), size_t(GLOW_COVER_PIECES));
}

TEST(NeonGlowCoverLayoutTest, PieceSpansTileThePerimeterExactlyOnce)
{
    for (const InstanceConfig &config : SpanConfigs())
    {
        // Arrange
        const auto spans = GetGlowCoverPieceSpans(config);
        float total = 0.0f;
        std::vector<GlowCoverPieceSpan> sorted;
        for (const GlowCoverPieceSpan &span : spans)
        {
            total += span.length;
            // A zero-length piece covers nothing, so where it sits is immaterial.
            if (span.length > 0.0f)
            {
                sorted.push_back(span);
            }
        }

        // Act: order the pieces round the ring
        std::sort(sorted.begin(), sorted.end(), [](const GlowCoverPieceSpan &a, const GlowCoverPieceSpan &b)
                  { return LowerEnd(a) < LowerEnd(b); });

        // Assert: lengths sum to the whole ring and each piece starts where the previous ends
        EXPECT_NEAR(total, 1.0f, 1e-4f) << config.geometry.width << "x" << config.geometry.height << " r"
                                        << config.geometry.cornerRadius;
        for (size_t i = 0; i < sorted.size(); ++i)
        {
            const GlowCoverPieceSpan &prev = sorted[i];
            const GlowCoverPieceSpan &next = sorted[(i + 1) % sorted.size()];
            float gap = LowerEnd(next) - (LowerEnd(prev) + prev.length);
            gap -= std::round(gap);
            EXPECT_NEAR(gap, 0.0f, 1e-4f) << "piece " << i;
        }
    }
}

TEST(NeonGlowCoverLayoutTest, PieceSpansHaveUnitSignsAndNonNegativeLengths)
{
    // Arrange / Act / Assert
    for (const InstanceConfig &config : SpanConfigs())
    {
        for (const GlowCoverPieceSpan &span : GetGlowCoverPieceSpans(config))
        {
            EXPECT_TRUE(span.sign == 1.0f || span.sign == -1.0f);
            EXPECT_GE(span.length, 0.0f);
            EXPECT_GE(span.start, 0.0f);
            EXPECT_LT(span.start, 1.0f + 1e-6f);
        }
    }
}

namespace
{
    struct PieceExpect
    {
        float start;
        float sign;
        float length;
    };

    void ExpectSpans(const std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> &spans, const PieceExpect (&expected)[8],
                     float tolerance)
    {
        for (int i = 0; i < GLOW_COVER_PIECES; ++i)
        {
            EXPECT_TRUE(SameFraction(spans[i].start, expected[i].start, tolerance))
                << "piece " << i << " start " << spans[i].start << " expected " << expected[i].start;
            EXPECT_FLOAT_EQ(spans[i].sign, expected[i].sign) << "piece " << i;
            EXPECT_NEAR(spans[i].length, expected[i].length, tolerance) << "piece " << i;
        }
    }

    // How many positive-length pieces hold x, and which one is the first.
    int Holders(const std::array<GlowCoverPieceSpan, GLOW_COVER_PIECES> &spans, float x, int &first)
    {
        int count = 0;
        first = -1;
        for (int i = 0; i < GLOW_COVER_PIECES; ++i)
        {
            if (spans[i].length > 0.0f && PieceContains(spans[i], x))
            {
                first = (first < 0) ? i : first;
                ++count;
            }
        }
        return count;
    }
}

TEST(NeonGlowCoverLayoutTest, ClockwiseSpansOfASharpRectMatchTheHandComputedTable)
{
    // Arrange: 800 x 600, r 0: perimeter 2800, ws = 2/7, hs = 3/14, no arcs.
    // Walking clockwise from the top left (the shader's straightStart / cornerStart):
    //  piece 0 vertical straight: start 2 ws + hs = 11/14, +1, length hs (runs to 1)
    //  piece 2 vertical straight: start ws + hs = 1/2, -1, length hs (runs back to 2/7)
    //  piece 4 horizontal:        start 2 ws + hs = 11/14, -1, length ws (back to 1/2)
    //  piece 6 horizontal:        start 0, +1, length ws
    //  corners (zero length) sit at 11/14, 1/2, 1 (= 0), 2/7: starts and signs
    //  from the band's corner signs (-sx * sy).
    const InstanceConfig config = MakeClockwise(800, 600, 0);
    const float ws = 2.0f / 7.0f;
    const float hs = 3.0f / 14.0f;
    const PieceExpect expected[8] = {
        {11.0f / 14.0f, +1.0f, hs}, {11.0f / 14.0f, -1.0f, 0.0f}, {0.5f, -1.0f, hs}, {0.5f, +1.0f, 0.0f},
        {11.0f / 14.0f, -1.0f, ws}, {1.0f, +1.0f, 0.0f},          {0.0f, +1.0f, ws}, {2.0f / 7.0f, -1.0f, 0.0f}};

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert
    ExpectSpans(spans, expected, 1e-5f);
}

TEST(NeonGlowCoverLayoutTest, CounterClockwiseSpansOfASharpRectAreTheMirrorOfTheClockwiseTable)
{
    // Arrange: counter-clockwise the start is 1 - arcLen - cwStart (wrapped) and the direction flips:
    //  piece 0: 3/14, -1, hs        piece 1: 3/14, +1, 0
    //  piece 2: 1/2,  +1, hs        piece 3: 1/2,  -1, 0
    //  piece 4: 3/14, +1, ws        piece 5: 0,    -1, 0
    //  piece 6: 0,    -1, ws        piece 7: 5/7,  +1, 0
    InstanceConfig config = MakeConfig(800, 600, 0);
    config.geometry.winding = Winding::COUNTER_CLOCKWISE;
    const float ws = 2.0f / 7.0f;
    const float hs = 3.0f / 14.0f;
    const PieceExpect expected[8] = {{3.0f / 14.0f, -1.0f, hs}, {3.0f / 14.0f, +1.0f, 0.0f}, {0.5f, +1.0f, hs},
                                     {0.5f, -1.0f, 0.0f},        {3.0f / 14.0f, +1.0f, ws},  {0.0f, -1.0f, 0.0f},
                                     {0.0f, -1.0f, ws},          {5.0f / 7.0f, +1.0f, 0.0f}};

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert
    ExpectSpans(spans, expected, 1e-5f);
}

TEST(NeonGlowCoverLayoutTest, ClockwiseSpansOfARoundedRectMatchTheHandComputedCornerPieces)
{
    // Arrange: 800 x 600, r 100: perimeter 2000 + 200 pi = 2628.32, so
    // arc = (pi / 2 * 100) / 2628.32 = 0.059764, ws = 600 / 2628.32 = 0.228283, hs = 400 / 2628.32 = 0.152189.
    // Corner starts (clockwise): band0 2 ws + 3 arc + hs = 0.788047, -1; band1 ws + arc + hs = 0.440236, +1;
    // band2 0.788047 + hs = 0.940236, +1; band3 ws + arc = 0.288047, -1.
    const InstanceConfig config = MakeClockwise(800, 600, 100);

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert
    const float arc = 0.059764f;
    EXPECT_TRUE(SameFraction(spans[1].start, 0.788047f, 1e-4f));
    EXPECT_FLOAT_EQ(spans[1].sign, -1.0f);
    EXPECT_NEAR(spans[1].length, arc, 1e-4f);
    EXPECT_TRUE(SameFraction(spans[3].start, 0.440236f, 1e-4f));
    EXPECT_FLOAT_EQ(spans[3].sign, +1.0f);
    EXPECT_TRUE(SameFraction(spans[5].start, 0.940236f, 1e-4f));
    EXPECT_FLOAT_EQ(spans[5].sign, +1.0f);
    EXPECT_TRUE(SameFraction(spans[7].start, 0.288047f, 1e-4f));
    EXPECT_FLOAT_EQ(spans[7].sign, -1.0f);
    EXPECT_NEAR(spans[0].length, 0.152189f, 1e-4f);
    EXPECT_NEAR(spans[4].length, 0.228283f, 1e-4f);
}

TEST(NeonGlowCoverLayoutTest, ClockwisePerimeterFractionsLandInTheHandComputedPieces)
{
    // Arrange: sharp 800 x 600 clockwise: [0, 2/7] is piece 6, [2/7, 1/2] piece 2,
    // [1/2, 11/14] piece 4, [11/14, 1] piece 0.
    const auto spans = GetGlowCoverPieceSpans(MakeClockwise(800, 600, 0));
    const float fractions[] = {0.1f, 0.4f, 0.6f, 0.9f};
    const int expectedPiece[] = {6, 2, 4, 0};

    for (int i = 0; i < 4; ++i)
    {
        // Act
        int first = -1;
        const int holders = Holders(spans, fractions[i], first);

        // Assert
        EXPECT_EQ(holders, 1) << fractions[i];
        EXPECT_EQ(first, expectedPiece[i]) << fractions[i];
    }
}

TEST(NeonGlowCoverLayoutTest, CounterClockwisePerimeterFractionsLandInTheHandComputedPieces)
{
    // Arrange: counter-clockwise: [0, 3/14] is piece 0, [3/14, 1/2] piece 4,
    // [1/2, 5/7] piece 2, [5/7, 1] piece 6.
    InstanceConfig config = MakeConfig(800, 600, 0);
    config.geometry.winding = Winding::COUNTER_CLOCKWISE;
    const auto spans = GetGlowCoverPieceSpans(config);
    const float fractions[] = {0.1f, 0.35f, 0.6f, 0.9f};
    const int expectedPiece[] = {0, 4, 2, 6};

    for (int i = 0; i < 4; ++i)
    {
        // Act
        int first = -1;
        const int holders = Holders(spans, fractions[i], first);

        // Assert
        EXPECT_EQ(holders, 1) << fractions[i];
        EXPECT_EQ(first, expectedPiece[i]) << fractions[i];
    }
}

TEST(NeonGlowCoverLayoutTest, SharpRectsCornerPiecesAreZeroLength)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 0);

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert: odd pieces are corners
    for (int i = 1; i < GLOW_COVER_PIECES; i += 2)
    {
        EXPECT_FLOAT_EQ(spans[i].length, 0.0f) << "piece " << i;
    }
}

TEST(NeonGlowCoverLayoutTest, StraightPieceLengthsAreTheirSidesOverThePerimeter)
{
    // Arrange: 800 x 600, r 0 -> perimeter 2800
    InstanceConfig config = MakeConfig(800, 600, 0);

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert: even pieces 0 and 2 are the vertical sides, 4 and 6 the horizontal ones
    EXPECT_NEAR(spans[0].length, 600.0f / 2800.0f, 1e-6f);
    EXPECT_NEAR(spans[2].length, 600.0f / 2800.0f, 1e-6f);
    EXPECT_NEAR(spans[4].length, 800.0f / 2800.0f, 1e-6f);
    EXPECT_NEAR(spans[6].length, 800.0f / 2800.0f, 1e-6f);
}

TEST(NeonGlowCoverLayoutTest, StadiumHasNoVerticalStraightRun)
{
    // Arrange: height == 2 r
    InstanceConfig config = MakeConfig(400, 100, 50);

    // Act
    const auto spans = GetGlowCoverPieceSpans(config);

    // Assert
    EXPECT_FLOAT_EQ(spans[0].length, 0.0f);
    EXPECT_FLOAT_EQ(spans[2].length, 0.0f);
    EXPECT_GT(spans[4].length, 0.0f);
}

TEST(NeonGlowCoverLayoutTest, PieceStartUnderClockwiseWindingIsTheGivenStart)
{
    // Arrange / Act
    const GlowCoverPieceSpan span = GetGlowCoverPieceStart(0.3f, -1.0f, 0.05f, 0.2f, Winding::CLOCKWISE);

    // Assert
    EXPECT_FLOAT_EQ(span.start, 0.3f);
    EXPECT_FLOAT_EQ(span.sign, -1.0f);
    EXPECT_FLOAT_EQ(span.length, 0.2f);
}

TEST(NeonGlowCoverLayoutTest, PieceStartUnderCounterClockwiseWindingIsMirroredAndWrapped)
{
    // Arrange / Act
    const GlowCoverPieceSpan a = GetGlowCoverPieceStart(0.3f, 1.0f, 0.05f, 0.2f, Winding::COUNTER_CLOCKWISE);
    const GlowCoverPieceSpan b = GetGlowCoverPieceStart(0.98f, 1.0f, 0.05f, 0.2f, Winding::COUNTER_CLOCKWISE);

    // Assert: 1 - 0.05 - 0.3 = 0.65, direction flipped; 1 - 0.05 - 0.98 = -0.03 wraps to 0.97
    EXPECT_NEAR(a.start, 0.65f, 1e-6f);
    EXPECT_FLOAT_EQ(a.sign, -1.0f);
    EXPECT_NEAR(b.start, 0.97f, 1e-6f);
    EXPECT_GE(b.start, 0.0f);
    EXPECT_LT(b.start, 1.0f);
}

// ---------------------------------------------------------------------------
// GetGlowCoverPiecesTouching
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, TouchingAnIntervalAsWideAsTheRingIsEveryPiece)
{
    // Arrange
    const auto spans = GetGlowCoverPieceSpans(MakeConfig(800, 600, 40));

    // Act / Assert
    EXPECT_EQ(GetGlowCoverPiecesTouching(spans, 0.0f, 1.0f), GLOW_COVER_ALL_PIECES);
    EXPECT_EQ(GetGlowCoverPiecesTouching(spans, -0.3f, 0.8f), GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, TouchingIsUnchangedByAWholeLapOfTheInterval)
{
    // Arrange
    const auto spans = GetGlowCoverPieceSpans(MakeConfig(800, 600, 40));

    // Act
    const uint32_t direct = GetGlowCoverPiecesTouching(spans, 0.30f, 0.38f);
    const uint32_t shifted = GetGlowCoverPiecesTouching(spans, 1.30f, 1.38f);
    const uint32_t negative = GetGlowCoverPiecesTouching(spans, -0.70f, -0.62f);

    // Assert
    EXPECT_EQ(direct, shifted);
    EXPECT_EQ(direct, negative);
}

TEST(NeonGlowCoverLayoutTest, TouchingAShortIntervalInsideAPieceFindsThatPiece)
{
    // Arrange
    const auto spans = GetGlowCoverPieceSpans(MakeConfig(800, 600, 40));
    for (int piece = 0; piece < GLOW_COVER_PIECES; ++piece)
    {
        if (spans[piece].length <= 0.0f)
        {
            continue;
        }
        const float mid = LowerEnd(spans[piece]) + spans[piece].length * 0.5f;

        // Act
        const uint32_t mask = GetGlowCoverPiecesTouching(spans, mid - 1e-4f, mid + 1e-4f);

        // Assert
        EXPECT_NE(mask & (1u << piece), 0u) << "piece " << piece;
    }
}

TEST(NeonGlowCoverLayoutTest, TouchingAnIntervalAcrossTheWrapFindsPiecesOnBothSides)
{
    // Arrange
    const auto spans = GetGlowCoverPieceSpans(MakeConfig(800, 600, 40));

    // Act
    const uint32_t mask = GetGlowCoverPiecesTouching(spans, -0.02f, 0.02f);

    // Assert: both 0.01 and 0.99 are on some piece the mask names
    uint32_t expected = 0;
    for (int piece = 0; piece < GLOW_COVER_PIECES; ++piece)
    {
        if (PieceContains(spans[piece], 0.01f) || PieceContains(spans[piece], 0.99f))
        {
            expected |= 1u << piece;
        }
    }
    EXPECT_EQ(mask & expected, expected);
}

// ---------------------------------------------------------------------------
// GetGlowCoverDirtyArcPieces
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, UnchangedArcBlockDirtiesNothing)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.2f), MakeArc(0.6f, 0.1f, 0.5f)};
    const ArcBlockData block = PackArcs(config);

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(block, block, config), 0u);
}

TEST(NeonGlowCoverLayoutTest, MovedArcDirtiesASubsetOfThePiecesButNotNone)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.10f, 0.05f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.11f, 0.05f)};
    const ArcBlockData after = PackArcs(config);

    // Act
    const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);

    // Assert
    EXPECT_NE(mask, 0u);
    EXPECT_EQ(mask & ~GLOW_COVER_ALL_PIECES, 0u);
    EXPECT_LT(PopCount(mask), size_t(GLOW_COVER_PIECES));
}

TEST(NeonGlowCoverLayoutTest, MovedArcsMaskNeverExceedsTheUnionOfTheOldAndNewSupports)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const float perimeter = GetPerimeter(config);
    const float tail = static_cast<float>(TAIL_FEATHER_PX) / perimeter;
    const float head = static_cast<float>(HEAD_FEATHER_PX) / perimeter;
    const auto spans = GetGlowCoverPieceSpans(config);
    for (float start = 0.0f; start < 1.0f; start += 0.07f)
    {
        config.neon.arcs = {MakeArc(start, 0.12f)};
        const ArcBlockData before = PackArcs(config);
        config.neon.arcs = {MakeArc(start + 0.013f, 0.12f)};
        const ArcBlockData after = PackArcs(config);

        // Act
        const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);
        const uint32_t supports =
            GetGlowCoverPiecesTouching(spans, start - tail, start + 0.12f + head) |
            GetGlowCoverPiecesTouching(spans, start + 0.013f - tail, start + 0.013f + 0.12f + head);

        // Assert
        EXPECT_EQ(mask & ~supports, 0u) << "start " << start;
    }
}

TEST(NeonGlowCoverLayoutTest, MovedArcsHeadDirtiesThePieceItEntered)
{
    // Arrange: a wipe whose head crosses the middle of the longest straight
    InstanceConfig config = MakeConfig(800, 600, 40);
    const auto spans = GetGlowCoverPieceSpans(config);
    int longest = 0;
    for (int i = 0; i < GLOW_COVER_PIECES; ++i)
    {
        if (spans[i].length > spans[longest].length)
        {
            longest = i;
        }
    }
    const float mid = LowerEnd(spans[longest]) + spans[longest].length * 0.5f;
    config.neon.arcs = {MakeArc(mid - 0.05f, 0.049f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(mid - 0.05f, 0.051f)};
    const ArcBlockData after = PackArcs(config);

    // Act
    const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);

    // Assert
    EXPECT_NE(mask & (1u << longest), 0u);
    EXPECT_NE(mask, GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, ChangeToTheBrightestArcsIntensityDirtiesEveryPiece)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.0f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.4f)};
    const ArcBlockData after = PackArcs(config);

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(before, after, config), GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, ChangeToADimmerArcDirtiesOnlyWhereItReaches)
{
    // Arrange: arc 0 is the brightest and stays; arc 1 dims
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.0f), MakeArc(0.6f, 0.05f, 0.6f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.0f), MakeArc(0.6f, 0.05f, 0.4f)};
    const ArcBlockData after = PackArcs(config);

    // Act
    const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);

    // Assert
    EXPECT_NE(mask, 0u);
    EXPECT_LT(PopCount(mask), size_t(GLOW_COVER_PIECES));
}

TEST(NeonGlowCoverLayoutTest, ArcGrowingToTheWholeRingDirtiesEveryPiece)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.0f, 0.5f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};
    const ArcBlockData after = PackArcs(config);

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(before, after, config), GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, AddingAnArcDirtiesThePiecesItReaches)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.05f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.1f, 0.05f), MakeArc(0.6f, 0.05f)};
    const ArcBlockData after = PackArcs(config);

    // Act
    const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);

    // Assert: counter-clockwise, 0.6 to 0.65 lies inside the right side, 0.5 to 0.69
    // of the way round, which is band 1's straight
    EXPECT_EQ(mask, Pieces({2}));
}

TEST(NeonGlowCoverLayoutTest, MovingADarkArcDirtiesNothing)
{
    // Arrange: an arc with no intensity lights no piece
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.0f), MakeArc(0.6f, 0.05f, 0.0f)};
    const ArcBlockData before = PackArcs(config);
    config.neon.arcs = {MakeArc(0.1f, 0.05f, 1.0f), MakeArc(0.7f, 0.05f, 0.0f)};
    const ArcBlockData after = PackArcs(config);

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(before, after, config), 0u);
}

namespace
{
    // Dirty mask for arcs before -> after on a clockwise 800 x 600 sharp rect, whose pieces are
    //  P0 [11/14, 1]  P1 point 11/14  P2 [2/7, 1/2]  P3 point 1/2
    //  P4 [1/2, 11/14]  P5 point 0  P6 [0, 2/7]  P7 point 2/7
    // and whose arc feathers are 14 px / 2800 = 0.005 at each end. Every touching test widens
    // a piece by GLOW_COVER_SPAN_SLACK = 0.001. All arc positions are dyadic fractions so
    // "moved" (bitwise) is exact.
    uint32_t DirtyArcs(const std::vector<Arc> &before, const std::vector<Arc> &after)
    {
        InstanceConfig config = MakeClockwise(800, 600, 0);
        const float perimeter = GetPerimeter(config);
        return GetGlowCoverDirtyArcPieces(PackArcBlock(before, perimeter), PackArcBlock(after, perimeter), config);
    }
}

TEST(NeonGlowCoverLayoutTest, WipingTheHeadDirtiesTheSweptBandPlusTheFarPieceHoldingTheOtherEndsRamp)
{
    // Arrange: an arc [0.20, 0.70] whose head moves to 0.72, tail fixed.
    //  near(head sweep) = [0.695, 0.725] +/- slack -> P4.
    //  far = the same band half a perimeter on, [1.195, 1.225] = [0.195, 0.225] -> P6,
    //  kept because it also holds the (unmoved) tail's ramp [0.195, 0.205] -> P6.
    //  Both supports hold P6, P7, P2, P3, P4 (5 pieces); the 2-piece answer is smaller, so it wins.
    const std::vector<Arc> before = {MakeArc(0.20f, 0.50f)};
    const std::vector<Arc> after = {MakeArc(0.20f, 0.52f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({4, 6}));
}

TEST(NeonGlowCoverLayoutTest, WipingTheHeadAcrossAPieceBoundaryDirtiesBothSidesAndTheFarPiece)
{
    // Arrange: an arc [0.20, 0.78] whose head moves to 0.80, crossing 11/14 = 0.7857.
    //  near(head sweep) = [0.775, 0.805] +/- slack -> P4 (ends 0.7857), P1 (the corner point there),
    //  P0 (starts there). far = [0.274, 0.306] -> P6, P7, P2, of which the tail's ramp
    //  [0.195, 0.205] holds only P6. Supports hold 7 pieces; the 4-piece answer wins.
    const std::vector<Arc> before = {MakeArc(0.20f, 0.58f)};
    const std::vector<Arc> after = {MakeArc(0.20f, 0.60f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({0, 1, 4, 6}));
}

TEST(NeonGlowCoverLayoutTest, MovingTheTailOnlyDirtiesTheSweptBandAndTheFarPieceHoldingTheHead)
{
    // Arrange: an arc [0.25, 0.75] whose tail moves to 0.28125, head fixed.
    //  near(tail sweep) = [0.245, 0.28625] +/- slack -> P6, P7 (point 2/7), P2 (starts 2/7).
    //  far = [0.744, 0.787] -> P4, P1, P0, of which the head's ramp [0.745, 0.755] holds P4.
    //  The supports hold P6, P7, P2, P3, P4 (5 pieces); the 4-piece answer wins, and P3 (the point
    //  at 0.5, covered by the plateau only) is NOT dirty.
    const std::vector<Arc> before = {MakeArc(0.25f, 0.5f)};
    const std::vector<Arc> after = {MakeArc(0.28125f, 0.46875f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({2, 4, 6, 7}));
}

TEST(NeonGlowCoverLayoutTest, AnArcThatJumpsFarDirtiesExactlyItsOldAndNewSupports)
{
    // Arrange: a short arc [0.125, 0.1875] jumping to [0.375, 0.4375]. Both ends move, so the
    // swept bands are [0.12, 0.38] and [0.18, 0.44] (P6, P7, P2: 3 pieces) which would dirty the
    // point P7 the arc never touches; the supports are P6 (old) and P2 (new): 2 pieces, so
    // the support union wins - no more than the two supports.
    const std::vector<Arc> before = {MakeArc(0.125f, 0.0625f)};
    const std::vector<Arc> after = {MakeArc(0.375f, 0.0625f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({2, 6}));
}

TEST(NeonGlowCoverLayoutTest, ADimmerArcThatMovesAndChangesIntensityDirtiesBothSupports)
{
    // Arrange: arc B changes intensity (0.5 -> 0.4) AND moves, so it is not the plain-move
    // case; the bright arc A elsewhere keeps the brightest value. Old support of B
    // [0.12, 0.1925] -> P6; new [0.37, 0.4425] -> P2; A [0.6, 0.7] is unchanged.
    const Arc bright = MakeArc(0.625f, 0.125f, 1.0f);
    const std::vector<Arc> before = {bright, MakeArc(0.125f, 0.0625f, 0.5f)};
    const std::vector<Arc> after = {bright, MakeArc(0.375f, 0.0625f, 0.4f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({2, 6}));
}

TEST(NeonGlowCoverLayoutTest, ADimmerArcSwitchedOffDirtiesThePiecesItLit)
{
    // Arrange: arc B (not the brightest) goes dark: its old support [0.12, 0.1925] -> P6 must be re-baked.
    const Arc bright = MakeArc(0.625f, 0.125f, 1.0f);
    const std::vector<Arc> before = {bright, MakeArc(0.125f, 0.0625f, 0.5f)};
    const std::vector<Arc> after = {bright, MakeArc(0.125f, 0.0625f, 0.0f)};

    // Act
    const uint32_t mask = DirtyArcs(before, after);

    // Assert
    EXPECT_EQ(mask, Pieces({6}));
}

TEST(NeonGlowCoverLayoutTest, DimmingTheBrightestArcDirtiesEveryPiece)
{
    // Arrange: the brightest arc's intensity clamps every piece, so DIMMING it moves them all too.
    const std::vector<Arc> before = {MakeArc(0.125f, 0.0625f, 1.0f)};
    const std::vector<Arc> after = {MakeArc(0.125f, 0.0625f, 0.5f)};

    // Act / Assert
    EXPECT_EQ(DirtyArcs(before, after), GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, ARoundedRectsMovedArcDirtiesBetweenItsEndPiecesAndItsSupports)
{
    // Arrange: bounds only, an exact mask is not worth deriving through the arcs' ramps. An arc
    // that jumps from near 0.125 to near 0.575 on a counter-clockwise 800 x 600 r 40 rect must
    // dirty the piece holding each end's position and no piece outside the two supports.
    InstanceConfig config = MakeConfig(800, 600, 40);
    const float perimeter = GetPerimeter(config);
    const ArcBlockData before = PackArcBlock({MakeArc(0.125f, 0.0625f)}, perimeter);
    const ArcBlockData after = PackArcBlock({MakeArc(0.575f, 0.0625f)}, perimeter);
    const auto spans = GetGlowCoverPieceSpans(config);
    const float feather = 14.0f / perimeter;

    // Act
    const uint32_t mask = GetGlowCoverDirtyArcPieces(before, after, config);

    // Assert
    uint32_t required = 0;
    uint32_t allowed = 0;
    for (int i = 0; i < GLOW_COVER_PIECES; ++i)
    {
        for (float x : {0.15f, 0.60f})
        {
            if (spans[i].length > 0.0f && PieceContains(spans[i], x))
            {
                required |= 1u << i;
            }
        }
    }
    allowed = GetGlowCoverPiecesTouching(spans, 0.125f - feather, 0.1875f + feather) |
              GetGlowCoverPiecesTouching(spans, 0.575f - feather, 0.6375f + feather);
    EXPECT_NE(required, 0u);
    EXPECT_EQ(mask & required, required);
    EXPECT_EQ(mask & ~allowed, 0u);
}

// ---------------------------------------------------------------------------
// GetGlowCoverDirtySegmentPieces
// ---------------------------------------------------------------------------

TEST(NeonGlowCoverLayoutTest, UnchangedSegmentBlockDirtiesNothing)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const SegmentBlockData block = PackSegmentBlock({MakeSegment(0.2f, 0.05f), MakeSegment(0.7f, 0.05f)});

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtySegmentPieces(block, block, config), 0u);
}

TEST(NeonGlowCoverLayoutTest, MovedNarrowSegmentDirtiesASubsetOfThePiecesButNotNone)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const SegmentBlockData before = PackSegmentBlock({MakeSegment(0.20f, 0.02f)});
    const SegmentBlockData after = PackSegmentBlock({MakeSegment(0.21f, 0.02f)});

    // Act
    const uint32_t mask = GetGlowCoverDirtySegmentPieces(before, after, config);

    // Assert
    EXPECT_NE(mask, 0u);
    EXPECT_EQ(mask & ~GLOW_COVER_ALL_PIECES, 0u);
    EXPECT_LT(PopCount(mask), size_t(GLOW_COVER_PIECES));
}

TEST(NeonGlowCoverLayoutTest, MovedSegmentDirtiesThePieceUnderItsNewPosition)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const auto spans = GetGlowCoverPieceSpans(config);
    for (int piece = 0; piece < GLOW_COVER_PIECES; ++piece)
    {
        if (spans[piece].length <= 0.0f)
        {
            continue;
        }
        const float mid = LowerEnd(spans[piece]) + spans[piece].length * 0.5f;
        const SegmentBlockData before = PackSegmentBlock({MakeSegment(mid - 0.3f, 0.02f)});
        const SegmentBlockData after = PackSegmentBlock({MakeSegment(mid, 0.02f)});

        // Act
        const uint32_t mask = GetGlowCoverDirtySegmentPieces(before, after, config);

        // Assert
        EXPECT_NE(mask & (1u << piece), 0u) << "piece " << piece;
    }
}

TEST(NeonGlowCoverLayoutTest, SegmentWithNoBoostDirtiesNothingWhenItMoves)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const SegmentBlockData before = PackSegmentBlock({MakeSegment(0.20f, 0.05f, 0.0f)});
    const SegmentBlockData after = PackSegmentBlock({MakeSegment(0.60f, 0.05f, 0.0f)});

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtySegmentPieces(before, after, config), 0u);
}

TEST(NeonGlowCoverLayoutTest, SegmentWhoseBellReachesRoundTheRingDirtiesEveryPiece)
{
    // Arrange: invSigma 2 -> reach min(3 / 2, 0.5) = 0.5
    InstanceConfig config = MakeConfig(800, 600, 40);
    const SegmentBlockData before = PackSegmentBlock({MakeSegment(0.2f, 1.0f)});
    const SegmentBlockData after = PackSegmentBlock({MakeSegment(0.3f, 1.0f)});

    // Act / Assert
    EXPECT_EQ(GetGlowCoverDirtySegmentPieces(before, after, config), GLOW_COVER_ALL_PIECES);
}

TEST(NeonGlowCoverLayoutTest, AddingOrRemovingASegmentDirtiesTheSamePieces)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40);
    const SegmentBlockData none = PackSegmentBlock({});
    const SegmentBlockData one = PackSegmentBlock({MakeSegment(0.4f, 0.03f)});

    // Act
    const uint32_t added = GetGlowCoverDirtySegmentPieces(none, one, config);
    const uint32_t removed = GetGlowCoverDirtySegmentPieces(one, none, config);

    // Assert
    EXPECT_NE(added, 0u);
    EXPECT_EQ(added, removed);
}

TEST(NeonGlowCoverLayoutTest, ArcAndSegmentMasksAreIndependent)
{
    // Arrange: only a segment moves
    InstanceConfig config = MakeConfig(800, 600, 40);
    config.neon.arcs = {MakeArc(0.1f, 0.05f)};
    const ArcBlockData arcs = PackArcs(config);

    // Act / Assert: the arc mask is empty, the segment mask is not
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(arcs, arcs, config), 0u);
    EXPECT_NE(GetGlowCoverDirtySegmentPieces(PackSegmentBlock({MakeSegment(0.2f, 0.02f)}),
                                             PackSegmentBlock({MakeSegment(0.4f, 0.02f)}), config),
              0u);
}

TEST(NeonGlowCoverLayoutTest, ASegmentsWholeBellAtFullWidthSetsTheDirtyPieces)
{
    // Arrange: length 0.05 -> invSigma = 1 / 0.025 = 40, bell reach = 3 / 40 = 0.075 each side.
    // Position 0.26 with the boost changing: support [0.185, 0.335] +/- slack -> P6 ([0, 0.2857]),
    // P7 (the point at 0.2857) and P2 ([0.2857, 0.5]); the leading half [0.26, 0.335] alone reaches P2.
    InstanceConfig config = MakeClockwise(800, 600, 0);
    const SegmentBlockData before = PackSegmentBlock({MakeSegment(0.26f, 0.05f, 1.0f)});
    const SegmentBlockData after = PackSegmentBlock({MakeSegment(0.26f, 0.05f, 2.0f)});

    // Act
    const uint32_t mask = GetGlowCoverDirtySegmentPieces(before, after, config);

    // Assert
    EXPECT_EQ(mask, Pieces({2, 6, 7}));
}

TEST(NeonGlowCoverLayoutTest, AMovingSegmentDirtiesBothFullWidthSupports)
{
    // Arrange: 0.26 -> 0.40, reach 0.075: old [0.185, 0.335] -> P6, P7, P2; new [0.325, 0.475] -> P2.
    InstanceConfig config = MakeClockwise(800, 600, 0);
    const SegmentBlockData before = PackSegmentBlock({MakeSegment(0.26f, 0.05f)});
    const SegmentBlockData after = PackSegmentBlock({MakeSegment(0.40f, 0.05f)});

    // Act
    const uint32_t mask = GetGlowCoverDirtySegmentPieces(before, after, config);

    // Assert
    EXPECT_EQ(mask, Pieces({2, 6, 7}));
}

TEST(NeonGlowCoverLayoutTest, TheSlackWidensAPieceByAThousandthOfThePerimeter)
{
    // Arrange: P2 starts at 2/7 = 0.285714. An interval ending at 0.2850 is 0.0007 short of
    // it, inside the 0.001 slack, so it still touches P2; one ending at 0.2840 is 0.0017 short, outside.
    const auto spans = GetGlowCoverPieceSpans(MakeClockwise(800, 600, 0));

    // Act
    const uint32_t inside = GetGlowCoverPiecesTouching(spans, 0.05f, 0.2850f);
    const uint32_t outside = GetGlowCoverPiecesTouching(spans, 0.05f, 0.2840f);

    // Assert
    EXPECT_NE(inside & Pieces({2}), 0u);
    EXPECT_EQ(outside & Pieces({2}), 0u);
}

