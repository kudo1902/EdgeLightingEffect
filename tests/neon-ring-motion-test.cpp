// The colour ring's part in the fields' schedule: an opaque ring that changes moves
// only the two gathered hues, so the fields are kept; any other change drops them.
#include "renderer/neon/neon-rect-targets.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;
using namespace EdgeLighting::NeonDetail;

namespace
{
    const glm::ivec2 VIEWPORT(1280, 720);
    const float INTENSITY = 1.0f;

    /// A schedule whose field was baked and is being served, over @p motion's ring.
    LazyBake MakeServing(const RingMotion &motion)
    {
        LazyBake schedule;
        schedule.Decide(VIEWPORT, motion.fieldVersion, false, INTENSITY, false);
        EXPECT_TRUE(schedule.Decide(VIEWPORT, motion.fieldVersion, false, INTENSITY, false).bake);
        schedule.OnBaked(true, INTENSITY);
        return schedule;
    }
}

TEST(NeonRingMotionTest, TheFirstRingIsNotMotion)
{
    RingMotion motion;
    motion.Observe(1, true);
    EXPECT_FALSE(motion.moving);
}

TEST(NeonRingMotionTest, AnOpaqueChangeMovesForOneFrameOnly)
{
    RingMotion motion;
    motion.Observe(1, true);
    motion.Observe(2, true);
    EXPECT_TRUE(motion.moving);
    motion.Observe(2, true);
    EXPECT_FALSE(motion.moving);
}

TEST(NeonRingMotionTest, AChangeToOrWithinATranslucentRingIsNotMotion)
{
    RingMotion motion;
    motion.Observe(1, true);
    motion.Observe(2, false);
    EXPECT_FALSE(motion.moving);
    motion.Observe(3, false);
    EXPECT_FALSE(motion.moving);
}

TEST(NeonRingMotionTest, AFieldSurvivesAnOpaqueColourChange)
{
    RingMotion motion;
    motion.Observe(1, true);
    LazyBake schedule = MakeServing(motion);

    motion.Observe(2, true);
    const LazyBake::Decision decision = schedule.Decide(VIEWPORT, motion.fieldVersion, false, INTENSITY, false);

    EXPECT_TRUE(decision.use);
    EXPECT_FALSE(decision.bake);
    EXPECT_EQ(decision.gain, 1.0f);
}

TEST(NeonRingMotionTest, AFieldIsDroppedWheneverATranslucentRingIsInvolved)
{
    // opaque -> translucent, translucent -> translucent, translucent -> opaque
    const bool cases[][2] = {{true, false}, {false, false}, {false, true}};
    for (const auto &opaque : cases)
    {
        RingMotion motion;
        motion.Observe(1, opaque[0]);
        LazyBake schedule = MakeServing(motion);

        motion.Observe(2, opaque[1]);
        const LazyBake::Decision decision = schedule.Decide(VIEWPORT, motion.fieldVersion, false, INTENSITY, false);

        EXPECT_FALSE(decision.use) << opaque[0] << " -> " << opaque[1];
    }
}
