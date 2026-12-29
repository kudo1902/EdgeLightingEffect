#include "neon-test-helpers.h"
#include "renderer/neon/neon-glow-cover-layout.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::NeonGeometry;
using NeonTest::MakeArc;
using NeonTest::MakeConfig;
using NeonTest::MakeSegment;

namespace
{
    // The rect centre as the region helpers take it: viewport px from the
    // lower-left corner, y up.
    const glm::vec2 kCenter(500.0f, 400.0f);
    constexpr int kViewportW = 1000;
    constexpr int kViewportH = 800;
}

// ---------------------------------------------------------------------------
// GetClampedResolutionScale / GetClampedNumSamples / GetScaledExtent
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, ResolutionScaleBelowTheFloorClampsToTheMinimum)
{
    // Arrange
    InstanceConfig zero = MakeConfig(100, 100, 0, 0.0f);
    InstanceConfig negative = MakeConfig(100, 100, 0, -3.0f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetClampedResolutionScale(zero), MIN_RESOLUTION_SCALE);
    EXPECT_FLOAT_EQ(GetClampedResolutionScale(negative), MIN_RESOLUTION_SCALE);
}

TEST(NeonGeometryTest, ResolutionScaleAboveOneIsRefusedNotSupersampled)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100, 0, 2.0f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetClampedResolutionScale(config), 1.0f);
}

TEST(NeonGeometryTest, ResolutionScaleInRangeIsUnchanged)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100, 0, 0.35f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetClampedResolutionScale(config), 0.35f);
}

TEST(NeonGeometryTest, SampleCountClampsToOneAtTheBottom)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100);

    // Act / Assert
    config.neon.numSamples = 0;
    EXPECT_EQ(GetClampedNumSamples(config), 1);
    config.neon.numSamples = -7;
    EXPECT_EQ(GetClampedNumSamples(config), 1);
}

TEST(NeonGeometryTest, SampleCountClampsToTheShaderArrayCeiling)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100);
    config.neon.numSamples = 100000;

    // Act / Assert
    EXPECT_EQ(GetClampedNumSamples(config), int(NEON_MAX_LOOP_SAMPLES));
}

TEST(NeonGeometryTest, SampleCountInRangeIsUnchanged)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100);
    config.neon.numSamples = 64;

    // Act / Assert
    EXPECT_EQ(GetClampedNumSamples(config), 64);
}

TEST(NeonGeometryTest, ScaledExtentTruncatesAndKeepsAtLeastOneTexel)
{
    // Arrange / Act / Assert
    EXPECT_EQ(GetScaledExtent(1000, 0.25f), 250);
    EXPECT_EQ(GetScaledExtent(1234, 0.7f), 863); // 863.8 truncated
    EXPECT_EQ(GetScaledExtent(0, 0.5f), 1);
    EXPECT_EQ(GetScaledExtent(1, 0.001f), 1);
}

// ---------------------------------------------------------------------------
// GetRegionLayout
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, RegionLayoutSnapsOriginDownAndFarEdgeUpToTheSnap)
{
    // Arrange
    const glm::ivec2 grid(1000, 800);
    const glm::ivec4 window(40, 70, 100, 130);

    // Act
    const ReducedLayout layout = GetRegionLayout(grid, window);

    // Assert: origin 32, 64 (floored); far edge 128, 160 (ceiled)
    EXPECT_EQ(layout.origin, glm::ivec2(32, 64));
    EXPECT_EQ(layout.texels, glm::ivec2(96, 96));
    EXPECT_EQ(layout.grid, grid);
}

TEST(NeonGeometryTest, RegionLayoutWindowReachingTheGridEdgeEndsExactlyAtTheGrid)
{
    // Arrange: a grid that is not a multiple of the snap
    const glm::ivec2 grid(100, 80);
    const glm::ivec4 window(40, 10, 100, 80);

    // Act
    const ReducedLayout layout = GetRegionLayout(grid, window);

    // Assert
    EXPECT_EQ(layout.origin + layout.texels, grid);
}

TEST(NeonGeometryTest, RegionLayoutOriginIsTheWindowCornerFlooredToTheSnapAtEveryBoundary)
{
    // Arrange: the far edge is fixed far away, so only the origin varies.
    // Hand-computed: 31 -> 0, 32 -> 32, 33 -> 32, 63 -> 32, 64 -> 64.
    const glm::ivec2 grid(1000, 800);
    const int corners[] = {31, 32, 33, 63, 64};
    const int expected[] = {0, 32, 32, 32, 64};

    for (int i = 0; i < 5; ++i)
    {
        // Act
        const ReducedLayout layout = GetRegionLayout(grid, glm::ivec4(corners[i], corners[i], 500, 400));

        // Assert
        EXPECT_EQ(layout.origin, glm::ivec2(expected[i])) << "corner " << corners[i];
    }
}

TEST(NeonGeometryTest, RegionLayoutFarEdgeIsTheWindowEdgeCeiledToTheSnapAtEveryBoundary)
{
    // Arrange: the corner is at 0, so the texel count IS the far edge.
    // Hand-computed: 31 -> 32, 32 -> 32, 33 -> 64, 65 -> 96.
    const glm::ivec2 grid(1000, 800);
    const int edges[] = {31, 32, 33, 65};
    const int expected[] = {32, 32, 64, 96};

    for (int i = 0; i < 4; ++i)
    {
        // Act
        const ReducedLayout layout = GetRegionLayout(grid, glm::ivec4(0, 0, edges[i], edges[i]));

        // Assert
        EXPECT_EQ(layout.texels, glm::ivec2(expected[i])) << "edge " << edges[i];
    }
}

TEST(NeonGeometryTest, RegionLayoutWindowAlreadyOnTheSnapIsUnchanged)
{
    // Arrange
    const glm::ivec2 grid(1000, 800);
    const glm::ivec4 window(64, 32, 192, 96);

    // Act
    const ReducedLayout layout = GetRegionLayout(grid, window);

    // Assert
    EXPECT_EQ(layout.origin, glm::ivec2(64, 32));
    EXPECT_EQ(layout.texels, glm::ivec2(128, 64));
}

