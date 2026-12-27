// Animations address arcs and segments by their stable id: two animations on
// different ids never clobber each other, and a binding, a requirement, an
// ADD / MULTIPLY term or a RESTORE follows its light across a reorder, an erase
// and a re-append instead of landing on whatever sits at the old slot. Expected
// values are worked out by hand. CPU only, no GL.

#include "animation/animation-manager.h"
#include "animation/animation-recipes.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "config/config.h"
#include "util/light-ids.h"

#include <gtest/gtest.h>

#include <memory>
#include <utility>

using namespace EdgeLighting;

namespace
{
    ModulatorPtr K(float value)
    {
        return std::make_shared<Constant>(value);
    }

    FieldIndex Light(uint32_t id, int stop = 0)
    {
        FieldIndex index;
        index.item = static_cast<int>(id);
        index.stop = stop;
        return index;
    }

    // Segments with ids 1..n, boost 1 each, positions 0.
    Config WithSegments(int n)
    {
        Config c;
        c.neon.rects[0].arcs.clear();
        c.neon.rects[0].segmentBoosts.clear();
        for (int i = 0; i < n; ++i)
        {
            SegmentBoost s;
            s.boost = 1.0f;
            LightIds::Add(c.neon.rects[0].segmentBoosts, s, MAX_SEGMENT_BOOSTS);
        }
        return c;
    }

    const SegmentBoost *SegmentById(const Config &c, uint32_t id)
    {
        const auto &v = c.neon.rects[0].segmentBoosts;
        const int i = LightIds::FindIndex(v, id);
        return i < 0 ? nullptr : &v[i];
    }

    // The segment-position animation of the light @p id, driven to @p value.
    std::shared_ptr<FieldBoundAnimation> Drive(uint32_t id, float value, ComposeMode mode = ComposeMode::OVERRIDE)
    {
        auto a = std::make_shared<FieldBoundAnimation>();
        EXPECT_TRUE(a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, Light(id), K(value), mode));
        a->Play();
        a->Update(0.1f);
        return a;
    }

    Config Frame(AnimationManager &manager, const Config &base)
    {
        Config c = base;
        manager.Apply(c);
        return c;
    }
} // namespace

TEST(AnimationLightIdsTest, TwoAnimationsOnTwoIdsNeverClobberEachOtherAcrossReorderEraseAndReappend)
{
    // Arrange: segments 1, 2, 3; animation A drives id 1 to 0.25, B drives id 2 to 0.75
    Config base = WithSegments(3);
    AnimationManager manager;
    manager.Attach(Drive(1, 0.25f));
    manager.Attach(Drive(2, 0.75f));

    // Act / Assert: as built
    Config c = Frame(manager, base);
    EXPECT_EQ(SegmentById(c, 1)->position, 0.25f);
    EXPECT_EQ(SegmentById(c, 2)->position, 0.75f);
    EXPECT_EQ(SegmentById(c, 3)->position, 0.0f);

    // Reorder: 2 first
    std::swap(base.neon.rects[0].segmentBoosts[0], base.neon.rects[0].segmentBoosts[1]);
    c = Frame(manager, base);
    EXPECT_EQ(SegmentById(c, 1)->position, 0.25f);
    EXPECT_EQ(SegmentById(c, 2)->position, 0.75f);
    EXPECT_EQ(SegmentById(c, 3)->position, 0.0f);

    // Erase id 2: A is still on 1, B writes nothing, 3 is untouched
    ASSERT_TRUE(LightIds::EraseById(base.neon.rects[0].segmentBoosts, 2));
    c = Frame(manager, base);
    ASSERT_EQ(c.neon.rects[0].segmentBoosts.size(), 2u);
    EXPECT_EQ(SegmentById(c, 1)->position, 0.25f);
    EXPECT_EQ(SegmentById(c, 3)->position, 0.0f);

    // Re-append: the next id is 4 (highest + 1), so B's id 2 stays unmatched
    // and the new light is nobody's
    const uint32_t added = LightIds::Add(base.neon.rects[0].segmentBoosts, SegmentBoost(), MAX_SEGMENT_BOOSTS);
    c = Frame(manager, base);
    EXPECT_EQ(added, 4u);
    EXPECT_EQ(SegmentById(c, added)->position, 0.0f);
    EXPECT_EQ(SegmentById(c, 1)->position, 0.25f);
}

