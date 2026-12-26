#include "neon-test-helpers.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>

// I119 and V40: the region and ring-field math at the table's new maxima, and
// the filament's CPU extent against the shader's own expression.

using namespace EdgeLighting;
using namespace EdgeLighting::NeonGeometry;
using NeonTest::MakeConfig;

namespace
{
    // The hard maxima of config-fields.cpp (PIXEL_LIMIT, GAIN_LIMIT).
    constexpr float kPixelLimit = 65536.0f;
    constexpr float kGainLimit = 1000.0f;

    InstanceConfig MakeExtremeConfig(float scale)
    {
        InstanceConfig config = MakeConfig(kPixelLimit, kPixelLimit, kPixelLimit, scale);
        config.neon.glowRadius = kPixelLimit;
        config.neon.bloomStrength = kGainLimit;
        config.neon.intensity = kGainLimit;
        config.neon.lineWidth = kPixelLimit;
        config.neon.insideCutoff.enable = true;
        config.neon.insideCutoff.size = kPixelLimit;
        config.neon.insideCutoff.softness = kPixelLimit;
        config.neon.outsideCutoff.enable = true;
        config.neon.outsideCutoff.size = kPixelLimit;
        config.neon.outsideCutoff.softness = kPixelLimit;
        return config;
    }

    void ExpectSaneRegion(const BufferRegion &region)
    {
        EXPECT_GE(region.texels.x, 1);
        EXPECT_GE(region.texels.y, 1);
        EXPECT_LT(region.texels.x, INT_MAX / 4);
        EXPECT_LT(region.texels.y, INT_MAX / 4);
        EXPECT_TRUE(std::isfinite(region.origin.x) && std::isfinite(region.origin.y));
        EXPECT_TRUE(std::isfinite(region.size.x) && std::isfinite(region.size.y));
    }

    void ExpectSaneWindow(const glm::ivec4 &window, const glm::ivec2 &total)
    {
        EXPECT_GE(window.x, 0);
        EXPECT_GE(window.y, 0);
        EXPECT_LE(window.x, window.z);
        EXPECT_LE(window.y, window.w);
        EXPECT_LE(window.z, total.x);
        EXPECT_LE(window.w, total.y);
        EXPECT_GE(window.z - window.x, 1);
        EXPECT_GE(window.w - window.y, 1);
    }

    void ExpectSaneRingLayout(const RingFieldLayout &layout, int width, int height)
    {
        EXPECT_GE(layout.size.x, 0);
        EXPECT_GE(layout.size.y, 0);
        EXPECT_LE(layout.size.x, width);
        EXPECT_LE(layout.size.y, height);
        EXPECT_GE(layout.hole.x, 0);
        EXPECT_GE(layout.hole.y, 0);
        EXPECT_LE(layout.hole.x, layout.hole.z);
        EXPECT_LE(layout.hole.y, layout.hole.w);
        EXPECT_LE(layout.hole.z, layout.size.x);
        EXPECT_LE(layout.hole.w, layout.size.y);
        EXPECT_GE(layout.rows.x, 0);
        EXPECT_GE(layout.rows.y, layout.rows.x);
        EXPECT_GE(layout.atlas.x, 0);
        EXPECT_GE(layout.atlas.y, layout.rows.y);
        EXPECT_LT(layout.atlas.y, INT_MAX / 4);
    }

    // The shader's sigma and reach, ported from neon-shade.glsl in double with
    // NO exponent cap - the ground truth the capped CPU mirror has to cover.
    // `float N = 2.0 * max(uFilamentFalloff, 1e-3);`
    // `float nyquist = (uResolutionScale < 1.0) ? FILAMENT_NYQUIST_SAMPLE_PX / pow(log2(1.0 / FILAMENT_NYQUIST_MIN_SHARE), 1.0 / N) : 0.0;`
    // `float sigma = max(max(halfWidth, max(minHalf, 1e-3)), nyquist);`
    // `float reachSigmas = clamp(pow(log2(FILAMENT_GAIN / FILAMENT_CUTOFF), 1.0 / N), 2.0, 64.0);`
    double ShaderReach(float falloff, float scale, float lineWidth)
    {
        const double n = 2.0 * std::max(static_cast<double>(falloff), 1e-3);
        const double minHalf = FILAMENT_MIN_HALF_WIDTH * static_cast<double>(scale);
        const double halfWidth = static_cast<double>(lineWidth) * 0.5 * static_cast<double>(scale);
        const double nyquist =
            (scale < 1.0f) ? FILAMENT_NYQUIST_SAMPLE_PX / std::pow(std::log2(1.0 / FILAMENT_NYQUIST_MIN_SHARE), 1.0 / n)
                           : 0.0;
        const double sigma = std::max(std::max(halfWidth, std::max(minHalf, 1e-3)), nyquist);
        const double reachSigmas = std::clamp(std::pow(std::log2(FILAMENT_GAIN / FILAMENT_CUTOFF), 1.0 / n),
                                              FILAMENT_REACH_MIN_SIGMAS, FILAMENT_REACH_MAX_SIGMAS);
        return sigma * reachSigmas;
    }
}

