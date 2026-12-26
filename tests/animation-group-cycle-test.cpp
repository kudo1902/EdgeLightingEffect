// I133: AnimationGroup::Add refuses a child that holds the group, which every
// walk of the children (Update, Apply, Play, GetDuration) would recurse into
// until the stack ran out. CPU only.

#include "animation/animation-group.h"

#include <gtest/gtest.h>

#include <memory>

using namespace EdgeLighting;

namespace
{
    /// Counts what reaches it.
    class CountingAnimation : public Animation
    {
    public:
        mutable int applies = 0;

    protected:
        void ApplyAt(Config &, double, ChannelComposer *) const override { ++applies; }
    };
} // namespace

TEST(AnimationGroupCycleTest, AGroupIsRefusedAsItsOwnChild)
{
    auto group = std::make_shared<AnimationGroup>();

    EXPECT_FALSE(group->Add(group));
    EXPECT_TRUE(group->IsEmpty());
}

TEST(AnimationGroupCycleTest, AMutualPairIsRefusedOnTheSecondAdd)
{
    auto a = std::make_shared<AnimationGroup>();
    auto b = std::make_shared<AnimationGroup>();

    EXPECT_TRUE(a->Add(b));
    EXPECT_FALSE(b->Add(a));
    EXPECT_TRUE(b->IsEmpty());
}

TEST(AnimationGroupCycleTest, ALoopThroughSeveralGroupsIsRefused)
{
    auto a = std::make_shared<AnimationGroup>();
    auto b = std::make_shared<AnimationGroup>();
    auto c = std::make_shared<AnimationGroup>();
    ASSERT_TRUE(a->Add(b));
    ASSERT_TRUE(b->Add(c));

    EXPECT_FALSE(c->Add(a));
    EXPECT_TRUE(c->IsEmpty());
}

TEST(AnimationGroupCycleTest, ANullChildIsRefused)
{
    AnimationGroup group;

    EXPECT_FALSE(group.Add(nullptr));
    EXPECT_TRUE(group.IsEmpty());
}

TEST(AnimationGroupCycleTest, OneChildUnderTwoGroupsIsNoLoopAndIsApplied)
{
    // Arrange: the leaf is reached by two paths, neither of them back to the top
    auto leaf = std::make_shared<CountingAnimation>();
    auto left = std::make_shared<AnimationGroup>();
    auto right = std::make_shared<AnimationGroup>();
    auto top = std::make_shared<AnimationGroup>();
    ASSERT_TRUE(left->Add(leaf));
    ASSERT_TRUE(right->Add(leaf));

    // Act
    EXPECT_TRUE(top->Add(left));
    EXPECT_TRUE(top->Add(right));
    Config cfg;
    top->Play();
    top->Update(0.1f);
    top->Apply(cfg);

    // Assert
    EXPECT_EQ(leaf->applies, 2);
}

TEST(AnimationGroupCycleTest, ARemovedChildNoLongerCounts)
{
    auto a = std::make_shared<AnimationGroup>();
    auto b = std::make_shared<AnimationGroup>();
    ASSERT_TRUE(a->Add(b));
    ASSERT_TRUE(a->Remove(b));

    EXPECT_TRUE(b->Add(a));
}

TEST(AnimationGroupCycleTest, AChildTheGroupAlreadyHasIsRefusedAndRunsAtItsOwnSpeed)
{
    AnimationGroup group;
    auto child = std::make_shared<CountingAnimation>();
    EXPECT_TRUE(group.Add(child));
    EXPECT_FALSE(group.Add(child));
    EXPECT_EQ(group.GetSize(), 1u);

    group.Play();
    group.Update(0.1f);
    EXPECT_NEAR(child->GetElapsed(), 0.1, 1.0e-6);

    // Removed, it may come back.
    EXPECT_TRUE(group.Remove(child));
    EXPECT_TRUE(group.Add(child));
}
