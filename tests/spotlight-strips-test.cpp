// The spotlight's strips against spotlight.frag's falloff: outside its strip a lamp
// must write less than its share of half an 8-bit step, or light is cut in a
// straight line. The falloff below is written from the shader, not from the solve
// that inverts it, so the two can disagree.
#include "renderer/spotlight/spotlight-strips.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace EdgeLighting;
using namespace EdgeLighting::SpotlightStrips;

namespace
{
    double Smoothstep(double e0, double e1, double x)
    {
        const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }

    /// spotlight.frag's brightest channel at (along, across), before the highlight
    /// shoulder (which only lowers it), the clip and the dither, from the attributes
    /// the shader is handed.
    double Falloff(const StripVertex &v, double along, double across)
    {
        const double tanHalf = v.p0[0], throwLength = v.p0[1], softK = v.p0[2], intensity = v.p0[3];
        const double aperture = v.p1[0], bloomStrength = v.p1[1], r = v.p1[2], window = v.p1[3];
        const double halfW = aperture + std::max(along, 0.0) * tanHalf;
        const double lat = across / halfW;
        double cone = std::exp(-lat * lat * softK);
        cone *= Smoothstep(-aperture, SPOT_NEAR_FADE * aperture, along);
        cone *= std::exp(-std::max(along, 0.0) / throwLength);
        cone *= std::pow(aperture / halfW, static_cast<double>(v.spreadFalloff));
        const double d2 = along * along + across * across;
        double bloom = bloomStrength * r * r / (d2 + r * r);
        bloom *= 1.0 - Smoothstep(window * SPOT_BLOOM_WINDOW_INNER, window, std::sqrt(d2));
        const double channel = std::max({v.color[0], v.color[1], v.color[2]});
        return channel * intensity * (cone + bloom);
    }

    /// spotlight.frag's spotClipMask for a KEEP_INSIDE area.
    double KeptInside(const ClipSolve &clip, double x, double y)
    {
        const double qx = std::fabs(x - clip.center.x) - clip.half.x + clip.radius;
        const double qy = std::fabs(y - clip.center.y) - clip.half.y + clip.radius;
        const double d = std::min(std::max(qx, qy), 0.0) +
                         std::hypot(std::max(qx, 0.0), std::max(qy, 0.0)) - clip.radius;
        const double h = std::max(static_cast<double>(clip.softness), 1.0e-4) * 0.5;
        return 1.0 - Smoothstep(-h, h, d);
    }

    /// One lamp's strip read back from its vertices: half-width by position along the
    /// axis, linear between stations as the triangles are.
    struct Strip
    {
        std::vector<double> a, c;

        explicit Strip(const StripVertex *v)
        {
            // Quad corners arrive as {0, 2, 1, 0, 3, 2}: 4 is (aA, +cA), 2 is (aB, -cB).
            for (int seg = 0; seg < SPOT_STRIP_SEGMENTS; ++seg)
            {
                a.push_back(v[seg * 6 + 4].local[0]);
                c.push_back(v[seg * 6 + 4].local[1]);
            }
            a.push_back(v[(SPOT_STRIP_SEGMENTS - 1) * 6 + 2].local[0]);
            c.push_back(-v[(SPOT_STRIP_SEGMENTS - 1) * 6 + 2].local[1]);
        }

