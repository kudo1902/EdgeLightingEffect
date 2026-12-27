// Binding by FieldId and composition per channel: FieldBoundAnimation::Bind,
// AnimationManager's OVERRIDE / ADD / MULTIPLY. CPU only, no GL.

#include "animation/animation-group.h"
#include "animation/animation-manager.h"
#include "animation/animation.h"
#include "animation/channel-compose.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "config/config.h"

#include "util/light-ids.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>

using namespace EdgeLighting;

namespace
{
    ModulatorPtr K(float value)
    {
        return std::make_shared<Constant>(value);
    }

    FieldIndex At(int item, int stop = 0)
    {
        return FieldIndex{0, item, stop};
    }

    // A started animation: elapsed 0.1, Apply writes ApplyAt.
    template <typename A>
    std::shared_ptr<A> Started(std::shared_ptr<A> a)
    {
        a->Play();
        a->Update(0.1f);
        return a;
    }

    std::shared_ptr<FieldBoundAnimation> One(FieldId field, float value, ComposeMode mode = ComposeMode::OVERRIDE)
    {
        auto a = std::make_shared<FieldBoundAnimation>();
        EXPECT_TRUE(a->Bind(field, K(value), mode));
        return Started(a);
    }

    // A subclass-style writer: sets intensity directly, without a binding.
    class DirectIntensity : public Animation
    {
    public:
        explicit DirectIntensity(float value) : mValue(value) {}

    protected:
        void ApplyAt(Config &cfg, double, ChannelComposer *) const override
        {
            if (NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget()))
            {
                rect->intensity = mValue;
            }
        }

    private:
        float mValue;
    };

    Config Base()
    {
        Config c;
        c.neon.rects[0].intensity = 1.0f;
        return c;
    }

    float Frame(const std::vector<AnimationPtr> &order, const Config &base = Base())
    {
        AnimationManager manager;
        for (const AnimationPtr &a : order)
        {
            manager.Attach(a);
        }
        Config c = base;
        manager.Apply(c);
        return c.neon.rects[0].intensity;
    }

    bool SameBits(float a, float b)
    {
        return std::memcmp(&a, &b, sizeof(float)) == 0;
    }
} // namespace

TEST(AnimationComposeTest, OverrideLaterAttachedWins)
{
    // Arrange
    AnimationPtr a = One(FieldId::NEON_RECT_INTENSITY, 2.0f);
    AnimationPtr b = One(FieldId::NEON_RECT_INTENSITY, 3.0f);

    // Act / Assert
    EXPECT_EQ(Frame({a, b}), 3.0f);
    EXPECT_EQ(Frame({b, a}), 2.0f);
}

TEST(AnimationComposeTest, OverrideInterleavesWithADirectSubclassWriteInBothOrders)
{
    // Arrange
    AnimationPtr direct = Started(std::make_shared<DirectIntensity>(7.0f));
    AnimationPtr bound = One(FieldId::NEON_RECT_INTENSITY, 3.0f);

    // Act / Assert
    EXPECT_EQ(Frame({direct, bound}), 3.0f);
    EXPECT_EQ(Frame({bound, direct}), 7.0f);
}

TEST(AnimationComposeTest, AddAndMultiplyMath)
{
    // Arrange: base 1
    AnimationPtr add1 = One(FieldId::NEON_RECT_INTENSITY, 0.5f, ComposeMode::ADD);
    AnimationPtr add2 = One(FieldId::NEON_RECT_INTENSITY, 0.25f, ComposeMode::ADD);
    AnimationPtr mul1 = One(FieldId::NEON_RECT_INTENSITY, 2.0f, ComposeMode::MULTIPLY);
    AnimationPtr mul2 = One(FieldId::NEON_RECT_INTENSITY, 3.0f, ComposeMode::MULTIPLY);

    // Act / Assert
    EXPECT_EQ(Frame({add1, add2}), 1.75f);
    EXPECT_EQ(Frame({mul1, mul2}), 6.0f);
    EXPECT_EQ(Frame({add1, mul1}), 3.0f); // (1 + 0.5) * 2
}