TEST(NeonGeometryTest, RegionLayoutInvariantsHoldForManyWindows)
{
    // Arrange
    const glm::ivec2 grid(517, 333);
    for (int x0 = 0; x0 < grid.x; x0 += 37)
    {
        for (int y0 = 0; y0 < grid.y; y0 += 29)
        {
            for (int w = 1; x0 + w <= grid.x; w += 91)
            {
                const glm::ivec4 window(x0, y0, x0 + w, std::min(y0 + 53, grid.y));

                // Act
                const ReducedLayout layout = GetRegionLayout(grid, window);
                const glm::ivec2 end = layout.origin + layout.texels;

                // Assert: inside the grid, snapped, containing the window
                EXPECT_GE(layout.origin.x, 0);
                EXPECT_GE(layout.origin.y, 0);
                EXPECT_LE(end.x, grid.x);
                EXPECT_LE(end.y, grid.y);
                EXPECT_EQ(layout.origin.x % REGION_ORIGIN_SNAP, 0);
                EXPECT_EQ(layout.origin.y % REGION_ORIGIN_SNAP, 0);
                EXPECT_TRUE(end.x % REGION_ORIGIN_SNAP == 0 || end.x == grid.x);
                EXPECT_TRUE(end.y % REGION_ORIGIN_SNAP == 0 || end.y == grid.y);
                EXPECT_LE(layout.origin.x, window.x);
                EXPECT_LE(layout.origin.y, window.y);
                EXPECT_GE(end.x, window.z);
                EXPECT_GE(end.y, window.w);
                EXPECT_EQ(layout.texels, end - layout.origin);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// GetViewportRegion / GetSubWindow / GetWindowRegion
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, ViewportRegionHoldsFloorViewportTimesScaleTexels)
{
    // Arrange / Act
    const BufferRegion region = GetViewportRegion(kCenter, 1234, 777, 0.7f);

    // Assert: floor(863.8) x floor(543.9)
    EXPECT_EQ(region.texels, glm::ivec2(863, 543));
}

TEST(NeonGeometryTest, ViewportRegionCoversTheWholeViewportFromTheRectCentre)
{
    // Arrange / Act
    const BufferRegion region = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);

    // Assert: the extent is the exact viewport, not the truncated texel count
    EXPECT_EQ(region.origin, -kCenter);
    EXPECT_EQ(region.size, glm::vec2(1000.0f, 800.0f));
    EXPECT_EQ(region.texels, glm::ivec2(500, 400));
}

TEST(NeonGeometryTest, SubWindowCoversTheBoxTexelsAndStaysInsideTheRegion)
{
    // Arrange: 2 px per texel; a box of +/-100 x +/-50 px about the centre
    const BufferRegion whole = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);
    const glm::vec2 outer(100.0f, 50.0f);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, outer);

    // Assert: the box spans texels 200..300 inclusive in x and 175..225 in y,
    // so the window starts at or before 200 / 175 and ends past 300 / 225
    // (its far edge is exclusive, hence z >= 301 and w >= 226)
    EXPECT_GE(window.x, 0);
    EXPECT_GE(window.y, 0);
    EXPECT_LE(window.z, whole.texels.x);
    EXPECT_LE(window.w, whole.texels.y);
    EXPECT_LE(window.x, 200);
    EXPECT_GE(window.z, 301);
    EXPECT_LE(window.y, 175);
    EXPECT_GE(window.w, 226);
}

TEST(NeonGeometryTest, SubWindowMatchesTheHandComputedWindowForAKnownBox)
{
    // Arrange: 2 px per texel, 500 x 400 grid, centre (500, 400), box +/-100 x +/-50.
    // x: first texel floor((-100 + 500) / 2) - 1 = 199, last ceil((100 + 500) / 2) + 1 = 301,
    //    102 texels wanted -> rounded up to 112 (a multiple of 16); 199 + 112 = 311.
    // y: floor(350 / 2) - 1 = 174, ceil(450 / 2) + 1 = 226, 52 wanted -> 64; 174 + 64 = 238.
    const BufferRegion whole = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, glm::vec2(100.0f, 50.0f));

    // Assert
    EXPECT_EQ(window, glm::ivec4(199, 174, 311, 238));
}

TEST(NeonGeometryTest, SubWindowSizeIsRoundedUpToTheAllocationStep)
{
    // Arrange
    const BufferRegion whole = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, glm::vec2(100.0f, 50.0f));

    // Assert
    EXPECT_EQ((window.z - window.x) % REGION_ALLOC_STEP, 0);
    EXPECT_EQ((window.w - window.y) % REGION_ALLOC_STEP, 0);
}

TEST(NeonGeometryTest, SubWindowOfABoxBiggerThanTheViewportIsTheWholeRegion)
{
    // Arrange
    const BufferRegion whole = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, glm::vec2(1.0e5f, 1.0e5f));

    // Assert
    EXPECT_EQ(window, glm::ivec4(0, 0, whole.texels.x, whole.texels.y));
}

TEST(NeonGeometryTest, SubWindowOfABoxOffTheViewportIsClampedAndNonEmpty)
{
    // Arrange: the rect centre far to the right of the viewport
    const BufferRegion whole = GetViewportRegion(glm::vec2(5000.0f, 400.0f), kViewportW, kViewportH, 0.5f);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, glm::vec2(100.0f, 50.0f));

    // Assert: still a valid window inside the grid, at least one step wide
    EXPECT_GE(window.x, 0);
    EXPECT_LT(window.x, window.z);
    EXPECT_LE(window.z, whole.texels.x);
    EXPECT_LT(window.y, window.w);
    EXPECT_LE(window.w, whole.texels.y);
}

TEST(NeonGeometryTest, SubWindowOfAnUnknownViewportIsAllOfIt)
{
    // Arrange: a region with no extent yet (the first frame's viewport)
    BufferRegion whole;
    whole.texels = glm::ivec2(10, 12);

    // Act
    const glm::ivec4 window = GetSubWindow(whole, glm::vec2(5.0f, 5.0f));

    // Assert
    EXPECT_EQ(window, glm::ivec4(0, 0, 10, 12));
}