        /// Negative outside the strip's span, where nothing is drawn.
        double HalfWidth(double along) const
        {
            if (along < a.front() || along > a.back())
            {
                return -1.0;
            }
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (along <= a[k])
                {
                    return c[k - 1] + (c[k] - c[k - 1]) * (along - a[k - 1]) / (a[k] - a[k - 1]);
                }
            }
            return c.back();
        }
    };

    /// The brightest value any lamp of @p config writes outside its own strip, as a
    /// multiple of its share of SPOT_VISIBILITY_FLOOR; at most 1 is the contract.
    /// Walks the axis pixel by pixel, and outwards from the strip's edge in steps
    /// that grow, since every term falls off with |across|.
    double WorstOutside(const SpotlightConfig &config)
    {
        std::vector<StripVertex> verts;
        BuildStrips(config, verts);
        const ClipSolve clip = DeriveClip(config.clipArea);
        const int drawn = static_cast<int>(verts.size()) / VERTS_PER_LAMP;
        const double floor = SPOT_VISIBILITY_FLOOR / std::max(drawn, 1);
        double worst = 0.0;
        for (int lamp = 0; lamp < drawn; ++lamp)
        {
            const StripVertex *v = &verts[static_cast<size_t>(lamp * VERTS_PER_LAMP)];
            const Strip strip(v);
            // The lamp's frame, from two corners of its first quad.
            const double da = v[2].local[0] - v[0].local[0], dc = v[2].local[1] - v[0].local[1];
            const double dx = v[2].pos[0] - v[0].pos[0], dy = v[2].pos[1] - v[0].pos[1];
            const double n = da * da + dc * dc;
            const double ca = (dx * da + dy * dc) / n, sa = (dy * da - dx * dc) / n;
            const double ox = v[0].pos[0] - v[0].local[0] * ca + v[0].local[1] * sa;
            const double oy = v[0].pos[1] - v[0].local[0] * sa - v[0].local[1] * ca;
            for (double along = std::floor(strip.a.front()) - 200.0; along <= strip.a.back() + 400.0; along += 1.0)
            {
                const double edge = std::max(strip.HalfWidth(along), 0.0);
                for (double step = 0.0; step < 3000.0; step = step * 1.5 + 0.5)
                {
                    for (const double side : {-1.0, 1.0})
                    {
                        const double across = side * (edge + step);
                        double lit = Falloff(*v, along, across);
                        if (v->clipWeight > 0.0f && clip.keepInside)
                        {
                            lit *= KeptInside(clip, ox + along * ca - across * sa, oy + along * sa + across * ca);
                        }
                        worst = std::max(worst, lit / floor);
                    }
                }
            }
        }
        return worst;
    }

    SpotLight Lamp(float angle = 90.0f)
    {
        SpotLight lamp;
        lamp.position = glm::vec2(640.0f, 100.0f);
        lamp.angle = angle;
        return lamp;
    }

    SpotlightConfig Rig(std::vector<SpotLight> lamps)
    {
        SpotlightConfig config;
        config.enable = true;
        config.lamps = std::move(lamps);
        return config;
    }
} // namespace

TEST(SpotlightStripsTest, NoLampWritesOutsideItsStrip)
{
    struct Case
    {
        const char *name;
        void (*edit)(SpotLight &);
    };
    const Case cases[] = {
        {"defaults", [](SpotLight &) {}},
        {"narrow beam", [](SpotLight &l) { l.beamAngle = 2.0f; }},
        {"wide beam", [](SpotLight &l) { l.beamAngle = 150.0f; }},
        {"long throw", [](SpotLight &l) { l.throwLength = 900.0f; }},
        {"very long throw", [](SpotLight &l) { l.throwLength = 4000.0f; }},
        {"large aperture", [](SpotLight &l) { l.apertureWidth = 60.0f; }},
        {"large bloom", [](SpotLight &l) { l.bloomRadius = 90.0f; l.bloom = 2.0f; }},
        {"no bloom", [](SpotLight &l) { l.bloom = 0.0f; }},
        {"boosted tint", [](SpotLight &l) { l.intensity = 50.0f; l.tint = glm::vec3(4.0f); }},
        {"one channel boosted", [](SpotLight &l) { l.tint = glm::vec3(0.1f, 0.1f, 6.0f); }},
        {"no spread loss", [](SpotLight &l) { l.spreadFalloff = 0.0f; }},
        {"steep spread loss", [](SpotLight &l) { l.spreadFalloff = 2.0f; }},
        {"hard edge", [](SpotLight &l) { l.softness = 0.0f; }},
        {"soft edge", [](SpotLight &l) { l.softness = 1.0f; }},
    };
    for (const Case &c : cases)
    {
        SpotLight lamp = Lamp(37.0f);
        c.edit(lamp);
        EXPECT_LE(WorstOutside(Rig({lamp})), 1.0) << c.name;
    }
}

TEST(SpotlightStripsTest, EachLampOfARigStaysUnderItsShareOfTheFloor)
{
    std::vector<SpotLight> lamps;
    for (int i = 0; i < SPOT_MAX_LAMPS; ++i)
    {
        lamps.push_back(Lamp(20.0f * static_cast<float>(i)));
    }
    EXPECT_LE(WorstOutside(Rig(lamps)), 1.0);
}

