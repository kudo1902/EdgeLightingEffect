// An AnimationGroup refuses its own speed, playback mode, end action and
// duration (they are its children's), forwards CaptureBaseline, and a ONE_SHOT
// of duration 0 completes on its first Update. CPU only, no GL.

#include "animation/animation-group.h"
#include "animation/animation.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "config/config.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <memory>

using namespace EdgeLighting;

namespace
{
    /// Writes nothing; records what the base class asks of it.
    class ProbeAnimation : public Animation
    {
    public:
        ProbeAnimation() = default;
        explicit ProbeAnimation(float duration) : Animation(duration) {}
        void CaptureBaseline(const Config &) override { ++captures; }
        int captures = 0;

    protected:
        void ApplyAt(Config &, double, ChannelComposer *) const override {}
    };
} // namespace

TEST(AnimationGroupSettingsTest, GroupRefusesItsOwnSettingsAndStaysUnchanged)
{
    AnimationGroup group;
    group.Add(std::make_shared<ProbeAnimation>());

    EXPECT_FALSE(group.SetSpeed(3.0f));
    EXPECT_FLOAT_EQ(group.GetSpeed(), 1.0f);

    EXPECT_FALSE(group.SetPlaybackMode(PlaybackMode::ONE_SHOT));
    // Derived from the (looping) child, and the member stays LOOP.
    EXPECT_EQ(group.GetPlaybackMode(), PlaybackMode::LOOP);

    EXPECT_FALSE(group.SetEndAction(EndAction::HOLD_END));
    EXPECT_EQ(group.GetEndAction(), EndAction::HOLD_CURRENT);

    EXPECT_FALSE(group.SetDuration(5.0f));
    EXPECT_FLOAT_EQ(group.GetDuration(), 0.0f);
}

TEST(AnimationGroupSettingsTest, PlainAnimationStillAcceptsThem)
{
    ProbeAnimation a;
    EXPECT_TRUE(a.SetSpeed(2.0f));
    EXPECT_FLOAT_EQ(a.GetSpeed(), 2.0f);
    EXPECT_TRUE(a.SetPlaybackMode(PlaybackMode::ONE_SHOT));
    EXPECT_EQ(a.GetPlaybackMode(), PlaybackMode::ONE_SHOT);
    EXPECT_TRUE(a.SetEndAction(EndAction::HOLD_START));
    EXPECT_EQ(a.GetEndAction(), EndAction::HOLD_START);
    EXPECT_TRUE(a.SetDuration(4.0f));
    EXPECT_FLOAT_EQ(a.GetDuration(), 4.0f);
}

TEST(AnimationGroupSettingsTest, CaptureBaselineReachesEveryChild)
{
    AnimationGroup group;
    auto a = std::make_shared<ProbeAnimation>();
    auto b = std::make_shared<ProbeAnimation>();
    group.Add(a);
    group.Add(b);
    Config cfg;
    group.CaptureBaseline(cfg);
    EXPECT_EQ(a->captures, 1);
    EXPECT_EQ(b->captures, 1);
}

TEST(AnimationGroupSettingsTest, ZeroLengthOneShotCompletesOnFirstUpdate)
{
    ProbeAnimation a(0.0f); // the float constructor makes a ONE_SHOT
    int completed = 0;
    a.OnComplete = [&completed]() { ++completed; };
    a.Play();
    ASSERT_TRUE(a.IsPlaying());
    a.Update(0.016f);
    EXPECT_TRUE(a.IsStopped());
    EXPECT_EQ(completed, 1);
    a.Update(0.016f);
    EXPECT_EQ(completed, 1);
}

TEST(AnimationGroupSettingsTest, ZeroLengthLoopKeepsPlaying)
{
    ProbeAnimation a;
    int completed = 0;
    a.OnComplete = [&completed]() { ++completed; };
    a.Play();
    a.Update(0.5f);
    a.Update(0.5f);
    EXPECT_TRUE(a.IsPlaying());
    EXPECT_EQ(completed, 0);
    EXPECT_NEAR(a.GetElapsed(), 1.0, 1e-9);
}

TEST(AnimationGroupSettingsTest, GroupOfZeroLengthChildrenIsNotCompletedByTheRule)
{
    AnimationGroup group;
    group.Add(std::make_shared<ProbeAnimation>());
    int completed = 0;
    group.OnComplete = [&completed]() { ++completed; };
    group.Play();
    group.Update(0.5f);
    EXPECT_TRUE(group.IsPlaying());
    EXPECT_EQ(completed, 0);
}

