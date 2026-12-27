// A PassKey that is cleared and rebuilt to the same length allocates nothing. Its
// own executable, because it replaces the global operator new to count
// allocations - which would count every other test's too.
#include "gl/pass-key.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdlib>
#include <new>

namespace
{
    std::atomic<long> gAllocations{0};
    std::atomic<bool> gCounting{false};
}

void *operator new(std::size_t size)
{
    if (gCounting.load(std::memory_order_relaxed))
    {
        gAllocations.fetch_add(1, std::memory_order_relaxed);
    }
    void *p = std::malloc(size ? size : 1);
    if (p == nullptr)
    {
        throw std::bad_alloc();
    }
    return p;
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

using namespace EdgeLighting;

namespace
{
    void Build(PassKey &key, int salt)
    {
        key.Clear();
        for (int i = 0; i < 40; ++i)
        {
            key.Add(i + salt);
        }
        key.Add(glm::vec4(1.0f, 2.0f, 3.0f, 4.0f));
        key.Add(glm::mat4(1.0f));
    }

    long CountDuring(void (*body)())
    {
        gAllocations = 0;
        gCounting = true;
        body();
        gCounting = false;
        return gAllocations.load();
    }

    PassKey gScratch;
    void RebuildScratch100Times()
    {
        for (int frame = 0; frame < 100; ++frame)
        {
            Build(gScratch, frame);
        }
    }
    PassCache gCache;
    PassKey gKeys[2];
    void CommitAlternately100Times()
    {
        for (int frame = 0; frame < 100; ++frame)
        {
            gCache.Commit(gKeys[frame % 2], true);
        }
    }
    void BuildFresh100Times()
    {
        for (int frame = 0; frame < 100; ++frame)
        {
            PassKey fresh;
            Build(fresh, frame);
        }
    }
}

TEST(PassKeyAllocationTest, ARetainedKeyRebuiltToTheSameLengthAllocatesNothing)
{
    Build(gScratch, 0); // the first build grows it
    EXPECT_EQ(CountDuring(&RebuildScratch100Times), 0);
}

TEST(PassKeyAllocationTest, CommittingAKeyOfTheSameLengthAllocatesNothing)
{
    Build(gKeys[0], 0);
    Build(gKeys[1], 1);
    gCache.Commit(gKeys[1], true); // the first commit grows the stored key
    EXPECT_EQ(CountDuring(&CommitAlternately100Times), 0);
    EXPECT_TRUE(gCache.Hit(gKeys[1], false));
    EXPECT_FALSE(gCache.Hit(gKeys[0], false));
}

TEST(PassKeyAllocationTest, AFreshKeyAllocatesOnEveryBuild)
{
    // The control: the counter works, and this is what a local key costs.
    EXPECT_GE(CountDuring(&BuildFresh100Times), 100);
}