TEST(SpotlightStripsTest, AKeepInsideClipNeverCutsLightItKeeps)
{
    for (const float angle : {0.0f, 37.0f, 90.0f, 200.0f})
    {
        for (const float softness : {0.0f, 24.0f})
        {
            SpotLight lamp = Lamp(angle);
            lamp.clipped = true;
            SpotlightConfig config = Rig({lamp});
            config.clipArea.position = glm::vec2(560.0f, 60.0f);
            config.clipArea.width = 300.0f;
            config.clipArea.height = 220.0f;
            config.clipArea.cornerRadius = 40.0f;
            config.clipArea.edgeSoftness = softness;
            config.clipArea.mode = ClipMode::KEEP_INSIDE;
            EXPECT_LE(WorstOutside(config), 1.0) << "angle " << angle << " softness " << softness;
        }
    }
}

TEST(SpotlightStripsTest, AKeepInsideClipNarrowsTheStripAndKeepOutsideDoesNot)
{
    SpotLight lamp = Lamp(90.0f); // Straight down: along is +y, across is -x.
    const auto lastStation = [](const SpotlightConfig &config) {
        std::vector<StripVertex> verts;
        BuildStrips(config, verts);
        return Strip(verts.data()).a.back();
    };
    const double unclipped = lastStation(Rig({lamp}));

    lamp.clipped = true;
    SpotlightConfig config = Rig({lamp});
    config.clipArea.position = glm::vec2(600.0f, 100.0f);
    config.clipArea.width = 80.0f;
    config.clipArea.height = 50.0f;
    config.clipArea.edgeSoftness = 4.0f;
    config.clipArea.mode = ClipMode::KEEP_INSIDE;
    // The area ends 50 px below the lamp, plus half the feather and the 1 px margin.
    EXPECT_NEAR(lastStation(config), 53.0, 1e-3);

    config.clipArea.mode = ClipMode::KEEP_OUTSIDE;
    EXPECT_DOUBLE_EQ(lastStation(config), unclipped);
}

TEST(SpotlightStripsTest, ALampThatDrawsNothingHasNoStrip)
{
    SpotLight off = Lamp();
    off.enable = false;
    SpotLight dark = Lamp();
    dark.intensity = 0.0f;
    SpotLight black = Lamp();
    black.tint = glm::vec3(0.0f);
    SpotLight clippedAway = Lamp();
    clippedAway.clipped = true;
    SpotlightConfig config = Rig({off, dark, black, clippedAway});
    config.clipArea.width = 0.0f;
    config.clipArea.height = 0.0f;
    config.clipArea.mode = ClipMode::KEEP_INSIDE;

    std::vector<StripVertex> verts(3); // Stale contents must go.
    BuildStrips(config, verts);
    EXPECT_TRUE(verts.empty());

    config.lamps.push_back(Lamp());
    BuildStrips(config, verts);
    EXPECT_EQ(static_cast<int>(verts.size()), VERTS_PER_LAMP);
    EXPECT_EQ(verts.front().clipWeight, 0.0f);
}

TEST(SpotlightStripsTest, LampsPastTheCapAreDropped)
{
    std::vector<StripVertex> verts;
    BuildStrips(Rig(std::vector<SpotLight>(SPOT_MAX_LAMPS + 3, Lamp())), verts);
    EXPECT_EQ(static_cast<int>(verts.size()), MAX_VERTS);
}

TEST(SpotlightStripsTest, AThrowPastFloatPrecisionStillSolves)
{
    // An animation can write any finite throw. Past 2^24 adjacent floats are more than
    // 1 px apart, so a solve that bisects down to 1 px there never returns.
    for (const float throwLength : {6.0e4f, 2.0e7f, 1.0e20f, 3.4e38f})
    {
        // Arrange
        SpotLight lamp = Lamp();
        lamp.throwLength = throwLength;
        lamp.intensity = 1.0e9f;

        // Act
        std::vector<StripVertex> verts;
        BuildStrips(Rig({lamp}), verts);

        // Assert
        ASSERT_EQ(static_cast<int>(verts.size()), VERTS_PER_LAMP) << throwLength;
        const Strip strip(verts.data());
        EXPECT_TRUE(std::isfinite(strip.a.back())) << throwLength;
        EXPECT_GT(strip.a.back(), 32768.0) << "short of the largest viewport, throw " << throwLength;
    }
}