// ---------------------------------------------------------------------------
// ClampToIntRange
// ---------------------------------------------------------------------------

TEST(NeonGeometryLimitsTest, ClampToIntRangeLeavesAnyUsableValueAlone)
{
    EXPECT_EQ(ClampToIntRange(0.0f), 0.0f);
    EXPECT_EQ(ClampToIntRange(-1234.5f), -1234.5f);
    EXPECT_EQ(ClampToIntRange(INT_CONVERT_LIMIT), INT_CONVERT_LIMIT);
}

TEST(NeonGeometryLimitsTest, ClampToIntRangeBoundsHugeAndNonFiniteValues)
{
    EXPECT_EQ(ClampToIntRange(1e10f), INT_CONVERT_LIMIT);
    EXPECT_EQ(ClampToIntRange(-FLT_MAX), -INT_CONVERT_LIMIT);
    EXPECT_EQ(ClampToIntRange(INFINITY), INT_CONVERT_LIMIT);
    EXPECT_EQ(ClampToIntRange(NAN), 0.0f);
}

// ---------------------------------------------------------------------------
// The region and ring-field math at the maxima
// ---------------------------------------------------------------------------

TEST(NeonGeometryLimitsTest, RegionAndRingLayoutsStayInsideIntAtTheMaxima)
{
    const int viewports[][2] = {{1920, 1080}, {3840, 2160}, {64, 48}};
    const float scales[] = {0.001f, 0.35f, 0.5f, 1.0f};
    for (const auto &vp : viewports)
    {
        for (const float scale : scales)
        {
            // Arrange
            const InstanceConfig config = MakeExtremeConfig(scale);
            const float ringWidth = GetRingWidth(config, scale);
            const float margin = GetGlowMargin(config, scale, true);
            const glm::vec2 centerFull(vp[0] * 0.5f, vp[1] * 0.5f);
            const glm::vec2 outer(std::max(ringWidth, margin) + kPixelLimit);
            const glm::ivec2 total(vp[0], vp[1]);

            // Act
            const BufferRegion gather = GetBufferRegion(outer, centerFull, vp[0], vp[1], scale);
            const BufferRegion whole = GetViewportRegion(centerFull, vp[0], vp[1], scale);
            const glm::ivec4 window = GetSubWindow(whole, outer);
            const BufferRegion field = GetFieldRegion(config, outer, vp[0], vp[1]);
            const ReducedLayout reduced = GetRegionLayout(whole.texels, window);
            Annulus ring;
            ring.outer = outer;
            ring.hole = glm::vec2(kPixelLimit);
            const RingFieldLayout layout = ComputeRingFieldLayout(ring, centerFull, vp[0], vp[1]);

            // Assert
            EXPECT_TRUE(std::isfinite(ringWidth)) << "scale " << scale;
            EXPECT_TRUE(std::isfinite(margin)) << "scale " << scale;
            ExpectSaneRegion(gather);
            ExpectSaneRegion(whole);
            ExpectSaneRegion(field);
            ExpectSaneWindow(window, whole.texels);
            EXPECT_LE(reduced.origin.x + reduced.texels.x, whole.texels.x);
            EXPECT_LE(reduced.origin.y + reduced.texels.y, whole.texels.y);
            EXPECT_GE(reduced.texels.x, 1);
            EXPECT_GE(reduced.texels.y, 1);
            ExpectSaneRingLayout(layout, vp[0], vp[1]);
        }
    }
}

