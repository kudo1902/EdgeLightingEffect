#include "util/segment-utils.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;
using namespace EdgeLighting::SegmentUtils;

namespace
{
    SegmentBoost MakeBoost(float position)
    {
        SegmentBoost s;
        s.position = position;
        return s;
    }
} // namespace

TEST(SegmentUtilsTest, FirstAcquiredIdIsTenAndNeverZero)
{
    // Arrange
    NeonRectConfig neon;

    // Act
    const uint32_t id = AcquireSegment(neon);

    // Assert: ids 1-9 are reserved.
    EXPECT_EQ(id, 10u);
    EXPECT_EQ(neon.preservedSegmentBoosts.size(), 1u);
}

TEST(SegmentUtilsTest, AcquiredIdsAreUniqueAmongLiveEntries)
{
    // Arrange
    NeonRectConfig neon;

    // Act
    const uint32_t a = AcquireSegment(neon);
    const uint32_t b = AcquireSegment(neon);
    const uint32_t c = AcquireSegment(neon);

    // Assert
    EXPECT_NE(a, 0u);
    EXPECT_NE(a, b);
    EXPECT_NE(b, c);
    EXPECT_NE(a, c);
}

TEST(SegmentUtilsTest, AcquireReturnsZeroWhenThePoolIsFull)
{
    // Arrange
    NeonRectConfig neon;
    for (int i = 0; i < NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP; ++i)
    {
        ASSERT_NE(AcquireSegment(neon), 0u);
    }

    // Act
    const uint32_t overflow = AcquireSegment(neon);

    // Assert
    EXPECT_EQ(overflow, 0u);
    EXPECT_EQ(static_cast<int>(neon.preservedSegmentBoosts.size()), NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP);
}

TEST(SegmentUtilsTest, ReleasingTheHighestIdFreesItForReuse)
{
    // Arrange
    NeonRectConfig neon;
    AcquireSegment(neon);
    const uint32_t second = AcquireSegment(neon);

    // Act
    const bool released = ReleaseSegment(neon, second);
    const uint32_t again = AcquireSegment(neon);

    // Assert: the documented caveat - ids derive from the pool.
    EXPECT_TRUE(released);
    EXPECT_EQ(again, second);
}

TEST(SegmentUtilsTest, ReleasingAMiddleIdLeavesOthersUntouched)
{
    // Arrange
    NeonRectConfig neon;
    const uint32_t a = AcquireSegment(neon);
    const uint32_t b = AcquireSegment(neon);
    const uint32_t c = AcquireSegment(neon);

    // Act
    ReleaseSegment(neon, b);
    const uint32_t next = AcquireSegment(neon);

    // Assert
    EXPECT_GE(FindPreservedSegment(neon, a), 0);
    EXPECT_GE(FindPreservedSegment(neon, c), 0);
    EXPECT_EQ(FindPreservedSegment(neon, b), -1);
    EXPECT_GT(next, c);
}

TEST(SegmentUtilsTest, FindReturnsIndexOfOwningEntryAndMinusOneForUnknownOrZero)
{
    // Arrange
    NeonRectConfig neon;
    AcquireSegment(neon);
    const uint32_t second = AcquireSegment(neon);

    // Act / Assert
    EXPECT_EQ(FindPreservedSegment(neon, second), 1);
    EXPECT_EQ(FindPreservedSegment(neon, 999), -1);
    EXPECT_EQ(FindPreservedSegment(neon, 0), -1);
}

TEST(SegmentUtilsTest, ReleaseOfUnknownIdReturnsFalse)
{
    // Arrange
    NeonRectConfig neon;
    AcquireSegment(neon);

    // Act / Assert
    EXPECT_FALSE(ReleaseSegment(neon, 12345));
    EXPECT_FALSE(ReleaseSegment(neon, 0));
    EXPECT_EQ(neon.preservedSegmentBoosts.size(), 1u);
}

