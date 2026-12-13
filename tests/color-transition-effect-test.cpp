// C3: EdgeLightingEffect is the one owner of a colour cross-fade. It stamps
// NeonRectConfig::colorTransition into the ACTIVE config when a rect's stops
// change, against the clock, and the base never holds it. Touches no GL: the
// effect carries one counting renderer and is never initialised. CPU only.

#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "core/edge-lighting.h"
#include "renderer/base-renderer.h"
#include "renderer/renderer-registry.h"
#include "util/color-utils.h"

#include <gtest/gtest.h>

#include <memory>

using namespace EdgeLighting;

namespace
{
    constexpr float STEP = 1.0f / 60.0f;
    constexpr float FADE_SECONDS = 1.0f;

    /// Counts how often the effect announces a config change.
    class CountingRenderer : public BaseRenderer
    {
    public:
        bool Initialize() override { return true; }
        void Update(const FrameContext &) override {}
        void Render(const FrameContext &) override {}
        void OnConfigChanged(const Config &) override { ++changes; }
        RendererId GetRendererId() const override { return id; }
        RendererId id = RendererId::NONE;
        int changes = 0;
    };

    std::vector<ColorStop> Stops(float red)
    {
        ColorStop a;
        a.position = 0.0f;
        a.color = glm::vec4(red, 0.0f, 0.0f, 1.0f);
        ColorStop b;
        b.position = 0.5f;
        b.color = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
        return {a, b};
    }

    Config WithStops(float red, float duration = FADE_SECONDS)
    {
        Config c;
        c.neon.rects[0].colorStops = Stops(red);
        c.neon.rects[0].colorTransitionDuration = duration;
        return c;
    }

    const ColorTransition &Overlay(const EdgeLightingEffect &e, size_t rect = 0)
    {
        return e.GetActiveConfig().neon.rects[rect].colorTransition;
    }

    std::vector<float> RingOf(float red, int size = 256)
    {
        return ColorUtils::BakeRing(Stops(red), BlendSpace::RGB, size);
    }
} // namespace

TEST(ColorTransitionEffectTest, TheFirstConfigSnapsAndTheBaseNeverHoldsAnOverlay)
{
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);

    EXPECT_FALSE(Overlay(effect).Active());
    effect.SetConfig(WithStops(0.5f));
    effect.Update(STEP);
    ASSERT_TRUE(Overlay(effect).Active());
    EXPECT_FALSE(effect.GetConfig().neon.rects[0].colorTransition.Active());
}

TEST(ColorTransitionEffectTest, AStopChangeWhilePlayingStartsAFadeFromTheRingOnScreen)
{
    // Arrange
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    for (int i = 0; i < 5; ++i)
    {
        effect.Update(STEP);
    }
    const double now = effect.GetClock().GetTime();

    // Act
    effect.SetConfig(WithStops(0.5f));

    // Assert
    const ColorTransition &t = Overlay(effect);
    ASSERT_TRUE(t.Active());
    EXPECT_EQ(t.startTime, now);
    EXPECT_EQ(t.duration, FADE_SECONDS);
    EXPECT_FALSE(t.chase);
    EXPECT_EQ(t.from, RingOf(1.0f));
}

TEST(ColorTransitionEffectTest, NoFadeForZeroDurationOrAChangedRingWidth)
{
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f, 0.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f, 0.0f));
    EXPECT_FALSE(Overlay(effect).Active()) << "duration 0 snaps";

    Config wider = WithStops(0.25f);
    wider.neon.rects[0].gradientLutSize = 128;
    effect.SetConfig(wider);
    EXPECT_FALSE(Overlay(effect).Active()) << "rings of two widths cannot be blended";
}

TEST(ColorTransitionEffectTest, AnEditMadeWhileTheClockIsPausedSnaps)
{
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.GetClock().Pause();

    effect.SetConfig(WithStops(0.5f));
    effect.Update(STEP);

    EXPECT_FALSE(Overlay(effect).Active());
}

TEST(ColorTransitionEffectTest, AFadeInFlightWhenTheClockPausesFreezesWhereItWas)
{
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    for (int i = 0; i < 10; ++i)
    {
        effect.Update(STEP);
    }
    const ColorTransition before = Overlay(effect);
    ASSERT_TRUE(before.Active());
    effect.GetClock().Pause();

    for (int i = 0; i < 30; ++i)
    {
        effect.Update(STEP);
    }

    EXPECT_EQ(Overlay(effect), before);
    EXPECT_EQ(effect.GetClock().GetTime(), before.startTime + 10 * static_cast<double>(STEP) + 0.0)
        << "the clock did not move, so neither does the evaluated ring";
}