TEST(AnimationLightIdsTest, AddAndMultiplyTermsFollowTheLightAcrossAReorder)
{
    // Arrange: id 2 has position 0.5 beneath; ADD 0.25 and MULTIPLY 2 on id 2
    Config base = WithSegments(2);
    base.neon.rects[0].segmentBoosts[1].position = 0.5f;
    AnimationManager manager;
    auto add = Drive(2, 0.25f, ComposeMode::ADD);
    auto mul = Drive(2, 2.0f, ComposeMode::MULTIPLY);
    manager.Attach(add);
    manager.Attach(mul);

    // Act: before and after a reorder
    const Config before = Frame(manager, base);
    std::swap(base.neon.rects[0].segmentBoosts[0], base.neon.rects[0].segmentBoosts[1]);
    const Config after = Frame(manager, base);

    // Assert: (0.5 + 0.25) * 2 = 1.5 on id 2 both times; id 1 untouched
    EXPECT_FLOAT_EQ(SegmentById(before, 2)->position, 1.5f);
    EXPECT_FLOAT_EQ(SegmentById(after, 2)->position, 1.5f);
    EXPECT_EQ(SegmentById(after, 1)->position, 0.0f);
}

TEST(AnimationLightIdsTest, ComposedTermsOnTwoLightsStayApart)
{
    // Arrange: ADD 1 on id 1 and ADD 5 on id 2, reordered
    Config base = WithSegments(2);
    std::swap(base.neon.rects[0].segmentBoosts[0], base.neon.rects[0].segmentBoosts[1]);
    AnimationManager manager;
    manager.Attach(Drive(1, 1.0f, ComposeMode::ADD));
    manager.Attach(Drive(2, 5.0f, ComposeMode::ADD));

    // Act
    const Config c = Frame(manager, base);

    // Assert: each term landed on its own light, not on the slot's occupant
    EXPECT_FLOAT_EQ(SegmentById(c, 1)->position, 1.0f);
    EXPECT_FLOAT_EQ(SegmentById(c, 2)->position, 5.0f);
}

TEST(AnimationLightIdsTest, StopsOfALightAreAddressedThroughItsId)
{
    // Arrange: segment 2 has a stop; the animation drives that stop's position
    Config base = WithSegments(2);
    ColorStop stop;
    base.neon.rects[0].segmentBoosts[1].colorStops.push_back(stop);
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_POSITION, Light(2, 0), K(0.6f)));
    a->Play();
    a->Update(0.1f);
    AnimationManager manager;
    manager.Attach(a);

    // Act: reorder so id 2 sits in slot 0
    std::swap(base.neon.rects[0].segmentBoosts[0], base.neon.rects[0].segmentBoosts[1]);
    const Config c = Frame(manager, base);

    // Assert
    EXPECT_FLOAT_EQ(SegmentById(c, 2)->colorStops[0].position, 0.6f);
}

TEST(AnimationLightIdsTest, RequireLightAppendsOnceAndSurvivesAReorder)
{
    // Arrange: a recipe on id 2 over one segment (id 1)
    Config base = WithSegments(1);
    AnimationManager manager;
    auto travel = MakeSegmentTravel(3.0f, 0.15f, 4.0f, 2);
    travel->Play();
    travel->Update(1.0f);
    manager.Attach(travel);

    // Act: two frames; between them the added light moves to slot 0 and loses its position
    const Config first = Frame(manager, base);
    Config reordered = first;
    std::swap(reordered.neon.rects[0].segmentBoosts[0], reordered.neon.rects[0].segmentBoosts[1]);
    reordered.neon.rects[0].segmentBoosts[0].position = 0.9f;
    const Config again = Frame(manager, reordered);

    // Assert: exactly one light was added, with id 2, and it is driven
    ASSERT_EQ(first.neon.rects[0].segmentBoosts.size(), 2u);
    EXPECT_EQ(again.neon.rects[0].segmentBoosts.size(), 2u);
    EXPECT_NEAR(SegmentById(first, 2)->position, 1.0f / 3.0f, 1e-5f);
    EXPECT_EQ(SegmentById(first, 1)->position, 0.0f);
    EXPECT_EQ(again.neon.rects[0].segmentBoosts[0].id, 2u);
    EXPECT_NEAR(SegmentById(again, 2)->position, 1.0f / 3.0f, 1e-5f);
    EXPECT_EQ(SegmentById(again, 1)->position, 0.0f);
}

