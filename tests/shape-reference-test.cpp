// SetConfig points a shape reference that names an id no shape has back to 0
// ("the first shape"), so a later grow that hands the id out cannot retarget
// the layer. CPU only.

#include "config/config-fields.h"
#include "core/edge-lighting.h"
#include "test-helpers.h"

#include <gtest/gtest.h>

#include <vector>

using namespace EdgeLighting;

namespace
{
    void GrowShapes(Config &config, int count)
    {
        GetCollectionInfo(FieldCollection::SHAPES)->resize(config, FieldIndex{}, count);
    }

    Config TwoShapes()
    {
        Config config;
        GrowShapes(config, 2);
        return config;
    }
} // namespace

TEST(ShapeReferenceTest, EveryKindOfReferenceToAnAbsentIdIsRepointedToZero)
{
    Config config = TwoShapes();
    config.neon.rects[0].shapeId = 7;
    config.droplets.followShape = 8;
    config.lensFlare.followShape = 9;
    config.debug.shape = 10;
    config.spotlight.clipShape = 11;

    EdgeLightingEffect effect;
    effect.SetConfig(config);

    const Config &stored = effect.GetConfig();
    EXPECT_EQ(stored.neon.rects[0].shapeId, 0u);
    EXPECT_EQ(stored.droplets.followShape, 0u);
    EXPECT_EQ(stored.lensFlare.followShape, 0u);
    EXPECT_EQ(stored.debug.shape, 0u);
    EXPECT_EQ(stored.spotlight.clipShape, 0u);
    EXPECT_EQ(effect.GetActiveConfig().droplets.followShape, 0u);
}

TEST(ShapeReferenceTest, EveryRectIsRepointed)
{
    Config config = TwoShapes();
    config.neon.rects.resize(3);
    config.neon.rects[1].shapeId = 2; // valid
    config.neon.rects[2].shapeId = 40;
    EdgeLightingEffect effect;
    effect.SetConfig(config);
    EXPECT_EQ(effect.GetConfig().neon.rects[1].shapeId, 2u);
    EXPECT_EQ(effect.GetConfig().neon.rects[2].shapeId, 0u);
}

TEST(ShapeReferenceTest, ValidIdsAndZeroAreUntouched)
{
    Config config = TwoShapes();
    ASSERT_EQ(config.shapes[1].id, 2u);
    config.neon.rects[0].shapeId = 2;
    config.droplets.followShape = 1;
    config.lensFlare.followShape = 0;
    config.debug.shape = 2;
    config.spotlight.clipShape = 1;
    EdgeLightingEffect effect;
    effect.SetConfig(config);
    const Config &stored = effect.GetConfig();
    EXPECT_EQ(stored.neon.rects[0].shapeId, 2u);
    EXPECT_EQ(stored.droplets.followShape, 1u);
    EXPECT_EQ(stored.lensFlare.followShape, 0u);
    EXPECT_EQ(stored.debug.shape, 2u);
    EXPECT_EQ(stored.spotlight.clipShape, 1u);
}

TEST(ShapeReferenceTest, ALaterGrowDoesNotRetargetARepointedReference)
{
    EdgeLightingEffect effect;
    Config config = TwoShapes();
    config.droplets.followShape = 5; // nobody has id 5 yet
    effect.SetConfig(config);

    Config grown = effect.GetConfig();
    GrowShapes(grown, 5); // hands out ids 3, 4 and 5
    ASSERT_EQ(grown.shapes[4].id, 5u);
    effect.SetConfig(grown);

    EXPECT_EQ(effect.GetConfig().droplets.followShape, 0u);
    const Config &stored = effect.GetConfig();
    EXPECT_EQ(stored.ResolveShape(stored.droplets.followShape).id, stored.shapes[0].id);
}

TEST(ShapeReferenceTest, ADanglingReferenceIsLoggedOncePerChange)
{
    TestHelpers::LogCapture capture(Util::Level::WARN);
    EdgeLightingEffect effect;
    Config config = TwoShapes();
    config.droplets.followShape = 5;
    effect.SetConfig(config);
    effect.SetConfig(config); // a host that sets the same config every frame
    effect.SetConfig(config);
    EXPECT_EQ(capture.messages.size(), 1u);
}

