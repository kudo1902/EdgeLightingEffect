// CPU tests for the context generation (D6): the counter, the GLName holder and the
// Stamp renewal that every wrapper relies on. No GL call: a GLName holds a plain integer.
#include "core/gl-context.h"
#include "gl/version-stamp.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

TEST(GLContextTest, LostMovesTheGenerationForward)
{
    const uint64_t before = GLContext::Generation();
    GLContext::Lost();
    EXPECT_GT(GLContext::Generation(), before);
}

TEST(GLNameTest, AFreshHolderHoldsNothing)
{
    GLName name;
    EXPECT_FALSE(name.IsLive());
    EXPECT_FALSE(name.IsStale());
    EXPECT_EQ(name.Get(), 0u);
    EXPECT_EQ(name.Take(), 0u);
}

TEST(GLNameTest, ANameMadeInTheCurrentGenerationIsLiveAndTakenForDeletion)
{
    GLName name;
    name.Set(7);
    EXPECT_TRUE(name.IsLive());
    EXPECT_EQ(name.Get(), 7u);
    EXPECT_EQ(name.Take(), 7u);
    EXPECT_FALSE(name.IsLive());
    EXPECT_EQ(name.Take(), 0u);
}

TEST(GLNameTest, ANameFromBeforeALossReadsZeroAndIsNeverHandedOutToDelete)
{
    GLName name;
    name.Set(7);
    GLContext::Lost();
    EXPECT_FALSE(name.IsLive());
    EXPECT_TRUE(name.IsStale());
    EXPECT_EQ(name.Get(), 0u);
    // The point of the whole step: the number is not returned, so no glDelete can be made on it.
    EXPECT_EQ(name.Take(), 0u);
    EXPECT_FALSE(name.IsStale());
}

TEST(GLNameTest, ANameMadeAfterTheLossIsLiveAgain)
{
    GLName name;
    name.Set(7);
    GLContext::Lost();
    (void)name.Take();
    name.Set(7); // the new context reuses the number
    EXPECT_TRUE(name.IsLive());
    EXPECT_EQ(name.Take(), 7u);
}

TEST(StampContextTest, ALossRenewsTheIdAndResetsTheVersion)
{
    Stamp stamp;
    stamp.Bump();
    const uint64_t id = stamp.GetId();
    GLContext::Lost();
    EXPECT_NE(stamp.GetId(), id);
    EXPECT_EQ(stamp.GetVersion(), 0u);
    stamp.Bump();
    EXPECT_EQ(stamp.GetVersion(), 1u);
}

TEST(StampContextTest, TheRenewalHappensOnceNotOnEveryRead)
{
    Stamp stamp;
    GLContext::Lost();
    const uint64_t id = stamp.GetId();
    EXPECT_EQ(stamp.GetId(), id);
    stamp.Bump();
    EXPECT_EQ(stamp.GetId(), id);
}

TEST(StampContextTest, ABumpAfterALossRenewsBeforeCounting)
{
    Stamp stamp;
    const uint64_t id = stamp.GetId();
    GLContext::Lost();
    stamp.Bump(); // first touch after the loss
    EXPECT_NE(stamp.GetId(), id);
    EXPECT_EQ(stamp.GetVersion(), 1u);
}

TEST(StampContextTest, AMovedStampKeepsItsGenerationSoItRenewsOnce)
{
    Stamp a;
    GLContext::Lost();
    Stamp b(std::move(a));
    const uint64_t id = b.GetId();
    EXPECT_EQ(b.GetId(), id);
}
