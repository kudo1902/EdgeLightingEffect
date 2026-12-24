// CPU tests for the render kit's versioned-resource types (Stamp, PassKey,
// PassCache, the UniformSet X-macro). Header-only and GL-free.
#include "gl/framebuffer.h"
#include "buffer/shared-buffer-view.h"
#include "gl/pass-key.h"
#include "gl/texture-2d.h"
#include "gl/uniform-set.h"
#include "gl/version-stamp.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <thread>
#include <utility>
#include <vector>
#include <algorithm>

using namespace EdgeLighting;

namespace
{
    uint32_t FloatBits(float value)
    {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

#define TEST_UNIFORMS(X)         \
    X(glm::vec2, uSize, size)    \
    X(float, uIntensity, intensity) \
    X(int, uCount, count)

    struct TestUniforms
    {
        EL_UNIFORM_SET_MEMBERS(TEST_UNIFORMS)
        EL_UNIFORM_SET_APPEND(TEST_UNIFORMS)
    };
} // namespace

TEST(StampTest, EveryStampHasItsOwnNonZeroId)
{
    Stamp a;
    Stamp b;
    EXPECT_NE(a.GetId(), 0u);
    EXPECT_NE(a.GetId(), b.GetId());
}

TEST(StampTest, StartsAtVersionZeroAndBumpAdvancesByOne)
{
    Stamp stamp;
    EXPECT_EQ(stamp.GetVersion(), 0u);
    stamp.Bump();
    EXPECT_EQ(stamp.GetVersion(), 1u);
    stamp.Bump();
    EXPECT_EQ(stamp.GetVersion(), 2u);
}

TEST(StampTest, MoveConstructionKeepsIdAndVersion)
{
    Stamp source;
    source.Bump();
    const uint64_t id = source.GetId();

    Stamp moved(std::move(source));
    EXPECT_EQ(moved.GetId(), id);
    EXPECT_EQ(moved.GetVersion(), 1u);
}

TEST(StampTest, MoveAssignmentKeepsIdAndVersion)
{
    Stamp source;
    source.Bump();
    source.Bump();
    const uint64_t id = source.GetId();

    Stamp target;
    target = std::move(source);
    EXPECT_EQ(target.GetId(), id);
    EXPECT_EQ(target.GetVersion(), 2u);
}

TEST(StampTest, MovedFromStampCannotMatchTheMovedToOne)
{
    Stamp source;
    const uint64_t id = source.GetId();
    Stamp moved(std::move(source));
    EXPECT_NE(source.GetId(), id); // NOLINT: reading a moved-from Stamp is the point
    EXPECT_NE(source.GetId(), 0u);
    EXPECT_EQ(source.GetVersion(), 0u);
}

TEST(StampTest, MovedFromStampAfterMoveAssignmentDiffersFromBothParties)
{
    Stamp source;
    Stamp target;
    const uint64_t sourceId = source.GetId();
    const uint64_t targetId = target.GetId();
    target = std::move(source);
    EXPECT_EQ(target.GetId(), sourceId);
    EXPECT_NE(source.GetId(), sourceId); // NOLINT: moved-from on purpose
    EXPECT_NE(source.GetId(), targetId);
}

TEST(StampTest, IdsAreUniqueAcrossThreads)
{
    constexpr int THREADS = 4;
    constexpr int PER_THREAD = 5000;
    std::vector<std::vector<uint64_t>> ids(THREADS);
    std::vector<std::thread> threads;
    for (int t = 0; t < THREADS; ++t)
    {
        threads.emplace_back([&ids, t]() {
            ids[t].reserve(PER_THREAD);
            for (int i = 0; i < PER_THREAD; ++i)
            {
                Stamp stamp;
                ids[t].push_back(stamp.GetId());
            }
        });
    }
    for (std::thread &thread : threads)
    {
        thread.join();
    }
    std::vector<uint64_t> all;
    for (const std::vector<uint64_t> &part : ids)
    {
        all.insert(all.end(), part.begin(), part.end());
    }
    std::sort(all.begin(), all.end());
    EXPECT_EQ(std::adjacent_find(all.begin(), all.end()), all.end());
    EXPECT_EQ(all.size(), static_cast<size_t>(THREADS * PER_THREAD));
}

TEST(StampTest, VersionIsSixtyFourBits)
{
    static_assert(sizeof(Stamp().GetVersion()) == 8, "a 32-bit version laps in two years of uptime");
    PassKey key;
    Stamp stamp;
    key.Add(stamp);
    EXPECT_EQ(key.GetWordCount(), 4u); // id: 2 words, version: 2 words
}

TEST(StampTest, EveryVersionGetterIsSixtyFourBits)
{
    // I130: the shared buffer's (public) version, the Texture2D and Framebuffer
    // getters were 32 bits against the Stamp's rationale, and a key narrower
    // than its source would compare a truncated lap.
    static_assert(sizeof(std::declval<const SharedBufferView &>().GetVersion()) == 8, "SharedBufferView");
    static_assert(sizeof(std::declval<const Texture2D &>().GetVersion()) == 8, "Texture2D");
    static_assert(sizeof(std::declval<const Framebuffer &>().GetVersion()) == 8, "Framebuffer");
    SUCCEED();
}

TEST(FramebufferStampTest, AnUnallocatedFramebufferNeverMovesItsStamp)
{
    // The allocation half of the rule (bump on Resize, on a failed Resize and
    // on destroying storage that existed) needs a GL context; the CPU-visible
    // half is that releasing or destroying NOTHING leaves the stamp alone.
    Framebuffer buffer("test");
    const uint64_t id = buffer.GetStamp().GetId();
    EXPECT_EQ(buffer.GetVersion(), 0u);
    buffer.Release();
    buffer.Release();
    EXPECT_EQ(buffer.GetVersion(), 0u);
    EXPECT_EQ(buffer.GetStamp().GetId(), id);
}

TEST(FramebufferStampTest, MoveKeepsTheIdAndLeavesTheSourceAFreshOne)
{
    Framebuffer source("test");
    const uint64_t id = source.GetStamp().GetId();
    Framebuffer moved(std::move(source));
    EXPECT_EQ(moved.GetStamp().GetId(), id);
    EXPECT_NE(source.GetStamp().GetId(), id); // NOLINT: moved-from on purpose
}

TEST(PassKeyTest, KeyableTypesAreTheUnpaddedOnes)
{
    struct Padded
    {
        char a;
        int b;
    };
    struct Packed
    {
        int a;
        int b;
    };
    static_assert(PassKeyDetail::IsKeyable<float>::value, "");
    static_assert(PassKeyDetail::IsKeyable<glm::mat4>::value, "");
    static_assert(PassKeyDetail::IsKeyable<glm::vec3>::value, "");
    static_assert(PassKeyDetail::IsKeyable<Packed>::value, "");
    static_assert(!PassKeyDetail::IsKeyable<Padded>::value, "padding bytes are indeterminate");
    PassKey key;
    key.Add(glm::mat4(1.0f));
    EXPECT_EQ(key.GetWordCount(), 16u);
}

TEST(StampTest, RenewGivesANewIdAndResetsTheVersion)
{
    Stamp stamp;
    stamp.Bump();
    const uint64_t id = stamp.GetId();
    stamp.Renew();
    EXPECT_NE(stamp.GetId(), id);
    EXPECT_EQ(stamp.GetVersion(), 0u);
}

TEST(ProducedImageTest, MarkDrawnBumpsItsStamp)
{
    ProducedImage image;
    EXPECT_EQ(image.stamp.GetVersion(), 0u);
    image.MarkDrawn();
    EXPECT_EQ(image.stamp.GetVersion(), 1u);
}

TEST(PassKeyTest, EmptyKeysAreEqual)
{
    PassKey a;
    PassKey b;
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a != b);
}