TEST(ShapeReferenceTest, ACopiedShapeGetsAFreshIdAndNothingIsRepointedToIt)
{
    // Arrange: shape 2 is a copy of shape 1 (same id); a layer follows id 1
    Config config = TwoShapes();
    config.shapes[1] = config.shapes[0];
    config.shapes[1].geometry.width = 777.0f;
    ASSERT_EQ(config.shapes[0].id, config.shapes[1].id);
    config.droplets.followShape = config.shapes[0].id;
    TestHelpers::LogCapture capture(Util::Level::WARN);

    // Act: twice, as a host that sets the config every frame does
    EdgeLightingEffect effect;
    effect.SetConfig(config);
    effect.SetConfig(config);

    // Assert
    const Config &stored = effect.GetConfig();
    ASSERT_EQ(stored.shapes.size(), 2u);
    EXPECT_NE(stored.shapes[0].id, stored.shapes[1].id);
    EXPECT_EQ(stored.shapes[0].id, config.shapes[0].id);
    EXPECT_EQ(stored.shapes[1].geometry.width, 777.0f) << "the copy keeps its data";
    EXPECT_EQ(stored.droplets.followShape, config.shapes[0].id) << "the original keeps its follower";
    EXPECT_FALSE(HasDuplicateShapeIds(stored));
    EXPECT_EQ(capture.messages.size(), 1u) << "logged once per change";
}

namespace
{
    // Shape 2 copied by hand, as a host may before SetConfig gives the copy its own id.
    Config WithACopyOfShapeTwo()
    {
        Config config = TwoShapes();
        config.shapes.push_back(config.shapes[1]);
        config.neon.rects[0].shapeId = 2;
        config.debug.shape = 2;
        return config;
    }
} // namespace

TEST(ShapeReferenceTest, ErasingACopyKeepsReferencesToTheIdThatIsLeft)
{
    Config config = WithACopyOfShapeTwo();
    const CollectionInfo *shapes = GetCollectionInfo(FieldCollection::SHAPES);

    ASSERT_TRUE(shapes->erase(config, FieldIndex{}, 2));
    EXPECT_EQ(config.neon.rects[0].shapeId, 2u);
    EXPECT_EQ(config.debug.shape, 2u);

    // The last shape of that id takes the references with it.
    ASSERT_TRUE(shapes->erase(config, FieldIndex{}, 1));
    EXPECT_EQ(config.neon.rects[0].shapeId, 0u);
    EXPECT_EQ(config.debug.shape, 0u);
}

TEST(ShapeReferenceTest, ShrinkingAwayACopyKeepsReferencesToTheIdThatIsLeft)
{
    Config config = WithACopyOfShapeTwo();

    GrowShapes(config, 2);
    EXPECT_EQ(config.neon.rects[0].shapeId, 2u);

    GrowShapes(config, 1);
    EXPECT_EQ(config.neon.rects[0].shapeId, 0u);
}

TEST(ShapeReferenceTest, ADanglingReferenceIsNotCapturedByACopysFreshId)
{
    // Arrange: two shapes of id 1, and references to id 2, the id the copy is given
    Config config = TwoShapes();
    config.shapes[1] = config.shapes[0];
    config.shapes[1].geometry.width = 777.0f;
    config.neon.rects[0].shapeId = 2;
    config.droplets.followShape = 2;
    TestHelpers::LogCapture capture(Util::Level::WARN);

    // Act: twice, as a host that sets the config every frame does
    EdgeLightingEffect effect;
    effect.SetConfig(config);
    effect.SetConfig(config);

    // Assert
    const Config &stored = effect.GetConfig();
    ASSERT_EQ(stored.shapes[1].id, 2u);
    EXPECT_EQ(stored.neon.rects[0].shapeId, 0u);
    EXPECT_EQ(stored.droplets.followShape, 0u);
    EXPECT_EQ(capture.messages.size(), 2u) << "one line for the id, one for the references, once per change";
}
