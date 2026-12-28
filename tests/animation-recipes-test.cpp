// Animation recipes and what they are built from: the collection requirement of
// FieldBoundAnimation, the explicit composer, the modulators the recipes need.
// Expected values are worked out by hand in the comments, not computed with the
// code's own formulas. CPU only, no GL.

#include "animation/animation-group.h"
#include "animation/animation-manager.h"
#include "animation/animation-recipes.h"
#include "animation/channel-compose.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "animation/recipe-modulators.h"
#include "config/config.h"
#include "util/light-ids.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace EdgeLighting;

namespace
{
    ModulatorPtr K(float value)
    {
        return std::make_shared<Constant>(value);
    }

    // Playing, with the clock at @p seconds.
    template <typename A>
    std::shared_ptr<A> At(std::shared_ptr<A> a, float seconds)
    {
        a->Play();
        a->Update(seconds);
        return a;
    }

    Config Empty()
    {
        Config c;
        c.neon.rects[0].arcs.clear();
        c.neon.rects[0].segmentBoosts.clear();
        c.neon.rects[0].intensity = 1.0f;
        return c;
    }

    Config Applied(const AnimationPtr &a, const Config &base)
    {
        Config c = base;
        a->Apply(c);
        return c;
    }

    // An animation that needs the segment with id @p id, seeded with a boost
    // when it has to add it, and has nothing else to do.
    std::shared_ptr<FieldBoundAnimation> Requiring(uint32_t id, float boost)
    {
        auto a = std::make_shared<FieldBoundAnimation>();
        EXPECT_TRUE(a->RequireLight(FieldCollection::SEGMENTS, id,
                                    {{FieldId::NEON_RECT_SEGMENT_BOOST, 0, boost}}));
        return a;
    }

    // Segments with ids 1..n, boost @p boost each.
    void GiveSegments(Config &c, int n, float boost)
    {
        for (int i = 0; i < n; ++i)
        {
            SegmentBoost s;
            s.boost = boost;
            LightIds::Add(c.neon.rects[0].segmentBoosts, s, MAX_SEGMENT_BOOSTS);
        }
    }
} // namespace

// --- The collection requirement ------------------------------------------

TEST(RequireLightTest, AddsAMissingLightUnderItsIdAndSeedsOnlyThatOne)
{
    // Arrange: one segment the host made (id 1), boost 7
    Config base = Empty();
    GiveSegments(base, 1, 7.0f);
    auto a = Requiring(3, 2.5f);

    // Act
    const Config c = Applied(At(a, 0.1f), base);

    // Assert: the old one untouched, ONE new light under id 3 (not two slots)
    ASSERT_EQ(c.neon.rects[0].segmentBoosts.size(), 2u);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[0].id, 1u);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[0].boost, 7.0f);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[1].id, 3u);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[1].boost, 2.5f);
}

TEST(RequireLightTest, AnExistingLightIsNeverTouchedOrDuplicated)
{
    // Arrange: segments 1 and 2; 2 sits in slot 0 after a reorder
    Config base = Empty();
    GiveSegments(base, 2, 7.0f);
    std::swap(base.neon.rects[0].segmentBoosts[0], base.neon.rects[0].segmentBoosts[1]);
    auto a = Requiring(2, 2.5f);

    // Act: applied twice
    Config c = Applied(At(a, 0.1f), base);
    a->Apply(c);

    // Assert
    EXPECT_EQ(c.neon.rects[0].segmentBoosts, base.neon.rects[0].segmentBoosts);
}

TEST(RequireLightTest, NeverShrinksALongerVectorOrTouchesItsElements)
{
    // Arrange: five arcs, each with its own length
    Config base = Empty();
    for (int i = 0; i < 5; ++i)
    {
        Arc arc;
        arc.length = 0.1f * static_cast<float>(i + 1);
        LightIds::Add(base.neon.rects[0].arcs, arc, MAX_ARCS);
    }
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->RequireLight(FieldCollection::ARCS, 2,
                                {{FieldId::NEON_RECT_ARC_LENGTH, 0, 0.9f}}));

    // Act
    const Config c = Applied(At(a, 0.1f), base);

    // Assert
    EXPECT_EQ(c.neon.rects[0].arcs, base.neon.rects[0].arcs);
}

