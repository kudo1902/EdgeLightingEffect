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

namespace
{
    // Runs a fade from ring 1.0 to 0.5 to its landing, and returns the frames spent.
    void LandAFade(EdgeLightingEffect &effect)
    {
        effect.SetConfig(WithStops(1.0f));
        effect.Update(STEP);
        effect.SetConfig(WithStops(0.5f));
        for (int i = 0; i < 90; ++i)
        {
            effect.Update(STEP);
        }
    }

    // The ring the renderers would show: the overlay evaluated at @p time.
    std::vector<float> ShownRing(const EdgeLightingEffect &effect, double time)
    {
        std::vector<float> out;
        EvaluateRing(Overlay(effect), RingOf(0.5f), time, out);
        return out;
    }
}

TEST(ColorTransitionEffectTest, ALandedFadeIsClearedSoASeekBackShowsTheTargetNotTheOldColours)
{
    // Arrange
    EdgeLightingEffect effect;
    LandAFade(effect);

    // Assert: landed, so no overlay is left holding `from`.
    EXPECT_FALSE(Overlay(effect).Active());

    // Act: Stop resets the clock to 0, well before the fade's start.
    effect.GetClock().Stop();
    effect.GetClock().Play();
    effect.Update(STEP);

    // Assert
    EXPECT_FALSE(Overlay(effect).Active());
    EXPECT_EQ(ShownRing(effect, effect.GetClock().GetTime()), RingOf(0.5f));
    effect.GetClock().SetTime(0.0);
    effect.Update(0.0f);
    EXPECT_EQ(ShownRing(effect, 0.0), RingOf(0.5f));
}

TEST(ColorTransitionEffectTest, AFadeInFlightIsDroppedWhenTheClockIsSoughtBackBeforeItsStart)
{
    // Arrange: a fade in flight, started at the first frame's clock time
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    for (int i = 0; i < 10; ++i)
    {
        effect.Update(STEP);
    }
    ASSERT_TRUE(Overlay(effect).Active());
    ASSERT_GT(Overlay(effect).startTime, 0.0);

    // Act: the clock goes back before the fade's start
    effect.GetClock().SetTime(0.0);
    effect.Update(0.0f);

    // Assert: it shows the target, not the old colours until the start comes round
    EXPECT_FALSE(Overlay(effect).Active());
    EXPECT_EQ(ShownRing(effect, 0.0), RingOf(0.5f));
}

TEST(ColorTransitionEffectTest, TheLandingCostsOneConfigChangeAndNoMore)
{
    // Arrange
    auto renderer = std::make_shared<CountingRenderer>();
    RendererId id = RendererRegistry::Instance().Register("c3-counting-landing", [renderer] { return renderer; });
    renderer->id = id;
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    ASSERT_TRUE(effect.AddRenderer(id));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    int landingFrames = 0;
    for (int i = 0; i < 90; ++i)
    {
        const int before = renderer->changes;
        effect.Update(STEP);
        if (renderer->changes != before)
        {
            ++landingFrames;
        }
    }

    // Assert: only the frame it landed on announced anything.
    EXPECT_EQ(landingFrames, 1);
    const int settled = renderer->changes;
    for (int i = 0; i < 30; ++i)
    {
        effect.Update(STEP);
    }
    EXPECT_EQ(renderer->changes, settled);
}

TEST(ColorTransitionEffectTest, AnEditAfterASeekBackSeedsFromTheRingLastDrawn)
{
    // Arrange: a fade in flight, drawn at clock time 0.5 s ...
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    for (int i = 0; i < 30; ++i)
    {
        effect.Update(STEP);
    }
    const ColorTransition first = Overlay(effect);
    ASSERT_TRUE(first.Active());
    const double drawnAt = effect.GetClock().GetTime();
    std::vector<float> drawn;
    ASSERT_FALSE(EvaluateRing(first, RingOf(0.5f), drawnAt, drawn));

    // Act: ... then the clock is sought back and the stops edited.
    effect.GetClock().SetTime(drawnAt - 0.3);
    effect.SetConfig(WithStops(0.0f));

    // Assert: the chase starts from what was drawn at drawnAt, not at the seek.
    const ColorTransition &second = Overlay(effect);
    ASSERT_TRUE(second.Active());
    EXPECT_EQ(second.from, drawn);
    EXPECT_LE(second.startTime, effect.GetClock().GetTime());
}

TEST(ColorTransitionEffectTest, SetConfigOfTheActiveConfigLeavesTheBaseWithoutAnOverlay)
{
    // Arrange: a fade in flight, so the active config holds an overlay.
    EdgeLightingEffect effect;
    effect.SetConfig(WithStops(1.0f));
    effect.Update(STEP);
    effect.SetConfig(WithStops(0.5f));
    effect.Update(STEP);
    ASSERT_TRUE(Overlay(effect).Active());
    const ColorTransition fade = Overlay(effect);

    // Act: a host round-trips the active config.
    effect.SetConfig(effect.GetActiveConfig());

    // Assert
    EXPECT_FALSE(effect.GetConfig().neon.rects[0].colorTransition.Active());
    EXPECT_EQ(Overlay(effect), fade) << "and it is no edit: the fade carries on untouched";
}
