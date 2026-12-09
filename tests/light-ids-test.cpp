#include "core/config.h"
#include "util/light-ids.h"

#include <gtest/gtest.h>

#include <climits>

using namespace EdgeLighting;
using namespace EdgeLighting::LightIds;

namespace
{
    constexpr int CAP = 8;

    SegmentBoost Seg(uint32_t id)
    {
        SegmentBoost s;
        s.id = id;
        return s;
    }

    Arc ArcWith(uint32_t id)
    {
        Arc a;
        a.id = id;
        return a;
    }
} // namespace

TEST(LightIdsTest, TheFirstIdOfAnEmptyListIsOne)
{
    std::vector<SegmentBoost> lights;
    EXPECT_EQ(NextFreeId(lights, CAP), 1u);
    EXPECT_EQ(Add(lights, SegmentBoost(), CAP), 1u);
    ASSERT_EQ(lights.size(), 1u);
    EXPECT_EQ(lights[0].id, 1u);
}

TEST(LightIdsTest, AddedIdsAreUniqueAndOnePastTheHighest)
{
    std::vector<Arc> lights;
    EXPECT_EQ(Add(lights, Arc(), CAP), 1u);
    EXPECT_EQ(Add(lights, Arc(), CAP), 2u);
    EXPECT_EQ(Add(lights, Arc(), CAP), 3u);
    EXPECT_TRUE(HasUniqueIds(lights));
}

TEST(LightIdsTest, AddOverwritesTheIdTheCallerHeld)
{
    std::vector<SegmentBoost> lights = {Seg(4)};
    // A copy of an existing light carries its id; Add must not keep it.
    EXPECT_EQ(Add(lights, lights[0], CAP), 5u);
    EXPECT_TRUE(HasUniqueIds(lights));
}

TEST(LightIdsTest, AddAtTheCapAppendsNothingAndReturnsZero)
{
    std::vector<SegmentBoost> lights;
    for (int i = 0; i < CAP; ++i)
    {
        ASSERT_NE(Add(lights, SegmentBoost(), CAP), 0u);
    }
    EXPECT_EQ(Add(lights, SegmentBoost(), CAP), 0u);
    EXPECT_EQ(lights.size(), static_cast<size_t>(CAP));
    EXPECT_EQ(NextFreeId(lights, CAP), 0u);
}

TEST(LightIdsTest, ErasingTheHighestIdFreesItForReuse)
{
    std::vector<SegmentBoost> lights = {Seg(1), Seg(2), Seg(3)};
    ASSERT_TRUE(EraseById(lights, 3));
    EXPECT_EQ(NextFreeId(lights, CAP), 3u);
}

TEST(LightIdsTest, ErasingAMiddleIdLeavesTheOthersTheirIds)
{
    std::vector<SegmentBoost> lights = {Seg(1), Seg(2), Seg(3)};
    ASSERT_TRUE(EraseById(lights, 2));
    ASSERT_EQ(lights.size(), 2u);
    EXPECT_EQ(lights[0].id, 1u);
    EXPECT_EQ(lights[1].id, 3u);
    EXPECT_EQ(FindIndex(lights, 3), 1);
    // One past the highest: the gap at 2 is not reused.
    EXPECT_EQ(NextFreeId(lights, CAP), 4u);
}

TEST(LightIdsTest, ErasingAnAbsentOrZeroIdChangesNothing)
{
    std::vector<SegmentBoost> lights = {Seg(1), Seg(0)};
    EXPECT_FALSE(EraseById(lights, 7));
    EXPECT_FALSE(EraseById(lights, 0));
    EXPECT_EQ(lights.size(), 2u);
}

TEST(LightIdsTest, FindIndexMatchesTheIdAndNeverZero)
{
    std::vector<Arc> lights = {ArcWith(0), ArcWith(5), ArcWith(9)};
    EXPECT_EQ(FindIndex(lights, 5), 1);
    EXPECT_EQ(FindIndex(lights, 9), 2);
    EXPECT_EQ(FindIndex(lights, 6), -1);
    EXPECT_EQ(FindIndex(lights, 0), -1);
}

TEST(LightIdsTest, AHighestIdOfUint32MaxFallsBackToTheLowestFreeId)
{
    std::vector<SegmentBoost> lights = {Seg(UINT32_MAX), Seg(1), Seg(2)};
    EXPECT_EQ(NextFreeId(lights, CAP), 3u);
}

TEST(LightIdsTest, NoIdAboveInt32MaxIsEverHandedOut)
{
    // The field table and the C ABI expose ids as int32: INT32_MAX + 1 is out.
    std::vector<SegmentBoost> lights = {Seg(2147483647u), Seg(1)};
    EXPECT_EQ(NextFreeId(lights, CAP), 2u);
    std::vector<SegmentBoost> justBelow = {Seg(2147483646u)};
    EXPECT_EQ(NextFreeId(justBelow, CAP), 2147483647u);
    std::vector<SegmentBoost> anonymous = {Seg(0), Seg(2147483647u)};
    EXPECT_EQ(AssignMissingIds(anonymous), 1);
    EXPECT_EQ(anonymous[0].id, 1u);
}

TEST(LightIdsTest, AssignMissingIdsNumbersOnlyTheAnonymousOnes)
{
    std::vector<SegmentBoost> lights = {Seg(0), Seg(7), Seg(0)};
    EXPECT_EQ(AssignMissingIds(lights), 2);
    EXPECT_EQ(lights[0].id, 8u);
    EXPECT_EQ(lights[1].id, 7u);
    EXPECT_EQ(lights[2].id, 9u);
    EXPECT_TRUE(HasUniqueIds(lights));
}

TEST(LightIdsTest, HasUniqueIdsSeesADuplicateButIgnoresAnonymousElements)
{
    EXPECT_TRUE(HasUniqueIds(std::vector<Arc>{ArcWith(0), ArcWith(0), ArcWith(1)}));
    EXPECT_FALSE(HasUniqueIds(std::vector<Arc>{ArcWith(2), ArcWith(1), ArcWith(2)}));
}
