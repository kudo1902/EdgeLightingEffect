// CPU tests for the crossing tiles (neon-batch-tiles.h): over random rings,
// every pixel a ring covers while a LOWER ring covers it lies in exactly one
// of that ring's tiles, tiles stay inside their own ring and the frame, never
// more than NEON_BATCH_TILES of them, and they pack into the atlas without
// overlapping.
#include "renderer/neon/neon-batch-tiles.h"

#include <gtest/gtest.h>

#include <random>

using namespace EdgeLighting;

namespace
{
    constexpr int WIDTH = 160;
    constexpr int HEIGHT = 120;

    /// neon-batch.glsl's batchInRing.
    bool InRing(const NeonBatchRect &r, const glm::vec2 &p)
    {
        return NeonBatchCells::Holds(r.ringOuter, p) && !NeonBatchCells::Holds(r.ringHole, p);
    }

    /// Ring boxes as FillBatchRect makes them: Snap'ed, a box with no extent
    /// on either axis empty.
    NeonBatchBlockData RandomRings(std::mt19937 &random)
    {
        auto draw = [&](float lo, float hi)
        { return lo + (hi - lo) * float(random() % 10000) / 10000.0f; };
        NeonBatchBlockData block;
        const int count = 2 + int(random() % (NEON_BATCH_RECTS - 1));
        block.info.x = float(count);
        for (int k = 0; k < count; ++k)
        {
            const glm::vec2 c(draw(0.0f, WIDTH), draw(0.0f, HEIGHT));
            const glm::vec2 half(draw(4.0f, 90.0f), draw(4.0f, 90.0f));
            const float out = draw(1.0f, 20.0f);
            // Every fifth ring is wide enough to have no hole.
            const float in = random() % 5 == 0 ? 200.0f : draw(1.0f, 20.0f);
            auto box = [&](glm::vec2 e)
            {
                e = (e.x > 0.0f && e.y > 0.0f) ? e : glm::vec2(0.0f);
                return NeonBatchCells::Snap(glm::vec4(c - e, c + e));
            };
            block.rects[k].ringOuter = box(half + out);
            block.rects[k].ringHole = box(half - in);
        }
        return block;
    }

    bool Inside(const NeonBatchBlockData &block, int k, int tile)
    {
        const int first = int(block.rects[k].tiles.x);
        return tile >= first && tile < first + int(block.rects[k].tiles.y);
    }
}

TEST(NeonBatchTilesTest, EveryPixelALowerRingDrawsHasOneTile)
{
    std::mt19937 random(7);
    int most = 0;
    long covered = 0;
    for (int trial = 0; trial < 600; ++trial)
    {
        NeonBatchBlockData block = RandomRings(random);
        const int count = int(block.info.x);
        const int tiles = NeonBatchTiles::Build(block, glm::vec2(WIDTH, HEIGHT));
        ASSERT_LE(tiles, NEON_BATCH_TILES);
        most = std::max(most, tiles);
        EXPECT_EQ(block.rects[0].tiles.y, 0.0f) << "the lowest ring never needs a tile";

        for (int y = 0; y < HEIGHT; ++y)
        {
            for (int x = 0; x < WIDTH; ++x)
            {
                const glm::vec2 p(x + 0.5f, y + 0.5f);
                bool lower = false;
                for (int k = 0; k < count; ++k)
                {
                    int holds = 0;
                    for (int t = 0; t < tiles; ++t)
                    {
                        holds += Inside(block, k, t) && NeonBatchCells::Holds(block.tiles[t].box, p) ? 1 : 0;
                    }
                    const bool inRing = InRing(block.rects[k], p);
                    ASSERT_LE(holds, 1) << "trial " << trial << " rect " << k << " at " << x << ", " << y;
                    if (inRing && lower)
                    {
                        ++covered;
                        ASSERT_EQ(holds, 1) << "trial " << trial << " rect " << k << " at " << x << ", " << y;
                    }
                    if (holds != 0)
                    {
                        // A tile holds only what its own ring could shade.
                        ASSERT_TRUE(inRing) << "trial " << trial << " rect " << k << " at " << x << ", " << y;
                    }
                    lower = lower || inRing;
                }
            }
        }
    }
    EXPECT_GT(covered, 100000);
    EXPECT_GT(most, 12);
}

TEST(NeonBatchTilesTest, PackedTilesDoNotOverlapAndFitTheAtlas)
{
    std::mt19937 random(11);
    for (int trial = 0; trial < 300; ++trial)
    {
        NeonBatchBlockData block = RandomRings(random);
        const int tiles = NeonBatchTiles::Build(block, glm::vec2(WIDTH, HEIGHT));
        const glm::ivec2 need = NeonBatchTiles::Pack(block, tiles);
        std::vector<int> used(size_t(need.x) * size_t(need.y), 0);
        for (int t = 0; t < tiles; ++t)
        {
            const glm::vec4 &box = block.tiles[t].box;
            for (int y = int(box.y); y < int(box.w); ++y)
            {
                for (int x = int(box.x); x < int(box.z); ++x)
                {
                    const int u = x + int(block.tiles[t].offset.x);
                    const int v = y + int(block.tiles[t].offset.y);
                    ASSERT_TRUE(u >= 0 && v >= 0 && u < need.x && v < need.y) << "trial " << trial;
                    ASSERT_EQ(used[size_t(v) * size_t(need.x) + size_t(u)]++, 0) << "trial " << trial;
                }
            }
        }
    }
}

TEST(NeonBatchTilesTest, TheAtlasSizeHoldsStillWhileItFits)
{
    const glm::ivec2 first = NeonBatchTiles::AtlasSize(glm::ivec2(0), glm::ivec2(100, 70));
    EXPECT_EQ(first, glm::ivec2(128, 128));
    // A crossing that breathes keeps the buffer.
    EXPECT_EQ(NeonBatchTiles::AtlasSize(first, glm::ivec2(90, 60)), first);
    EXPECT_EQ(NeonBatchTiles::AtlasSize(first, glm::ivec2(128, 100)), first);
    // One that grows keeps the other side.
    EXPECT_EQ(NeonBatchTiles::AtlasSize(first, glm::ivec2(200, 60)), glm::ivec2(256, 128));
    // And one that all but goes gives the memory back.
    EXPECT_EQ(NeonBatchTiles::AtlasSize(glm::ivec2(1024, 1024), glm::ivec2(100, 70)), glm::ivec2(128, 128));
    // Whatever the history, what is needed fits.
    std::mt19937 random(3);
    glm::ivec2 size(0);
    for (int i = 0; i < 2000; ++i)
    {
        const glm::ivec2 need(1 + int(random() % 1500), 1 + int(random() % 900));
        size = NeonBatchTiles::AtlasSize(size, need);
        ASSERT_GE(size.x, need.x);
        ASSERT_GE(size.y, need.y);
        ASSERT_EQ(NeonBatchTiles::AtlasSize(size, need), size) << "a repeated need must not reallocate";
    }
}