TEST(AnimationComposeTest, AddAndMultiplyAreOrderIndependentDownToTheBit)
{
    // Arrange: terms whose float sum depends on the order they are added in
    const float terms[] = {1.0e8f, 1.0f, -1.0e8f, 0.1f};
    std::vector<AnimationPtr> adds;
    for (float t : terms)
    {
        adds.push_back(One(FieldId::NEON_RECT_INTENSITY, t, ComposeMode::ADD));
    }
    AnimationPtr mul = One(FieldId::NEON_RECT_INTENSITY, 1.1f, ComposeMode::MULTIPLY);
    adds.push_back(mul);
    std::vector<size_t> order(adds.size());
    std::iota(order.begin(), order.end(), 0);

    // Act
    const float reference = Frame(adds);
    bool allSame = true;
    do
    {
        std::vector<AnimationPtr> permuted;
        for (size_t i : order)
        {
            permuted.push_back(adds[i]);
        }
        allSame = allSame && SameBits(Frame(permuted), reference);
    } while (std::next_permutation(order.begin(), order.end()));

    // Assert
    EXPECT_TRUE(allSame);
}

TEST(AnimationComposeTest, MixedOverrideAddMultiplyIsAddAfterOverrideThenMultiply)
{
    // Arrange: the OVERRIDE is attached last and still comes before the ADD
    AnimationPtr add = One(FieldId::NEON_RECT_INTENSITY, 0.5f, ComposeMode::ADD);
    AnimationPtr mul = One(FieldId::NEON_RECT_INTENSITY, 2.0f, ComposeMode::MULTIPLY);
    AnimationPtr over = One(FieldId::NEON_RECT_INTENSITY, 4.0f);
    AnimationPtr direct = Started(std::make_shared<DirectIntensity>(5.0f));

    // Act / Assert: (4 + 0.5) * 2, whatever the attach order
    EXPECT_EQ(Frame({add, mul, over}), 9.0f);
    EXPECT_EQ(Frame({over, mul, add}), 9.0f);
    EXPECT_EQ(Frame({mul, over, add}), 9.0f);
    // a direct write is an OVERRIDE too: (5 + 0.5) * 2
    EXPECT_EQ(Frame({add, direct, mul}), 11.0f);
}

TEST(AnimationComposeTest, AnUnreachedChannelIsLeftAloneAndFramesDoNotAccumulate)
{
    // Arrange
    AnimationManager manager;
    manager.Attach(One(FieldId::NEON_RECT_INTENSITY, 0.5f, ComposeMode::ADD));

    // Act
    Config first = Base();
    Config second = Base();
    manager.Apply(first);
    manager.Apply(second);

    // Assert: the second frame is the first, not 2 * 0.5 on top of it
    EXPECT_EQ(first.neon.rects[0].intensity, 1.5f);
    EXPECT_EQ(second.neon.rects[0].intensity, 1.5f);
    EXPECT_EQ(first.neon.rects[0].glowRadius, Base().neon.rects[0].glowRadius);
}

TEST(AnimationComposeTest, AVectorComponentBindingWritesOnlyThatComponent)
{
    // Arrange
    Config base;
    base.spotlight.lamps.resize(2);
    base.spotlight.lamps[1].position = glm::vec2(10.0f, 20.0f);
    base.spotlight.lamps[1].tint = glm::vec3(0.1f, 0.2f, 0.3f);
    base.neon.rects[0].colorStops.resize(2);
    base.neon.rects[0].colorStops[1].color = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::SPOTLIGHT_LAMP_POSITION, At(1), 1, K(99.0f)));
    ASSERT_TRUE(a->Bind(FieldId::SPOTLIGHT_LAMP_TINT, At(1), 2, K(0.9f)));
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_STOP_COLOR, At(0, 1), 3, K(0.8f)));

    // Act
    Config c = base;
    Started(a)->Apply(c);

    // Assert
    EXPECT_EQ(c.spotlight.lamps[1].position, glm::vec2(10.0f, 99.0f));
    EXPECT_EQ(c.spotlight.lamps[1].tint, glm::vec3(0.1f, 0.2f, 0.9f));
    EXPECT_EQ(c.neon.rects[0].colorStops[1].color, glm::vec4(0.1f, 0.2f, 0.3f, 0.8f));
    EXPECT_EQ(c.spotlight.lamps[0], base.spotlight.lamps[0]);
}

