// SanitizeConfig replaces NaN, maps infinity to the row's bound and clamps
// everything else to [min, max], over every numeric leaf of every collection;
// the effect applies it to what a host sets. CPU only, no GL.

#include "config/config-fields.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "core/edge-lighting.h"

#include <gtest/gtest.h>

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstring>

using namespace EdgeLighting;

namespace
{
    const float NAN_F = std::numeric_limits<float>::quiet_NaN();
    const float INF_F = std::numeric_limits<float>::infinity();

    /// A config with one element in every collection, so every path can be addressed at index 0.
    Config Populated()
    {
        Config c;
        c.neon.rects[0].arcs.push_back(Arc());
        c.neon.rects[0].arcs[0].id = 1;
        c.neon.rects[0].arcs[0].colorStops.push_back(ColorStop{0.5f, glm::vec4(0.5f)});
        c.neon.rects[0].segmentBoosts.push_back(SegmentBoost());
        c.neon.rects[0].segmentBoosts[0].id = 1;
        c.neon.rects[0].segmentBoosts[0].colorStops.push_back(ColorStop{0.5f, glm::vec4(0.5f)});
        c.neon.rects[0].colorStops.push_back(ColorStop{0.5f, glm::vec4(0.5f)});
        c.spotlight.lamps.push_back(SpotLight());
        return c;
    }

    float *Leaf(Config &config, const char *path)
    {
        const FieldDescriptor *field = FindField(path);
        EXPECT_NE(field, nullptr) << path;
        return field ? static_cast<float *>(field->locate(config, FieldIndex{})) : nullptr;
    }

    const FieldDescriptor &Row(const char *path)
    {
        const FieldDescriptor *field = FindField(path);
        EXPECT_NE(field, nullptr) << path;
        return *field;
    }
} // namespace

TEST(ConfigSanitizeTest, ACleanConfigIsReportedUnchangedAndLeftBitIdentical)
{
    // Arrange
    Config config = Populated();
    const Config before = config;

    // Act
    const bool needs = NeedsSanitizing(config);
    const bool changed = SanitizeConfig(config);

    // Assert
    EXPECT_FALSE(needs);
    EXPECT_FALSE(changed);
    EXPECT_TRUE(config == before);
}

TEST(ConfigSanitizeTest, ADefaultConfigIsClean)
{
    Config config;
    EXPECT_FALSE(NeedsSanitizing(config));
    EXPECT_FALSE(SanitizeConfig(config));
}

TEST(ConfigSanitizeTest, NaNBecomesTheDefaultOfATopLevelFloat)
{
    // Arrange
    Config config = Populated();
    *Leaf(config, "droplets.amount") = NAN_F;
    *Leaf(config, "neon.resolutionScale") = NAN_F;

    // Act
    const bool changed = SanitizeConfig(config);

    // Assert
    const Config defaults;
    EXPECT_TRUE(changed);
    EXPECT_EQ(config.droplets.amount, defaults.droplets.amount);
    EXPECT_EQ(config.neon.resolutionScale, defaults.neon.resolutionScale);
}

TEST(ConfigSanitizeTest, InfinityBecomesTheRowBoundAndAnOutOfRangeValueIsClamped)
{
    // Arrange
    Config config = Populated();
    NeonRectConfig &rect = config.neon.rects[0];
    rect.intensity = INF_F;
    rect.bloomStrength = -INF_F;
    rect.glowRadius = 1e30f;
    config.neon.resolutionScale = 7.0f;

    // Act
    SanitizeConfig(config);

    // Assert
    EXPECT_EQ(static_cast<double>(rect.intensity), Row("neon.rects[].intensity").max);
    EXPECT_EQ(static_cast<double>(rect.bloomStrength), Row("neon.rects[].bloomStrength").min);
    EXPECT_EQ(static_cast<double>(rect.glowRadius), Row("neon.rects[].glowRadius").max);
    EXPECT_EQ(static_cast<double>(config.neon.resolutionScale), Row("neon.resolutionScale").max);
}

TEST(ConfigSanitizeTest, EachComponentOfAVectorIsSanitisedAlone)
{
    // Arrange: the lamp's position is unbounded finite, its tint a vec3 with a hard max.
    Config config = Populated();
    SpotLight &lamp = config.spotlight.lamps[0];
    lamp.position = glm::vec2(123.0f, NAN_F);
    lamp.tint = glm::vec3(INF_F, 0.25f, -INF_F);

    // Act
    SanitizeConfig(config);

    // Assert
    const SpotLight defaults;
    EXPECT_EQ(lamp.position.x, 123.0f) << "a finite component is left alone";
    EXPECT_EQ(lamp.position.y, defaults.position.y);
    EXPECT_EQ(static_cast<double>(lamp.tint.x), Row("spotlight.lamps[].tint").max);
    EXPECT_EQ(lamp.tint.y, 0.25f);
    EXPECT_EQ(static_cast<double>(lamp.tint.z), Row("spotlight.lamps[].tint").min);
}

