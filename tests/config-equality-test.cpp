// B2: the per-struct operator== is derived from the field table
// (lib/src/config/config-equality.cpp). This file holds it to the hand-written
// operators it replaced, which are frozen below, with a differential test over
// seeded random configs and a handful of explicit cases. No GL.
#include "config/config-fields.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <random>
#include <vector>

using namespace EdgeLighting;

namespace
{
    // ---------------------------------------------------------------------
    // The frozen reference. These are the operator== bodies of
    // lib/include/config/config.h at 5166b2c, the commit before B2
    // (`git show 5166b2c:lib/include/config/config.h`), copied with `member == o.member` turned into
    // `a.member == b.member`, a struct member into LegacyEqual and a vector into
    // LegacyEqualVector (std::vector::operator== is size, then each element).
    // FROZEN: never update this block, whatever Config grows - with ONE deliberate
    // exception, B6a: Arc and SegmentBoost gained an `id` (a stable identity the
    // table derives into operator==), so their two bodies below compare it too,
    // marked "B6a". An id-only difference must count as unequal; every other leaf
    // is as it was. The differential
    // test below is the proof that the derived operators behave as these did
    // on every field that existed then.
    // ---------------------------------------------------------------------
    bool LegacyEqual(const Cutoff &a, const Cutoff &b);
    bool LegacyEqual(const ClipArea &a, const ClipArea &b);
    bool LegacyEqual(const ColorStop &a, const ColorStop &b);
    bool LegacyEqual(const SegmentBoost &a, const SegmentBoost &b);
    bool LegacyEqual(const Arc &a, const Arc &b);
    bool LegacyEqual(const RectGeometry &a, const RectGeometry &b);
    bool LegacyEqual(const Shape &a, const Shape &b);
    bool LegacyEqual(const NeonRectConfig &a, const NeonRectConfig &b);
    bool LegacyEqual(const NeonConfig &a, const NeonConfig &b);
    bool LegacyEqual(const DebugConfig &a, const DebugConfig &b);
    bool LegacyEqual(const DropletsConfig &a, const DropletsConfig &b);
    bool LegacyEqual(const LensFlareConfig &a, const LensFlareConfig &b);
    bool LegacyEqual(const SpotLight &a, const SpotLight &b);
    bool LegacyEqual(const SpotlightConfig &a, const SpotlightConfig &b);
    bool LegacyEqual(const Config &a, const Config &b);

    template <typename T>
    bool LegacyEqualVector(const std::vector<T> &a, const std::vector<T> &b)
    {
        if (a.size() != b.size())
        {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (!LegacyEqual(a[i], b[i]))
            {
                return false;
            }
        }
        return true;
    }

    bool LegacyEqual(const Cutoff &a, const Cutoff &b)
    {
        return a.enable == b.enable && a.size == b.size && a.softness == b.softness;
    }

    bool LegacyEqual(const ClipArea &a, const ClipArea &b)
    {
        return a.position == b.position &&
               a.width == b.width &&
               a.height == b.height &&
               a.cornerRadius == b.cornerRadius &&
               a.edgeSoftness == b.edgeSoftness &&
               a.mode == b.mode;
    }

    bool LegacyEqual(const ColorStop &a, const ColorStop &b)
    {
        return a.position == b.position && a.color == b.color;
    }

    bool LegacyEqual(const SegmentBoost &a, const SegmentBoost &b)
    {
        return a.position == b.position &&
               a.length == b.length &&
               a.boost == b.boost &&
               LegacyEqualVector(a.colorStops, b.colorStops) &&
               a.blendSpace == b.blendSpace &&
               a.id == b.id; // B6a
    }

    bool LegacyEqual(const Arc &a, const Arc &b)
    {
        return a.start == b.start &&
               a.length == b.length &&
               a.intensity == b.intensity &&
               LegacyEqualVector(a.colorStops, b.colorStops) &&
               a.blendSpace == b.blendSpace &&
               a.id == b.id; // B6a
    }

    bool LegacyEqual(const RectGeometry &a, const RectGeometry &b)
    {
        return a.width == b.width &&
               a.height == b.height &&
               a.position == b.position &&
               a.cornerRadius == b.cornerRadius &&
               a.winding == b.winding;
    }