TEST(RequireLightTest, TwoLightsRequiredInAManagerNeverClobberEachOther)
{
    // Arrange: A needs id 1 (boost 1), B needs id 2 (boost 9)
    AnimationPtr a = At(Requiring(1, 1.0f), 0.1f);
    AnimationPtr b = At(Requiring(2, 9.0f), 0.1f);

    // Act: both attach orders
    AnimationManager aFirst;
    aFirst.Attach(a);
    aFirst.Attach(b);
    Config c1 = Empty();
    aFirst.Apply(c1);
    aFirst.DetachAll(); // an animation is attached to one manager at a time
    AnimationManager bFirst;
    bFirst.Attach(b);
    bFirst.Attach(a);
    Config c2 = Empty();
    bFirst.Apply(c2);

    // Assert: two lights each way, each seeded by its own animation
    for (const Config *c : {&c1, &c2})
    {
        const auto &s = c->neon.rects[0].segmentBoosts;
        ASSERT_EQ(s.size(), 2u);
        const int one = LightIds::FindIndex(s, 1);
        const int two = LightIds::FindIndex(s, 2);
        ASSERT_GE(one, 0);
        ASSERT_GE(two, 0);
        EXPECT_EQ(s[one].boost, 1.0f);
        EXPECT_EQ(s[two].boost, 9.0f);
    }
}

TEST(RequireLightTest, RestoreRestoresTheWholeVectorNotJustTheBoundChannels)
{
    // Arrange: one segment at capture; the recipe drives id 3 (adds it)
    Config base = Empty();
    GiveSegments(base, 1, 3.0f);
    auto a = MakeSegmentTravel(3.0f, 0.15f, 4.0f, 3);
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(base);
    At(a, 1.0f);
    const Config playing = Applied(a, base);
    ASSERT_EQ(playing.neon.rects[0].segmentBoosts.size(), 2u);
    a->Stop();

    // Act: stopped, on a config the host has since edited to two other segments
    Config later = Empty();
    GiveSegments(later, 2, 0.0f);
    later.neon.rects[0].segmentBoosts[1].boost = 11.0f;
    a->Apply(later);

    // Assert: the vector is the captured one, size and all
    EXPECT_EQ(later.neon.rects[0].segmentBoosts, base.neon.rects[0].segmentBoosts);
}

TEST(RequireLightTest, HoldEndKeepsTheGrownVector)
{
    // Arrange: a one-shot tracer on a config with no arcs
    auto a = MakeOutlineTracer(1.0f, EasingFunction::Linear, 0.8f);
    a->SetEndAction(EndAction::HOLD_END);
    a->Play();
    a->Update(2.0f);
    ASSERT_EQ(a->GetState(), AnimationState::STOPPED);

    // Act
    const Config c = Applied(a, Empty());

    // Assert: the arc the requirement added, held at the sweep's end
    ASSERT_EQ(c.neon.rects[0].arcs.size(), 1u);
    EXPECT_FLOAT_EQ(c.neon.rects[0].arcs[0].length, 0.8f);
}

TEST(RequireLightTest, ARectPastTheGroupAndAnAppendPastTheCapAreNoOps)
{
    // Arrange
    auto pastRect = Requiring(2, 1.0f);
    pastRect->SetNeonTarget(5);
    auto pastCap = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(pastCap->RequireLight(FieldCollection::ARCS, 1000));
    Config base = Empty();
    for (int i = 0; i < MAX_ARCS; ++i)
    {
        LightIds::Add(base.neon.rects[0].arcs, Arc(), MAX_ARCS);
    }

    // Act
    const Config a = Applied(At(pastRect, 0.1f), base);
    const Config b = Applied(At(pastCap, 0.1f), base);

    // Assert
    EXPECT_EQ(a.neon.rects[0], base.neon.rects[0]);
    EXPECT_EQ(b.neon.rects[0].arcs.size(), static_cast<size_t>(MAX_ARCS));
}

TEST(RequireElementsTest, RefusesWhatAnAnimationMayNotGrowAndASeedThatDoesNotFit)
{
    // Arrange
    FieldBoundAnimation a;

    // Act / Assert: lights are required by id, never by count
    EXPECT_FALSE(a.RequireElements(FieldCollection::ARCS, FieldIndex(), 2));
    EXPECT_FALSE(a.RequireElements(FieldCollection::SEGMENTS, FieldIndex(), 2));
    EXPECT_FALSE(a.RequireElements(FieldCollection::NEON_RECTS, FieldIndex(), 2));
    EXPECT_FALSE(a.RequireElements(FieldCollection::NONE, FieldIndex(), 2));
    EXPECT_FALSE(a.RequireElements(FieldCollection::RECT_STOPS, FieldIndex(), -1));
    EXPECT_FALSE(a.RequireElements(FieldCollection::RECT_STOPS, FieldIndex(), 2,
                                   {{FieldId::NEON_RECT_SEGMENT_BOOST, 0, 1.0f}}));
    EXPECT_TRUE(a.RequireElements(FieldCollection::RECT_STOPS, FieldIndex(), 2));
}