TEST(AnimationLightIdsTest, StandaloneRestoreWritesTheCapturedCollectionOnce)
{
    // Arrange: a one-shot on id 2 that grows the light; captured over one segment
    Config base = WithSegments(1);
    auto a = MakeSegmentTravel(1.0f, 0.2f, 3.0f, 2);
    a->SetEndAction(EndAction::RESTORE);
    a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
    a->CaptureBaseline(base);
    a->Play();
    a->Update(0.5f);
    Config playing = base;
    a->Apply(playing);
    ASSERT_EQ(playing.neon.rects[0].segmentBoosts.size(), 2u);

    // Act: run out the clock on the persistent target
    a->Update(1.0f);
    a->Apply(playing);

    // Assert: the vector is what was captured
    EXPECT_EQ(playing.neon.rects[0].segmentBoosts, base.neon.rects[0].segmentBoosts);
}

TEST(AnimationLightIdsTest, RestoreUnderAManagerWritesNothingAfterTheStop)
{
    // Arrange: the same recipe under a manager, stopped
    Config base = WithSegments(1);
    auto a = MakeSegmentTravel(1.0f, 0.2f, 3.0f, 2);
    a->SetEndAction(EndAction::RESTORE);
    a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
    a->CaptureBaseline(base);
    AnimationManager manager;
    manager.Attach(a);
    a->Play();
    manager.Update(0.5f);
    ASSERT_EQ(Frame(manager, base).neon.rects[0].segmentBoosts.size(), 2u);
    a->Stop();

    // Act
    const Config c = Frame(manager, base);

    // Assert: the base, untouched
    EXPECT_EQ(c.neon.rects[0].segmentBoosts, base.neon.rects[0].segmentBoosts);
}

TEST(AnimationLightIdsTest, ABindingToAMissingIdWritesNothingUntilTheLightAppears)
{
    // Arrange: id 7 is not there
    Config base = WithSegments(2);
    AnimationManager manager;
    manager.Attach(Drive(7, 0.9f));

    // Act / Assert: nothing written
    EXPECT_EQ(Frame(manager, base), base);

    // The light with that id appears (carrying id 7 from elsewhere)
    base.neon.rects[0].segmentBoosts[1].id = 7;
    EXPECT_EQ(SegmentById(Frame(manager, base), 7)->position, 0.9f);
}

TEST(AnimationLightIdsTest, ArcStopsAreAddressedThroughTheArcIdAfterAReorder)
{
    // Arrange: two arcs (ids 1, 2); arc 2 has a stop; bind that stop's position by arc id
    Config base;
    base.neon.rects[0].arcs.clear();
    for (int i = 0; i < 2; ++i)
    {
        LightIds::Add(base.neon.rects[0].arcs, Arc(), MAX_ARCS);
    }
    base.neon.rects[0].arcs[1].colorStops.push_back(ColorStop());
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_ARC_STOP_POSITION, Light(2, 0), K(0.7f)));
    a->Play();
    a->Update(0.1f);
    AnimationManager manager;
    manager.Attach(a);

    // Act: reorder so arc 2 sits in slot 0
    std::swap(base.neon.rects[0].arcs[0], base.neon.rects[0].arcs[1]);
    const Config c = Frame(manager, base);

    // Assert
    const auto &arcs = c.neon.rects[0].arcs;
    EXPECT_FLOAT_EQ(arcs[LightIds::FindIndex(arcs, 2)].colorStops[0].position, 0.7f);
}

TEST(AnimationLightIdsTest, StopRequirementOfALightGrowsThatLightsStopsAndRestoresThem)
{
    // Arrange: arcs 1, 2 with arc 2 in slot 0; a requirement of 2 stops under arc id 2
    Config base;
    base.neon.rects[0].arcs.clear();
    for (int i = 0; i < 2; ++i)
    {
        LightIds::Add(base.neon.rects[0].arcs, Arc(), MAX_ARCS);
    }
    std::swap(base.neon.rects[0].arcs[0], base.neon.rects[0].arcs[1]);
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->RequireElements(FieldCollection::ARC_STOPS, Light(2), 2));
    a->SetDuration(1.0f);
    a->SetEndAction(EndAction::RESTORE);
    a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
    a->CaptureBaseline(base);
    a->Play();
    a->Update(0.1f);

    // Act: grown while playing
    Config playing = base;
    a->Apply(playing);

    // Assert: arc id 2 (slot 0) got the stops, arc id 1 none
    EXPECT_EQ(playing.neon.rects[0].arcs[0].colorStops.size(), 2u);
    EXPECT_TRUE(playing.neon.rects[0].arcs[1].colorStops.empty());

    // Act: stopped, standalone: restored once
    a->Update(5.0f);
    a->Apply(playing);

    // Assert
    EXPECT_EQ(playing.neon.rects[0].arcs, base.neon.rects[0].arcs);
}

