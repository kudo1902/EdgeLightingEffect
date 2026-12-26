// I112 and I119: the finite maxima of the field table, and the ring width's
// clamp where the colour ring is baked and where the effect compares widths.
// CPU only; the effect is never initialised.

#include "config/capacities.h"
#include "config/config-fields.h"
#include "core/edge-lighting.h"
#include "util/color-utils.h"

#include <gtest/gtest.h>

#include <cfloat>
#include <climits>
#include <string>
#include <vector>

using namespace EdgeLighting;

namespace
{
    const char *const PIXEL_PATHS[] = {
        "shapes[].geometry.width", "shapes[].geometry.height", "shapes[].geometry.cornerRadius",
        "shapes[].glowSideSoftness", "neon.rects[].opaqueInsideCutoff.size",
        "neon.rects[].opaqueInsideCutoff.softness", "neon.rects[].opaqueOutsideCutoff.size",
        "neon.rects[].opaqueOutsideCutoff.softness", "neon.rects[].lineWidth", "neon.rects[].glowRadius",
        "neon.rects[].insideCutoff.size", "neon.rects[].insideCutoff.softness", "neon.rects[].outsideCutoff.size",
        "neon.rects[].outsideCutoff.softness", "droplets.bandWidth", "spotlight.clipArea.width",
        "spotlight.clipArea.height", "spotlight.clipArea.cornerRadius", "spotlight.clipArea.edgeSoftness",
        "spotlight.lamps[].throwLength", "spotlight.lamps[].apertureWidth", "spotlight.lamps[].bloomRadius"};

    const char *const GAIN_PATHS[] = {
        "neon.rects[].intensity", "neon.rects[].bloomStrength", "neon.rects[].arcs[].intensity",
        "neon.rects[].segmentBoosts[].boost", "lensFlare.size", "lensFlare.color", "lensFlare.intensity",
        "lensFlare.spread", "lensFlare.ghostSpacing", "lensFlare.ghostColor", "droplets.tint",
        "spotlight.lamps[].intensity", "spotlight.lamps[].bloom", "spotlight.lamps[].tint"};

    // Unbounded on purpose: a host may accumulate a position, an angle, a rate.
    const char *const UNBOUNDED_PATHS[] = {"shapes[].geometry.position", "neon.rects[].hueRotationRate",
                                           "neon.rects[].arcs[].start", "spotlight.lamps[].angle",
                                           "lensFlare.perimeterOffset", "droplets.speed"};

    const FieldDescriptor &Row(const char *path)
    {
        const FieldDescriptor *field = FindField(path);
        EXPECT_NE(field, nullptr) << path;
        static const FieldDescriptor none{};
        return field != nullptr ? *field : none;
    }
}

TEST(InputLimitsTest, EveryPixelLengthHasTheSameFiniteMaximum)
{
    for (const char *path : PIXEL_PATHS)
    {
        EXPECT_EQ(Row(path).max, 65536.0) << path;
    }
}

TEST(InputLimitsTest, EveryMultiplierHasTheSameFiniteMaximum)
{
    for (const char *path : GAIN_PATHS)
    {
        EXPECT_EQ(Row(path).max, 1000.0) << path;
    }
}

TEST(InputLimitsTest, PositionsAnglesAndRatesStayUnbounded)
{
    for (const char *path : UNBOUNDED_PATHS)
    {
        EXPECT_GE(Row(path).max, static_cast<double>(FLT_MAX)) << path;
    }
}

TEST(InputLimitsTest, RingSizeLanesAndFalloffAreCapped)
{
    EXPECT_EQ(Row("neon.rects[].gradientLutSize").max, static_cast<double>(ColorUtils::MAX_RING_SIZE));
    EXPECT_EQ(Row("droplets.lanes").max, static_cast<double>(Limits::DROPLET_LANES));
    EXPECT_EQ(Row("neon.rects[].filamentFalloff").max, 32.0);
    EXPECT_EQ(std::string(Row("neon.rects[].gradientLutSize").help).find("no upper limit"), std::string::npos);
}

TEST(InputLimitsTest, NoSoftRangeExceedsItsHardMaximum)
{
    size_t count = 0;
    const FieldDescriptor *table = GetFieldDescriptors(count);
    for (size_t i = 0; i < count; ++i)
    {
        EXPECT_LE(table[i].softMax, table[i].max) << table[i].path;
    }
}

TEST(InputLimitsTest, BakeRingClampsAHugeWidthInsteadOfAllocatingIt)
{
    ColorStop stop;
    stop.color = glm::vec4(1.0f);
    const std::vector<float> ring = ColorUtils::BakeRing({stop}, BlendSpace::RGB, INT_MAX);
    EXPECT_EQ(ring.size(), static_cast<size_t>(ColorUtils::MAX_RING_SIZE) * 4);
    EXPECT_EQ(ColorUtils::BakeRing({stop}, BlendSpace::RGB, -5).size(), static_cast<size_t>(ColorUtils::MIN_RING_SIZE) * 4);
}

TEST(InputLimitsTest, TwoWidthsAboveTheCapAreOneWidthToTheFade)
{
    // Arrange: a fade compares ring widths, and rings of two widths cannot be
    // blended. Past the cap both widths are the cap, so a stop change fades.
    auto make = [](int width, float red) {
        Config c;
        NeonRectConfig &rect = c.neon.rects[0];
        rect.gradientLutSize = width;
        rect.colorTransitionDuration = 1.0f;
        ColorStop a;
        a.position = 0.0f;
        a.color = glm::vec4(red, 0.0f, 0.0f, 1.0f);
        ColorStop b;
        b.position = 0.5f;
        b.color = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
        rect.colorStops = {a, b};
        return c;
    };
    EdgeLightingEffect effect;
    effect.SetConfig(make(5000, 1.0f));
    effect.Update(1.0f / 60.0f);

    // Act
    effect.SetConfig(make(9000, 0.5f));
    effect.Update(1.0f / 60.0f);

    // Assert
    EXPECT_TRUE(effect.GetActiveConfig().neon.rects[0].colorTransition.Active());
}