TEST(RequireLightTest, RefusesIdZeroOtherCollectionsAndASeedThatDoesNotFit)
{
    // Arrange
    FieldBoundAnimation a;

    // Act / Assert
    EXPECT_FALSE(a.RequireLight(FieldCollection::ARCS, 0));
    EXPECT_FALSE(a.RequireLight(FieldCollection::LAMPS, 1));
    EXPECT_FALSE(a.RequireLight(FieldCollection::RECT_STOPS, 1));
    EXPECT_FALSE(a.RequireLight(FieldCollection::ARCS, 1, {{FieldId::NEON_RECT_SEGMENT_BOOST, 0, 1.0f}}));
    EXPECT_FALSE(a.RequireLight(FieldCollection::ARCS, 1, {{FieldId::NEON_RECT_ARC_LENGTH, 1, 1.0f}}));
    EXPECT_TRUE(a.RequireLight(FieldCollection::ARCS, 1, {{FieldId::NEON_RECT_ARC_LENGTH, 0, 1.0f}}));
}

// --- The explicit composer ------------------------------------------------

namespace
{
    std::shared_ptr<FieldBoundAnimation> Add(float v)
    {
        auto a = std::make_shared<FieldBoundAnimation>();
        a->Bind(FieldId::NEON_RECT_INTENSITY, K(v), ComposeMode::ADD);
        return At(a, 0.1f);
    }
} // namespace

TEST(ExplicitComposerTest, NullptrAppliesAtOnceAndAComposerDefersToResolve)
{
    // Arrange
    AnimationPtr a = Add(0.5f);

    // Act: nullptr
    Config now = Empty();
    a->Apply(now, nullptr);

    // Act: a composer
    Config deferred = Empty();
    ChannelComposer composer;
    a->Apply(deferred, &composer);
    const float beforeResolve = deferred.neon.rects[0].intensity;
    composer.Resolve(deferred);

    // Assert
    EXPECT_EQ(now.neon.rects[0].intensity, 1.5f);
    EXPECT_EQ(beforeResolve, 1.0f);
    EXPECT_EQ(deferred.neon.rects[0].intensity, 1.5f);
}

TEST(ExplicitComposerTest, AGroupForwardsItsComposerToEveryChild)
{
    // Arrange: two ADD children in a group
    auto group = std::make_shared<AnimationGroup>();
    group->Add(Add(0.5f));
    group->Add(Add(0.25f));

    // Act
    Config c = Empty();
    ChannelComposer composer;
    group->Apply(c, &composer);

    // Assert: collected, not applied; one channel, resolved to 1 + 0.75
    EXPECT_EQ(c.neon.rects[0].intensity, 1.0f);
    EXPECT_EQ(composer.GetChannelCount(), 1u);
    composer.Resolve(c);
    EXPECT_EQ(c.neon.rects[0].intensity, 1.75f);
}

TEST(ExplicitComposerTest, AManagerCollectsAGroupsTermsAndResolvesThemOnce)
{
    // Arrange: a group of two ADDs beside a direct OVERRIDE attached AFTER it
    auto group = std::make_shared<AnimationGroup>();
    group->Add(Add(0.5f));
    group->Add(Add(0.25f));
    auto override_ = std::make_shared<FieldBoundAnimation>();
    override_->Bind(FieldId::NEON_RECT_INTENSITY, K(2.0f));
    AnimationManager manager;
    manager.Attach(group);
    manager.Attach(At(override_, 0.1f));

    // Act
    Config c = Empty();
    manager.Apply(c);

    // Assert: (2 + 0.5 + 0.25), the override having run after the group's terms
    // were collected
    EXPECT_EQ(c.neon.rects[0].intensity, 2.75f);
}

// --- Recipes, against hand-computed values --------------------------------

TEST(RecipesTest, IntensityPulseIsASineBetweenItsBounds)
{
    // Arrange: 1 s period, 0.4 .. 1.0: phase 0 is the midpoint 0.7, a quarter 1.0, three quarters 0.4

    // Act / Assert
    for (const auto &[t, expected] : std::vector<std::pair<float, float>>{{0.0f, 0.7f}, {0.25f, 1.0f}, {0.75f, 0.4f}})
    {
        auto pulse = At(MakeIntensityPulse(1.0f, 0.4f, 1.0f), t);
        EXPECT_NEAR(Applied(pulse, Empty()).neon.rects[0].intensity, expected, 1e-5f) << "t=" << t;
    }
}

TEST(RecipesTest, SetDurationRetimesAPulseAsTheSubclassDid)
{
    // Arrange: a 1 s pulse retimed to 2 s; at 0.5 s a 2 s sine is at its peak
    auto a = MakeIntensityPulse(1.0f, 0.4f, 1.0f);
    a->SetDuration(2.0f);
    At(a, 0.5f);

    // Act
    const Config c = Applied(a, Empty());

    // Assert
    EXPECT_NEAR(c.neon.rects[0].intensity, 1.0f, 1e-5f);
}