TEST(AnimationComposeTest, TheNeonTargetPicksTheRectAndIndexRectIsIgnored)
{
    // Arrange
    Config base;
    base.neon.rects.resize(3);
    auto a = std::make_shared<FieldBoundAnimation>();
    FieldIndex ignoredRect{2, 0, 0};
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, ignoredRect, K(55.0f)));
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_INTENSITY, K(0.5f), ComposeMode::ADD));
    a->SetNeonTarget(1);

    // Act
    AnimationManager manager;
    manager.Attach(Started(a));
    Config c = base;
    manager.Apply(c);

    // Assert: rect 1 only, for the OVERRIDE and the collected ADD alike
    EXPECT_EQ(c.neon.rects[1].glowRadius, 55.0f);
    EXPECT_EQ(c.neon.rects[1].intensity, base.neon.rects[1].intensity + 0.5f);
    EXPECT_EQ(c.neon.rects[0], base.neon.rects[0]);
    EXPECT_EQ(c.neon.rects[2], base.neon.rects[2]);
}

TEST(AnimationComposeTest, ATargetPastTheGroupOrNegativeWritesNothing)
{
    // Arrange
    const Config base = Base();
    for (int target : {1, 7, -1})
    {
        auto a = std::make_shared<FieldBoundAnimation>();
        a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, K(55.0f));
        a->Bind(FieldId::NEON_RECT_INTENSITY, K(2.0f), ComposeMode::MULTIPLY);
        a->SetNeonTarget(target);

        // Act
        AnimationManager manager;
        manager.Attach(Started(a));
        Config c = base;
        manager.Apply(c);

        // Assert
        EXPECT_TRUE(c == base) << "target " << target;
    }
}

TEST(AnimationComposeTest, AGroupForwardsItsTargetToBoundChildren)
{
    // Arrange
    Config base;
    base.neon.rects.resize(2);
    auto group = std::make_shared<AnimationGroup>();
    auto child = std::make_shared<FieldBoundAnimation>();
    child->Bind(FieldId::NEON_RECT_GLOW_RADIUS, K(44.0f));
    group->Add(child);
    group->SetNeonTarget(1);
    group->Play();
    group->Update(0.1f);

    // Act
    Config c = base;
    group->Apply(c);

    // Assert
    EXPECT_EQ(c.neon.rects[1].glowRadius, 44.0f);
    EXPECT_EQ(c.neon.rects[0], base.neon.rects[0]);
}

TEST(AnimationComposeTest, RefusedBindsAreLoggedNothingAndNeverApplied)
{
    // Arrange
    FieldBoundAnimation a;

    // Act / Assert: not a float
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_NUM_SAMPLES, K(1.0f)));          // int
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_ENABLE, K(1.0f)));               // bool
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_OPAQUE_MODE, K(1.0f)));          // enum
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_ARC_ID, At(0), K(1.0f)));  // uint, read-only
    // a component the leaf does not have
    EXPECT_FALSE(a.Bind(FieldId::SPOTLIGHT_LAMP_POSITION, At(0), 2, K(1.0f))); // vec2
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 1, K(1.0f))); // float
    EXPECT_FALSE(a.Bind(FieldId::SPOTLIGHT_LAMP_TINT, At(0), -1, K(1.0f)));
    // a missing modulator, a bad mode, an unknown field
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_INTENSITY, nullptr));
    EXPECT_FALSE(a.Bind(FieldId::NEON_RECT_INTENSITY, K(1.0f), static_cast<ComposeMode>(9)));
    EXPECT_FALSE(a.Bind(static_cast<FieldId>(60000), K(1.0f)));
    EXPECT_EQ(a.GetBindingCount(), 0u);

    // Applying the empty animation changes nothing
    Config c = Base();
    const Config before = c;
    a.Play();
    a.Update(0.1f);
    a.Apply(c);
    EXPECT_TRUE(c == before);
}

