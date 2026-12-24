#include "config/config.h"
#include "config/config-fields.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

namespace
{
    /// Three shapes of ids 1, 2, 3 (the first is the config's default).
    Config ThreeShapes()
    {
        Config config;
        config.shapes.resize(3);
        config.shapes[0].id = 1;
        config.shapes[1].id = 2;
        config.shapes[2].id = 3;
        config.shapes[1].geometry.width = 222.0f;
        config.shapes[2].geometry.width = 333.0f;
        return config;
    }
}

TEST(ShapesTest, ADanglingIdResolvesToTheFirstShapeAndSaysSo)
{
    // Arrange
    Config config = ThreeShapes();
    bool dangling = false;

    // Act
    const Shape &resolved = config.ResolveShape(99, &dangling);

    // Assert
    EXPECT_EQ(&resolved, &config.shapes[0]);
    EXPECT_TRUE(dangling);
}

TEST(ShapesTest, ZeroIsTheFirstShapeAndIsNotDangling)
{
    // Arrange
    Config config = ThreeShapes();
    bool dangling = true;

    // Act / Assert
    EXPECT_EQ(&config.ResolveShape(0, &dangling), &config.shapes[0]);
    EXPECT_FALSE(dangling);
    EXPECT_EQ(&config.ResolveShape(3, &dangling), &config.shapes[2]);
    EXPECT_FALSE(dangling);
}

TEST(ShapesTest, AnEmptyListResolvesToADefaultShape)
{
    // Arrange
    Config config;
    config.shapes.clear();

    // Act
    const Shape &resolved = config.ResolveShape(7);

    // Assert
    EXPECT_EQ(resolved.geometry, RectGeometry());
    EXPECT_TRUE(resolved.enable);
}

TEST(ShapesTest, TwoRectsMayShareOneShapeAndAShapeMayHaveNoRect)
{
    // Arrange
    Config config = ThreeShapes();
    config.neon.rects.resize(2);
    config.neon.rects[0].shapeId = 2;
    config.neon.rects[1].shapeId = 2;

    // Act / Assert
    EXPECT_EQ(&config.GetShapeOf(config.neon.rects[0]), &config.shapes[1]);
    EXPECT_EQ(&config.GetShapeOf(config.neon.rects[1]), &config.shapes[1]);
    EXPECT_EQ(config.GetShape(3), &config.shapes[2]); // no rect names it: still there
}

TEST(ShapesTest, ADisabledShapeSwitchesOffTheRectsOnIt)
{
    // Arrange
    Config config = ThreeShapes();
    config.neon.rects.resize(2);
    config.neon.rects[0].shapeId = 2;
    config.neon.rects[1].shapeId = 3;
    config.neon.enable = true;

    // Act / Assert
    EXPECT_TRUE(config.IsAnyNeonEnabled());
    config.shapes[1].enable = false;
    EXPECT_TRUE(config.IsAnyNeonEnabled()); // rect 1 is on shape 3
    config.shapes[2].enable = false;
    EXPECT_FALSE(config.IsAnyNeonEnabled());
}

TEST(ShapesTest, ErasingAShapeRepointsEveryReferenceToTheFirstShape)
{
    // Arrange
    Config config = ThreeShapes();
    config.neon.rects.resize(2);
    config.neon.rects[0].shapeId = 2;
    config.neon.rects[1].shapeId = 3;
    config.droplets.followShape = 2;
    config.lensFlare.followShape = 2;
    config.debug.shape = 2;
    config.spotlight.clipShape = 2;
    const CollectionInfo *info = GetCollectionInfo(FieldCollection::SHAPES);
    ASSERT_NE(info, nullptr);

    // Act
    const bool erased = info->erase(config, FieldIndex(), 1);

    // Assert
    ASSERT_TRUE(erased);
    ASSERT_EQ(config.shapes.size(), 2u);
    EXPECT_EQ(config.neon.rects[0].shapeId, 0u);
    EXPECT_EQ(config.neon.rects[1].shapeId, 3u); // a reference to another shape stays
    EXPECT_EQ(config.droplets.followShape, 0u);
    EXPECT_EQ(config.lensFlare.followShape, 0u);
    EXPECT_EQ(config.debug.shape, 0u);
    EXPECT_EQ(config.spotlight.clipShape, 0u);
}

TEST(ShapesTest, ErasingPastTheEndIsRefusedAndChangesNothing)
{
    // Arrange
    Config config = ThreeShapes();
    config.droplets.followShape = 3;
    const CollectionInfo *info = GetCollectionInfo(FieldCollection::SHAPES);
    ASSERT_NE(info, nullptr);

    // Act / Assert
    EXPECT_FALSE(info->erase(config, FieldIndex(), 3));
    EXPECT_FALSE(info->erase(config, FieldIndex(), -1));
    EXPECT_EQ(config.shapes.size(), 3u);
    EXPECT_EQ(config.droplets.followShape, 3u);
}

TEST(ShapesTest, AGrowGivesEachNewShapeAFreshId)
{
    // Arrange
    Config config;
    const CollectionInfo *info = GetCollectionInfo(FieldCollection::SHAPES);
    ASSERT_NE(info, nullptr);

    // Act
    ASSERT_TRUE(info->resize(config, FieldIndex(), 4));

    // Assert
    ASSERT_EQ(config.shapes.size(), 4u);
    for (size_t i = 0; i < config.shapes.size(); ++i)
    {
        EXPECT_NE(config.shapes[i].id, 0u);
        for (size_t j = i + 1; j < config.shapes.size(); ++j)
        {
            EXPECT_NE(config.shapes[i].id, config.shapes[j].id);
        }
    }
}

TEST(ShapesTest, ShrinkingRepointsLikeAnEraseSoAGrowDoesNotRetargetAReference)
{
    // Arrange: rect, droplets, flare, debug and clip all name shape 3
    Config config = ThreeShapes();
    config.neon.rects.resize(1);
    config.neon.rects[0].shapeId = 3;
    config.droplets.followShape = 3;
    config.lensFlare.followShape = 3;
    config.debug.shape = 3;
    config.spotlight.clipShape = 3;
    const CollectionInfo *info = GetCollectionInfo(FieldCollection::SHAPES);
    ASSERT_NE(info, nullptr);

    // Act: shrink drops shape 3, a grow hands its id (one past the highest) out again
    ASSERT_TRUE(info->resize(config, FieldIndex(), 2));
    ASSERT_TRUE(info->resize(config, FieldIndex(), 3));

    // Assert: the references stayed on the first shape; none landed on the new one
    EXPECT_EQ(config.shapes[2].id, 3u);
    EXPECT_EQ(config.neon.rects[0].shapeId, 0u);
    EXPECT_EQ(config.droplets.followShape, 0u);
    EXPECT_EQ(config.lensFlare.followShape, 0u);
    EXPECT_EQ(config.debug.shape, 0u);
    EXPECT_EQ(config.spotlight.clipShape, 0u);
}

TEST(ShapesTest, ShrinkingLeavesReferencesToTheShapesThatStay)
{
    // Arrange
    Config config = ThreeShapes();
    config.droplets.followShape = 2;
    const CollectionInfo *info = GetCollectionInfo(FieldCollection::SHAPES);
    ASSERT_NE(info, nullptr);

    // Act
    ASSERT_TRUE(info->resize(config, FieldIndex(), 2));

    // Assert
    EXPECT_EQ(config.droplets.followShape, 2u);
}
