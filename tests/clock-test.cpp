#include "animation/clock.h"
#include "renderer/droplets/droplets-tuning.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace EdgeLighting;

namespace
{
    constexpr double TEN_DAYS = 10.0 * 24.0 * 3600.0;
    constexpr float FRAME_DT = 1.0f / 60.0f;
} // namespace

TEST(ClockTest, StartsPlayingAtTimeZero)
{
    // Arrange / Act
    Clock clock;

    // Assert
    EXPECT_TRUE(clock.IsPlaying());
    EXPECT_EQ(clock.GetTime(), 0.0);
}

TEST(ClockTest, UpdateAdvancesTimeAndReturnsTheDelta)
{
    // Arrange
    Clock clock;

    // Act
    const float advanced = clock.Update(0.25f);

    // Assert
    EXPECT_EQ(advanced, 0.25f);
    EXPECT_DOUBLE_EQ(clock.GetTime(), 0.25);
}

TEST(ClockTest, PausedClockReturnsZeroAndHoldsTime)
{
    // Arrange
    Clock clock;
    clock.Update(1.0f);
    clock.Pause();

    // Act
    const float advanced = clock.Update(5.0f);

    // Assert
    EXPECT_EQ(advanced, 0.0f);
    EXPECT_DOUBLE_EQ(clock.GetTime(), 1.0);
    EXPECT_FALSE(clock.IsPlaying());
}

TEST(ClockTest, PlayAfterPauseResumesFromHeldTime)
{
    // Arrange
    Clock clock;
    clock.Update(1.0f);
    clock.Pause();
    clock.Update(3.0f);

    // Act
    clock.Play();
    clock.Update(0.5f);

    // Assert
    EXPECT_DOUBLE_EQ(clock.GetTime(), 1.5);
}

TEST(ClockTest, StopPausesAndResetsTime)
{
    // Arrange
    Clock clock;
    clock.Update(2.0f);

    // Act
    clock.Stop();

    // Assert
    EXPECT_FALSE(clock.IsPlaying());
    EXPECT_EQ(clock.GetTime(), 0.0);
}

TEST(ClockTest, ResetZeroesTimeWithoutChangingPlayState)
{
    // Arrange
    Clock clock;
    clock.Update(2.0f);

    // Act
    clock.Reset();

    // Assert
    EXPECT_TRUE(clock.IsPlaying());
    EXPECT_EQ(clock.GetTime(), 0.0);
}

TEST(ClockTest, SetTimeRefusesANonFiniteTimeAndKeepsTheOldOne)
{
    // Arrange
    Clock clock;
    ASSERT_TRUE(clock.SetTime(3.0));

    // Act / Assert
    EXPECT_FALSE(clock.SetTime(std::numeric_limits<double>::quiet_NaN()));
    EXPECT_FALSE(clock.SetTime(std::numeric_limits<double>::infinity()));
    EXPECT_FALSE(clock.SetTime(-std::numeric_limits<double>::infinity()));
    EXPECT_EQ(clock.GetTime(), 3.0);
    EXPECT_TRUE(clock.SetTime(-1.0)) << "a negative time is finite, and allowed";
}

TEST(ClockTest, AdvancesByEveryFrameDeltaAtTenDaysIn)
{
    // Arrange: a float accumulator freezes or steps wrongly this far in.
    Clock clock;
    clock.SetTime(TEN_DAYS);
    const int frames = 600;

    // Act
    for (int i = 0; i < frames; ++i)
    {
        clock.Update(FRAME_DT);
    }

    // Assert: 10 s of 60 fps frames advanced by 10 s (to float-delta precision).
    EXPECT_NEAR(clock.GetTime() - TEN_DAYS, frames * static_cast<double>(FRAME_DT), 1e-6);
}

TEST(WrapPeriodTest, WrapsPositiveAndNegativeValuesIntoThePeriod)
{
    // Arrange / Act / Assert
    EXPECT_DOUBLE_EQ(WrapPeriod(5.25, 2.0), 1.25);
    EXPECT_DOUBLE_EQ(WrapPeriod(-0.25, 1.0), 0.75);
    EXPECT_EQ(WrapPeriod(3.0, 1.0), 0.0);
}

TEST(GetCyclePhaseTest, IsTheFractionalPartOfTimeTimesRate)
{
    // Arrange / Act / Assert
    EXPECT_FLOAT_EQ(GetCyclePhase(2.5, 1.0), 0.5f);
    EXPECT_FLOAT_EQ(GetCyclePhase(1.0, 0.25), 0.25f);
    EXPECT_EQ(GetCyclePhase(123.0, 0.0), 0.0f);
}

