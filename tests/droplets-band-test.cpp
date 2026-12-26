#include "renderer/droplets/droplets-band.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::DropletsBand;

namespace
{
    typedef struct Box
    {
        float x0;
        float y0;
        float x1;
        float y1;
    } Box;

    Config MakeConfig(float width, float height, float radius, GlowSide side, float bandWidth, float bandOffset,
                      glm::vec2 position = glm::vec2(0.0f))
    {
        Config config;
        config.shapes.resize(1);
        Shape &shape = config.shapes[0];
        shape.geometry.width = width;
        shape.geometry.height = height;
        shape.geometry.cornerRadius = radius;
        shape.geometry.position = position;
        shape.glowSide = side;
        config.droplets.followShape = 0;
        config.droplets.bandWidth = bandWidth;
        config.droplets.bandOffset = bandOffset;
        return config;
    }

    /// The axis-aligned boxes of the triangle pairs the strips are built from.
    /// Each pair must itself be a whole rectangle (two triangles of equal area
    /// that fill their bounding box), or the box would claim coverage the
    /// triangles lack.
    std::vector<Box> Boxes(const std::vector<float> &v)
    {
        std::vector<Box> boxes;
        EXPECT_EQ(v.size() % 12, 0u);
        for (size_t i = 0; i + 12 <= v.size(); i += 12)
        {
            Box b{v[i], v[i + 1], v[i], v[i + 1]};
            double area = 0.0;
            for (int t = 0; t < 2; ++t)
            {
                const float *p = &v[i + t * 6];
                area += 0.5 * std::fabs(static_cast<double>(p[2] - p[0]) * (p[5] - p[1]) -
                                        static_cast<double>(p[4] - p[0]) * (p[3] - p[1]));
            }
            for (int k = 0; k < 6; ++k)
            {
                b.x0 = std::min(b.x0, v[i + 2 * k]);
                b.x1 = std::max(b.x1, v[i + 2 * k]);
                b.y0 = std::min(b.y0, v[i + 2 * k + 1]);
                b.y1 = std::max(b.y1, v[i + 2 * k + 1]);
            }
            EXPECT_NEAR(area, static_cast<double>(b.x1 - b.x0) * (b.y1 - b.y0), 1e-3 * (1.0 + area));
            boxes.push_back(b);
        }
        return boxes;
    }

    float SdRoundBox(float px, float py, float halfW, float halfH, float r)
    {
        const float qx = std::fabs(px) - halfW + r;
        const float qy = std::fabs(py) - halfH + r;
        return std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f)) +
               std::min(std::max(qx, qy), 0.0f) - r;
    }

    int Covering(const std::vector<Box> &boxes, float x, float y)
    {
        int n = 0;
        for (const Box &b : boxes)
        {
            if (x > b.x0 && x < b.x1 && y > b.y0 && y < b.y1)
            {
                ++n;
            }
        }
        return n;
    }

    void ExpectTilesTheBand(const Config &config, const char *label)
    {
        SCOPED_TRACE(label);
        const std::vector<float> strips = BuildBandStrips(config);
        ASSERT_TRUE(strips.size() == 48 || strips.size() == 12) << strips.size();
        const std::vector<Box> boxes = Boxes(strips);

        // Disjoint: no two boxes share a positive area. Edges are shared
        // exactly, so the tolerance is zero.
        for (size_t i = 0; i < boxes.size(); ++i)
        {
            for (size_t j = i + 1; j < boxes.size(); ++j)
            {
                const float w = std::min(boxes[i].x1, boxes[j].x1) - std::max(boxes[i].x0, boxes[j].x0);
                const float h = std::min(boxes[i].y1, boxes[j].y1) - std::max(boxes[i].y0, boxes[j].y0);
                EXPECT_FALSE(w > 0.0f && h > 0.0f) << "strips " << i << " and " << j << " overlap";
            }
        }

        // Together they are the outer box minus the hole box: areas add up.
        // (Disjointness above makes equal area mean no gap.)
        const RectGeometry &g = config.shapes[0].geometry;
        const BandExtent band = GetBandExtent(config);
        double total = 0.0;
        float ox = 0.0f;
        float oy = 0.0f;
        for (const Box &b : boxes)
        {
            total += static_cast<double>(b.x1 - b.x0) * (b.y1 - b.y0);
            ox = std::max(ox, b.x1);
            oy = std::max(oy, b.y1);
        }
        if (strips.size() == 48)
        {
            // top strip spans the full width from y = iy to oy; its inner edge
            // is the hole's.
            const float iy = boxes[0].y0;
            const float ix = boxes[3].x0;
            EXPECT_NEAR(total, 4.0 * ox * oy - 4.0 * ix * iy, 1e-3 * (1.0 + total));
        }
        else
        {
            EXPECT_NEAR(total, 4.0 * ox * oy, 1e-3 * (1.0 + total));
        }

        // The band is covered exactly once, and the hole holds no band.
        const float halfW = g.width * 0.5f;
        const float halfH = g.height * 0.5f;
        const float r = GeometryUtils::GetEffectiveCornerRadius(g);
        const float reach = std::max(halfW, halfH) + std::fabs(band.outer) + std::fabs(band.inner) + 10.0f;
        const float step = std::max(reach / 90.0f, 0.37f);
        long inBand = 0;
        for (float y = -reach; y <= reach; y += step)
        {
            for (float x = -reach; x <= reach; x += step)
            {
                const float sd = SdRoundBox(x, y, halfW, halfH, r);
                const int n = Covering(boxes, x, y);
                EXPECT_LE(n, 1) << "(" << x << ", " << y << ")";
                if (sd >= band.inner && sd <= band.outer)
                {
                    ++inBand;
                    // A point exactly on a shared edge is in neither open
                    // box; the grid steps are irrational enough that this is
                    // rare, but allow it only on a box edge.
                    if (n == 0)
                    {
                        bool onEdge = false;
                        for (const Box &b : boxes)
                        {
                            onEdge = onEdge || x == b.x0 || x == b.x1 || y == b.y0 || y == b.y1;
                        }
                        EXPECT_TRUE(onEdge) << "band point uncovered at (" << x << ", " << y << ") sd " << sd;
                    }
                }
            }
        }
        EXPECT_GT(inBand, 0) << "the sampled band is empty - the case tests nothing";
    }
}