TEST(RecipesTest, StrobeAndFadeInHoldTheirValues)
{
    // Arrange / Act / Assert: 0.25 s period, off 0 / on 1: phase 0.2 is off, 0.6 is on
    EXPECT_EQ(Applied(At(MakeIntensityStrobe(0.25f, 0.0f, 1.0f), 0.05f), Empty()).neon.rects[0].intensity, 0.0f);
    EXPECT_EQ(Applied(At(MakeIntensityStrobe(0.25f, 0.0f, 1.0f), 0.15f), Empty()).neon.rects[0].intensity, 1.0f);

    // A 0.4 s linear fade to 1.8: halfway is 0.9, and it holds 1.8 once done
    auto fade = MakeIntensityFadeIn(1.8f, 0.4f, EasingFunction::Linear);
    At(fade, 0.2f);
    EXPECT_NEAR(Applied(fade, Empty()).neon.rects[0].intensity, 0.9f, 1e-5f);
    fade->Update(1.0f);
    EXPECT_EQ(Applied(fade, Empty()).neon.rects[0].intensity, 1.8f);
}

TEST(RecipesTest, HueReverseFlipsAtEveryHalfPeriodBoundary)
{
    // Arrange: rate 0.5, 8 s cycle, so the sign flips at 4, 8, 12 ...
    // Act / Assert: [0,4) +, [4,8) -; 9 s wraps to 1 s: +. The boundary itself
    // belongs to the later half.
    const std::vector<std::pair<float, float>> expected = {{1.0f, 0.5f}, {3.9f, 0.5f}, {4.0f, -0.5f}, {5.0f, -0.5f}, {9.0f, 0.5f}};
    for (const auto &[t, rate] : expected)
    {
        auto a = MakeHueRotationReverse(0.5f, 8.0f);
        At(a, t);
        EXPECT_EQ(Applied(a, Empty()).neon.rects[0].hueRotationRate, rate) << "t=" << t;
    }
}

TEST(RecipesTest, SegmentTravelAddsTheDrivenLightByIdAndSweepsIt)
{
    // Arrange: drive id 3 of an empty vector; a sawtooth over 3 s is at 1/3 after 1 s
    auto a = At(MakeSegmentTravel(3.0f, 0.15f, 4.0f, 3), 1.0f);

    // Act
    const Config c = Applied(a, Empty());

    // Assert: only that light exists (no lower slots), under id 3
    const auto &s = c.neon.rects[0].segmentBoosts;
    ASSERT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0].id, 3u);
    EXPECT_FLOAT_EQ(s[0].length, 0.15f);
    EXPECT_FLOAT_EQ(s[0].boost, 4.0f);
    EXPECT_NEAR(s[0].position, 1.0f / 3.0f, 1e-5f);
}

TEST(RecipesTest, SegmentRecipesRefuseIdZeroAndDriveNothing)
{
    // Arrange / Act
    const Config c = Applied(At(MakeSegmentTravel(3.0f, 0.15f, 4.0f, 0), 1.0f), Empty());

    // Assert
    EXPECT_TRUE(c.neon.rects[0].segmentBoosts.empty());
}

TEST(RecipesTest, SegmentBounceIsATriangle)
{
    // Arrange: 4 s period: up to 1 at 2 s, back to 0 at 4 s; 1 s is 0.5, 3 s is 0.5
    // Act / Assert
    EXPECT_NEAR(Applied(At(MakeSegmentBounce(4.0f, 0.2f, 3.5f), 1.0f), Empty()).neon.rects[0].segmentBoosts[0].position, 0.5f, 1e-5f);
    EXPECT_NEAR(Applied(At(MakeSegmentBounce(4.0f, 0.2f, 3.5f), 2.0f), Empty()).neon.rects[0].segmentBoosts[0].position, 1.0f, 1e-5f);
    EXPECT_NEAR(Applied(At(MakeSegmentBounce(4.0f, 0.2f, 3.5f), 3.0f), Empty()).neon.rects[0].segmentBoosts[0].position, 0.5f, 1e-5f);
}