TEST(NeonGeometryTest, WindowRegionIsWholeTexelsOfTheParentGrid)
{
    // Arrange
    const BufferRegion whole = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f); // 2 px per texel
    const glm::ivec4 window(10, 20, 60, 40);

    // Act
    const BufferRegion region = GetWindowRegion(whole, window);

    // Assert
    EXPECT_EQ(region.texels, glm::ivec2(50, 20));
    EXPECT_FLOAT_EQ(region.origin.x, whole.origin.x + 20.0f);
    EXPECT_FLOAT_EQ(region.origin.y, whole.origin.y + 40.0f);
    EXPECT_FLOAT_EQ(region.size.x, 100.0f);
    EXPECT_FLOAT_EQ(region.size.y, 40.0f);
}

// ---------------------------------------------------------------------------
// GetBufferRegion (the gather buffer)
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, BufferRegionTexelCountIsTheUnsnappedBoxPlusOneRoundedUpToTheStep)
{
    // Arrange: scale 0.5 -> 2 px per texel; box 200 x 100 px
    const glm::vec2 outer(100.0f, 50.0f);

    // Act
    const BufferRegion region = GetBufferRegion(outer, kCenter, kViewportW, kViewportH, 0.5f);

    // Assert: 100 + 1 -> 112, 50 + 1 -> 64
    EXPECT_EQ(region.texels, glm::ivec2(112, 64));
    EXPECT_FLOAT_EQ(region.size.x, 224.0f);
    EXPECT_FLOAT_EQ(region.size.y, 128.0f);
    EXPECT_FLOAT_EQ(region.origin.x, -100.0f);
    EXPECT_FLOAT_EQ(region.origin.y, -50.0f);
}

TEST(NeonGeometryTest, BufferRegionIsNeverCappedAtTheViewport)
{
    // Arrange: a box far larger than the viewport
    const glm::vec2 outer(10000.0f, 10000.0f);

    // Act
    const BufferRegion region = GetBufferRegion(outer, kCenter, kViewportW, kViewportH, 0.5f);

    // Assert: grown past the scaled viewport by the bilinear footprint
    EXPECT_GT(region.texels.x, GetScaledExtent(kViewportW, 0.5f));
    EXPECT_GT(region.texels.y, GetScaledExtent(kViewportH, 0.5f));
    EXPECT_EQ(region.texels.x % REGION_ALLOC_STEP, 0);
    EXPECT_EQ(region.texels.y % REGION_ALLOC_STEP, 0);
}

TEST(NeonGeometryTest, BufferRegionKeepsItsAllocationWhenTheRectMovesWithinTheViewport)
{
    // Arrange
    const glm::vec2 outer(100.0f, 50.0f);
    const BufferRegion first = GetBufferRegion(outer, kCenter, kViewportW, kViewportH, 0.5f);

    // Act: slide by less than the allocation step, one px at a time
    for (int dx = 1; dx < 8; ++dx)
    {
        const BufferRegion moved =
            GetBufferRegion(outer, kCenter + glm::vec2(static_cast<float>(dx), 0.0f), kViewportW, kViewportH, 0.5f);

        // Assert
        EXPECT_EQ(moved.texels, first.texels) << "dx = " << dx;
    }
}

TEST(NeonGeometryTest, BufferRegionOfABoxMissingTheViewportStillHasOneStepOfTexels)
{
    // Arrange: the whole box left of the viewport
    const glm::vec2 outer(100.0f, 50.0f);

    // Act
    const BufferRegion region = GetBufferRegion(outer, glm::vec2(-5000.0f, 400.0f), kViewportW, kViewportH, 0.5f);

    // Assert
    EXPECT_EQ(region.texels.x, REGION_ALLOC_STEP);
}

TEST(NeonGeometryTest, BufferRegionTexelGridStaysOnTheViewportsGrid)
{
    // Arrange: 4 px per texel
    const glm::vec2 outer(130.0f, 70.0f);

    // Act
    const BufferRegion region = GetBufferRegion(outer, kCenter, kViewportW, kViewportH, 0.25f);

    // Assert: the region's corner, in viewport px, is a whole number of texels
    const float cornerX = (region.origin.x + kCenter.x) / 4.0f;
    const float cornerY = (region.origin.y + kCenter.y) / 4.0f;
    EXPECT_NEAR(cornerX, std::round(cornerX), 1e-4f);
    EXPECT_NEAR(cornerY, std::round(cornerY), 1e-4f);
}

// ---------------------------------------------------------------------------
// GetRegionUVMap / GetRegionProjection
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, UVMapSendsATexelCentreToThatTexelsCentreUV)
{
    // Arrange: 2 px per texel
    const BufferRegion region = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);
    const UVMap map = GetRegionUVMap(region, 1.0f);
    const glm::ivec2 texel(120, 30);
    const glm::vec2 px = region.origin + (glm::vec2(texel) + 0.5f) * (region.size / glm::vec2(region.texels));

    // Act
    const glm::vec2 uv = px * map.scale + map.offset;

    // Assert
    EXPECT_NEAR(uv.x, (120.5f) / 500.0f, 1e-5f);
    EXPECT_NEAR(uv.y, (30.5f) / 400.0f, 1e-5f);
}

TEST(NeonGeometryTest, UVMapForAScaledReaderLandsOnTheSameTexel)
{
    // Arrange: a reader whose px are half the full-res ones
    const BufferRegion region = GetViewportRegion(kCenter, kViewportW, kViewportH, 0.5f);
    const UVMap map = GetRegionUVMap(region, 0.5f);
    const glm::vec2 fullRes = region.origin + glm::vec2(250.0f, 100.0f);

    // Act
    const glm::vec2 uv = (fullRes * 0.5f) * map.scale + map.offset;

    // Assert
    EXPECT_NEAR(uv.x, 250.0f / 1000.0f, 1e-5f);
    EXPECT_NEAR(uv.y, 100.0f / 800.0f, 1e-5f);
}