TEST(DropletsBandTest, StripsTileTheBandAcrossShapesSidesAndRadii)
{
    const float sizes[][2] = {{400.0f, 200.0f}, {60.0f, 60.0f}, {40.0f, 300.0f}, {1000.0f, 30.0f}};
    const float radii[] = {0.0f, 24.0f, 10000.0f};
    const GlowSide sides[] = {GlowSide::INSIDE, GlowSide::OUTSIDE, GlowSide::BOTH};
    const float bands[][2] = {{24.0f, 0.0f}, {8.0f, 12.0f}, {60.0f, -20.0f}};
    for (const auto &size : sizes)
    {
        for (float radius : radii)
        {
            for (GlowSide side : sides)
            {
                for (const auto &band : bands)
                {
                    const Config config = MakeConfig(size[0], size[1], radius, side, band[0], band[1]);
                    char label[96];
                    std::snprintf(label, sizeof(label), "%gx%g r%g side%d bw%g off%g", size[0], size[1], radius,
                                  static_cast<int>(side), band[0], band[1]);
                    ExpectTilesTheBand(config, label);
                }
            }
        }
    }
}

TEST(DropletsBandTest, ARingWithAHoleIsBuiltWhenTheBandIsThin)
{
    const Config config = MakeConfig(400.0f, 200.0f, 24.0f, GlowSide::OUTSIDE, 24.0f, 0.0f);

    EXPECT_EQ(BuildBandStrips(config).size(), 48u);
}

TEST(DropletsBandTest, TheRingDegeneratesToOneQuadWhenTheBandReachesTheMiddle)
{
    // An INSIDE band wider than the rect erodes the hole away.
    const Config config = MakeConfig(60.0f, 60.0f, 0.0f, GlowSide::INSIDE, 200.0f, 0.0f);

    EXPECT_EQ(BuildBandStrips(config).size(), 12u);
}

TEST(DropletsBandTest, ThePositionDoesNotChangeTheStrips)
{
    // A rect partly (or wholly) off screen: the transform carries the place,
    // the strips are rect-local.
    const Config centred = MakeConfig(400.0f, 200.0f, 24.0f, GlowSide::BOTH, 24.0f, 0.0f);
    const Config offscreen = MakeConfig(400.0f, 200.0f, 24.0f, GlowSide::BOTH, 24.0f, 0.0f, glm::vec2(-350.0f, 9000.0f));

    EXPECT_EQ(BuildBandStrips(centred), BuildBandStrips(offscreen));
}

TEST(DropletsBandTest, ABandNarrowerThanOnePixelIsFlooredLikeTheShader)
{
    const Config narrow = MakeConfig(400.0f, 200.0f, 24.0f, GlowSide::OUTSIDE, 0.25f, 0.0f);
    const Config one = MakeConfig(400.0f, 200.0f, 24.0f, GlowSide::OUTSIDE, 1.0f, 0.0f);

    EXPECT_EQ(BuildBandStrips(narrow), BuildBandStrips(one));
}
