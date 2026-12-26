// CPU tests for the format-tier walk (I116): which tier a buffer latches after
// an allocation succeeds or fails. A fake allocate callback stands in for the
// driver, so no GL is touched.
#include "buffer/format-tier-walk.h"

#include <gtest/gtest.h>
#include <vector>

using namespace EdgeLighting;

namespace
{
    // Allocation succeeds only at the tiers in @p ok.
    bool Walk(size_t count, size_t &tier, const std::vector<bool> &ok, std::vector<size_t> *tried = nullptr,
              std::vector<size_t> *fellBack = nullptr)
    {
        return WalkFormatTiers(
            count, tier,
            [&](size_t t) {
                if (tried != nullptr)
                {
                    tried->push_back(t);
                }
                return ok[t];
            },
            [&](size_t t) {
                if (fellBack != nullptr)
                {
                    fellBack->push_back(t);
                }
            });
    }
}

TEST(FormatTierWalkTest, TopTierSuccessStaysAtTierZero)
{
    size_t tier = 0;
    EXPECT_TRUE(Walk(2, tier, {true, true}));
    EXPECT_EQ(tier, 0u);
}

TEST(FormatTierWalkTest, ALowerTierThatSucceedsIsLatched)
{
    size_t tier = 0;
    std::vector<size_t> tried, fellBack;
    EXPECT_TRUE(Walk(2, tier, {false, true}, &tried, &fellBack));
    EXPECT_EQ(tier, 1u);
    EXPECT_EQ(fellBack, std::vector<size_t>({0}));

    // The next call resumes there: tier 0 is not asked again.
    tried.clear();
    EXPECT_TRUE(Walk(2, tier, {true, true}, &tried));
    EXPECT_EQ(tried, std::vector<size_t>({1}));
    EXPECT_EQ(tier, 1u);
}

TEST(FormatTierWalkTest, ATotalFailureIsNotLatched)
{
    size_t tier = 0;
    EXPECT_FALSE(Walk(2, tier, {false, false}));
    EXPECT_EQ(tier, 0u);

    // The transient failure passes; the next attempt retries from the top and
    // lands on tier 0, not on the 8-bit tier the failed walk ended on.
    EXPECT_TRUE(Walk(2, tier, {true, true}));
    EXPECT_EQ(tier, 0u);
}

TEST(FormatTierWalkTest, ATotalFailureReportsNoFallbackHoweverOftenItRepeats)
{
    // A failing buffer is asked for again every frame; a line a frame would
    // bury the log.
    size_t tier = 0;
    std::vector<size_t> fellBack;
    for (int frame = 0; frame < 3; ++frame)
    {
        EXPECT_FALSE(Walk(3, tier, {false, false, false}, nullptr, &fellBack));
    }
    EXPECT_TRUE(fellBack.empty());

    EXPECT_TRUE(Walk(3, tier, {false, false, true}, nullptr, &fellBack));
    EXPECT_TRUE(Walk(3, tier, {false, false, true}, nullptr, &fellBack));
    EXPECT_EQ(fellBack, std::vector<size_t>({0, 1}));
}

TEST(FormatTierWalkTest, ATotalFailureFromALatchedTierRetriesFromTheTop)
{
    size_t tier = 1;
    EXPECT_FALSE(Walk(2, tier, {true, false}));
    EXPECT_EQ(tier, 0u);
    EXPECT_TRUE(Walk(2, tier, {true, false}));
    EXPECT_EQ(tier, 0u);
}

TEST(FormatTierWalkTest, TwoTiersKeptSeparatelyDoNotAffectEachOther)
{
    // The coverage table's main and segment buffers each keep a tier.
    size_t mainTier = 0;
    size_t segTier = 0;
    EXPECT_FALSE(Walk(2, segTier, {false, false}));
    EXPECT_TRUE(Walk(2, mainTier, {true, true}));
    EXPECT_EQ(mainTier, 0u);
    EXPECT_EQ(segTier, 0u);

    EXPECT_TRUE(Walk(2, segTier, {false, true}));
    EXPECT_EQ(segTier, 1u);
    EXPECT_TRUE(Walk(2, mainTier, {true, true}));
    EXPECT_EQ(mainTier, 0u);
}

TEST(FormatTierWalkTest, AnEmptyListFailsAtTierZero)
{
    size_t tier = 0;
    EXPECT_FALSE(Walk(0, tier, {}));
    EXPECT_EQ(tier, 0u);
}