TEST(NeonGeometryTest, UVMapSendsTheRegionCornersToZeroAndOne)
{
    // Arrange
    const BufferRegion region = GetBufferRegion(glm::vec2(100.0f, 50.0f), kCenter, kViewportW, kViewportH, 0.5f);
    const UVMap map = GetRegionUVMap(region, 1.0f);

    // Act
    const glm::vec2 lo = region.origin * map.scale + map.offset;
    const glm::vec2 hi = (region.origin + region.size) * map.scale + map.offset;

    // Assert
    EXPECT_NEAR(lo.x, 0.0f, 1e-5f);
    EXPECT_NEAR(lo.y, 0.0f, 1e-5f);
    EXPECT_NEAR(hi.x, 1.0f, 1e-5f);
    EXPECT_NEAR(hi.y, 1.0f, 1e-5f);
}

TEST(NeonGeometryTest, RegionProjectionMapsTheRegionsExtentOntoMinusOneToOne)
{
    // Arrange
    const float scale = 0.5f;
    const BufferRegion region = GetBufferRegion(glm::vec2(100.0f, 50.0f), kCenter, kViewportW, kViewportH, scale);
    const glm::mat4 projection = GetRegionProjection(region, scale);
    const glm::vec2 lo = region.origin * scale;
    const glm::vec2 hi = (region.origin + region.size) * scale;

    // Act
    const glm::vec4 a = projection * glm::vec4(lo, 0.0f, 1.0f);
    const glm::vec4 b = projection * glm::vec4(hi, 0.0f, 1.0f);

    // Assert
    EXPECT_NEAR(a.x, -1.0f, 1e-5f);
    EXPECT_NEAR(a.y, -1.0f, 1e-5f);
    EXPECT_NEAR(b.x, 1.0f, 1e-5f);
    EXPECT_NEAR(b.y, 1.0f, 1e-5f);
}

// ---------------------------------------------------------------------------
// Annulus
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, AnnulusAreaIsTheBoxLessTheHole)
{
    // Arrange
    Annulus ring;
    ring.outer = glm::vec2(10.0f, 5.0f);
    ring.hole = glm::vec2(4.0f, 2.0f);
    Annulus solid;
    solid.outer = glm::vec2(10.0f, 5.0f);

    // Act / Assert: 4 * (50 - 8) and 4 * 50
    EXPECT_FLOAT_EQ(GetAnnulusArea(ring), 168.0f);
    EXPECT_FLOAT_EQ(GetAnnulusArea(solid), 200.0f);
}

TEST(NeonGeometryTest, AnnulusCoversItself)
{
    // Arrange
    Annulus ring;
    ring.outer = glm::vec2(10.0f, 5.0f);
    ring.hole = glm::vec2(4.0f, 2.0f);
    Annulus solid;
    solid.outer = glm::vec2(10.0f, 5.0f);

    // Act / Assert
    EXPECT_TRUE(AnnulusCovers(ring, ring));
    EXPECT_TRUE(AnnulusCovers(solid, solid));
}

TEST(NeonGeometryTest, AnnulusCoversASmallerBoxWithALargerHole)
{
    // Arrange
    Annulus outer;
    outer.outer = glm::vec2(10.0f, 5.0f);
    outer.hole = glm::vec2(4.0f, 2.0f);
    Annulus inner;
    inner.outer = glm::vec2(8.0f, 4.0f);
    inner.hole = glm::vec2(5.0f, 3.0f);

    // Act / Assert
    EXPECT_TRUE(AnnulusCovers(outer, inner));
}

TEST(NeonGeometryTest, AnnulusDoesNotCoverALargerBox)
{
    // Arrange
    Annulus outer;
    outer.outer = glm::vec2(10.0f, 5.0f);
    outer.hole = glm::vec2(4.0f, 2.0f);
    Annulus larger;
    larger.outer = glm::vec2(11.0f, 5.0f);
    larger.hole = glm::vec2(4.0f, 2.0f);

    // Act / Assert
    EXPECT_FALSE(AnnulusCovers(outer, larger));
}

TEST(NeonGeometryTest, AnnulusDoesNotCoverAnotherWhoseHoleIsSmaller)
{
    // Arrange: the inner one lights pixels inside the outer one's hole
    Annulus outer;
    outer.outer = glm::vec2(10.0f, 5.0f);
    outer.hole = glm::vec2(4.0f, 2.0f);
    Annulus inner;
    inner.outer = glm::vec2(8.0f, 4.0f);
    inner.hole = glm::vec2(3.0f, 1.0f);

    // Act / Assert
    EXPECT_FALSE(AnnulusCovers(outer, inner));
}

TEST(NeonGeometryTest, SolidAnnulusCoversAnyAnnulusInsideItsBox)
{
    // Arrange
    Annulus solid;
    solid.outer = glm::vec2(10.0f, 5.0f);
    Annulus ring;
    ring.outer = glm::vec2(9.0f, 5.0f);
    ring.hole = glm::vec2(1.0f, 1.0f);

    // Act / Assert
    EXPECT_TRUE(AnnulusCovers(solid, ring));
    EXPECT_FALSE(AnnulusCovers(ring, solid));
}

TEST(NeonGeometryTest, AnnulusWithAHoleEmptyOnOneAxisIsSolid)
{
    // Arrange: a hole of 0 width is no hole (PushAnnulus draws the whole box)
    Annulus flat;
    flat.outer = glm::vec2(10.0f, 5.0f);
    flat.hole = glm::vec2(0.0f, 3.0f);
    Annulus inner;
    inner.outer = glm::vec2(10.0f, 5.0f);
    inner.hole = glm::vec2(0.5f, 0.5f);

    // Act / Assert
    EXPECT_TRUE(AnnulusCovers(flat, inner));
}