TEST(AnimationComposeTest, ABindingToAMissingElementIsANoOpUntilTheElementAppears)
{
    // Arrange
    Config base = Base();
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_ARC_LENGTH, At(4), K(0.5f))); // arc id 4
    ASSERT_TRUE(a->Bind(FieldId::SPOTLIGHT_LAMP_ANGLE, At(2), K(33.0f), ComposeMode::ADD));
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_POSITION, At(0, 4), K(0.5f)));
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, At(99), K(9.0f))); // no such segment id
    Started(a);
    AnimationManager manager;
    manager.Attach(a);

    // Act: nothing there
    Config c = base;
    manager.Apply(c);

    // Assert
    EXPECT_TRUE(c == base);

    // Act: the arc appears
    base.neon.rects[0].arcs.resize(4);
    LightIds::AssignMissingIds(base.neon.rects[0].arcs); // ids 1..4
    Config d = base;
    manager.Apply(d);

    // Assert
    EXPECT_EQ(d.neon.rects[0].arcs[3].length, 0.5f);
}

TEST(AnimationComposeTest, ASegmentBindingIsAddressedByIdNotSlot)
{
    // Arrange
    Config base;
    NeonRectConfig &rect = base.neon.rects[0];
    rect.segmentBoosts.resize(2);
    LightIds::AssignMissingIds(rect.segmentBoosts);
    const uint32_t second = rect.segmentBoosts[1].id;
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, At(static_cast<int>(second)), K(6.0f)));
    Started(a);

    // Act: erase the first segment; the second moves to slot 0
    ASSERT_TRUE(LightIds::EraseById(rect.segmentBoosts, rect.segmentBoosts[0].id));
    Config c = base;
    a->Apply(c);

    // Assert
    ASSERT_EQ(c.neon.rects[0].segmentBoosts.size(), 1u);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[0].id, second);
    EXPECT_EQ(c.neon.rects[0].segmentBoosts[0].boost, 6.0f);
}

TEST(AnimationComposeTest, OutsideAManagerAddAndMultiplyApplyAtOnceInBindingOrder)
{
    // Arrange: base 1
    auto a = std::make_shared<FieldBoundAnimation>();
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(0.5f), ComposeMode::ADD);
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(2.0f), ComposeMode::MULTIPLY);
    Started(a);

    // Act
    Config c = Base();
    a->Apply(c);

    // Assert: (1 + 0.5) * 2, applied to the value found
    EXPECT_EQ(c.neon.rects[0].intensity, 3.0f);
}

TEST(AnimationComposeTest, RestoreUnderAManagerWritesNothingOnAnyChannel)
{
    // Arrange
    const Config base = Base();
    auto a = std::make_shared<FieldBoundAnimation>();
    a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, K(55.0f));
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(0.5f), ComposeMode::ADD);
    a->Bind(FieldId::NEON_RECT_BLOOM_STRENGTH, K(3.0f), ComposeMode::MULTIPLY);
    a->SetEndAction(EndAction::RESTORE);
    a->CaptureBaseline(base);
    AnimationManager manager;
    manager.Attach(a);
    a->Play();
    a->Update(0.1f);

    // Act: playing
    Config playing = base;
    manager.Apply(playing);

    // Assert
    EXPECT_EQ(playing.neon.rects[0].glowRadius, 55.0f);
    EXPECT_EQ(playing.neon.rects[0].intensity, base.neon.rects[0].intensity + 0.5f);
    EXPECT_EQ(playing.neon.rects[0].bloomStrength, base.neon.rects[0].bloomStrength * 3.0f);

    // Act: stopped, on a config that has since moved on (a host edit)
    a->Stop();
    Config later = base;
    later.neon.rects[0].intensity = 1.25f;
    later.neon.rects[0].glowRadius = 12.0f;
    manager.Apply(later);

    // Assert: under a manager RESTORE writes nothing: the OVERRIDE channel
    // shows the host's edit, and the ADD and MULTIPLY channels contribute nothing
    EXPECT_EQ(later.neon.rects[0].glowRadius, 12.0f);
    EXPECT_EQ(later.neon.rects[0].intensity, 1.25f);
    EXPECT_EQ(later.neon.rects[0].bloomStrength, base.neon.rects[0].bloomStrength);
}