TEST(RecipesTest, OutlineTracerAndCollapseSweepTheFirstArcsLength)
{
    // Arrange / Act / Assert: tracer 0 -> 1.4 over 1 s linear: 0.7 at the middle
    auto tracer = At(MakeOutlineTracer(1.0f, EasingFunction::Linear, 1.4f), 0.5f);
    const Config t = Applied(tracer, Empty());
    ASSERT_EQ(t.neon.rects[0].arcs.size(), 1u);
    EXPECT_NEAR(t.neon.rects[0].arcs[0].length, 0.7f, 1e-5f);

    // Collapse 1 -> 0: 0.25 of the way is 0.75; it never touches the start
    Config base = Empty();
    base.neon.rects[0].arcs.resize(1);
    base.neon.rects[0].arcs[0].id = 1;
    base.neon.rects[0].arcs[0].start = 0.6f;
    const Config k = Applied(At(MakeOutlineCollapse(2.0f, EasingFunction::Linear), 0.5f), base);
    EXPECT_NEAR(k.neon.rects[0].arcs[0].length, 0.75f, 1e-5f);
    EXPECT_EQ(k.neon.rects[0].arcs[0].start, 0.6f);
}

TEST(RecipesTest, ArcWipeGrowsChasesAndShrinks)
{
    // Arrange: 3 s, a full loop from 0, arc 0.5 long. totalDist 1, speed
    // (1 + 0.5) / 3 = 0.5, so each of grow and shrink takes 1 s and the chase 1 s.
    // Act / Assert: grow at 0.5 s: start 0, length 0.25
    const Config grow = Applied(At(MakeArcWipe(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear), 0.5f), Empty());
    ASSERT_EQ(grow.neon.rects[0].arcs.size(), 1u);
    EXPECT_NEAR(grow.neon.rects[0].arcs[0].start, 0.0f, 1e-5f);
    EXPECT_NEAR(grow.neon.rects[0].arcs[0].length, 0.25f, 1e-5f);

    // chase at 1.5 s: halfway, the tail has moved half of (1 - 0.5)
    const Config chase = Applied(At(MakeArcWipe(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear), 1.5f), Empty());
    EXPECT_NEAR(chase.neon.rects[0].arcs[0].start, 0.25f, 1e-5f);
    EXPECT_NEAR(chase.neon.rects[0].arcs[0].length, 0.5f, 1e-5f);

    // shrink at 2.5 s: length 0.25, the tail at 1 - 0.25 = 0.75
    const Config shrink = Applied(At(MakeArcWipe(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear), 2.5f), Empty());
    EXPECT_NEAR(shrink.neon.rects[0].arcs[0].start, 0.75f, 1e-5f);
    EXPECT_NEAR(shrink.neon.rects[0].arcs[0].length, 0.25f, 1e-5f);
}

TEST(RecipesTest, ArcWipeFromMoreThanALapPastItsEndGoesForward)
{
    // Arrange: 1.5 to 0.2 goes forward to 2.2, so totalDist is 0.7. Arc 0.3 long over
    // 1 s: speed 1, so grow takes 0.3 s.
    // Act / Assert: grow at 0.15 s: the tail at 1.5, which is 0.5, length 0.15
    const Config grow = Applied(At(MakeArcWipe(1.0f, 1.5f, 0.2f, 0.3f, EasingFunction::Linear), 0.15f), Empty());
    EXPECT_NEAR(grow.neon.rects[0].arcs[0].start, 0.5f, 1e-5f);
    EXPECT_NEAR(grow.neon.rects[0].arcs[0].length, 0.15f, 1e-5f);

    // chase at 0.5 s: 0.2 s into it, half of (0.7 - 0.3)
    const Config chase = Applied(At(MakeArcWipe(1.0f, 1.5f, 0.2f, 0.3f, EasingFunction::Linear), 0.5f), Empty());
    EXPECT_NEAR(chase.neon.rects[0].arcs[0].start, 0.7f, 1e-5f);
    EXPECT_NEAR(chase.neon.rects[0].arcs[0].length, 0.3f, 1e-5f);

    // Exactly a lap apart is one full loop, as equal positions are
    const Config lap = Applied(At(MakeArcWipe(3.0f, 1.25f, 0.25f, 0.5f, EasingFunction::Linear), 1.5f), Empty());
    EXPECT_NEAR(lap.neon.rects[0].arcs[0].start, 0.5f, 1e-5f);
    EXPECT_NEAR(lap.neon.rects[0].arcs[0].length, 0.5f, 1e-5f);
}

TEST(RecipesTest, ACurveRecipeDrivesItsOneField)
{
    // Arrange / Act / Assert: each curve recipe writes its field
    Config c = Applied(At(MakeBloomStrengthCurve(K(0.33f)), 0.1f), Empty());
    EXPECT_EQ(c.neon.rects[0].bloomStrength, 0.33f);
    c = Applied(At(MakeHueRotationRateCurve(K(-0.4f)), 0.1f), Empty());
    EXPECT_EQ(c.neon.rects[0].hueRotationRate, -0.4f);
    c = Applied(At(MakeGlowRadiusCurve(K(17.0f), 2.0f), 0.1f), Empty());
    EXPECT_EQ(c.neon.rects[0].glowRadius, 17.0f);
    EXPECT_EQ(MakeGlowRadiusCurve(K(17.0f), 2.0f)->GetPlaybackMode(), PlaybackMode::ONE_SHOT);
    EXPECT_EQ(MakeIntensityCurve(K(1.0f))->GetPlaybackMode(), PlaybackMode::LOOP);
}