    bool LegacyEqual(const Shape &a, const Shape &b)
    {
        return a.id == b.id &&
               LegacyEqual(a.geometry, b.geometry) &&
               a.enable == b.enable &&
               a.glowSide == b.glowSide &&
               a.glowSideSoftness == b.glowSideSoftness;
    }

    bool LegacyEqual(const NeonRectConfig &a, const NeonRectConfig &b)
    {
        return a.shapeId == b.shapeId &&
               a.enable == b.enable &&
               a.numSamples == b.numSamples &&
               a.gradientLutSize == b.gradientLutSize &&
               a.opaqueMode == b.opaqueMode &&
               a.opaqueColor == b.opaqueColor &&
               LegacyEqual(a.opaqueInsideCutoff, b.opaqueInsideCutoff) &&
               LegacyEqual(a.opaqueOutsideCutoff, b.opaqueOutsideCutoff) &&
               a.lineWidth == b.lineWidth &&
               a.filamentFalloff == b.filamentFalloff &&
               a.intensity == b.intensity &&
               a.glowRadius == b.glowRadius &&
               a.bloomStrength == b.bloomStrength &&
               LegacyEqual(a.insideCutoff, b.insideCutoff) &&
               LegacyEqual(a.outsideCutoff, b.outsideCutoff) &&
               a.blendSpace == b.blendSpace &&
               LegacyEqualVector(a.colorStops, b.colorStops) &&
               a.hueRotationRate == b.hueRotationRate &&
               LegacyEqualVector(a.segmentBoosts, b.segmentBoosts) &&
               LegacyEqualVector(a.arcs, b.arcs) &&
               a.colorTransitionDuration == b.colorTransitionDuration;
    }

    bool LegacyEqual(const NeonConfig &a, const NeonConfig &b)
    {
        return a.enable == b.enable &&
               a.resolutionScale == b.resolutionScale &&
               LegacyEqualVector(a.rects, b.rects);
    }

    bool LegacyEqual(const DebugConfig &a, const DebugConfig &b)
    {
        return a.enable == b.enable &&
               a.showGradientLUT == b.showGradientLUT &&
               a.showColorStops == b.showColorStops &&
               a.showWireframe == b.showWireframe &&
               a.wireframeColor == b.wireframeColor &&
               a.showSharedBuffer == b.showSharedBuffer &&
               a.sharedBufferInsetSize == b.sharedBufferInsetSize &&
               a.opaqueOnly == b.opaqueOnly &&
               a.shape == b.shape &&
               a.rect == b.rect;
    }

    bool LegacyEqual(const DropletsConfig &a, const DropletsConfig &b)
    {
        return a.enable == b.enable &&
               a.amount == b.amount &&
               a.speed == b.speed &&
               a.lanes == b.lanes &&
               a.bandWidth == b.bandWidth &&
               a.bandOffset == b.bandOffset &&
               a.tint == b.tint &&
               a.followShape == b.followShape;
    }

    bool LegacyEqual(const LensFlareConfig &a, const LensFlareConfig &b)
    {
        return a.enable == b.enable &&
               a.perimeterPosition == b.perimeterPosition &&
               a.perimeterOffset == b.perimeterOffset &&
               a.size == b.size &&
               a.color == b.color &&
               a.intensity == b.intensity &&
               a.spread == b.spread &&
               a.ghostSpacing == b.ghostSpacing &&
               a.ghostSize == b.ghostSize &&
               a.ghostOffset == b.ghostOffset &&
               a.ghostColor == b.ghostColor &&
               a.ghostTint == b.ghostTint &&
               a.flareCenter == b.flareCenter &&
               a.rayDensity == b.rayDensity &&
               a.rotationRate == b.rotationRate &&
               a.resolutionScale == b.resolutionScale &&
               a.followShape == b.followShape;
    }