TEST(GetCyclePhaseTest, StaysInHalfOpenUnitRangeAtTenDays)
{
    // Arrange / Act
    const float phase = GetCyclePhase(TEN_DAYS + 0.3, 0.1);

    // Assert
    EXPECT_GE(phase, 0.0f);
    EXPECT_LT(phase, 1.0f);
}

TEST(PhaseAccumulatorTest, ConstantRateMatchesTheClosedForm)
{
    // Arrange
    PhaseAccumulator acc;
    const double rate = 0.37;

    // Act / Assert: the header promises bit-for-bit equality with the closed
    // form while the rate never changes, so EXPECT_EQ, not NEAR. It holds at every time, ten days included.
    for (double t : {0.0, 1.0, 17.3, 1000.7, TEN_DAYS + 0.016})
    {
        EXPECT_EQ(acc.AdvanceCyclePhase(t, rate), GetCyclePhase(t, rate)) << "t = " << t;
    }
}

TEST(PhaseAccumulatorTest, AskingTwiceAtOneTimeReturnsOnePhase)
{
    // Arrange
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.5, 1.0);

    // Act
    const double first = acc.Advance(3.3, 0.5, 1.0);
    const double second = acc.Advance(3.3, 0.5, 1.0);

    // Assert
    EXPECT_EQ(first, second);
}

TEST(PhaseAccumulatorTest, RateChangeReAnchorsWithoutAJump)
{
    // Arrange: 0.5 rev/s for 1 s reaches phase 0.5.
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.5, 1.0);
    const double before = acc.Advance(1.0, 0.5, 1.0);

    // Act: the rate changes at t = 1; the phase there must stay continuous.
    const double atChange = acc.Advance(1.0, 2.0, 1.0);
    const double later = acc.Advance(1.25, 2.0, 1.0);

    // Assert
    EXPECT_DOUBLE_EQ(before, 0.5);
    EXPECT_DOUBLE_EQ(atChange, 0.5);
    EXPECT_DOUBLE_EQ(later, 0.0); // 0.5 + 0.25 * 2 = 1.0, wrapped
}

TEST(PhaseAccumulatorTest, LateRateChangeDoesNotJumpByTimeTimesChange)
{
    // Arrange: ten days in, the rate moves from 0.1 to 0.2.
    PhaseAccumulator acc;
    acc.Advance(TEN_DAYS, 0.1, 1.0);
    const double before = acc.Advance(TEN_DAYS + 1.0, 0.1, 1.0);

    // Act
    const double after = acc.Advance(TEN_DAYS + 1.0, 0.2, 1.0);

    // Assert: `rate * time` would have jumped by time * 0.1; this does not.
    EXPECT_DOUBLE_EQ(after, before);
}

TEST(PhaseAccumulatorTest, RateZeroHoldsThePhaseWhereItStopped)
{
    // Arrange
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.25, 1.0);
    const double reached = acc.Advance(2.0, 0.25, 1.0); // 0.5

    // Act
    const double held = acc.Advance(10.0, 0.0, 1.0);
    const double stillHeld = acc.Advance(50.0, 0.0, 1.0);

    // Assert
    EXPECT_DOUBLE_EQ(reached, 0.5);
    EXPECT_DOUBLE_EQ(held, 0.5);
    EXPECT_DOUBLE_EQ(stillHeld, 0.5);
}

TEST(PhaseAccumulatorTest, NonFiniteRateCountsAsZero)
{
    // Arrange
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.25, 1.0);
    const double reached = acc.Advance(2.0, 0.25, 1.0);

    // Act
    const double nanRate = acc.Advance(2.0, std::nan(""), 1.0);
    const double later = acc.Advance(5.0, std::nan(""), 1.0);

    // Assert: 0.5 reached, and held for the 3 s the rate is not a number
    EXPECT_DOUBLE_EQ(reached, 0.5);
    EXPECT_DOUBLE_EQ(nanRate, reached);
    EXPECT_DOUBLE_EQ(later, reached);
}