TEST(RecipesTest, RestoreOfAScalarRecipePutsTheCapturedValueBack)
{
    // Arrange
    Config base = Empty();
    base.neon.rects[0].intensity = 0.8f;
    auto a = MakeIntensityPulse();
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(base);
    At(a, 0.3f);
    a->Stop();

    // Act: a config whose intensity has moved on
    Config later = Empty();
    later.neon.rects[0].intensity = 0.1f;
    a->Apply(later);

    // Assert
    EXPECT_EQ(later.neon.rects[0].intensity, 0.8f);
}

TEST(RecipesTest, ClearBindingsAlsoDropsTheDurationRebuildThatAddressedThem)
{
    // Arrange: a pulse stripped of its binding and given one of the host's own
    auto a = MakeIntensityPulse(1.0f, 0.4f, 1.0f);
    a->ClearBindings();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, K(9.0f)));

    // Act: a retime must not rebuild "binding 0" into a sine
    a->SetDuration(2.0f);
    const Config c = Applied(At(a, 0.1f), Empty());

    // Assert
    EXPECT_EQ(c.neon.rects[0].glowRadius, 9.0f);
    EXPECT_EQ(c.neon.rects[0].intensity, 1.0f);
}

TEST(RecipesTest, ADurationRebuildMayDropItselfWhileItRuns)
{
    // Arrange: a hook whose captures are read after it has cleared the bindings, and
    // itself with them. The token dies with the hook.
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, K(1.0f)));
    auto token = std::make_shared<int>(7);
    const std::weak_ptr<int> alive = token;
    bool heldAfterClear = false;
    a->SetDurationRebuild([token, alive, &heldAfterClear](FieldBoundAnimation &self, float)
                          {
                              const std::weak_ptr<int> watch = alive;
                              bool &held = heldAfterClear;
                              self.ClearBindings();
                              held = !watch.expired();
                          });
    token.reset();

    // Act
    a->SetDuration(3.0f);

    // Assert
    EXPECT_TRUE(heldAfterClear) << "the hook was destroyed while it ran";
    EXPECT_TRUE(alive.expired()) << "the cleared hook is still held";
    EXPECT_TRUE(a->GetBindings().empty());
}

TEST(AlternatingSignTest, TakesTheHalfPeriodCountInDoubleNotInFloat)
{
    // Arrange: 2^24 + 1 seconds is not a float; with a 1 s half period its count is
    // odd in double (16777217) and even in float (16777216)
    AlternatingSign flip(0.5f, 1.0f);

    // Act / Assert
    EXPECT_EQ(flip.Evaluate(16777217.0), -0.5f);
    EXPECT_EQ(flip.Evaluate(16777216.0), 0.5f);
}

TEST(RecipesTest, SetDurationRetimesEveryDurationDependentRecipe)
{
    // HueRotationReverse 8 s -> 4 s: the sign flips every 2 s now; at 3 s that is the
    // second half, negative (still the first half, +0.5, if the half period were 4 s)
    auto hue = MakeHueRotationReverse(0.5f, 8.0f);
    hue->SetDuration(4.0f);
    EXPECT_EQ(Applied(At(hue, 3.0f), Empty()).neon.rects[0].hueRotationRate, -0.5f);

    // Strobe 0.25 s -> 1 s: at 0.6 s the phase is 0.6, on (the 0.25 s one would be at 0.4, off)
    auto strobe = MakeIntensityStrobe(0.25f, 0.0f, 1.0f);
    strobe->SetDuration(1.0f);
    EXPECT_EQ(Applied(At(strobe, 0.6f), Empty()).neon.rects[0].intensity, 1.0f);

    // GlowRadiusBreath 2 s -> 4 s, 4 .. 12: at 1 s a quarter cycle, the peak 12 (8 at the old period)
    auto breath = MakeGlowRadiusBreath(2.0f, 4.0f, 12.0f);
    breath->SetDuration(4.0f);
    EXPECT_NEAR(Applied(At(breath, 1.0f), Empty()).neon.rects[0].glowRadius, 12.0f, 1e-4f);

    // SegmentBounce 4 s -> 8 s: a triangle at a quarter cycle is 0.5 (1.0 at the old period)
    auto bounce = MakeSegmentBounce(4.0f, 0.2f, 3.5f);
    bounce->SetDuration(8.0f);
    EXPECT_NEAR(Applied(At(bounce, 2.0f), Empty()).neon.rects[0].segmentBoosts[0].position, 0.5f, 1e-5f);

    // OutlineCollapse 2 s -> 4 s, linear: a quarter of the way is 0.75 (0.5 at the old length)
    auto collapse = MakeOutlineCollapse(2.0f, EasingFunction::Linear);
    collapse->SetDuration(4.0f);
    EXPECT_NEAR(Applied(At(collapse, 1.0f), Empty()).neon.rects[0].arcs[0].length, 0.75f, 1e-5f);

    // OutlineTracer 2 s -> 4 s, linear to 1: a quarter of the way is 0.25 (0.5 before)
    auto tracer = MakeOutlineTracer(2.0f, EasingFunction::Linear, 1.0f);
    tracer->SetDuration(4.0f);
    EXPECT_NEAR(Applied(At(tracer, 1.0f), Empty()).neon.rects[0].arcs[0].length, 0.25f, 1e-5f);
}