    bool LegacyEqual(const SpotLight &a, const SpotLight &b)
    {
        return a.position == b.position &&
               a.angle == b.angle &&
               a.beamAngle == b.beamAngle &&
               a.throwLength == b.throwLength &&
               a.spreadFalloff == b.spreadFalloff &&
               a.apertureWidth == b.apertureWidth &&
               a.softness == b.softness &&
               a.intensity == b.intensity &&
               a.bloom == b.bloom &&
               a.bloomRadius == b.bloomRadius &&
               a.colorTemp == b.colorTemp &&
               a.tint == b.tint &&
               a.enable == b.enable &&
               a.clipped == b.clipped;
    }

    bool LegacyEqual(const SpotlightConfig &a, const SpotlightConfig &b)
    {
        return a.enable == b.enable && LegacyEqualVector(a.lamps, b.lamps) &&
               LegacyEqual(a.clipArea, b.clipArea) &&
               a.resolutionScale == b.resolutionScale &&
               a.clipFollowsShape == b.clipFollowsShape &&
               a.clipShape == b.clipShape;
    }

    bool LegacyEqual(const Config &a, const Config &b)
    {
        return LegacyEqualVector(a.shapes, b.shapes) &&
               LegacyEqual(a.neon, b.neon) &&
               LegacyEqual(a.debug, b.debug) &&
               LegacyEqual(a.droplets, b.droplets) &&
               LegacyEqual(a.lensFlare, b.lensFlare) &&
               LegacyEqual(a.spotlight, b.spotlight);
    }

    // ---------------------------------------------------------------------
    // Random configs
    // ---------------------------------------------------------------------
    constexpr size_t MAX_VECTOR = 4;
    typedef std::mt19937 Rng;

    int Pick(Rng &rng, int count)
    {
        return static_cast<int>(rng() % static_cast<unsigned>(count));
    }

    float RandomFloat(Rng &rng, float current)
    {
        switch (Pick(rng, 9))
        {
        case 0:
        {
            return current; // reassigned to the value it holds
        }
        case 1:
        {
            return 0.0f;
        }
        case 2:
        {
            return -0.0f;
        }
        case 3:
        {
            return std::numeric_limits<float>::quiet_NaN();
        }
        case 4:
        {
            return 1.0f;
        }
        case 5:
        {
            return std::numeric_limits<float>::infinity();
        }
        default:
        {
            return static_cast<float>(Pick(rng, 2001) - 1000) / 100.0f;
        }
        }
    }

    /// Writes a random value (sometimes the one it holds) into the leaf @p field
    /// describes at @p where, which is a pointer typed per field.type.
    void MutateLeaf(Rng &rng, const FieldDescriptor &field, void *where)
    {
        switch (field.type)
        {
        case FieldType::BOOL:
        {
            *static_cast<bool *>(where) = (Pick(rng, 2) == 1);
            break;
        }
        case FieldType::INT:
        {
            *static_cast<int *>(where) = Pick(rng, 5) - 1;
            break;
        }
        case FieldType::UINT:
        {
            *static_cast<uint32_t *>(where) = static_cast<uint32_t>(Pick(rng, 4));
            break;
        }
        case FieldType::FLOAT:
        {
            float &value = *static_cast<float *>(where);
            value = RandomFloat(rng, value);
            break;
        }
        case FieldType::VEC2:
        {
            glm::vec2 &value = *static_cast<glm::vec2 *>(where);
            const int c = Pick(rng, 2);
            value[c] = RandomFloat(rng, value[c]);
            break;
        }
        case FieldType::VEC3:
        {
            glm::vec3 &value = *static_cast<glm::vec3 *>(where);
            const int c = Pick(rng, 3);
            value[c] = RandomFloat(rng, value[c]);
            break;
        }
        case FieldType::VEC4:
        {
            glm::vec4 &value = *static_cast<glm::vec4 *>(where);
            const int c = Pick(rng, 4);
            value[c] = RandomFloat(rng, value[c]);
            break;
        }
        case FieldType::ENUM:
        {
            *static_cast<int *>(where) = Pick(rng, field.enumCount);
            break;
        }
        }
    }

