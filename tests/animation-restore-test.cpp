// EndAction::RESTORE (I93): under an AnimationManager (a target rebuilt from the
// base every frame) a stopped RESTORE animation writes nothing, so the base and
// earlier animations show through; standalone (a persistent target) the stop is
// a one-time restore event. Expected values are worked out by hand. CPU only,
// no GL.

#include "animation/animation-group.h"
#include "animation/animation-manager.h"
#include "animation/animation-recipes.h"
#include "animation/animation.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "config/config.h"

#include <gtest/gtest.h>

#include <memory>

using namespace EdgeLighting;

namespace
{
    constexpr float BASE_INTENSITY = 1.0f;
    constexpr float ANIMATED_INTENSITY = 0.25f;
    constexpr float HOST_EDIT = 0.75f;
    constexpr float HELD_VALUE = 0.5f;

    ModulatorPtr K(float value)
    {
        return std::make_shared<Constant>(value);
    }

    float Intensity(const Config &c)
    {
        return c.neon.rects[0].intensity;
    }

    Config BaseConfig()
    {
        Config c;
        c.neon.rects[0].intensity = BASE_INTENSITY;
        return c;
    }

    // An intensity animation writing @p value, with the given end action. When
    // @p capture is set its baseline is taken from @p base before Play.
    std::shared_ptr<FieldBoundAnimation> IntensityAnim(float value, EndAction action, const Config &base,
                                                       bool capture = true)
    {
        auto a = std::make_shared<FieldBoundAnimation>(FieldId::NEON_RECT_INTENSITY, K(value));
        a->SetEndAction(action);
        if (capture)
        {
            a->CaptureBaseline(base);
        }
        return a;
    }

    // One frame the way EdgeLightingEffect builds it: a copy of the base, then the manager.
    Config Frame(AnimationManager &manager, const Config &base)
    {
        Config active = base;
        manager.Apply(active);
        return active;
    }

    void RunAndStop(Animation &a)
    {
        a.Play();
        a.Update(0.1f);
        a.Stop();
    }
} // namespace

// --- Under a manager ------------------------------------------------------

TEST(RestoreUnderManagerTest, ShowsAHostEditMadeAfterTheStopOnEveryFrame)
{
    // Arrange: captured at 1.0, ran (0.25), stopped; then the host edits the base to 0.75
    Config base = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, base);
    AnimationManager manager;
    manager.Attach(a);
    a->Play();
    manager.Update(0.1f);
    EXPECT_EQ(Intensity(Frame(manager, base)), ANIMATED_INTENSITY);
    a->Stop();
    base.neon.rects[0].intensity = HOST_EDIT;

    // Act + Assert: several consecutive frames show the edit
    for (int i = 0; i < 4; ++i)
    {
        manager.Update(0.016f);
        EXPECT_EQ(Intensity(Frame(manager, base)), HOST_EDIT) << "frame " << i;
    }
}

TEST(RestoreUnderManagerTest, StoppedArcWipeLeavesAnArcTheHostAddedAlone)
{
    // Arrange: the wipe grows one arc while it runs; after the stop the host adds one
    Config base = BaseConfig();
    base.neon.rects[0].arcs.clear();
    auto wipe = MakeArcWipe(1.0f);
    wipe->SetEndAction(EndAction::RESTORE);
    wipe->CaptureBaseline(base);
    AnimationManager manager;
    manager.Attach(wipe);
    wipe->Play();
    manager.Update(0.5f);
    EXPECT_EQ(Frame(manager, base).neon.rects[0].arcs.size(), 1u); // running: the requirement grew it
    wipe->Stop();
    Arc hostArc;
    hostArc.start = 0.3f;
    hostArc.length = 0.2f;
    base.neon.rects[0].arcs.push_back(hostArc);

    // Act
    const Config active = Frame(manager, base);

    // Assert: exactly the base - one arc, the host's values
    EXPECT_TRUE(active == base);
    ASSERT_EQ(active.neon.rects[0].arcs.size(), 1u);
    EXPECT_EQ(active.neon.rects[0].arcs[0].start, 0.3f);
    EXPECT_EQ(active.neon.rects[0].arcs[0].length, 0.2f);
}

TEST(RestoreUnderManagerTest, DoesNotClobberAnEarlierAnimationsHeldValue)
{
    // Arrange: A holds 0.5 at its end; B (later) was captured at 1.0 and is RESTORE, stopped
    Config base = BaseConfig();
    auto a = IntensityAnim(HELD_VALUE, EndAction::HOLD_END, base, false);
    auto b = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, base);
    AnimationManager manager;
    manager.Attach(a);
    manager.Attach(b);
    RunAndStop(*a);
    RunAndStop(*b);

    // Act
    const Config active = Frame(manager, base);

    // Assert: A's hold shows, not B's snapshot of 1.0
    EXPECT_EQ(Intensity(active), HELD_VALUE);
}