TEST(AnimationComposeTest, HoldEndKeepsAnAddChannelContributing)
{
    // Arrange
    auto a = std::make_shared<FieldBoundAnimation>(1.0f, PlaybackMode::ONE_SHOT);
    a->Bind(FieldId::NEON_RECT_INTENSITY, K(0.5f), ComposeMode::ADD);
    a->SetEndAction(EndAction::HOLD_END);
    a->Play();
    a->Update(2.0f); // past the end: stopped
    ASSERT_EQ(a->GetState(), AnimationState::STOPPED);

    // Act
    const float held = Frame({a});

    // Assert
    EXPECT_EQ(held, 1.5f);
}

namespace
{
    // An animation that blends through a scratch Config of its own: it applies a
    // field-bound child to a copy of the config and publishes the scratch value
    // on another channel.
    class ScratchPreview : public Animation
    {
    public:
        explicit ScratchPreview(AnimationPtr child) : mChild(std::move(child)) {}

    protected:
        void ApplyAt(Config &cfg, double, ChannelComposer *) const override
        {
            Config scratch = cfg;
            // Its own Config, so its own (absent) composer: the child's terms apply
            // at once to the scratch copy and nothing is handed to the outer frame.
            mChild->Apply(scratch, nullptr);
            cfg.neon.rects[0].glowRadius = scratch.neon.rects[0].intensity;
        }

    private:
        AnimationPtr mChild;
    };

    // Resizes the arcs of rect 0 when applied: a later animation that removes an
    // element an earlier one collected a term for.
    class ShrinkArcs : public Animation
    {
    public:
        explicit ShrinkArcs(size_t count) : mCount(count) {}

    protected:
        void ApplyAt(Config &cfg, double, ChannelComposer *) const override
        {
            cfg.neon.rects[0].arcs.resize(mCount);
        }

    private:
        size_t mCount;
    };
} // namespace

TEST(AnimationComposeTest, AFieldBoundChildAppliedToAScratchConfigDoesNotLeakIntoTheOuterFrame)
{
    // Arrange: the child ADDs 0.5 to intensity (base 1), on a scratch copy
    AnimationPtr child = One(FieldId::NEON_RECT_INTENSITY, 0.5f, ComposeMode::ADD);
    AnimationPtr preview = Started(std::make_shared<ScratchPreview>(child));

    // Act
    AnimationManager manager;
    manager.Attach(preview);
    Config c = Base();
    manager.Apply(c);

    // Assert: the scratch copy got the term (it was applied to ITS config),
    // the outer config's intensity did not
    EXPECT_EQ(c.neon.rects[0].glowRadius, 1.5f);
    EXPECT_EQ(c.neon.rects[0].intensity, 1.0f);
}

TEST(AnimationComposeTest, ANonFiniteTermIsDroppedAndTheRestStillCompose)
{
    // Arrange
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    AnimationPtr bad = One(FieldId::NEON_RECT_INTENSITY, nan, ComposeMode::ADD);
    AnimationPtr worse = One(FieldId::NEON_RECT_INTENSITY, inf, ComposeMode::MULTIPLY);
    AnimationPtr good = One(FieldId::NEON_RECT_INTENSITY, 0.5f, ComposeMode::ADD);

    // Act / Assert: inside a manager and outside one
    EXPECT_EQ(Frame({bad, worse, good}), 1.5f);
    Config c = Base();
    bad->Apply(c);
    worse->Apply(c);
    EXPECT_EQ(c.neon.rects[0].intensity, 1.0f);
}

