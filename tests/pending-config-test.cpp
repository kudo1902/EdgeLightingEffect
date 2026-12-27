// What a PendingConfig hands over, on one thread. That it is safe between two is
// pending-config-thread-test.cpp's job, run under ThreadSanitizer.
#include "core/pending-config.h"
#include "core/edge-lighting.h"

#include <gtest/gtest.h>

#include <optional>
#include <type_traits>
#include <utility>

using namespace EdgeLighting;

namespace
{
    Config makeConfig(float width)
    {
        Config config;
        config.shapes.front().geometry.width = width;
        return config;
    }
} // namespace

// Two holders of one slot would each think the config is theirs.
static_assert(!std::is_copy_constructible<PendingConfig>::value, "a pending config has one identity");
static_assert(!std::is_copy_assignable<PendingConfig>::value, "a pending config has one identity");

TEST(PendingConfigTest, TakeReturnsNothingBeforeAnyPost)
{
    // Arrange
    PendingConfig pendingConfig;

    // Act / Assert
    EXPECT_FALSE(pendingConfig.Take().has_value());
}

TEST(PendingConfigTest, TakeReturnsAPostedConfigOnce)
{
    // Arrange
    PendingConfig pendingConfig;
    const Config posted = makeConfig(321.0f);
    pendingConfig.Post(posted);

    // Act
    const std::optional<Config> first = pendingConfig.Take();
    const std::optional<Config> second = pendingConfig.Take();

    // Assert
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(*first == posted);
    EXPECT_FALSE(second.has_value());
}

TEST(PendingConfigTest, ANewerPostReplacesOneNotYetTaken)
{
    // Arrange
    PendingConfig pendingConfig;
    pendingConfig.Post(makeConfig(10.0f));
    pendingConfig.Post(makeConfig(12.0f));
    pendingConfig.Post(makeConfig(15.0f));

    // Act
    const std::optional<Config> taken = pendingConfig.Take();

    // Assert
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->shapes.front().geometry.width, 15.0f);
    EXPECT_FALSE(pendingConfig.Take().has_value());
}

TEST(PendingConfigTest, IsUsableAgainAfterATake)
{
    // Arrange
    PendingConfig pendingConfig;
    pendingConfig.Post(makeConfig(10.0f));
    pendingConfig.Take();

    // Act
    pendingConfig.Post(makeConfig(20.0f));
    const std::optional<Config> taken = pendingConfig.Take();

    // Assert
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->shapes.front().geometry.width, 20.0f);
}

// A copy under the lock would allocate there, and hold the other thread for it.
TEST(PendingConfigTest, AMovedConfigIsNeverCopied)
{
    // Arrange
    PendingConfig pendingConfig;
    Config config = makeConfig(10.0f);
    const Shape *storage = config.shapes.data();

    // Act
    pendingConfig.Post(std::move(config));
    const std::optional<Config> taken = pendingConfig.Take();

    // Assert
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(taken->shapes.data(), storage);
}

// The frame a host writes, before Initialize so that nothing reaches GL.
TEST(PendingConfigTest, ATakenConfigBecomesTheEffectsBase)
{
    // Arrange
    PendingConfig pendingConfig;
    EdgeLightingEffect effect;
    pendingConfig.Post(makeConfig(432.0f));

    // Act
    if (const std::optional<Config> config = pendingConfig.Take())
    {
        effect.SetConfig(*config);
    }
    effect.Update(0.016f);

    // Assert
    EXPECT_EQ(effect.GetConfig().shapes.front().geometry.width, 432.0f);
    EXPECT_EQ(effect.GetActiveConfig().shapes.front().geometry.width, 432.0f);
}