TEST(ColorTransitionEffectTest, ARetargetInFlightChasesFromTheRingLastDisplayed)
{
    // Arrange
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    for (int i = 0; i < 6; ++i)
    {
        effect.Update(STEP);
    }
    const ColorTransition first = Overlay(effect);
    const double shownAt = effect.GetClock().GetTime();
    std::vector<float> shown;
    ASSERT_FALSE(EvaluateRing(first, RingOf(0.5f), shownAt, shown));

    // Act
    effect.SetConfig(WithStops(0.0f));

    // Assert
    const ColorTransition &second = Overlay(effect);
    EXPECT_TRUE(second.chase);
    EXPECT_EQ(second.startTime, shownAt);
    EXPECT_EQ(second.from, shown);
}

TEST(ColorTransitionEffectTest, AnAnimatedStopColourRestampsEveryFrame)
{
    // Arrange
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    auto wave = std::make_shared<Oscillator>(1.0f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH);
    auto animation = std::make_shared<FieldBoundAnimation>();
    FieldIndex stop0;
    stop0.stop = 0;
    animation->Bind(FieldId::NEON_RECT_STOP_COLOR, stop0, 0, wave);
    effect.Attach(animation);
    animation->Play();
    effect.Update(STEP);

    // Act / Assert: each frame is a retarget, so each carries a fresh start.
    double previousStart = Overlay(effect).startTime;
    for (int i = 0; i < 5; ++i)
    {
        effect.Update(STEP);
        const ColorTransition &t = Overlay(effect);
        ASSERT_TRUE(t.Active());
        EXPECT_GT(t.startTime, previousStart);
        previousStart = t.startTime;
    }
    EXPECT_TRUE(Overlay(effect).chase);
}

TEST(ColorTransitionEffectTest, RemovingARectShiftsTheFadeByIndex)
{
    // Arrange: two rects, rect 1 with its own stops.
    Config two = WithStops(1.0f);
    two.neon.rects.push_back(two.neon.rects[0]);
    two.neon.rects[1].colorStops = Stops(0.25f);
    EdgeLightingEffect effect;
    effect.SetConfig(two);
    effect.Update(STEP);

    // Act: drop rect 0, so rect 1's stops are now at index 0.
    Config one = two;
    one.neon.rects.erase(one.neon.rects.begin());
    effect.SetConfig(one);

    // Assert: index 0 fades from index 0's old ring, as the renderer's instance 0 does.
    ASSERT_EQ(effect.GetActiveConfig().neon.rects.size(), 1u);
    ASSERT_TRUE(Overlay(effect, 0).Active());
    EXPECT_EQ(Overlay(effect, 0).from, RingOf(1.0f));
}

TEST(ColorTransitionEffectTest, UnrelatedEditsLeaveTheOverlayAndAnnounceNothingExtra)
{
    // Arrange
    auto renderer = std::make_shared<CountingRenderer>();
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    const ColorTransition fade = Overlay(effect);
    ASSERT_TRUE(fade.Active());
    // A fake registered after the config exists sees only what follows.
    RendererRegistry &registry = RendererRegistry::Instance();
    RendererId id = RendererId::NONE;
    id = registry.Register("c3-counting", [renderer] { return renderer; });
    renderer->id = id;
    ASSERT_TRUE(effect.AddRenderer(id));
    const int baseline = renderer->changes;

    // Act: the clock moves and nothing is edited.
    for (int i = 0; i < 5; ++i)
    {
        effect.Update(STEP);
    }
    const int idle = renderer->changes;
    Config edited = WithStops(0.5f);
    edited.neon.rects[0].intensity = 0.5f;
    effect.SetConfig(edited);

    // Assert
    EXPECT_EQ(idle, baseline) << "a fade moving with the clock changes no config";
    EXPECT_EQ(renderer->changes, idle + 1);
    EXPECT_EQ(Overlay(effect), fade);
}

TEST(ColorTransitionEffectTest, AFarClockKeepsTheStartTimeExact)
{
    // Arrange: 870400 s is past 2^19, where a float clock has lost its frames.
    constexpr double FAR = 870400.0;
    EdgeLightingEffect effect;
    effect.GetClock().SetTime(FAR);
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);

    // Act
    effect.SetConfig(WithStops(0.5f));

    // Assert
    EXPECT_EQ(Overlay(effect).startTime, effect.GetClock().GetTime());
    EXPECT_GT(Overlay(effect).startTime, FAR);
}