// The arc recipes drive the arc of the id they are given (default 1) and
// append a new arc under it when the rect has none by that id.
TEST(RecipesTest, ArcRecipesDriveTheArcOfTheGivenId)
{
    // Arrange: arcs with ids 1 and 2
    Config base = Empty();
    base.neon.rects[0].arcs.clear();
    for (int i = 0; i < 2; ++i)
    {
        LightIds::Add(base.neon.rects[0].arcs, Arc(), MAX_ARCS);
        base.neon.rects[0].arcs.back().length = 0.0f;
    }

    // Act
    const Config c = Applied(At(MakeOutlineTracer(1.0f, EasingFunction::Linear, 0.8f, 2), 0.5f), base);

    // Assert: only arc id 2 moved
    EXPECT_EQ(c.neon.rects[0].arcs[0].length, 0.0f);
    EXPECT_NEAR(c.neon.rects[0].arcs[1].length, 0.4f, 1e-5f);

    // A missing id gets a new arc under it; id 0 drives nothing.
    const Config grown = Applied(At(MakeArcWipe(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear, 9), 0.5f), base);
    ASSERT_EQ(grown.neon.rects[0].arcs.size(), 3u);
    EXPECT_EQ(grown.neon.rects[0].arcs[2].id, 9u);
    EXPECT_TRUE(Applied(At(MakeOutlineCollapse(1.0f, EasingFunction::Linear, 0), 0.5f), base) == base);
}

TEST(RecipeDurationTest, SetDurationZeroOnALoopingRecipeIsRefusedAndKeepsTheOldValue)
{
    // Arrange
    auto pulse = MakeIntensityPulse(2.0f);
    pulse->Play();
    pulse->Update(0.4f);
    const Config before = Applied(pulse, Empty());

    // Act
    const bool accepted = pulse->SetDuration(0.0f);
    const Config after = Applied(pulse, Empty());

    // Assert
    EXPECT_FALSE(accepted);
    EXPECT_EQ(pulse->GetDuration(), 2.0f);
    EXPECT_TRUE(std::isfinite(after.neon.rects[0].intensity));
    EXPECT_EQ(after.neon.rects[0].intensity, before.neon.rects[0].intensity);
}