namespace
{
    // Two rects whose light lists differ, so a restore that lands on the wrong
    // rect is visible: rect 0 one arc / one segment, rect 1 two of each.
    Config TwoRects()
    {
        Config c;
        c.neon.rects.resize(2);
        for (int r = 0; r < 2; ++r)
        {
            NeonRectConfig &rect = c.neon.rects[r];
            rect.arcs.clear();
            rect.segmentBoosts.clear();
            for (int i = 0; i < r + 1; ++i)
            {
                Arc arc;
                arc.length = 0.1f * float(r + 1);
                LightIds::Add(rect.arcs, arc, MAX_ARCS);
                SegmentBoost seg;
                seg.boost = float(r + 1);
                LightIds::Add(rect.segmentBoosts, seg, MAX_SEGMENT_BOOSTS);
            }
        }
        return c;
    }
}

// The snapshot of a required collection is taken from, and restored to, the
// animation's neon target: a restore that went to rect 0 would overwrite it
// with rect 1's lists.
TEST(AnimationLightIdsTest, StandaloneRestoreOfRequiredCollectionsGoesToTheNeonTarget)
{
    // Arrange: grow arcs, segments and an arc's stops on rect 1
    Config base = TwoRects();
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->RequireLight(FieldCollection::ARCS, 7));
    ASSERT_TRUE(a->RequireLight(FieldCollection::SEGMENTS, 7));
    ASSERT_TRUE(a->RequireElements(FieldCollection::ARC_STOPS, Light(1), 3));
    a->SetNeonTarget(1);
    a->SetDuration(1.0f);
    a->SetEndAction(EndAction::RESTORE);
    a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
    a->CaptureBaseline(base);
    a->Play();
    a->Update(0.1f);
    Config playing = base;
    a->Apply(playing);
    ASSERT_EQ(playing.neon.rects[1].arcs.size(), 3u);
    ASSERT_EQ(playing.neon.rects[1].segmentBoosts.size(), 3u);
    ASSERT_EQ(playing.neon.rects[1].arcs[0].colorStops.size(), 3u);
    EXPECT_EQ(playing.neon.rects[0], base.neon.rects[0]);

    // Act: run out the clock on the persistent target
    a->Update(5.0f);
    a->Apply(playing);

    // Assert: rect 1 is what was captured, rect 0 was never touched
    EXPECT_EQ(playing.neon.rects[1], base.neon.rects[1]);
    EXPECT_EQ(playing.neon.rects[0], base.neon.rects[0]);
}

// An arc and a segment may carry the same id number: their ADD terms are keyed
// by field (which names its collection) as well, so they compose independently.
TEST(AnimationLightIdsTest, AddTermsOnAnArcAndASegmentOfTheSameIdDoNotCollide)
{
    // Arrange: arc id 2 and segment id 2 both exist
    Config base = TwoRects();
    ASSERT_EQ(base.neon.rects[1].arcs[1].id, 2u);
    ASSERT_EQ(base.neon.rects[1].segmentBoosts[1].id, 2u);
    auto arcAdd = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(arcAdd->Bind(FieldId::NEON_RECT_ARC_LENGTH, Light(2), K(0.5f), ComposeMode::ADD));
    auto segAdd = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(segAdd->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, Light(2), K(3.0f), ComposeMode::ADD));
    for (auto *a : {arcAdd.get(), segAdd.get()})
    {
        a->SetNeonTarget(1);
        a->Play();
        a->Update(0.1f);
    }
    AnimationManager manager;
    manager.Attach(arcAdd);
    manager.Attach(segAdd);

    // Act
    const Config c = Frame(manager, base);

    // Assert: each landed once on its own light
    EXPECT_FLOAT_EQ(c.neon.rects[1].arcs[1].length, base.neon.rects[1].arcs[1].length + 0.5f);
    EXPECT_FLOAT_EQ(c.neon.rects[1].segmentBoosts[1].boost, base.neon.rects[1].segmentBoosts[1].boost + 3.0f);
    EXPECT_FLOAT_EQ(c.neon.rects[1].arcs[0].length, base.neon.rects[1].arcs[0].length);
}