TEST(AnimationComposeTest, AddOnTwoComponentsOfOneColourComposesBoth)
{
    // Arrange: one stop's colour, components 0 and 1 (the key must tell them apart)
    Config base;
    base.neon.rects[0].colorStops.resize(1);
    base.neon.rects[0].colorStops[0].color = glm::vec4(0.1f, 0.2f, 0.3f, 0.4f);
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_STOP_COLOR, At(0, 0), 0, K(0.5f), ComposeMode::ADD));
    ASSERT_TRUE(a->Bind(FieldId::NEON_RECT_STOP_COLOR, At(0, 0), 1, K(0.25f), ComposeMode::ADD));
    AnimationManager manager;
    manager.Attach(Started(a));

    // Act
    Config c = base;
    manager.Apply(c);

    // Assert
    EXPECT_EQ(c.neon.rects[0].colorStops[0].color, glm::vec4(0.6f, 0.45f, 0.3f, 0.4f));
}

TEST(AnimationComposeTest, ASumOrProductThatOverflowsLeavesTheChannelsValue)
{
    // Arrange: every term is finite, the sum / product is not
    const FieldDescriptor *d = FindField(FieldId::NEON_RECT_INTENSITY);
    ASSERT_NE(d, nullptr);
    const ChannelKey key = MakeChannelKey(*d, FieldIndex(), 0, 0);
    const float big = std::numeric_limits<float>::max();

    // Act
    ChannelComposer sumComposer;
    sumComposer.Accumulate(key, ComposeMode::ADD, big);
    sumComposer.Accumulate(key, ComposeMode::ADD, big);
    Config summed = Base();
    sumComposer.Resolve(summed);

    ChannelComposer productComposer;
    productComposer.Accumulate(key, ComposeMode::MULTIPLY, big);
    productComposer.Accumulate(key, ComposeMode::MULTIPLY, big);
    Config multiplied = Base();
    productComposer.Resolve(multiplied);

    // Assert
    EXPECT_EQ(summed.neon.rects[0].intensity, 1.0f);
    EXPECT_EQ(multiplied.neon.rects[0].intensity, 1.0f);
}

TEST(AnimationComposeTest, ResolveForgetsItsTermsSoTheNextFrameStartsEmpty)
{
    // Arrange
    ChannelComposer composer;
    const FieldDescriptor *d = FindField(FieldId::NEON_RECT_INTENSITY);
    ASSERT_NE(d, nullptr);
    const ChannelKey key = MakeChannelKey(*d, FieldIndex(), 0, 0);
    composer.Accumulate(key, ComposeMode::ADD, 0.5f);
    ASSERT_EQ(composer.GetChannelCount(), 1u);

    // Act
    Config first = Base();
    composer.Resolve(first);
    Config second = Base();
    composer.Resolve(second);

    // Assert: the term was spent once; a second resolve writes nothing
    EXPECT_EQ(composer.GetChannelCount(), 0u);
    EXPECT_EQ(first.neon.rects[0].intensity, 1.5f);
    EXPECT_EQ(second.neon.rects[0].intensity, 1.0f);

    // And Clear drops terms that were never resolved
    composer.Accumulate(key, ComposeMode::MULTIPLY, 2.0f);
    composer.Clear();
    EXPECT_EQ(composer.GetChannelCount(), 0u);
}