TEST(PassKeyTest, SameValuesInTheSameOrderAreEqual)
{
    PassKey a;
    PassKey b;
    a.Add(1.5f);
    a.Add(7);
    a.Add(glm::vec2(1.0f, 2.0f));
    b.Add(1.5f);
    b.Add(7);
    b.Add(glm::vec2(1.0f, 2.0f));
    EXPECT_TRUE(a == b);
}

TEST(PassKeyTest, ADifferentValueOrOrderOrLengthDiffers)
{
    PassKey base;
    base.Add(1.0f);
    base.Add(2.0f);

    PassKey value;
    value.Add(1.0f);
    value.Add(3.0f);
    EXPECT_TRUE(base != value);

    PassKey order;
    order.Add(2.0f);
    order.Add(1.0f);
    EXPECT_TRUE(base != order);

    PassKey longer = base;
    longer.Add(0.0f);
    EXPECT_TRUE(base != longer);
}

TEST(PassKeyTest, NegativeZeroDiffersFromZeroWhereFloatEqualityWouldNot)
{
    ASSERT_TRUE(0.0f == -0.0f);
    PassKey positive;
    PassKey negative;
    positive.Add(0.0f);
    negative.Add(-0.0f);
    EXPECT_TRUE(positive != negative);
}

TEST(PassKeyTest, NaNEqualsItselfByBitsWhereFloatEqualityWouldNot)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    ASSERT_FALSE(nan == nan);
    PassKey a;
    PassKey b;
    a.Add(nan);
    b.Add(nan);
    EXPECT_TRUE(a == b);

    // A NaN with another payload is another key.
    uint32_t otherBits = FloatBits(nan) ^ 1u;
    float other = 0.0f;
    std::memcpy(&other, &otherBits, sizeof(other));
    PassKey c;
    c.Add(other);
    EXPECT_TRUE(a != c);
}