    /// A random change to the vector: grow, shrink, drop one, swap two, reverse.
    template <typename T>
    void Restructure(Rng &rng, std::vector<T> &items)
    {
        switch (Pick(rng, 5))
        {
        case 0:
        {
            if (items.size() < MAX_VECTOR)
            {
                items.push_back(T());
            }
            break;
        }
        case 1:
        {
            if (!items.empty())
            {
                items.pop_back();
            }
            break;
        }
        case 2:
        {
            if (!items.empty())
            {
                items.erase(items.begin() + Pick(rng, static_cast<int>(items.size())));
            }
            break;
        }
        case 3:
        {
            if (items.size() >= 2)
            {
                std::swap(items[static_cast<size_t>(Pick(rng, static_cast<int>(items.size())))],
                          items[static_cast<size_t>(Pick(rng, static_cast<int>(items.size())))]);
            }
            break;
        }
        default:
        {
            std::reverse(items.begin(), items.end());
            break;
        }
        }
    }

    void CollectStopVectors(Arc &a, std::vector<std::function<void(Rng &)>> &out)
    {
        out.push_back([&a](Rng &rng) { Restructure(rng, a.colorStops); });
    }

    /// Restructures one vector chosen at random from every vector in @p config.
    void RestructureOne(Rng &rng, Config &config)
    {
        std::vector<std::function<void(Rng &)>> actions;
        actions.push_back([&config](Rng &r) { Restructure(r, config.neon.rects); });
        actions.push_back([&config](Rng &r) { Restructure(r, config.shapes); });
        actions.push_back([&config](Rng &r) { Restructure(r, config.spotlight.lamps); });
        for (NeonRectConfig &rect : config.neon.rects)
        {
            NeonRectConfig *rp = &rect;
            actions.push_back([rp](Rng &r) { Restructure(r, rp->colorStops); });
            actions.push_back([rp](Rng &r) { Restructure(r, rp->arcs); });
            actions.push_back([rp](Rng &r) { Restructure(r, rp->segmentBoosts); });
            for (Arc &arc : rect.arcs)
            {
                CollectStopVectors(arc, actions);
            }
            for (SegmentBoost &seg : rect.segmentBoosts)
            {
                SegmentBoost *sp = &seg;
                actions.push_back([sp](Rng &r) { Restructure(r, sp->colorStops); });
            }
        }
        actions[static_cast<size_t>(Pick(rng, static_cast<int>(actions.size())))](rng);
    }

    /// One random change: a leaf (through the table, at a random index that
    /// exists) or the shape of a vector.
    void MutateOnce(Rng &rng, Config &config)
    {
        size_t count = 0;
        const FieldDescriptor *fields = GetFieldDescriptors(count);
        if (Pick(rng, 100) < 35)
        {
            RestructureOne(rng, config);
            return;
        }
        for (int attempt = 0; attempt < 40; ++attempt)
        {
            const FieldDescriptor &field = fields[Pick(rng, static_cast<int>(count))];
            FieldIndex index;
            index.rect = Pick(rng, static_cast<int>(MAX_VECTOR));
            index.item = Pick(rng, static_cast<int>(MAX_VECTOR));
            index.stop = Pick(rng, static_cast<int>(MAX_VECTOR));
            void *where = field.locate(config, index);
            if (where)
            {
                MutateLeaf(rng, field, where);
                return;
            }
        }
    }

    // ---------------------------------------------------------------------
    // Comparing every struct pair two configs share
    // ---------------------------------------------------------------------
    typedef struct Tally
    {
        long pairs = 0;
        long equalPairs = 0;
        long mismatches = 0;
    } Tally;

    template <typename T>
    void CheckPair(const T &a, const T &b, Tally &tally)
    {
        const bool legacy = LegacyEqual(a, b);
        ++tally.pairs;
        tally.equalPairs += legacy ? 1 : 0;
        if ((a == b) != legacy || (a != b) != !legacy || (b == a) != LegacyEqual(b, a))
        {
            ++tally.mismatches;
        }
    }

    void CheckStops(const std::vector<ColorStop> &a, const std::vector<ColorStop> &b, Tally &tally)
    {
        for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        {
            CheckPair(a[i], b[i], tally);
        }
    }