TEST(AnimationComposeTest, ATermWhoseElementVanishedBeforeTheResolveWritesNothing)
{
    // Arrange: arc 2 collects an ADD, then a later animation shortens the arcs to 2
    Config base = Base();
    base.neon.rects[0].arcs.resize(3);
    auto add = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(add->Bind(FieldId::NEON_RECT_ARC_LENGTH, At(2), K(0.25f), ComposeMode::ADD));
    AnimationManager manager;
    manager.Attach(Started(add));
    manager.Attach(Started(std::make_shared<ShrinkArcs>(2)));

    // Act
    Config c = base;
    manager.Apply(c);

    // Assert: no crash, no write, the shrink stands
    ASSERT_EQ(c.neon.rects[0].arcs.size(), 2u);
    EXPECT_EQ(c.neon.rects[0].arcs[0], base.neon.rects[0].arcs[0]);
    EXPECT_EQ(c.neon.rects[0].arcs[1], base.neon.rects[0].arcs[1]);
}

TEST(AnimationComposeTest, AShapeBindingByTargetAndByIdShareOneChannel)
{
    // Arrange: rect 1 is drawn on shape id 2. A binding with item 0 means "the
    // shape the target rect references"; another names id 2 outright. They are
    // the same channel, so two ADD terms compose rather than one overwriting
    // the other.
    Config base;
    base.shapes.resize(2);
    base.shapes[0].id = 1;
    base.shapes[1].id = 2;
    base.shapes[1].geometry.width = 100.0f;
    base.neon.rects.resize(2);
    base.neon.rects[1].shapeId = 2;
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, K(10.0f), ComposeMode::ADD));
    ASSERT_TRUE(a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 2, 0}, K(5.0f), ComposeMode::ADD));
    a->SetNeonTarget(1);

    // Act
    AnimationManager manager;
    manager.Attach(Started(a));
    Config c = base;
    manager.Apply(c);

    // Assert
    EXPECT_FLOAT_EQ(c.shapes[1].geometry.width, 115.0f);
    EXPECT_EQ(c.shapes[0], base.shapes[0]);
}

TEST(AnimationComposeTest, AShapeBindingWithItemZeroFollowsTheTargetRectsShape)
{
    // Arrange
    Config base;
    base.shapes.resize(2);
    base.shapes[0].id = 1;
    base.shapes[1].id = 2;
    base.neon.rects.resize(2);
    base.neon.rects[1].shapeId = 2;

    // Rect 0 is on the first shape and rect 1 on the second.
    for (int target : {0, 1})
    {
        SCOPED_TRACE(target);
        auto a = std::make_shared<FieldBoundAnimation>();
        ASSERT_TRUE(a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, K(77.0f)));
        a->SetNeonTarget(target);
        AnimationManager manager;
        manager.Attach(Started(a));

        // Act
        Config c = base;
        manager.Apply(c);

        // Assert
        const size_t followed = static_cast<size_t>(target);
        EXPECT_FLOAT_EQ(c.shapes[followed].geometry.width, 77.0f);
        EXPECT_EQ(c.shapes[1 - followed], base.shapes[1 - followed]);
    }
}

TEST(AnimationComposeTest, AShapeBindingFollowingNoRectWritesNothing)
{
    // Arrange: item 0 follows the target rect's shape; the target is past the group
    Config base;
    base.shapes[0].geometry.width = 100.0f;
    auto a = std::make_shared<FieldBoundAnimation>();
    ASSERT_TRUE(a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, K(9.0f)));
    a->SetNeonTarget(4);
    AnimationManager manager;
    manager.Attach(Started(a));

    // Act
    Config c = base;
    manager.Apply(c);
    Config empty = base;
    empty.neon.rects.clear();
    a->SetNeonTarget(0);
    manager.Apply(empty);

    // Assert
    EXPECT_TRUE(c == base);
    EXPECT_TRUE(empty.shapes == base.shapes);
}

TEST(AnimationComposeTest, ANegativeShapeIdIsRefusedAtBind)
{
    // Arrange
    FieldBoundAnimation a;

    // Act / Assert
    EXPECT_FALSE(a.Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, -1, 0}, K(1.0f)));
    EXPECT_TRUE(a.Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, K(1.0f)));
}
