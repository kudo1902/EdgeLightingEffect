// I92: an animation belongs to one manager at a time. Attached to two effects it
// advanced once per effect, so it ran at double speed. CPU only, no GL.

#include "animation/animation-group.h"
#include "animation/animation-manager.h"
#include "animation/animation-recipes.h"
#include "core/edge-lighting.h"

#include <gtest/gtest.h>

#include <memory>
#include <type_traits>

using namespace EdgeLighting;

namespace
{
    AnimationPtr Playing()
    {
        AnimationPtr a = MakeIntensityPulse(10.0f);
        a->Play();
        return a;
    }
} // namespace

TEST(AnimationOwnerTest, ASecondEffectRefusesAnAttachedAnimation)
{
    // Arrange
    EdgeLightingEffect first;
    EdgeLightingEffect second;
    const AnimationPtr a = Playing();
    ASSERT_TRUE(first.Attach(a));

    // Act / Assert: refused, and the first effect alone advances it.
    EXPECT_FALSE(second.Attach(a));
    EXPECT_FALSE(second.GetAnimationManager().Contains(a));
    first.Update(0.5f);
    second.Update(0.5f);
    EXPECT_NEAR(a->GetElapsed(), 0.5, 1e-6);
}

TEST(AnimationOwnerTest, ADetachedAnimationMayBeAttachedElsewhere)
{
    AnimationManager first;
    AnimationManager second;
    const AnimationPtr a = Playing();

    ASSERT_TRUE(first.Attach(a));
    ASSERT_TRUE(first.Detach(a));
    EXPECT_TRUE(second.Attach(a));

    second.DetachAll();
    EXPECT_TRUE(first.Attach(a)) << "DetachAll gives its animations up too";
}

TEST(AnimationOwnerTest, ADestroyedEffectGivesItsAnimationsUp)
{
    const AnimationPtr a = Playing();
    {
        EdgeLightingEffect gone;
        ASSERT_TRUE(gone.Attach(a));
    }
    EdgeLightingEffect next;
    EXPECT_TRUE(next.Attach(a));
}

TEST(AnimationOwnerTest, NullAndDuplicatesAddNothing)
{
    AnimationManager manager;
    const AnimationPtr a = Playing();

    EXPECT_FALSE(manager.Attach(nullptr));
    EXPECT_TRUE(manager.Attach(a));
    EXPECT_FALSE(manager.Attach(a));

    EXPECT_EQ(manager.GetCount(), 1u);
}

TEST(AnimationOwnerTest, AGroupIsOwnedAsOneUnit)
{
    AnimationManager first;
    AnimationManager second;
    auto group = std::make_shared<AnimationGroup>();
    ASSERT_TRUE(group->Add(Playing()));

    EXPECT_TRUE(first.Attach(group));
    EXPECT_FALSE(second.Attach(group));
}

TEST(AnimationOwnerTest, ACopyOfAnAttachedAnimationIsNotAttached)
{
    // Arrange
    AnimationManager first;
    AnimationManager second;
    const FieldBoundAnimationPtr original = MakeIntensityPulse(10.0f);
    ASSERT_TRUE(first.Attach(original));

    // Act: a copy, and an assignment over an attached one.
    const auto copy = std::make_shared<FieldBoundAnimation>(*original);
    EXPECT_TRUE(second.Attach(copy));
    *copy = *original;

    // Assert: assigning did not hand the copy over to the first manager.
    EXPECT_FALSE(first.Attach(copy));
    EXPECT_TRUE(second.Detach(copy));
    EXPECT_TRUE(first.Attach(copy));
}

TEST(AnimationOwnerTest, AManagerIsNotCopied)
{
    // Two managers would then hold one animation.
    EXPECT_FALSE(std::is_copy_constructible<AnimationManager>::value);
    EXPECT_FALSE(std::is_copy_assignable<AnimationManager>::value);
}