// ---------------------------------------------------------------------------
// GetCutoffEnd / GetLitExtent / GetRingWidth / GetRingExtent
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, CutoffEndOfADisabledCutoffIsTheSentinel)
{
    // Arrange
    Cutoff off{false, 10.0f, 4.0f};

    // Act / Assert
    EXPECT_FLOAT_EQ(GetCutoffEnd(off, CUTOFF_FLOOR_PX), CUTOFF_DISABLED_SIZE);
}

TEST(NeonGeometryTest, CutoffEndAtOrAboveTheFloorIsSizePlusSoftness)
{
    // Arrange
    Cutoff cutoff{true, 10.0f, 4.0f};

    // Act / Assert
    EXPECT_FLOAT_EQ(GetCutoffEnd(cutoff, 1.0f), 14.0f);
}

TEST(NeonGeometryTest, CutoffEndBelowTheFloorIsHalfAFloorPastTheMidpoint)
{
    // Arrange: softness 0 -> midpoint at size, floored width 1
    Cutoff hard{true, 10.0f, 0.0f};
    Cutoff negative{true, 10.0f, -5.0f};

    // Act / Assert
    EXPECT_FLOAT_EQ(GetCutoffEnd(hard, 1.0f), 10.5f);
    EXPECT_FLOAT_EQ(GetCutoffEnd(negative, 1.0f), 10.5f);
}

TEST(NeonGeometryTest, LitExtentIsUnboundedWithBothSidesAndNoCutoffs)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);

    // Act
    const EdgeExtent lit = GetLitExtent(config);

    // Assert
    EXPECT_FLOAT_EQ(lit.in, CUTOFF_DISABLED_SIZE);
    EXPECT_FLOAT_EQ(lit.out, CUTOFF_DISABLED_SIZE);
}

TEST(NeonGeometryTest, LitExtentOfAOneSidedGlowIsZeroOnTheDarkSide)
{
    // Arrange
    InstanceConfig outside = MakeConfig(400, 300);
    outside.neon.glowSide = GlowSide::OUTSIDE;
    InstanceConfig inside = MakeConfig(400, 300);
    inside.neon.glowSide = GlowSide::INSIDE;

    // Act / Assert
    EXPECT_FLOAT_EQ(GetLitExtent(outside).in, 0.0f);
    EXPECT_FLOAT_EQ(GetLitExtent(outside).out, CUTOFF_DISABLED_SIZE);
    EXPECT_FLOAT_EQ(GetLitExtent(inside).out, 0.0f);
    EXPECT_FLOAT_EQ(GetLitExtent(inside).in, CUTOFF_DISABLED_SIZE);
}

TEST(NeonGeometryTest, LitExtentFollowsTheCutoffEnds)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.insideCutoff = Cutoff{true, 10.0f, 4.0f};
    config.neon.outsideCutoff = Cutoff{true, 20.0f, 0.0f};

    // Act
    const EdgeExtent lit = GetLitExtent(config);

    // Assert
    EXPECT_FLOAT_EQ(lit.in, 14.0f);
    EXPECT_FLOAT_EQ(lit.out, 20.5f);
}

TEST(NeonGeometryTest, LitExtentIgnoresACutoffOnTheSideTheGlowSideCulls)
{
    // Arrange: an inside cutoff under an OUTSIDE-only glow is neutralised
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.glowSide = GlowSide::OUTSIDE;
    config.neon.insideCutoff = Cutoff{true, 10.0f, 4.0f};

    // Act / Assert
    EXPECT_FLOAT_EQ(GetLitExtent(config).in, 0.0f);
}

TEST(NeonGeometryTest, RingWidthGrowsWithLineWidth)
{
    // Arrange
    float previous = 0.0f;
    for (float lineWidth : {0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 40.0f})
    {
        InstanceConfig config = MakeConfig(800, 600, 40.0f);
        config.neon.lineWidth = lineWidth;

        // Act
        const float width = GetRingWidth(config, 0.5f);

        // Assert
        EXPECT_GE(width, previous) << "lineWidth = " << lineWidth;
        previous = width;
    }
}

TEST(NeonGeometryTest, RingWidthIsAtLeastTheGuardTexelsAtTheScale)
{
    // Arrange / Act / Assert
    for (float scale : {1.0f, 0.5f, 0.25f, 0.125f})
    {
        InstanceConfig config = MakeConfig(800, 600, 40.0f, scale);
        EXPECT_GE(GetRingWidth(config, scale), static_cast<float>(RING_GUARD_TEXELS) / scale) << "scale = " << scale;
    }
}

TEST(NeonGeometryTest, RingWidthMatchesTheHandComputedFilamentReachPlusTheGuard)
{
    // Arrange: lineWidth 4, falloff 1 (N = 2). The reach in sigmas is
    // sqrt(log2(FILAMENT_GAIN / FILAMENT_CUTOFF)) = sqrt(log2(12 / 0.002)) =
    // sqrt(log2(6000)) = sqrt(12.5507) = 3.5427.
    //  - scale 1.0: sigma = lineWidth / 2 = 2, reach 7.0854, guard 1 / 1 = 1 -> 8.0854
    //  - scale 0.5: the buffer's sigma is 1 (Nyquist floor 1 / sqrt(log2(16)) = 0.5
    //    is below it), reach 3.5427 buffer px = 7.0854 full-res, guard 1 / 0.5 = 2 -> 9.0854
    InstanceConfig full = MakeConfig(800, 600, 40.0f, 1.0f);
    full.neon.lineWidth = 4.0f;
    full.neon.filamentFalloff = 1.0f;
    InstanceConfig half = full;
    half.neon.resolutionScale = 0.5f;

    // Act / Assert
    EXPECT_NEAR(GetRingWidth(full, 1.0f), 8.0854f, 0.01f);
    EXPECT_NEAR(GetRingWidth(half, 0.5f), 9.0854f, 0.01f);
}