TEST(RecipeDurationTest, ARecipeRefusesANonFiniteOrNegativeDurationAndAcceptsAPositiveOne)
{
    auto pulse = MakeIntensityPulse(2.0f);
    EXPECT_FALSE(pulse->SetDuration(-1.0f));
    EXPECT_FALSE(pulse->SetDuration(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(pulse->SetDuration(std::numeric_limits<float>::infinity()));
    EXPECT_EQ(pulse->GetDuration(), 2.0f);
    EXPECT_TRUE(pulse->SetDuration(4.0f));
    EXPECT_EQ(pulse->GetDuration(), 4.0f);
}

TEST(RecipeDurationTest, EveryRebuildHookRecipeRefusesZero)
{
    // Every recipe that installs a rebuild hook divides by (or measures against) its duration.
    const AnimationPtr recipes[] = {MakeIntensityStrobe(2.0f), MakeIntensityFadeIn(1.0f, 2.0f), MakeGlowRadiusBreath(2.0f),
                                    MakeBloomPulse(2.0f), MakeHueRotationReverse(0.1f, 2.0f), MakeHueRotationEaseReverse(0.1f, 2.0f),
                                    MakeSegmentTravel(2.0f), MakeOutlineTracer(2.0f)};
    for (const AnimationPtr &recipe : recipes)
    {
        EXPECT_FALSE(recipe->SetDuration(0.0f));
    }
}

TEST(RecipeDurationTest, AFieldBoundAnimationWithoutAHookAcceptsZero)
{
    auto animation = std::make_shared<FieldBoundAnimation>();
    animation->Bind(FieldId::NEON_RECT_INTENSITY, K(1.0f));
    EXPECT_TRUE(animation->SetDuration(3.0f));
    EXPECT_TRUE(animation->SetDuration(0.0f));
    EXPECT_EQ(animation->GetDuration(), 0.0f);
}

TEST(RecipeDurationTest, AnOverrideBindingWhoseModulatorIsNaNWritesNothing)
{
    // Arrange
    auto animation = std::make_shared<FieldBoundAnimation>();
    animation->Bind(FieldId::NEON_RECT_INTENSITY, K(std::numeric_limits<float>::quiet_NaN()));
    Config base = Empty();
    base.neon.rects[0].intensity = 1.75f;

    // Act
    const Config c = Applied(At(animation, 0.1f), base);

    // Assert
    EXPECT_EQ(c.neon.rects[0].intensity, 1.75f);
}

TEST(AlternatingSignTest, AHalfPeriodOfZeroOrLessHoldsTheFirstValue)
{
    EXPECT_EQ(AlternatingSign(0.5f, 0.0f).Evaluate(3.0), 0.5f);
    EXPECT_EQ(AlternatingSign(0.5f, -2.0f).Evaluate(3.0), 0.5f);
}

TEST(AlternatingSignTest, AnEnormousTimeIsFiniteAndOneOfTheTwoValues)
{
    // 1e300 / 1 s is far past INT_MAX half periods: an int cast would be undefined there.
    const float value = AlternatingSign(0.5f, 1.0f).Evaluate(1e300);
    EXPECT_TRUE(value == 0.5f || value == -0.5f);
}

TEST(AlternatingSignTest, TheParityMatchesTheIntegerRuleOnEveryTimeTheOldCodeHandled)
{
    // Half period 0.25 s: the step n = floor(t / 0.25) flips on every odd n, negative t included.
    AlternatingSign flip(2.0f, 0.25f);
    for (int n = -9; n <= 9; ++n)
    {
        const double t = (n + 0.5) * 0.25;
        EXPECT_EQ(flip.Evaluate(t), (n & 1) ? -2.0f : 2.0f) << "n=" << n;
    }
}

TEST(AnimationUpdateTest, ANonFiniteOrNegativeDeltaLeavesTheElapsedTimeUnchanged)
{
    // Arrange
    auto a = std::make_shared<FieldBoundAnimation>();
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(1.0f));
    a->Play();
    a->Update(0.5f);

    // Act
    a->Update(std::numeric_limits<float>::quiet_NaN());
    a->Update(-3.0f);
    a->Update(std::numeric_limits<float>::infinity());

    // Assert
    EXPECT_DOUBLE_EQ(a->GetElapsed(), 0.5);
}

TEST(RecipeDurationTest, ARecipeBuiltWithANonPositiveOrNonFiniteDurationTakesItsDefault)
{
    // Arrange: each recipe with each bad duration, against the same recipe built with its default.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const float bad : {0.0f, -2.0f, nan, std::numeric_limits<float>::infinity()})
    {
        const struct
        {
            AnimationPtr made;
            float expected;
        } cases[] = {{MakeIntensityPulse(bad), 1.0f},          {MakeIntensityStrobe(bad), 0.25f},
                     {MakeIntensityFadeIn(1.0f, bad), 0.4f},    {MakeIntensityFadeOut(1.0f, bad), 0.4f},
                     {MakeGlowRadiusBreath(bad), 2.0f},         {MakeBloomPulse(bad), 1.5f},
                     {MakeHueRotationReverse(0.5f, bad), 8.0f}, {MakeHueRotationEaseReverse(0.5f, bad), 6.0f},
                     {MakeSegmentTravel(bad), 3.0f},            {MakeSegmentBounce(bad), 4.0f},
                     {MakeOutlineTracer(bad), 2.0f},            {MakeOutlineCollapse(bad), 2.0f},
                     {MakeArcWipe(bad), 2.0f}};

        // Act / Assert
        for (const auto &c : cases)
        {
            EXPECT_EQ(c.made->GetDuration(), c.expected) << "duration " << bad;
        }
    }
}

TEST(RecipeDurationTest, AnIntensityPulseBuiltWithZeroWritesAFiniteIntensity)
{
    // Arrange: unguarded, the oscillator's frequency would be 1 / 0.
    auto pulse = MakeIntensityPulse(0.0f);
    pulse->Play();
    pulse->Update(0.3f);

    // Act
    const Config c = Applied(pulse, Empty());

    // Assert
    EXPECT_TRUE(std::isfinite(c.neon.rects[0].intensity));
    EXPECT_EQ(c.neon.rects[0].intensity, Applied(At(MakeIntensityPulse(), 0.3f), Empty()).neon.rects[0].intensity);
}
