// CPU tests for ScaledTarget's GL-free parts: sizing, the format list and its
// holdsSubLevels flag, the frame core, and the reuse gate on a buffer that is
// not allocated (no GL context exists here, so nothing can allocate).
#include "buffer/scaled-target.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

using namespace EdgeLighting;

TEST(ScaledTargetTest, ExtentTruncatesAndIsAtLeastOne)
{
    EXPECT_EQ(ScaledTarget::ExtentFor(1920, 0.5f), 960);
    EXPECT_EQ(ScaledTarget::ExtentFor(1921, 0.5f), 960);
    EXPECT_EQ(ScaledTarget::ExtentFor(1081, 0.25f), 270);
    EXPECT_EQ(ScaledTarget::ExtentFor(3, 0.125f), 1);
    EXPECT_EQ(ScaledTarget::ExtentFor(1920, 1.0f), 1920);
}

TEST(ScaledTargetTest, SizeForIsPerAxis)
{
    EXPECT_EQ(ScaledTarget::SizeFor(glm::ivec2(1280, 721), 0.5f), glm::ivec2(640, 360));
    EXPECT_EQ(ScaledTarget::SizeFor(glm::ivec2(7, 1000), 0.1f), glm::ivec2(1, 100));
}

TEST(ScaledTargetTest, DefaultFormatsAreHalfFloatThenEightBit)
{
    const auto formats = ScaledTarget::DefaultFormats();
    ASSERT_EQ(formats.size(), 2u);
    EXPECT_EQ(formats[0].internalFormat, static_cast<GLint>(GL_RGBA16F));
    EXPECT_TRUE(formats[0].holdsSubLevels);
    EXPECT_EQ(formats[1].internalFormat, static_cast<GLint>(GL_RGBA8));
    EXPECT_FALSE(formats[1].holdsSubLevels);
}

TEST(ScaledTargetTest, HoldsSubLevelsFollowsTheFirstFormatBeforeAnyWrite)
{
    ScaledTarget best("test.best", ScaledTarget::DefaultFormats(), "x");
    EXPECT_TRUE(best.HoldsSubLevels());

    ScaledTarget eightBit("test.eight", {{GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8", false}}, "x");
    EXPECT_FALSE(eightBit.HoldsSubLevels());

    // A format added without the flag is the 8-bit case.
    ScaledTarget unflagged("test.unflagged", {{GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"}}, "x");
    EXPECT_FALSE(unflagged.HoldsSubLevels());

    ScaledTarget empty("test.empty", {}, "x");
    EXPECT_FALSE(empty.HoldsSubLevels());
}

TEST(ScaledTargetTest, NothingIsReusableWithoutAnAllocatedBuffer)
{
    ScaledTarget target("test.reuse", ScaledTarget::DefaultFormats(), "x");
    PassKey key;
    key.Add(7);
    EXPECT_FALSE(target.Reusable(key, false));
    target.Commit(key);
    // Committed, but there is no texture to blit.
    EXPECT_FALSE(target.Reusable(key, false));
    target.Release();
    EXPECT_FALSE(target.Reusable(key, false));
}

TEST(ScaledTargetTest, ShareHandsOutTheEngine)
{
    ScaledTarget target("test.share", ScaledTarget::DefaultFormats(), "x");
    EXPECT_EQ(target.Share().get(), &target.Buffer());
    EXPECT_EQ(target.operator->(), &target.Buffer());
    EXPECT_FALSE(target->IsReady());
}

TEST(FrameCoreTest, BeginAndNeedsPrepare)
{
    ScaledFrame frame;
    EXPECT_TRUE(frame.NeedsPrepare(glm::ivec2(10, 10)));
    frame.Begin(glm::ivec2(10, 10));
    EXPECT_FALSE(frame.NeedsPrepare(glm::ivec2(10, 10)));
    EXPECT_TRUE(frame.NeedsPrepare(glm::ivec2(10, 11)));
    EXPECT_FALSE(frame.scaledReady);
    frame.prepared = false;
    EXPECT_TRUE(frame.NeedsPrepare(glm::ivec2(10, 10)));
}