    /// Every struct type reachable from the two configs, compared pairwise at
    /// the same path (the elements both have).
    void CheckAll(const Config &a, const Config &b, Tally &tally)
    {
        CheckPair(a, b, tally);
        CheckPair(a.neon, b.neon, tally);
        CheckPair(a.debug, b.debug, tally);
        CheckPair(a.droplets, b.droplets, tally);
        CheckPair(a.lensFlare, b.lensFlare, tally);
        CheckPair(a.spotlight, b.spotlight, tally);
        CheckPair(a.spotlight.clipArea, b.spotlight.clipArea, tally);
        for (size_t i = 0; i < std::min(a.spotlight.lamps.size(), b.spotlight.lamps.size()); ++i)
        {
            CheckPair(a.spotlight.lamps[i], b.spotlight.lamps[i], tally);
        }
        for (size_t i = 0; i < std::min(a.shapes.size(), b.shapes.size()); ++i)
        {
            CheckPair(a.shapes[i], b.shapes[i], tally);
            CheckPair(a.shapes[i].geometry, b.shapes[i].geometry, tally);
        }
        for (size_t r = 0; r < std::min(a.neon.rects.size(), b.neon.rects.size()); ++r)
        {
            const NeonRectConfig &x = a.neon.rects[r];
            const NeonRectConfig &y = b.neon.rects[r];
            CheckPair(x, y, tally);
            CheckPair(x.opaqueInsideCutoff, y.opaqueInsideCutoff, tally);
            CheckPair(x.opaqueOutsideCutoff, y.opaqueOutsideCutoff, tally);
            CheckPair(x.insideCutoff, y.insideCutoff, tally);
            CheckPair(x.outsideCutoff, y.outsideCutoff, tally);
            CheckStops(x.colorStops, y.colorStops, tally);
            for (size_t i = 0; i < std::min(x.arcs.size(), y.arcs.size()); ++i)
            {
                CheckPair(x.arcs[i], y.arcs[i], tally);
                CheckStops(x.arcs[i].colorStops, y.arcs[i].colorStops, tally);
            }
            for (size_t i = 0; i < std::min(x.segmentBoosts.size(), y.segmentBoosts.size()); ++i)
            {
                CheckPair(x.segmentBoosts[i], y.segmentBoosts[i], tally);
                CheckStops(x.segmentBoosts[i].colorStops, y.segmentBoosts[i].colorStops, tally);
            }
        }
    }

    constexpr int DIFFERENTIAL_SEEDS = 24;
    constexpr int CASES_PER_SEED = 2000;
} // namespace

// The derived operators agree with the frozen hand-written ones on every struct
// type reachable, over seeded random pairs of configs: a base built by up to 30
// random changes, and a copy changed by 0 to 3 more (so most pairs differ in one
// place, and a fifth are equal or equal but for a NaN).
TEST(ConfigEqualityTest, MatchesTheFrozenHandWrittenOperatorsOnRandomConfigs)
{
    Tally tally;
    long configPairs = 0;
    long equalConfigPairs = 0;
    for (int seed = 1; seed <= DIFFERENTIAL_SEEDS; ++seed)
    {
        Rng rng(static_cast<unsigned>(seed));
        for (int c = 0; c < CASES_PER_SEED; ++c)
        {
            Config a;
            const int changes = Pick(rng, 31);
            for (int i = 0; i < changes; ++i)
            {
                MutateOnce(rng, a);
            }
            Config b = a;
            const int more = Pick(rng, 4);
            for (int i = 0; i < more; ++i)
            {
                MutateOnce(rng, b);
            }
            const long before = tally.mismatches;
            CheckAll(a, b, tally);
            CheckAll(a, a, tally);
            ++configPairs;
            equalConfigPairs += LegacyEqual(a, b) ? 1 : 0;
            ASSERT_EQ(before, tally.mismatches) << "seed " << seed << " case " << c;
        }
    }
    // Both outcomes must be common, or the test says nothing.
    EXPECT_GT(equalConfigPairs, configPairs / 20);
    EXPECT_LT(equalConfigPairs, configPairs - configPairs / 20);
    EXPECT_GT(tally.pairs, 1000000);
    EXPECT_EQ(tally.mismatches, 0);
    RecordProperty("config_pairs", static_cast<int>(configPairs));
    RecordProperty("struct_pairs", static_cast<int>(tally.pairs));
}

