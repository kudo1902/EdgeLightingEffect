// CPU tests for the summed blit's cells (neon-batch-cells.h): over random
// rects, every pixel some rect lights outside every ring is drawn exactly
// once and nothing else is, and only a pixel where a mask cannot matter, or
// one rect is alone, goes to a plain blit.
#include "renderer/neon/neon-batch-cells.h"

#include <gtest/gtest.h>

#include <random>

using namespace EdgeLighting;

namespace
{
    constexpr int WIDTH = 160;
    constexpr int HEIGHT = 120;

    /// How often each pixel centre is inside the boxes @p vertices describes.
    void Count(const std::vector<float> &vertices, std::vector<int> &drawn)
    {
        ASSERT_EQ(vertices.size() % 12, 0u);
        for (size_t i = 0; i < vertices.size(); i += 12)
        {
            // PushBox: lo is the first vertex, hi the third.
            const glm::vec4 box(vertices[i], vertices[i + 1], vertices[i + 4], vertices[i + 5]);
            for (int y = 0; y < HEIGHT; ++y)
            {
                for (int x = 0; x < WIDTH; ++x)
                {
                    drawn[size_t(y) * WIDTH + size_t(x)] +=
                        NeonBatchCells::Holds(box, glm::vec2(x + 0.5f, y + 0.5f)) ? 1 : 0;
                }
            }
        }
    }
}

TEST(NeonBatchCellsTest, EveryLitPixelOutsideTheRingsIsDrawnOnce)
{
    std::mt19937 random(1);
    auto draw = [&](float lo, float hi)
    { return lo + (hi - lo) * float(random() % 10000) / 10000.0f; };
    const float off = static_cast<float>(CUTOFF_NEUTRALISED);
    for (int trial = 0; trial < 200; ++trial)
    {
        NeonBatchBlockData block;
        glm::vec4 windows[NEON_BATCH_RECTS];
        const int count = 2 + int(random() % (NEON_BATCH_RECTS - 1));
        block.info.x = float(count);
        for (int k = 0; k < count; ++k)
        {
            NeonBatchRect &r = block.rects[k];
            const glm::vec2 c(draw(0.0f, WIDTH), draw(0.0f, HEIGHT));
            const glm::vec2 half(draw(8.0f, 60.0f), draw(8.0f, 60.0f));
            auto box = [&](float grow)
            { return NeonBatchCells::Snap(glm::vec4(c - half - grow, c + half + grow)); };
            r.centerHalf = glm::vec4(c, half);
            r.cut = glm::vec4(off, 0.0f, random() % 3 == 0 ? 6.0f : off, 0.0f);
            r.fillCut = glm::vec4(off, 0.0f, random() % 2 == 0 ? 3.0f : off, 0.0f);
            r.shape.w = float(k == 0 ? 0 : random() % 4);
            r.bandOuter = box(10.0f);
            r.bandHole = box(-12.0f);
            r.ringOuter = box(3.0f);
            r.ringHole = box(-3.0f);
            windows[k] = glm::vec4(c - half - 14.0f, c + half + 14.0f);
        }

        const NeonBatchCells::Plan plan = NeonBatchCells::Build(block, windows, glm::vec2(WIDTH, HEIGHT));
        std::vector<int> drawn(WIDTH * HEIGHT, 0);
        std::vector<int> plain(WIDTH * HEIGHT, 0);
        for (const std::vector<float> &vertices : plan.plain)
        {
            Count(vertices, plain);
        }
        Count(plan.mixed, drawn);
        for (int y = 0; y < HEIGHT; ++y)
        {
            for (int x = 0; x < WIDTH; ++x)
            {
                const size_t i = size_t(y) * WIDTH + size_t(x);
                const glm::vec2 p(x + 0.5f, y + 0.5f);
                bool ring = false;
                int lit = 0;
                int lights = 0;
                bool cut = false;
                for (int k = 0; k < count; ++k)
                {
                    const NeonBatchRect &r = block.rects[k];
                    ring = ring || (NeonBatchCells::Holds(r.ringOuter, p) && !NeonBatchCells::Holds(r.ringHole, p));
                    lit += NeonBatchCells::Holds(r.bandOuter, p) && !NeonBatchCells::Holds(r.bandHole, p);
                    if (NeonBatchCells::Holds(NeonBatchCells::Snap(windows[k]), p))
                    {
                        ++lights;
                        cut = cut || !NeonBatchCells::IsUncut(r);
                    }
                }
                ASSERT_EQ(drawn[i] + plain[i], (!ring && lit > 0) ? 1 : 0)
                    << "trial " << trial << " pixel " << x << ", " << y;
                if (plain[i] != 0)
                {
                    ASSERT_TRUE(!cut || lights == 1) << "trial " << trial << " pixel " << x << ", " << y;
                }
            }
        }
    }
}