TEST(NeonGeometryLimitsTest, RegionAndRingLayoutsSurviveBoxesBeyondAnyConfig)
{
    // Arrange: a half-extent no field row allows, up to the largest float.
    const float huge[] = {1e10f, 3e19f, FLT_MAX};
    const glm::vec2 centerFull(960.0f, 540.0f);
    for (const float h : huge)
    {
        const glm::vec2 outer(h);
        const BufferRegion whole = GetViewportRegion(centerFull, 1920, 1080, 0.5f);

        // Act
        const BufferRegion gather = GetBufferRegion(outer, centerFull, 1920, 1080, 0.5f);
        const glm::ivec4 window = GetSubWindow(whole, outer);
        Annulus ring;
        ring.outer = outer;
        ring.hole = outer * 0.5f;
        const RingFieldLayout layout = ComputeRingFieldLayout(ring, centerFull, 1920, 1080);

        // Assert
        ExpectSaneRegion(gather);
        ExpectSaneWindow(window, whole.texels);
        ExpectSaneRingLayout(layout, 1920, 1080);
        EXPECT_EQ(layout.size, glm::ivec2(1920, 1080)) << "a ring wider than the frame is the whole frame";
    }
}

TEST(NeonGeometryLimitsTest, ScaledExtentIsAtLeastOneAndNeverOverflows)
{
    EXPECT_EQ(GetScaledExtent(1920, 0.0f), 1);
    EXPECT_EQ(GetScaledExtent(INT_MAX, 1.0f), static_cast<int>(ClampToIntRange(static_cast<float>(INT_MAX))));
    EXPECT_EQ(GetScaledExtent(1920, 0.5f), 960);
}

// ---------------------------------------------------------------------------
// I131: the solve for the corner skip ends where floats are a pixel apart
// ---------------------------------------------------------------------------

TEST(NeonGeometryLimitsTest, CornerSkipSolveEndsWhereFloatsAreCoarserThanItsTolerance)
{
    // Arrange: legal settings whose crossing lies past 4.2M px, where two
    // neighbouring floats are more than the solve's 0.25 px apart. A
    // regression here does not fail, it hangs until ctest's timeout.
    const float glowRadii[] = {80.0f, 2000.0f, kPixelLimit};
    for (const float glowRadius : glowRadii)
    {
        for (const float emission : {330.0f, 1000.0f, 1.0e6f})
        {
            InstanceConfig config = MakeConfig(600, 400, 24, 1.0f);
            config.neon.glowRadius = glowRadius;
            config.neon.bloomStrength = kGainLimit;

            // Act
            const float skip = GetCornerSkip(config, 1.0f, emission);
            const float inner = GetGlowInnerReach(config, 1.0f, emission);

            // Assert: where the arc is cut its light is under the budget, unless
            // the solve gave up on cutting it
            EXPECT_TRUE(std::isfinite(skip) && std::isfinite(inner));
            EXPECT_GT(skip, 0.0f);
            if (skip != CUTOFF_DISABLED_SIZE)
            {
                const GlowBoundTerms terms = GetGlowBoundTerms(config, 1.0f, emission);
                EXPECT_LE(GetCornerArcBound(terms, skip), 0.25f * GetGlowInvisibleLevel());
            }
        }
    }
}

// ---------------------------------------------------------------------------
// V40: the filament's CPU extent against the shader's expression
// ---------------------------------------------------------------------------

TEST(NeonGeometryLimitsTest, FilamentExtentCoversTheShadersReachAcrossItsRanges)
{
    const float falloffs[] = {0.001f, 0.01f, 0.5f, 1.0f, 5.0f, 32.0f};
    const float scales[] = {0.001f, 0.002f, 0.01f, 0.5f, 1.0f};
    const float lineWidths[] = {0.0f, 0.5f, 4.0f, 20.0f};
    for (const float falloff : falloffs)
    {
        for (const float scale : scales)
        {
            for (const float lineWidth : lineWidths)
            {
                // Arrange
                InstanceConfig config = MakeConfig(400, 300, 20, scale);
                config.neon.filamentFalloff = falloff;
                config.neon.lineWidth = lineWidth;

                // Act
                const FilamentExtent extent = GetFilamentExtent(config, scale);
                const double shader = ShaderReach(falloff, scale, lineWidth);

                // Assert: never tighter than the shader (a float rounding of slack)
                EXPECT_TRUE(std::isfinite(extent.reach)) << falloff << " " << scale << " " << lineWidth;
                EXPECT_GE(static_cast<double>(extent.reach), shader * (1.0 - 1e-5))
                    << "falloff " << falloff << " scale " << scale << " lineWidth " << lineWidth;
            }
        }
    }
}