TEST(ConfigEqualityTest, ANaNFieldIsUnequalToItself)
{
    Config c;
    c.neon.rects[0].intensity = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(c == c);
    EXPECT_TRUE(c != c);
    EXPECT_FALSE(c.neon.rects[0] == c.neon.rects[0]);
    EXPECT_FALSE(LegacyEqual(c, c));

    // A NaN inside a vec member of a struct three deep.
    Config d;
    d.neon.rects.push_back(NeonRectConfig());
    d.neon.rects[1].arcs.push_back(Arc());
    d.neon.rects[1].arcs[0].colorStops.push_back(ColorStop());
    d.neon.rects[1].arcs[0].colorStops[0].color.y = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(d == d);
    EXPECT_FALSE(LegacyEqual(d, d));
}

TEST(ConfigEqualityTest, NegativeZeroEqualsPositiveZero)
{
    Config a;
    Config b;
    a.neon.rects[0].lineWidth = 0.0f;
    b.neon.rects[0].lineWidth = -0.0f;
    a.lensFlare.ghostOffset = 0.0f;
    b.lensFlare.ghostOffset = -0.0f;
    a.droplets.tint = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    b.droplets.tint = glm::vec4(-0.0f, 0.0f, -0.0f, 1.0f);
    EXPECT_TRUE(a == b);
    EXPECT_TRUE(LegacyEqual(a, b));
}

TEST(ConfigEqualityTest, VectorSizeCounts)
{
    Config a;
    Config b;
    EXPECT_TRUE(a == b);
    b.neon.rects[0].arcs.push_back(Arc());
    EXPECT_FALSE(a == b);
    a.neon.rects[0].arcs.push_back(Arc());
    EXPECT_TRUE(a == b);
    b.spotlight.lamps.push_back(SpotLight());
    EXPECT_FALSE(a == b);
    EXPECT_FALSE(a.spotlight == b.spotlight);
    a.neon.rects.push_back(NeonRectConfig());
    EXPECT_FALSE(a.neon == b.neon);
}

TEST(ConfigEqualityTest, VectorOrderCounts)
{
    Config a;
    Config b;
    Arc first;
    first.start = 0.1f;
    Arc second;
    second.start = 0.6f;
    a.neon.rects[0].arcs = {first, second};
    b.neon.rects[0].arcs = {second, first};
    EXPECT_FALSE(a == b);
    EXPECT_FALSE(LegacyEqual(a, b));
    b.neon.rects[0].arcs = {first, second};
    EXPECT_TRUE(a == b);
}

TEST(ConfigEqualityTest, AThreeDeepLeafCounts)
{
    Config a;
    a.neon.rects.resize(2);
    a.neon.rects[1].arcs.resize(2);
    a.neon.rects[1].arcs[1].colorStops.resize(2);
    Config b = a;
    EXPECT_TRUE(a == b);
    b.neon.rects[1].arcs[1].colorStops[1].color = glm::vec4(0.0f, 0.0f, 0.0f, 0.5f);
    EXPECT_FALSE(a == b);
    EXPECT_TRUE(a.neon.rects[0] == b.neon.rects[0]);
    EXPECT_FALSE(a.neon.rects[1] == b.neon.rects[1]);
    EXPECT_FALSE(a.neon.rects[1].arcs[1] == b.neon.rects[1].arcs[1]);
    EXPECT_TRUE(a.neon.rects[1].arcs[0] == b.neon.rects[1].arcs[0]);
    EXPECT_FALSE(a.neon.rects[1].arcs[1].colorStops[1] == b.neon.rects[1].arcs[1].colorStops[1]);
    EXPECT_EQ(a == b, LegacyEqual(a, b));
}

