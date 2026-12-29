// The debug strip's hue phase is the one the annotated rect's neon instance has.
// The renderer keeps one accumulator per rect index, all advanced every Update,
// so switching debug.rect shows that rect's own history.
// CPU only: Update draws nothing while the strip is hidden.
#include "renderer/debug/debug-renderer.h"
#include "animation/clock.h"
#include "renderer/frame-context.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

namespace
{
    Config TwoRects(double rate0, double rate1)
    {
        Config config;
        config.neon.rects.resize(2);
        config.neon.rects[0].hueRotationRate = static_cast<float>(rate0);
        config.neon.rects[1].hueRotationRate = static_cast<float>(rate1);
        config.debug.rect = 0;
        return config;
    }

    void Step(DebugRenderer &renderer, double time)
    {
        FrameContext ctx;
        ctx.clockTime = time;
        renderer.Update(ctx);
    }

    /// What a neon instance of that rate has at @p time, advanced every 0.5 s.
    float ReferencePhase(double rate, double time)
    {
        PhaseAccumulator phase;
        float value = 0.0f;
        for (double t = 0.0; t <= time + 1e-9; t += 0.5)
        {
            value = phase.AdvanceCyclePhase(t, rate);
        }
        return value;
    }
}

TEST(DebugHuePhaseTest, SwitchingRectShowsThatRectsOwnPhase)
{
    DebugRenderer renderer;
    Config config = TwoRects(0.1, 0.4);
    renderer.OnConfigChanged(config);
    for (double t = 0.0; t <= 100.0; t += 0.5)
    {
        Step(renderer, t);
    }
    EXPECT_NEAR(renderer.GetStripHuePhase(100.0), ReferencePhase(0.1, 100.0), 1e-4f);

    config.debug.rect = 1;
    renderer.OnConfigChanged(config);
    Step(renderer, 100.5);
    // Rect 1 has integrated 0.4 per second for 100.5 s: a single accumulator
    // would carry rect 0's 10 turns at rate 0.4 from here.
    EXPECT_NEAR(renderer.GetStripHuePhase(100.5), ReferencePhase(0.4, 100.5), 1e-4f);
}

TEST(DebugHuePhaseTest, AMissingRectStartsFreshWhenItAppears)
{
    DebugRenderer renderer;
    // Rect 1 runs at another rate first, so a history kept while it is gone would show.
    Config config = TwoRects(0.1, 0.25);
    renderer.OnConfigChanged(config);
    for (double t = 0.0; t <= 5.0; t += 0.5)
    {
        Step(renderer, t);
    }
    config.neon.rects.resize(1);
    config.debug.rect = 1; // clamped to the one drawn rect
    renderer.OnConfigChanged(config);
    for (double t = 5.5; t <= 10.0; t += 0.5)
    {
        Step(renderer, t);
    }
    // Rect 1 appears at t = 10.5: the neon creates its instance then, with a fresh accumulator.
    config = TwoRects(0.1, 0.4);
    config.debug.rect = 1;
    renderer.OnConfigChanged(config);
    Step(renderer, 10.5);
    Step(renderer, 11.0);
    PhaseAccumulator fresh;
    fresh.AdvanceCyclePhase(10.5, 0.4);
    EXPECT_NEAR(renderer.GetStripHuePhase(11.0), fresh.AdvanceCyclePhase(11.0, 0.4), 1e-4f);
}

TEST(DebugHuePhaseTest, AStaticRectAddedToAnEmptyGroupIsNotRotated)
{
    // Arrange: a static rect, then no rect at all for 3.3 s.
    DebugRenderer renderer;
    Config config;
    config.neon.rects[0].hueRotationRate = 0.0f;
    renderer.OnConfigChanged(config);
    Step(renderer, 0.0);
    Config empty = config;
    empty.neon.rects.clear();
    renderer.OnConfigChanged(empty);
    Step(renderer, 0.5);
    Step(renderer, 3.8);

    // Act: the static rect comes back.
    renderer.OnConfigChanged(config);
    Step(renderer, 4.0);

    // Assert: nothing on screen ever rotated, so its colours sit where its stops say.
    EXPECT_FLOAT_EQ(renderer.GetStripHuePhase(4.0), 0.0f);
}