TEST(PassKeyTest, SubWordTypesArePaddedWithZeros)
{
    PassKey a;
    PassKey b;
    a.Add(true);
    b.Add(true);
    EXPECT_EQ(a.GetWordCount(), 1u);
    EXPECT_TRUE(a == b);

    PassKey c;
    c.Add(false);
    EXPECT_TRUE(a != c);
}

TEST(PassKeyTest, DoublesAndSixtyFourBitIntegersTakeTwoWords)
{
    PassKey key;
    key.Add(1.0);
    EXPECT_EQ(key.GetWordCount(), 2u);
    key.Add(static_cast<uint64_t>(5));
    EXPECT_EQ(key.GetWordCount(), 4u);
}

TEST(PassKeyTest, AStampContributesItsIdAndVersion)
{
    Stamp stamp;
    PassKey before;
    before.Add(stamp);

    PassKey same;
    same.Add(stamp);
    EXPECT_TRUE(before == same);

    stamp.Bump();
    PassKey bumped;
    bumped.Add(stamp);
    EXPECT_TRUE(before != bumped);

    Stamp other;
    PassKey otherKey;
    otherKey.Add(other);
    PassKey fresh;
    fresh.Add(stamp);
    EXPECT_TRUE(fresh != otherKey);
}

TEST(PassKeyTest, ClearKeepsCapacityAndARebuiltKeyDoesNotReallocate)
{
    PassKey key;
    auto fill = [&key]() {
        key.Clear();
        for (int i = 0; i < 64; ++i)
        {
            key.Add(static_cast<float>(i));
        }
    };
    fill();
    const size_t capacity = key.GetCapacity();
    const uint32_t *data = key.GetData();
    ASSERT_GE(capacity, 64u);

    for (int frame = 0; frame < 10; ++frame)
    {
        fill();
        EXPECT_EQ(key.GetCapacity(), capacity);
        EXPECT_EQ(key.GetData(), data);
    }
}

TEST(PassCacheTest, MissesUntilCommittedThenHitsOnTheSameKey)
{
    PassCache cache;
    PassKey key;
    key.Add(3);
    EXPECT_FALSE(cache.Hit(key, false));

    cache.Commit(key, true);
    EXPECT_TRUE(cache.Hit(key, false));

    PassKey other;
    other.Add(4);
    EXPECT_FALSE(cache.Hit(other, false));
}

TEST(PassCacheTest, BypassForcesAMiss)
{
    PassCache cache;
    PassKey key;
    key.Add(3);
    cache.Commit(key, true);
    EXPECT_FALSE(cache.Hit(key, true));
}

TEST(PassCacheTest, AnApproximateImageIsNeverReused)
{
    PassCache cache;
    PassKey key;
    key.Add(3);
    cache.Commit(key, false);
    EXPECT_TRUE(cache.IsValid());
    EXPECT_FALSE(cache.Hit(key, false));
}

TEST(PassCacheTest, InvalidateEndsReuse)
{
    PassCache cache;
    PassKey key;
    key.Add(3);
    cache.Commit(key, true);
    cache.Invalidate();
    EXPECT_FALSE(cache.IsValid());
    EXPECT_FALSE(cache.Hit(key, false));
}

TEST(PassCacheTest, CommittingASecondKeyDoesNotReallocateTheStoredOne)
{
    PassCache cache;
    PassKey key;
    for (int i = 0; i < 32; ++i)
    {
        key.Add(i);
    }
    cache.Commit(key, true);
    // Hit compares against the stored copy; recommitting an equal-sized key
    // must still hit on the new one.
    PassKey next;
    for (int i = 0; i < 32; ++i)
    {
        next.Add(i + 1);
    }
    cache.Commit(next, true);
    EXPECT_TRUE(cache.Hit(next, false));
    EXPECT_FALSE(cache.Hit(key, false));
}

TEST(UniformSetTest, AppendToAddsEveryMemberInListOrder)
{
    TestUniforms uniforms;
    uniforms.size = glm::vec2(4.0f, 5.0f);
    uniforms.intensity = 0.5f;
    uniforms.count = 9;

    PassKey fromSet;
    uniforms.AppendTo(fromSet);

    PassKey byHand;
    byHand.Add(glm::vec2(4.0f, 5.0f));
    byHand.Add(0.5f);
    byHand.Add(9);
    EXPECT_TRUE(fromSet == byHand);
    EXPECT_EQ(fromSet.GetWordCount(), 4u);
}

TEST(UniformSetTest, MembersStartValueInitialised)
{
    TestUniforms uniforms;
    EXPECT_EQ(uniforms.intensity, 0.0f);
    EXPECT_EQ(uniforms.count, 0);
    EXPECT_EQ(uniforms.size, glm::vec2(0.0f));
}

TEST(UniformSetTest, ChangingAnyMemberChangesTheKey)
{
    TestUniforms uniforms;
    PassKey base;
    uniforms.AppendTo(base);

    uniforms.count = 1;
    PassKey changed;
    uniforms.AppendTo(changed);
    EXPECT_TRUE(base != changed);
}