// An infinite speed would make the elapsed time NaN on the next Update, with no
// later speed bringing it back.
TEST(AnimationGroupSettingsTest, ANonFiniteSpeedIsRefusedAndChangesNothing)
{
    ProbeAnimation a(2.0f);
    ASSERT_TRUE(a.SetSpeed(2.0f));

    EXPECT_FALSE(a.SetSpeed(std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(a.SetSpeed(-std::numeric_limits<float>::infinity()));
    EXPECT_FALSE(a.SetSpeed(std::numeric_limits<float>::quiet_NaN()));

    EXPECT_FLOAT_EQ(a.GetSpeed(), 2.0f);
    a.Play();
    a.Update(0.25f);
    EXPECT_NEAR(a.GetElapsed(), 0.5, 1e-6);
}

// A NaN progress would leave a one-shot playing for good, and an infinite elapsed
// time would turn a looping one's into NaN.
TEST(AnimationGroupSettingsTest, ANonFinitePlaybackPositionIsRefusedAndChangesNothing)
{
    ProbeAnimation a(2.0f);
    a.Play();
    ASSERT_TRUE(a.SetElapsed(0.5));

    EXPECT_FALSE(a.SetElapsed(std::numeric_limits<double>::quiet_NaN()));
    EXPECT_FALSE(a.SetElapsed(std::numeric_limits<double>::infinity()));
    EXPECT_FALSE(a.SetElapsed(-std::numeric_limits<double>::infinity()));
    EXPECT_FALSE(a.SetProgress(std::numeric_limits<float>::quiet_NaN()));

    EXPECT_EQ(a.GetElapsed(), 0.5);
    a.Update(2.0f);
    EXPECT_TRUE(a.IsStopped()) << "the one-shot still completes";
}

TEST(AnimationGroupSettingsTest, AFinitePlaybackPositionOutOfRangeIsPulledIn)
{
    ProbeAnimation a(2.0f);

    EXPECT_TRUE(a.SetElapsed(-1.0));
    EXPECT_EQ(a.GetElapsed(), 0.0);
    EXPECT_TRUE(a.SetProgress(3.0f));
    EXPECT_FLOAT_EQ(a.GetProgress(), 1.0f);
    EXPECT_TRUE(a.SetProgress(-std::numeric_limits<float>::infinity())) << "clamped, like any value below 0";
    EXPECT_FLOAT_EQ(a.GetProgress(), 0.0f);
}

TEST(AnimationGroupSettingsTest, ProgressMeansNothingWithoutADuration)
{
    ProbeAnimation a;
    ASSERT_TRUE(a.SetElapsed(1.5));

    EXPECT_FALSE(a.SetProgress(0.5f));

    EXPECT_EQ(a.GetElapsed(), 1.5);
}

TEST(AnimationGroupSettingsTest, TheLargestSpeedKeepsElapsedFinite)
{
    ProbeAnimation a;
    ASSERT_TRUE(a.SetSpeed(std::numeric_limits<float>::max()));
    a.Play();
    a.Update(10.0f);
    a.Update(10.0f);
    EXPECT_TRUE(std::isfinite(a.GetElapsed()));
}

TEST(AnimationGroupSettingsTest, ResetWritesEachChildOnce)
{
    // Arrange: a term that adds up when it is applied twice, in a nested group too
    auto add = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(add->Bind(FieldId::NEON_RECT_INTENSITY, FieldIndex{}, 0, std::make_shared<Constant>(5.0f), ComposeMode::ADD));
    auto inner = std::make_shared<AnimationGroup>();
    ASSERT_TRUE(inner->Add(add));
    AnimationGroup group;
    ASSERT_TRUE(group.Add(inner));
    group.Play();
    group.Update(0.5f);
    Config config;
    config.neon.rects[0].intensity = 1.0f;

    // Act
    group.Reset(config);

    // Assert
    EXPECT_FLOAT_EQ(config.neon.rects[0].intensity, 6.0f);
    EXPECT_EQ(add->GetElapsed(), 0.0);
    EXPECT_EQ(group.GetElapsed(), 0.0);
}