TEST(ConfigSanitizeTest, EveryCollectionIsWalked)
{
    // Arrange: one bad value in each of rects, arcs, segments, the three stop lists, lamps and shapes.
    Config config = Populated();
    config.neon.rects[0].lineWidth = NAN_F;
    config.neon.rects[0].arcs[0].length = 9.0f;
    config.neon.rects[0].segmentBoosts[0].boost = INF_F;
    config.neon.rects[0].colorStops[0].color = glm::vec4(NAN_F, 2.0f, 0.5f, 0.5f);
    config.neon.rects[0].arcs[0].colorStops[0].color = glm::vec4(0.5f, -3.0f, 0.5f, 0.5f);
    config.neon.rects[0].segmentBoosts[0].colorStops[0].color = glm::vec4(0.5f, 0.5f, INF_F, 0.5f);
    config.spotlight.lamps[0].intensity = NAN_F;
    config.shapes[0].geometry.width = -INF_F;

    // Act
    const bool changed = SanitizeConfig(config);

    // Assert
    const NeonRectConfig defaultRect;
    EXPECT_TRUE(changed);
    EXPECT_EQ(config.neon.rects[0].lineWidth, defaultRect.lineWidth);
    EXPECT_EQ(config.neon.rects[0].arcs[0].length, 1.0f);
    EXPECT_EQ(static_cast<double>(config.neon.rects[0].segmentBoosts[0].boost), Row("neon.rects[].segmentBoosts[].boost").max);
    EXPECT_EQ(config.neon.rects[0].colorStops[0].color, glm::vec4(1.0f, 1.0f, 0.5f, 0.5f)) << "NaN is the seeded stop's component 1";
    EXPECT_EQ(config.neon.rects[0].arcs[0].colorStops[0].color, glm::vec4(0.5f, 0.0f, 0.5f, 0.5f));
    EXPECT_EQ(config.neon.rects[0].segmentBoosts[0].colorStops[0].color, glm::vec4(0.5f, 0.5f, 1.0f, 0.5f));
    EXPECT_EQ(config.spotlight.lamps[0].intensity, SpotLight().intensity);
    EXPECT_EQ(static_cast<double>(config.shapes[0].geometry.width), Row("shapes[].geometry.width").min);
}

TEST(ConfigSanitizeTest, NaNInAnyColourStopBecomesTheSeededWhite)
{
    // Arrange: the same NaN colour in a stop of the ring, of an arc and of a segment
    const glm::vec4 bad(NAN_F, NAN_F, NAN_F, NAN_F);
    Config config;
    NeonRectConfig &rect = config.neon.rects[0];
    rect.colorStops = {{0.0f, bad}};
    rect.arcs.resize(1);
    rect.arcs[0].colorStops = {{0.0f, bad}};
    rect.segmentBoosts.resize(1);
    rect.segmentBoosts[0].colorStops = {{0.0f, bad}};

    // Act
    SanitizeConfig(config);

    // Assert
    const glm::vec4 white(1.0f);
    EXPECT_EQ(rect.colorStops[0].color, white);
    EXPECT_EQ(rect.arcs[0].colorStops[0].color, white);
    EXPECT_EQ(rect.segmentBoosts[0].colorStops[0].color, white);
}

TEST(ConfigSanitizeTest, EveryRectAndEveryElementOfAListIsWalked)
{
    // Arrange: a second rect with two arcs, a bad value in the last element of each.
    Config config = Populated();
    config.neon.rects.push_back(NeonRectConfig());
    config.neon.rects[1].arcs.resize(2);
    config.neon.rects[1].arcs[1].id = 2;
    config.neon.rects[1].arcs[1].intensity = NAN_F;
    config.neon.rects[1].arcs[1].colorStops.push_back(ColorStop{0.0f, glm::vec4(NAN_F, 1.0f, 1.0f, 1.0f)});
    config.spotlight.lamps.push_back(SpotLight());
    config.spotlight.lamps[1].intensity = INF_F;

    // Act
    SanitizeConfig(config);

    // Assert
    EXPECT_TRUE(std::isfinite(config.neon.rects[1].arcs[1].intensity));
    EXPECT_EQ(config.neon.rects[1].arcs[1].colorStops[0].color.x, 1.0f);
    EXPECT_EQ(static_cast<double>(config.spotlight.lamps[1].intensity), Row("spotlight.lamps[].intensity").max);
}

