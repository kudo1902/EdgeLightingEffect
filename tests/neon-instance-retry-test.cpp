// I117: a neon instance count whose build failed is not retried until the
// wanted count changes or the context is restored. The decision is a pure
// function; the renderer keeps the failed count and clears it on context loss.
#include "renderer/neon/neon-instance-retry.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

TEST(NeonInstanceRetryTest, NothingFailedAlwaysTries)
{
    EXPECT_TRUE(ShouldRetryInstances(1, 0));
    EXPECT_TRUE(ShouldRetryInstances(4, 0));
}

TEST(NeonInstanceRetryTest, TheSameFailedCountIsNotRetried)
{
    EXPECT_FALSE(ShouldRetryInstances(2, 2));
    EXPECT_FALSE(ShouldRetryInstances(4, 4));
}

TEST(NeonInstanceRetryTest, ADifferentCountIsRetried)
{
    EXPECT_TRUE(ShouldRetryInstances(3, 2));
    EXPECT_TRUE(ShouldRetryInstances(1, 2));
}

TEST(NeonInstanceRetryTest, AfterTheRecordIsClearedTheSameCountIsRetried)
{
    // Context lost / restored: the renderer sets the failed count back to 0.
    EXPECT_TRUE(ShouldRetryInstances(2, 0));
}