TEST(PhaseAccumulatorTest, NonFiniteTimeLeavesThePhaseWhereItWas)
{
    // Arrange: a non-zero rate, so "unchanged" is not trivially 0.
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.1, 1.0);
    const double before = acc.Advance(2.0, 0.1, 1.0);
    ASSERT_DOUBLE_EQ(before, 0.2);

    // Act
    acc.Advance(std::nan(""), 0.1, 1.0);
    const double resumed = acc.Advance(2.0, 0.1, 1.0);

    // Assert: the state is untouched. (The value the NaN call itself returns
    // is the last phase handed out - see the next test.)
    EXPECT_DOUBLE_EQ(resumed, before);
}

// A NaN time returns the phase last handed out, not the anchor's.
TEST(PhaseAccumulatorTest, NonFiniteTimeReturnsTheLastPhase)
{
    // Arrange
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.1, 1.0);
    const double before = acc.Advance(2.0, 0.1, 1.0);

    // Act
    const double afterNan = acc.Advance(std::nan(""), 0.1, 1.0);

    // Assert
    EXPECT_DOUBLE_EQ(afterNan, before);
}

TEST(PhaseAccumulatorTest, NonFiniteTimeAfterAReanchorReturnsTheLastPhaseAndChangesNothing)
{
    // Arrange: the rate changes mid-run, so the anchor phase differs from the last phase.
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.1, 1.0);
    acc.Advance(2.0, 0.1, 1.0);
    const double last = acc.Advance(3.0, 0.2, 1.0);
    PhaseAccumulator reference;
    reference.Advance(0.0, 0.1, 1.0);
    reference.Advance(2.0, 0.1, 1.0);
    reference.Advance(3.0, 0.2, 1.0);

    // Act
    const double afterNan = acc.Advance(std::nan(""), 0.2, 1.0);

    // Assert
    EXPECT_DOUBLE_EQ(afterNan, last);
    EXPECT_DOUBLE_EQ(acc.Advance(4.0, 0.2, 1.0), reference.Advance(4.0, 0.2, 1.0));
}

TEST(PhaseAccumulatorTest, NonFiniteTimeOnAFreshAccumulatorReturnsZero)
{
    // Arrange
    PhaseAccumulator acc;

    // Act
    const double phase = acc.Advance(std::nan(""), 0.5, 1.0);

    // Assert
    EXPECT_DOUBLE_EQ(phase, 0.0);
}

TEST(PhaseAccumulatorTest, ClockSetBackRunsThePhaseBackAtTheCurrentRate)
{
    // Arrange
    Clock clock;
    PhaseAccumulator acc;
    clock.SetTime(0.0);
    acc.Advance(clock.GetTime(), 0.1, 1.0);
    clock.SetTime(5.0);
    ASSERT_DOUBLE_EQ(acc.Advance(clock.GetTime(), 0.1, 1.0), 0.5);

    // Act
    clock.SetTime(2.0);
    const double setBack = acc.Advance(clock.GetTime(), 0.1, 1.0);

    // Assert: rate * time from the (0, 0) anchor, so back to 0.2.
    EXPECT_DOUBLE_EQ(setBack, 0.2);
}

TEST(PhaseAccumulatorTest, ClockSetBackAfterAReAnchorRunsBackFromTheAnchor)
{
    // Arrange: rate 0.1 until t = 4 (phase 0.4), then 0.2.
    PhaseAccumulator acc;
    acc.Advance(0.0, 0.1, 1.0);
    acc.Advance(4.0, 0.1, 1.0);
    ASSERT_DOUBLE_EQ(acc.Advance(4.0, 0.2, 1.0), 0.4);

    // Act: the clock is set back one second before the anchor.
    const double setBack = acc.Advance(3.0, 0.2, 1.0);

    // Assert: 0.4 + (3 - 4) * 0.2
    EXPECT_NEAR(setBack, 0.2, 1e-12);
}

// The CPU half of `neon-scale-check clock`, so ctest holds it too: the phase a
// shader is handed, stepped frame by frame from a start past 2^19 s.
namespace
{
    // 85 * 10240 s, about 10.07 days: a whole number of cycles of every phase
    // the frame reads (hue at 0.5 /s, rays at 0.25 /s, droplet time at speed 1).
    constexpr double CLOCK_START_SECONDS = 870400.0;
    constexpr int CPU_FRAMES = 600;

    // The change of a [0, 1) phase between two frames, wrapped to [0, 1).
    double WrappedStep(float from, float to)
    {
        double step = static_cast<double>(to) - static_cast<double>(from);
        return step - std::floor(step);
    }
} // namespace