TEST(ConfigSanitizeTest, IntegersAreClampedToTheirRow)
{
    // Arrange
    Config config = Populated();
    config.neon.rects[0].gradientLutSize = 1 << 20;
    config.droplets.lanes = 0;
    config.neon.rects[0].numSamples = INT_MIN;

    // Act
    SanitizeConfig(config);

    // Assert
    EXPECT_EQ(static_cast<double>(config.neon.rects[0].gradientLutSize), Row("neon.rects[].gradientLutSize").max);
    EXPECT_EQ(static_cast<double>(config.droplets.lanes), Row("droplets.lanes").min);
    EXPECT_EQ(static_cast<double>(config.neon.rects[0].numSamples), Row("neon.rects[].numSamples").min);
}

TEST(ConfigSanitizeTest, IdentityLeavesAndEnumsAreNotTouched)
{
    // Arrange: a duplicate-free id far past anything, and an arc id of 0 (anonymous) stay as they are.
    Config config = Populated();
    config.neon.rects[0].arcs[0].id = 0;
    config.neon.rects[0].segmentBoosts[0].id = 4000000000u;
    const Config before = config;

    // Act
    const bool changed = SanitizeConfig(config);

    // Assert
    EXPECT_FALSE(changed);
    EXPECT_TRUE(config == before);
}

TEST(ConfigSanitizeTest, SanitisingTwiceChangesNothingMore)
{
    // Arrange
    Config config = Populated();
    config.neon.rects[0].intensity = NAN_F;
    config.neon.rects[0].gradientLutSize = -5;
    config.spotlight.lamps[0].position = glm::vec2(NAN_F, INF_F);
    SanitizeConfig(config);
    const Config once = config;

    // Act
    const bool changedAgain = SanitizeConfig(config);

    // Assert
    EXPECT_FALSE(changedAgain);
    EXPECT_TRUE(config == once);
    EXPECT_FALSE(NeedsSanitizing(config));
}

TEST(ConfigSanitizeTest, NeedsSanitizingReadsOnly)
{
    // Arrange
    Config config = Populated();
    config.neon.rects[0].intensity = 1e9f;
    const Config before = config;

    // Act / Assert
    EXPECT_TRUE(NeedsSanitizing(config));
    EXPECT_EQ(config.neon.rects[0].intensity, before.neon.rects[0].intensity);
}

TEST(ConfigSanitizeEffectTest, SetConfigStoresTheSanitisedBase)
{
    // Arrange
    EdgeLightingEffect effect;
    Config config;
    config.neon.rects[0].intensity = NAN_F;
    config.neon.resolutionScale = INF_F;

    // Act
    effect.SetConfig(config);

    // Assert
    const NeonRectConfig defaultRect;
    EXPECT_EQ(effect.GetConfig().neon.rects[0].intensity, defaultRect.intensity);
    EXPECT_EQ(static_cast<double>(effect.GetConfig().neon.resolutionScale), Row("neon.resolutionScale").max);
    EXPECT_EQ(effect.GetActiveConfig().neon.rects[0].intensity, defaultRect.intensity);
}

TEST(ConfigSanitizeEffectTest, ANaNConfigIsNotAChangeEveryFrame)
{
    // Arrange: a NaN compares unequal to itself, so unsanitised it would re-key every frame.
    EdgeLightingEffect effect;
    Config config;
    config.neon.rects[0].intensity = NAN_F;
    effect.SetConfig(config);
    const Config first = effect.GetActiveConfig();

    // Act
    effect.SetConfig(config);
    effect.Update(1.0f / 60.0f);

    // Assert
    EXPECT_TRUE(effect.GetActiveConfig() == first);
}

TEST(ConfigSanitizeEffectTest, ANonFiniteFrameDeltaLeavesTheClockFinite)
{
    // Arrange
    EdgeLightingEffect effect;
    effect.Update(0.5f);

    // Act
    effect.Update(NAN_F);
    effect.Update(INF_F);
    effect.Update(-1.0f);

    // Assert
    EXPECT_DOUBLE_EQ(effect.GetClock().GetTime(), 0.5);
}