TEST(SegmentUtilsTest, AcquireWithHighestIdAtUint32MaxTakesLowestFreeIdFromTen)
{
    // Arrange
    NeonRectConfig neon;
    PreservedSegment top;
    top.id = UINT32_MAX;
    neon.preservedSegmentBoosts.push_back(top);

    // Act
    const uint32_t id = AcquireSegment(neon);

    // Assert
    EXPECT_EQ(id, 10u);
}

TEST(SegmentUtilsTest, EffectiveSegmentsListPreservedPoolFirstThenTransient)
{
    // Arrange
    NeonRectConfig neon;
    const uint32_t id = AcquireSegment(neon);
    neon.preservedSegmentBoosts[static_cast<size_t>(FindPreservedSegment(neon, id))].segment = MakeBoost(0.9f);
    neon.segmentBoosts = {MakeBoost(0.1f), MakeBoost(0.2f)};
    std::vector<SegmentBoost> out;

    // Act
    FillEffectiveSegments(neon, out);

    // Assert
    ASSERT_EQ(out.size(), 3u);
    EXPECT_FLOAT_EQ(out[0].position, 0.9f);
    EXPECT_FLOAT_EQ(out[1].position, 0.1f);
    EXPECT_FLOAT_EQ(out[2].position, 0.2f);
}

TEST(SegmentUtilsTest, EffectiveSegmentsWithNoPreservedEntriesEqualTheTransientPool)
{
    // Arrange
    NeonRectConfig neon;
    neon.segmentBoosts = {MakeBoost(0.3f), MakeBoost(0.6f)};
    std::vector<SegmentBoost> out;

    // Act
    FillEffectiveSegments(neon, out);

    // Assert
    EXPECT_EQ(out, neon.segmentBoosts);
}

TEST(SegmentUtilsTest, EffectiveSegmentsTruncateAtTheCapKeepingPreservedFirst)
{
    // Arrange: 3 preserved + (cap + 2) transient exceeds MAX_SEGMENT_BOOSTS.
    NeonRectConfig neon;
    for (int i = 0; i < 3; ++i)
    {
        const uint32_t id = AcquireSegment(neon);
        neon.preservedSegmentBoosts[static_cast<size_t>(FindPreservedSegment(neon, id))].segment = MakeBoost(0.5f);
    }
    for (int i = 0; i < MAX_SEGMENT_BOOSTS + 2; ++i)
    {
        neon.segmentBoosts.push_back(MakeBoost(0.1f));
    }
    std::vector<SegmentBoost> out;

    // Act
    FillEffectiveSegments(neon, out);

    // Assert
    ASSERT_EQ(static_cast<int>(out.size()), NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP);
    EXPECT_FLOAT_EQ(out[0].position, 0.5f);
    EXPECT_FLOAT_EQ(out[2].position, 0.5f);
    EXPECT_FLOAT_EQ(out[3].position, 0.1f);
}

TEST(SegmentUtilsTest, EffectiveSegmentsClearsTheOutputBufferFirst)
{
    // Arrange
    NeonRectConfig neon;
    std::vector<SegmentBoost> out = {MakeBoost(0.7f), MakeBoost(0.8f)};

    // Act
    FillEffectiveSegments(neon, out);

    // Assert
    EXPECT_TRUE(out.empty());
}

TEST(SegmentUtilsTest, AcquireAtUint32MaxSkipsAnOccupiedLowId)
{
    // Arrange: the highest id is UINT32_MAX and id 10 is taken too.
    NeonRectConfig neon;
    PreservedSegment top;
    top.id = UINT32_MAX;
    PreservedSegment ten;
    ten.id = 10;
    neon.preservedSegmentBoosts = {top, ten};

    // Act
    const uint32_t id = AcquireSegment(neon);

    // Assert
    EXPECT_EQ(id, 11u);
    EXPECT_EQ(neon.preservedSegmentBoosts.size(), 3u);
}