TEST(NeonGeometryTest, GlowReachGrowsWithGlowRadiusAndBloom)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40.0f);
    float previous = 0.0f;
    for (float radius : {1.0f, 5.0f, 20.0f, 80.0f})
    {
        config.neon.glowRadius = radius;

        // Act
        const float reach = GetGlowReach(config, 0.5f);

        // Assert
        EXPECT_GE(reach, previous) << "glowRadius = " << radius;
        previous = reach;
    }

    InstanceConfig dim = MakeConfig(800, 600, 40.0f);
    dim.neon.glowRadius = 20.0f;
    dim.neon.bloomStrength = 0.0f;
    InstanceConfig bright = dim;
    bright.neon.bloomStrength = 1.5f;
    EXPECT_GT(GetGlowReach(bright, 0.5f), GetGlowReach(dim, 0.5f));
}

TEST(NeonGeometryTest, GlowReachNeverFallsBelowTheFilamentsReach)
{
    // Arrange: no glow at all, a wide soft line
    InstanceConfig config = MakeConfig(800, 600, 40.0f);
    config.neon.glowRadius = 0.0f;
    config.neon.lineWidth = 20.0f;

    // Act / Assert
    EXPECT_GE(GetGlowReach(config, 0.5f), GetFilamentExtent(config, 0.5f).reach);
    EXPECT_GT(GetGlowReach(config, 0.5f), 0.0f);
}

TEST(NeonGeometryTest, RingExtentIsTheRingWidthWhenNothingBoundsTheLitBand)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40.0f);

    // Act
    const EdgeExtent ring = GetRingExtent(config, 0.5f);

    // Assert
    EXPECT_FLOAT_EQ(ring.in, GetRingWidth(config, 0.5f));
    EXPECT_FLOAT_EQ(ring.out, GetRingWidth(config, 0.5f));
}

TEST(NeonGeometryTest, RingExtentOfAOneSidedGlowKeepsOnlyTheSafetyOnTheDarkSide)
{
    // Arrange
    InstanceConfig config = MakeConfig(800, 600, 40.0f);
    config.neon.glowSide = GlowSide::OUTSIDE;

    // Act
    const EdgeExtent ring = GetRingExtent(config, 0.5f);

    // Assert
    EXPECT_FLOAT_EQ(ring.in, LIT_EDGE_SAFETY);
    EXPECT_FLOAT_EQ(ring.out, GetRingWidth(config, 0.5f));
}

TEST(NeonGeometryTest, RingExtentNeverExceedsTheRingWidthNorTheLitBandPlusSafety)
{
    // Arrange
    for (float size : {0.0f, 2.0f, 10.0f, 500.0f})
    {
        InstanceConfig config = MakeConfig(800, 600, 40.0f);
        config.neon.outsideCutoff = Cutoff{true, size, 3.0f};

        // Act
        const EdgeExtent ring = GetRingExtent(config, 0.5f);
        const EdgeExtent lit = GetLitExtent(config);

        // Assert
        EXPECT_LE(ring.out, GetRingWidth(config, 0.5f)) << "size = " << size;
        EXPECT_LE(ring.out, lit.out + LIT_EDGE_SAFETY) << "size = " << size;
    }
}

// ---------------------------------------------------------------------------
// GetGatherScale
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, GatherScaleIsTexelsPerKernelOverTheKernelWidthWhenUnclamped)
{
    // Arrange: a 600 x 400 sharp rect has perimeter 2000, so kc = 2000 * 0.0088
    InstanceConfig config = MakeConfig(600, 400, 0.0f);
    const float kc = 2000.0f * static_cast<float>(COLOR_BLEND_PERIM_FRAC);

    // Act
    const float gather = GetGatherScale(config, 1.0f);

    // Assert
    EXPECT_NEAR(gather, static_cast<float>(GATHER_TEXELS_PER_KERNEL) / kc, 1e-6f);
    EXPECT_GT(gather, static_cast<float>(GATHER_MIN_SCALE));
    EXPECT_LT(gather, static_cast<float>(GATHER_MAX_SCALE));
}

TEST(NeonGeometryTest, GatherScaleOfATinyRectIsCappedAtTheGatherMaximum)
{
    // Arrange
    InstanceConfig config = MakeConfig(40, 24, 0.0f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetGatherScale(config, 1.0f), static_cast<float>(GATHER_MAX_SCALE));
}

TEST(NeonGeometryTest, GatherScaleOfAHugeRectIsFlooredAtTheGatherMinimum)
{
    // Arrange
    InstanceConfig config = MakeConfig(4000, 4000, 0.0f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetGatherScale(config, 1.0f), static_cast<float>(GATHER_MIN_SCALE));
}

TEST(NeonGeometryTest, GatherScaleNeverExceedsTheResolutionScaleOrTheMaximum)
{
    // Arrange / Act / Assert
    for (float scale : {1.0f, 0.5f, 0.25f, 0.1f, 0.03f})
    {
        for (float side : {20.0f, 100.0f, 400.0f, 1600.0f, 6000.0f})
        {
            InstanceConfig config = MakeConfig(side, side * 0.6f, side * 0.1f);
            const float gather = GetGatherScale(config, scale);
            EXPECT_LE(gather, scale) << "scale " << scale << " side " << side;
            EXPECT_LE(gather, static_cast<float>(GATHER_MAX_SCALE)) << "scale " << scale << " side " << side;
            EXPECT_GE(gather, std::min(static_cast<float>(GATHER_MIN_SCALE), scale))
                << "scale " << scale << " side " << side;
        }
    }
}

TEST(NeonGeometryTest, GatherScaleFallsAsTheRectGrows)
{
    // Arrange
    float previous = 1.0f;
    for (float side : {50.0f, 100.0f, 300.0f, 900.0f, 2700.0f, 8100.0f})
    {
        InstanceConfig config = MakeConfig(side, side);

        // Act
        const float gather = GetGatherScale(config, 1.0f);

        // Assert
        EXPECT_LE(gather, previous) << "side = " << side;
        previous = gather;
    }
}

// ---------------------------------------------------------------------------
// Perimeter and the eligibility / unread predicates
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, PerimeterOfASharpRectIsTwiceTheSides)
{
    // Arrange
    InstanceConfig config = MakeConfig(600, 400, 0.0f);

    // Act / Assert
    EXPECT_FLOAT_EQ(GetPerimeter(config), 2000.0f);
}