TEST(ConfigSanitizeEffectTest, AFiniteAnimatedOvershootPassesThrough)
{
    // Arrange: a finite ADD of 1e30 on the intensity, and a MULTIPLY by 1e30 on the bloom strength.
    EdgeLightingEffect effect;
    effect.SetConfig(Config());
    auto animation = std::make_shared<FieldBoundAnimation>();
    animation->Bind(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 0, std::make_shared<Constant>(1e30f), ComposeMode::ADD);
    animation->Bind(FieldId::NEON_RECT_BLOOM_STRENGTH, FieldIndex(), 0, std::make_shared<Constant>(1e30f), ComposeMode::MULTIPLY);
    effect.Attach(animation);
    animation->Play();

    // Act
    effect.Update(1.0f / 60.0f);

    // Assert
    const NeonRectConfig &active = effect.GetActiveConfig().neon.rects[0];
    EXPECT_GT(active.intensity, 1e29f) << "a finite value past the row is not clamped";
    EXPECT_GT(active.bloomStrength, 1e29f) << "a finite value past the row is not clamped";
    EXPECT_EQ(effect.GetConfig().neon.rects[0].intensity, NeonRectConfig().intensity);
}

TEST(ConfigSanitizeEffectTest, ANegativeAnimatedShapeSizeReachesTheRenderersAsZero)
{
    // An ease that overshoots while it shrinks a shape. A negative side puts the
    // perimeter on its floor, and the coverage bake then loops once per lap of a
    // straight measured in it: a slow frame, or a GPU hang.
    for (const FieldId side : {FieldId::SHAPE_GEOMETRY_WIDTH, FieldId::SHAPE_GEOMETRY_HEIGHT})
    {
        // Arrange
        EdgeLightingEffect effect;
        Config config;
        config.shapes[0].geometry.width = 400.0f;
        config.shapes[0].geometry.height = 60.0f;
        effect.SetConfig(config);
        FieldIndex shape;
        shape.item = static_cast<int>(effect.GetConfig().shapes[0].id);
        auto animation = std::make_shared<FieldBoundAnimation>();
        ASSERT_TRUE(animation->Bind(side, shape, 0, std::make_shared<Constant>(-16.0f), ComposeMode::OVERRIDE));
        effect.Attach(animation);
        animation->Play();

        // Act
        effect.Update(1.0f / 60.0f);

        // Assert
        const RectGeometry &active = effect.GetActiveConfig().shapes[0].geometry;
        const bool isWidth = side == FieldId::SHAPE_GEOMETRY_WIDTH;
        EXPECT_EQ(active.width, isWidth ? 0.0f : 400.0f);
        EXPECT_EQ(active.height, isWidth ? 60.0f : 0.0f);
    }
}

TEST(ConfigSanitizeEffectTest, ANonFiniteAnimatedValueNeverReachesTheActiveConfig)
{
    // Arrange: two MULTIPLYs by 3e38 overflow float to infinity in the composer.
    EdgeLightingEffect effect;
    effect.SetConfig(Config());
    auto animation = std::make_shared<FieldBoundAnimation>();
    animation->Bind(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 0, std::make_shared<Constant>(3e38f), ComposeMode::MULTIPLY);
    animation->Bind(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 0, std::make_shared<Constant>(3e38f), ComposeMode::MULTIPLY);
    effect.Attach(animation);
    animation->Play();

    // Act
    effect.Update(1.0f / 60.0f);

    // Assert
    EXPECT_TRUE(std::isfinite(effect.GetActiveConfig().neon.rects[0].intensity));
}

TEST(ConfigSanitizeTest, NonFiniteOnlyLeavesFiniteValuesAloneAndReplacesTheRest)
{
    // Arrange
    Config config = Populated();
    config.neon.rects[0].intensity = 1e9f;
    config.neon.rects[0].arcs[0].length = 1.0033f;
    config.neon.rects[0].bloomStrength = NAN_F;
    config.neon.rects[0].glowRadius = INF_F;
    config.neon.rects[0].gradientLutSize = 1 << 20;

    // Act
    const bool changed = SanitizeConfig(config, SanitizeMode::NON_FINITE_ONLY);

    // Assert
    EXPECT_TRUE(changed);
    EXPECT_EQ(config.neon.rects[0].intensity, 1e9f);
    EXPECT_EQ(config.neon.rects[0].arcs[0].length, 1.0033f);
    EXPECT_EQ(config.neon.rects[0].gradientLutSize, 1 << 20);
    EXPECT_EQ(config.neon.rects[0].bloomStrength, NeonRectConfig().bloomStrength);
    EXPECT_EQ(static_cast<double>(config.neon.rects[0].glowRadius), Row("neon.rects[].glowRadius").max);
    EXPECT_FALSE(NeedsSanitizing(config, SanitizeMode::NON_FINITE_ONLY));
    EXPECT_TRUE(NeedsSanitizing(config));
}