TEST(RestoreUnderManagerTest, HoldEndStillHoldsEveryFrame)
{
    // Arrange
    Config base = BaseConfig();
    auto a = IntensityAnim(HELD_VALUE, EndAction::HOLD_END, base, false);
    AnimationManager manager;
    manager.Attach(a);
    RunAndStop(*a);

    // Act + Assert
    EXPECT_EQ(Intensity(Frame(manager, base)), HELD_VALUE);
    EXPECT_EQ(Intensity(Frame(manager, base)), HELD_VALUE);
}

TEST(RestoreUnderManagerTest, GroupChildWritesNothingAfterTheStop)
{
    // Arrange: a group holding a RESTORE child, attached to a manager
    Config base = BaseConfig();
    auto group = std::make_shared<AnimationGroup>();
    group->Add(IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, base));
    AnimationManager manager;
    manager.Attach(group);
    group->Play();
    manager.Update(0.1f);
    EXPECT_EQ(Intensity(Frame(manager, base)), ANIMATED_INTENSITY);
    group->Stop();
    base.neon.rects[0].intensity = HOST_EDIT;

    // Act + Assert
    EXPECT_EQ(Intensity(Frame(manager, base)), HOST_EDIT);
    EXPECT_EQ(Intensity(Frame(manager, base)), HOST_EDIT);
}

TEST(RestoreUnderManagerTest, OneShotCompletionBehavesLikeStop)
{
    // Arrange: a one-shot of 1 s, run past its end
    Config base = BaseConfig();
    auto a = std::make_shared<FieldBoundAnimation>(1.0f, PlaybackMode::ONE_SHOT);
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(ANIMATED_INTENSITY));
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(base);
    AnimationManager manager;
    manager.Attach(a);
    a->Play();
    manager.Update(0.5f);
    EXPECT_EQ(Intensity(Frame(manager, base)), ANIMATED_INTENSITY);
    manager.Update(1.0f); // completes
    ASSERT_FALSE(a->IsPlaying());
    base.neon.rects[0].intensity = HOST_EDIT;

    // Act + Assert
    EXPECT_EQ(Intensity(Frame(manager, base)), HOST_EDIT);
}

// --- Standalone -----------------------------------------------------------

TEST(RestoreStandaloneTest, RestoresTheSnapshotOnceThenLeavesALaterEdit)
{
    // Arrange: persistent config at 1.0, captured; runs (0.25); stops
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    a->Play();
    a->Update(0.1f);
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), ANIMATED_INTENSITY);
    a->Stop();

    // Act: first stopped apply
    a->Apply(cfg);

    // Assert: snapshot written; then a host edit survives further applies
    EXPECT_EQ(Intensity(cfg), BASE_INTENSITY);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, PlayingAgainAndStoppingRestoresOnceMore)
{
    // Arrange: one full cycle, edit survives
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    RunAndStop(*a);
    a->Apply(cfg);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);
    ASSERT_EQ(Intensity(cfg), HOST_EDIT);

    // Act: second run, then stop
    a->Play();
    a->Update(0.1f);
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), ANIMATED_INTENSITY);
    a->Stop();
    a->Apply(cfg);

    // Assert: the snapshot (1.0, captured before the first run) is written again
    EXPECT_EQ(Intensity(cfg), BASE_INTENSITY);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, ResetThenApplyWritesNothing)
{
    // Arrange: stopped with its restore still pending
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    RunAndStop(*a);

    // Act: Reset (writes the modulator's t=0 value, clears mHasRun), host edits, apply
    a->Reset(cfg);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);

    // Assert: nothing is restored
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, NeverPlayedWritesNothing)
{
    // Arrange
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    cfg.neon.rects[0].intensity = HOST_EDIT;

    // Act
    a->Apply(cfg);

    // Assert
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, GroupChildRestoresOnce)
{
    // Arrange
    Config cfg = BaseConfig();
    auto group = std::make_shared<AnimationGroup>();
    group->Add(IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg));
    group->Play();
    group->Update(0.1f);
    group->Apply(cfg);
    ASSERT_EQ(Intensity(cfg), ANIMATED_INTENSITY);
    group->Stop();

    // Act + Assert
    group->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), BASE_INTENSITY);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    group->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, OneShotCompletionRestoresOnce)
{
    // Arrange
    Config cfg = BaseConfig();
    auto a = std::make_shared<FieldBoundAnimation>(1.0f, PlaybackMode::ONE_SHOT);
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(ANIMATED_INTENSITY));
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(cfg);
    a->Play();
    a->Update(0.5f);
    a->Apply(cfg);
    ASSERT_EQ(Intensity(cfg), ANIMATED_INTENSITY);
    a->Update(1.0f); // completes
    ASSERT_FALSE(a->IsPlaying());

    // Act + Assert
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), BASE_INTENSITY);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, HoldEndStillHoldsOnEveryApply)
{
    // Arrange
    Config cfg = BaseConfig();
    auto a = IntensityAnim(HELD_VALUE, EndAction::HOLD_END, cfg, false);
    RunAndStop(*a);

    // Act + Assert: HOLD_* is unchanged - it holds, so a host edit is overwritten
    a->Apply(cfg);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Apply(cfg);
    EXPECT_EQ(Intensity(cfg), HELD_VALUE);
}