TEST(NeonGeometryTest, PerimeterOfACircleIsTwoPiR)
{
    // Arrange: radius clamps to half the shorter side
    InstanceConfig config = MakeConfig(200, 200, 1000.0f);

    // Act / Assert
    EXPECT_NEAR(GetPerimeter(config), 2.0f * glm::pi<float>() * 100.0f, 1e-3f);
}

TEST(NeonGeometryTest, GlowCoverIsUnreadForOneFullArcAndNoSegments)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};

    // Act / Assert
    EXPECT_TRUE(IsGlowCoverUnread({}, config));
}

TEST(NeonGeometryTest, GlowCoverIsReadWhenAnySegmentIsPresent)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};

    // Act / Assert
    EXPECT_FALSE(IsGlowCoverUnread({MakeSegment(0.5f, 0.1f)}, config));
}

TEST(NeonGeometryTest, GlowCoverIsReadForAPartialOrMultipleOrMissingArc)
{
    // Arrange
    InstanceConfig partial = MakeConfig(400, 300);
    partial.neon.arcs = {MakeArc(0.0f, 0.5f)};
    InstanceConfig nearlyFull = MakeConfig(400, 300);
    nearlyFull.neon.arcs = {MakeArc(0.0f, 1.0f - 1.0e-6f)};
    InstanceConfig two = MakeConfig(400, 300);
    two.neon.arcs = {MakeArc(0.0f, 1.0f), MakeArc(0.0f, 1.0f)};
    InstanceConfig none = MakeConfig(400, 300);
    none.neon.arcs.clear();

    // Act / Assert
    EXPECT_FALSE(IsGlowCoverUnread({}, partial));
    EXPECT_FALSE(IsGlowCoverUnread({}, nearlyFull));
    EXPECT_FALSE(IsGlowCoverUnread({}, two));
    EXPECT_FALSE(IsGlowCoverUnread({}, none));
}

TEST(NeonGeometryTest, PerimeterIsUnreadForAFullStoplessArcOnAnOpaqueRing)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};

    // Act / Assert
    EXPECT_TRUE(IsPerimeterUnread({}, config, true));
}

TEST(NeonGeometryTest, PerimeterIsReadWhenTheRingIsNotOpaque)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};

    // Act / Assert
    EXPECT_FALSE(IsPerimeterUnread({}, config, false));
}

TEST(NeonGeometryTest, PerimeterIsReadWhenAnySegmentExists)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f)};

    // Act / Assert
    EXPECT_FALSE(IsPerimeterUnread({MakeSegment(0.25f, 0.1f)}, config, true));
}

TEST(NeonGeometryTest, PerimeterIsReadForAPartialArcOrAnArcWithItsOwnStops)
{
    // Arrange
    InstanceConfig partial = MakeConfig(400, 300);
    partial.neon.arcs = {MakeArc(0.0f, 0.5f)};
    InstanceConfig stops = MakeConfig(400, 300);
    stops.neon.arcs = {MakeArc(0.0f, 1.0f)};
    stops.neon.arcs[0].colorStops = {{0.0f, glm::vec4(1.0f)}, {0.5f, glm::vec4(0.0f)}};

    // Act / Assert
    EXPECT_FALSE(IsPerimeterUnread({}, partial, true));
    EXPECT_FALSE(IsPerimeterUnread({}, stops, true));
}

TEST(NeonGeometryTest, PerimeterIgnoresADarkArcTheShaderSkips)
{
    // Arrange: a full lit arc plus a dark partial arc with stops
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.arcs = {MakeArc(0.0f, 1.0f), MakeArc(0.2f, 0.3f, 0.0f)};
    config.neon.arcs[1].colorStops = {{0.0f, glm::vec4(1.0f)}};

    // Act / Assert
    EXPECT_TRUE(IsPerimeterUnread({}, config, true));
}

TEST(NeonGeometryTest, FieldIsEligibleUnderARotatingHueOnAnOpaqueRing)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.5f;

    // Act / Assert
    EXPECT_TRUE(IsFieldEligible(config, true, false));
}

TEST(NeonGeometryTest, FieldIsNotEligibleForARotatingHueOverANonOpaqueRing)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.5f;

    // Act / Assert
    EXPECT_FALSE(IsFieldEligible(config, false, false));
    EXPECT_FALSE(IsFieldEligible(config, false, true));
}

TEST(NeonGeometryTest, FieldIsNotEligibleForAStillConfig)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.0f;

    // Act / Assert
    EXPECT_FALSE(IsFieldEligible(config, true, false));
}

TEST(NeonGeometryTest, FieldIsEligibleForAMovingIntensityWithAFixedHueEvenOnANonOpaqueRing)
{
    // Arrange: no rotating hue, so time cannot move the stop alpha
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.0f;

    // Act / Assert
    EXPECT_TRUE(IsFieldEligible(config, true, true));
    EXPECT_TRUE(IsFieldEligible(config, false, true));
}

TEST(NeonGeometryTest, FieldIsNeverEligibleWithTheLayerDisabled)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.enable = false;

    // Act / Assert
    EXPECT_FALSE(IsFieldEligible(config, true, true));
    EXPECT_FALSE(IsRingFieldEligible(config, true));
}

TEST(NeonGeometryTest, RingFieldIsEligibleWithAFixedHueOnAnyConfig)
{
    // Arrange: the ring is re-shaded every frame, so no motion is needed
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.0f;

    // Act / Assert
    EXPECT_TRUE(IsRingFieldEligible(config, true));
    EXPECT_TRUE(IsRingFieldEligible(config, false));
}

TEST(NeonGeometryTest, RingFieldRotatingHueNeedsAnOpaqueRing)
{
    // Arrange
    InstanceConfig config = MakeConfig(400, 300);
    config.neon.hueRotationRate = 0.5f;

    // Act / Assert
    EXPECT_TRUE(IsRingFieldEligible(config, true));
    EXPECT_FALSE(IsRingFieldEligible(config, false));
}