TEST(ClockPhaseTest, HuePhaseStepsByRateOverSixtiethEveryFrameAtTenDays)
{
    // Arrange
    const float rate = 0.5f;
    double time = CLOCK_START_SECONDS;
    float previous = GetCyclePhase(time, rate);
    double worst = 0.0;

    // Act
    for (int i = 0; i < CPU_FRAMES; ++i)
    {
        time += static_cast<double>(FRAME_DT);
        const float phase = GetCyclePhase(time, rate);
        worst = std::max(worst, std::fabs(WrappedStep(previous, phase) - static_cast<double>(rate * FRAME_DT)));
        previous = phase;
    }

    // Assert: a float phase accumulator drifts or freezes by this uptime.
    EXPECT_LT(worst, 1e-6);
}

TEST(ClockPhaseTest, PhasesAtTheStartTimeEqualThoseFromZeroAfterWholeCycles)
{
    // Arrange / Act / Assert: the start time is a whole number of cycles of
    // every time-reading layer's phase, so each matches its value from 0.
    EXPECT_EQ(GetCyclePhase(CLOCK_START_SECONDS, 0.5), GetCyclePhase(0.0, 0.5));  // hue
    EXPECT_EQ(GetCyclePhase(CLOCK_START_SECONDS, 0.25), GetCyclePhase(0.0, 0.25)); // flare rays
    PhaseAccumulator drops;
    EXPECT_NEAR(drops.Advance(CLOCK_START_SECONDS, DROPLET_TIME_SCALE, DROPLET_TIME_PERIOD), 0.0, 1e-6);
}

TEST(ClockPhaseTest, DropletTimeWrapsAtThePeriodAtEverySpeed)
{
    // Arrange: drop time is clock time * SCALE * speed wrapped into the
    // period, so one wrap of it is PERIOD / (SCALE * speed) clock seconds.
    for (double speed : {0.5, 1.0, 2.5})
    {
        PhaseAccumulator a;
        PhaseAccumulator b;
        const double rate = DROPLET_TIME_SCALE * speed;
        const double wrapSeconds = DROPLET_TIME_PERIOD / rate;
        for (double t : {0.0, 3.7, 100.0})
        {
            // Act
            const double before = a.Advance(t, rate, DROPLET_TIME_PERIOD);
            const double after = b.Advance(t + wrapSeconds, rate, DROPLET_TIME_PERIOD);

            // Assert: equal modulo the period (a value just under it equals one just over 0).
            const double d = std::fabs(before - after);
            EXPECT_LT(std::min(d, DROPLET_TIME_PERIOD - d), 1e-6) << "speed " << speed << " t " << t;
        }
    }
}

TEST(ClockPhaseTest, DropletTimeStaysInThePeriodAndMovesEveryFrame)
{
    // Arrange
    PhaseAccumulator drops;
    double time = CLOCK_START_SECONDS + 0.3;
    double previous = drops.Advance(time, DROPLET_TIME_SCALE, DROPLET_TIME_PERIOD);

    // Act / Assert
    for (int i = 0; i < CPU_FRAMES; ++i)
    {
        time += static_cast<double>(FRAME_DT);
        const double now = drops.Advance(time, DROPLET_TIME_SCALE, DROPLET_TIME_PERIOD);
        EXPECT_GE(now, 0.0);
        EXPECT_LT(now, DROPLET_TIME_PERIOD);
        EXPECT_NEAR(now - previous, DROPLET_TIME_SCALE * static_cast<double>(FRAME_DT), 1e-9);
        previous = now;
    }
}

TEST(ClockTest, ANonFiniteOrNegativeDeltaAdvancesNothingAndReturnsZero)
{
    // Arrange
    Clock clock;
    clock.Update(0.5f);

    // Act / Assert
    EXPECT_EQ(clock.Update(std::numeric_limits<float>::quiet_NaN()), 0.0f);
    EXPECT_EQ(clock.Update(std::numeric_limits<float>::infinity()), 0.0f);
    EXPECT_EQ(clock.Update(-std::numeric_limits<float>::infinity()), 0.0f);
    EXPECT_EQ(clock.Update(-0.1f), 0.0f);
    EXPECT_DOUBLE_EQ(clock.GetTime(), 0.5);
    // and the clock recovers: the next good step still advances it
    EXPECT_EQ(clock.Update(0.25f), 0.25f);
    EXPECT_DOUBLE_EQ(clock.GetTime(), 0.75);
}