TEST(RestoreStandaloneTest, StopFromPausedStillArmsTheRestore)
{
    // Arrange: Play, Pause, Stop
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    a->Play();
    a->Update(0.1f);
    a->Apply(cfg);
    ASSERT_EQ(Intensity(cfg), ANIMATED_INTENSITY);
    a->Pause();
    a->Stop();

    // Act
    a->Apply(cfg);

    // Assert
    EXPECT_EQ(Intensity(cfg), BASE_INTENSITY);
}

TEST(RestoreStandaloneTest, StopOnANeverPlayedAnimationWritesNothing)
{
    // Arrange: captured at 1.0, never played; the host edits, then Stop on the stopped animation
    Config cfg = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg);
    cfg.neon.rects[0].intensity = HOST_EDIT;
    a->Stop();

    // Act
    a->Apply(cfg);

    // Assert: a stop that stopped nothing is not a restore event
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

TEST(RestoreStandaloneTest, AGroupStoppedTwiceDoesNotRearmAChildThatAlreadyRestored)
{
    // Arrange: a run, a stop, the restore fires, the host edits
    Config cfg = BaseConfig();
    auto group = std::make_shared<AnimationGroup>();
    group->Add(IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, cfg));
    group->Play();
    group->Update(0.1f);
    group->Apply(cfg);
    group->Stop();
    group->Apply(cfg);
    ASSERT_EQ(Intensity(cfg), BASE_INTENSITY);
    cfg.neon.rects[0].intensity = HOST_EDIT;

    // Act: the second Stop reaches a child that is already stopped
    group->Stop();
    group->Apply(cfg);

    // Assert
    EXPECT_EQ(Intensity(cfg), HOST_EDIT);
}

// --- Mixed contexts -------------------------------------------------------

TEST(RestoreMixedContextTest, ManagerFramesDoNotConsumeAPendingStandaloneRestore)
{
    // Arrange: stopped RESTORE animation, applied under a manager for several frames
    Config base = BaseConfig();
    auto a = IntensityAnim(ANIMATED_INTENSITY, EndAction::RESTORE, base);
    AnimationManager manager;
    manager.Attach(a);
    RunAndStop(*a);
    for (int i = 0; i < 3; ++i)
    {
        EXPECT_EQ(Intensity(Frame(manager, base)), BASE_INTENSITY);
    }

    // Act: then once onto a persistent config that moved on
    Config persistent = BaseConfig();
    persistent.neon.rects[0].intensity = ANIMATED_INTENSITY;
    a->Apply(persistent);

    // Assert: the standalone apply still restores the snapshot
    EXPECT_EQ(Intensity(persistent), BASE_INTENSITY);
}

// --- Shape channels -------------------------------------------------------

TEST(RestoreShapeChannelTest, RestoresIntoTheShapeItCapturedEvenIfTheRectMovedToAnotherShape)
{
    // Arrange: rect 0 is on shape 1 (width 100); shape 2 holds 200. The binding
    // names "the target rect's shape" (item 0), captured while that was shape 1.
    Config cfg;
    cfg.shapes.resize(2);
    cfg.shapes[0].id = 1;
    cfg.shapes[0].geometry.width = 100.0f;
    cfg.shapes[1].id = 2;
    cfg.shapes[1].geometry.width = 200.0f;
    cfg.neon.rects[0].shapeId = 1;
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, K(5.0f)));
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(cfg);
    a->Play();
    a->Update(0.1f);
    a->Apply(cfg);
    ASSERT_EQ(cfg.shapes[0].geometry.width, 5.0f);

    // Act: the rect moves to shape 2, then the animation stops and restores
    cfg.neon.rects[0].shapeId = 2;
    a->Stop();
    a->Apply(cfg);

    // Assert: shape 1 got its own value back; shape 2 was not written
    EXPECT_EQ(cfg.shapes[0].geometry.width, 100.0f);
    EXPECT_EQ(cfg.shapes[1].geometry.width, 200.0f);
}