// ---------------------------------------------------------------------------
// Light block packing (the dirty masks read these)
// ---------------------------------------------------------------------------

TEST(NeonGeometryTest, PackedBlocksAreCappedAtTheShaderArraySizes)
{
    // Arrange
    std::vector<Arc> arcs(MAX_ARCS + 5, MakeArc(0.0f, 0.1f));
    std::vector<SegmentBoost> segments(MAX_SEGMENT_BOOSTS + 5, MakeSegment(0.5f, 0.1f));

    // Act
    const ArcBlockData arcBlock = PackArcBlock(arcs, 1000.0f);
    const SegmentBlockData segBlock = PackSegmentBlock(segments);

    // Assert
    EXPECT_EQ(arcBlock.count, int(MAX_ARCS));
    EXPECT_EQ(segBlock.count, int(MAX_SEGMENT_BOOSTS));
}

// A light's id is never packed. An id-only change makes the config unequal (so
// OnConfigChanged's arc / segment gates open) but every block the renderer compares or
// uploads is byte-equal, so no coverage piece is dirtied and no table is re-baked; the
// dirty-piece masks below are what the renderer ORs in.
TEST(NeonGeometryTest, AnIdOnlyChangeLeavesThePackedBlocksAndTheDirtyMasksUntouched)
{
    // Arrange
    std::vector<Arc> arcsA = {MakeArc(0.1f, 0.4f), MakeArc(0.6f, 0.2f)};
    std::vector<Arc> arcsB = arcsA;
    arcsA[0].id = 1;
    arcsA[1].id = 2;
    arcsB[0].id = 7;
    arcsB[1].id = 9;
    std::vector<SegmentBoost> segsA = {MakeSegment(0.25f, 0.2f, 3.0f), MakeSegment(0.7f, 0.1f, 2.0f)};
    std::vector<SegmentBoost> segsB = segsA;
    segsA[0].id = 1;
    segsA[1].id = 2;
    segsB[0].id = 5;
    segsB[1].id = 6;
    InstanceConfig config = MakeConfig(400, 300, 0, 0.0f);

    // Act
    const ArcBlockData arcBlockA = PackArcBlock(arcsA, 1000.0f);
    const ArcBlockData arcBlockB = PackArcBlock(arcsB, 1000.0f);
    const SegmentBlockData segBlockA = PackSegmentBlock(segsA);
    const SegmentBlockData segBlockB = PackSegmentBlock(segsB);

    // Assert
    EXPECT_EQ(std::memcmp(&arcBlockA, &arcBlockB, sizeof(ArcBlockData)), 0);
    EXPECT_EQ(std::memcmp(&segBlockA, &segBlockB, sizeof(SegmentBlockData)), 0);
    EXPECT_EQ(GetGlowCoverDirtyArcPieces(arcBlockA, arcBlockB, config), 0u);
    EXPECT_EQ(GetGlowCoverDirtySegmentPieces(segBlockA, segBlockB, config), 0u);
}

TEST(NeonGeometryTest, ALoneArcsEndsAbutEachOtherAsItClosesTheRing)
{
    // Arrange: one arc growing round a 1000 px outline. Free ends feather to 0 at
    // the seam, so ends still free just short of a full lap are a dark notch that
    // vanishes in the frame the length reaches 1.
    const float perimeter = 1000.0f;
    const auto abutment = [&](float length)
    {
        const std::vector<Arc> arcs = {MakeArc(0.15f, length)};
        // The packing of uArcs[].w: 2 * q for the start, 512 * q for the end.
        const int flags = static_cast<int>(PackArcFlags(arcs, 0, 1, perimeter));
        return glm::ivec2((flags / 2) % 256, flags / 512);
    };

    // Act
    const glm::ivec2 half = abutment(0.5f);
    const glm::ivec2 closing = abutment(1.0f - 0.5f * static_cast<float>(TAIL_FEATHER_PX) / perimeter);
    const glm::ivec2 closed = abutment(0.9999f);

    // Assert: free with a wide gap, sliding over the last feather's width, closed at the end.
    EXPECT_EQ(half, glm::ivec2(0, 0));
    EXPECT_NEAR(closing.x, 128, 3) << "start, half a feather short of a lap";
    EXPECT_NEAR(closing.y, 128, 3) << "end, half a feather short of a lap";
    EXPECT_GE(closed.x, 250) << "start, 0.1 px short of a lap";
    EXPECT_GE(closed.y, 250) << "end, 0.1 px short of a lap";
}

TEST(NeonGeometryTest, PackedSegmentCarriesPositionInverseSigmaBoostAndStopFlag)
{
    // Arrange
    SegmentBoost seg = MakeSegment(0.25f, 0.2f, 3.0f);

    // Act
    const SegmentBlockData block = PackSegmentBlock({seg});

    // Assert: invSigma = 1 / (length / 2)
    EXPECT_FLOAT_EQ(block.segments[0].x, 0.25f);
    EXPECT_FLOAT_EQ(block.segments[0].y, 10.0f);
    EXPECT_FLOAT_EQ(block.segments[0].z, 3.0f);
    EXPECT_FLOAT_EQ(block.segments[0].w, 0.0f);
}

// Only the first MAX_SEGMENT_BOOSTS segments reach the shader, so a longer
// list (the renderer reads the config's own vector) must not widen the glow
// bound past what the shader can emit.
TEST(NeonGeometryTest, GlowEmissionBoundIgnoresSegmentsPastTheShaderCap)
{
    // Arrange
    InstanceConfig config = MakeConfig(100, 100);
    std::vector<SegmentBoost> capped(MAX_SEGMENT_BOOSTS);
    for (SegmentBoost &s : capped)
    {
        s.boost = 0.5f;
    }
    std::vector<SegmentBoost> longer = capped;
    SegmentBoost extra;
    extra.boost = 100.0f;
    longer.push_back(extra);

    // Act / Assert
    EXPECT_FLOAT_EQ(NeonGeometry::GetGlowEmissionBound(config, longer),
                    NeonGeometry::GetGlowEmissionBound(config, capped));
}