// B6a: an arc's and a segment's id is part of their equality (the table derives it),
// so an id-only difference is a difference - the change checks fire once and the
// renderer, which never reads the id, re-bakes nothing (neon-geometry-test).
TEST(ConfigEqualityTest, AnArcsAndASegmentsIdCounts)
{
    Config a;
    a.neon.rects[0].segmentBoosts.resize(1);
    Config b = a;
    EXPECT_TRUE(a == b);
    b.neon.rects[0].arcs[0].id = 9;
    EXPECT_FALSE(a == b);
    b = a;
    b.neon.rects[0].segmentBoosts[0].id = 9;
    EXPECT_FALSE(a == b);
    EXPECT_FALSE(a.neon.rects[0].segmentBoosts[0] == b.neon.rects[0].segmentBoosts[0]);
}

// C3: the derived cross-fade is the one member outside the field table, so the
// derived operator== alone would miss it; the hand-written wrapper must see it.
TEST(ConfigEqualityTest, TheColorTransitionOverlayIsComparedAlthoughItIsNoTableField)
{
    // Arrange
    NeonRectConfig a;
    NeonRectConfig b;
    ASSERT_TRUE(a == b);

    // Act
    b.colorTransition.from = std::vector<float>(8, 0.5f);
    b.colorTransition.duration = 0.3f;

    // Assert
    EXPECT_TRUE(a != b);
    NeonConfig groupA;
    NeonConfig groupB;
    groupB.rects[0] = b;
    EXPECT_TRUE(groupA != groupB) << "a rect's overlay moves its group's equality";
    Config configA;
    Config configB;
    configB.neon.rects[0] = b;
    EXPECT_TRUE(configA != configB) << "and the whole config's, which is what reaches OnConfigChanged";
}

// I130: a leaf is listed by its offset in its owner, not by its member name, so
// no leaf can be merged into another's row. Every leaf the table names, changed
// ALONE in an otherwise equal config, must make the two unequal.
TEST(ConfigEqualityTest, EveryTableLeafAloneMakesTwoConfigsUnequal)
{
    // Arrange: a config with two elements in every vector
    Config base;
    base.shapes.resize(2);
    base.spotlight.lamps.resize(2);
    base.neon.rects.resize(2);
    for (NeonRectConfig &rect : base.neon.rects)
    {
        rect.colorStops.resize(2);
        rect.arcs.resize(2);
        rect.segmentBoosts.resize(2);
        for (Arc &arc : rect.arcs)
        {
            arc.colorStops.resize(2);
        }
        for (SegmentBoost &segment : rect.segmentBoosts)
        {
            segment.colorStops.resize(2);
        }
    }
    size_t count = 0;
    const FieldDescriptor *fields = GetFieldDescriptors(count);
    ASSERT_GT(count, 100u);

    // Act / Assert
    size_t checked = 0;
    for (size_t i = 0; i < count; ++i)
    {
        const FieldDescriptor &field = fields[i];
        for (int slot = 0; slot < 2; ++slot)
        {
            FieldIndex index;
            index.rect = slot;
            index.item = slot;
            index.stop = slot;
            Config changed = base;
            void *where = field.locate(changed, index);
            if (!where)
            {
                continue;
            }
            switch (field.type)
            {
            case FieldType::BOOL:
            {
                bool &v = *static_cast<bool *>(where);
                v = !v;
                break;
            }
            case FieldType::INT:
            case FieldType::ENUM:
            {
                *static_cast<int *>(where) += 1;
                break;
            }
            case FieldType::UINT:
            {
                *static_cast<uint32_t *>(where) += 1;
                break;
            }
            case FieldType::FLOAT:
            {
                *static_cast<float *>(where) += 1.0f;
                break;
            }
            case FieldType::VEC2:
            {
                static_cast<glm::vec2 *>(where)->x += 1.0f;
                break;
            }
            case FieldType::VEC3:
            {
                static_cast<glm::vec3 *>(where)->x += 1.0f;
                break;
            }
            case FieldType::VEC4:
            {
                static_cast<glm::vec4 *>(where)->x += 1.0f;
                break;
            }
            }
            EXPECT_FALSE(changed == base) << field.path << " at slot " << slot << " is not compared";
            ++checked;
        }
    }
    EXPECT_GT(checked, count);
}
