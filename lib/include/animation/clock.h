#ifndef _EDGE_LIGHTING_CLOCK_H_
#define _EDGE_LIGHTING_CLOCK_H_

#include "util/log-util.h"

#include <cmath>

namespace EdgeLighting
{
    /// @brief A frame delta every consumer can add: @p deltaTime when it is finite
    ///        and not negative, else 0 (logged once per process at WARN).
    /// @details A NaN would make the clock NaN for good (`+=` never recovers), a
    ///          negative step runs animations backwards (an arc wipe's length goes
    ///          negative). Both come only from a host's bad arithmetic, so the frame
    ///          simply does not advance. The effect applies it once at entry and
    ///          every public `Update` of the animation layer applies it again, so a
    ///          host driving them directly is covered too.
    inline float SanitizeFrameDelta(float deltaTime)
    {
        if (std::isfinite(deltaTime) && deltaTime >= 0.0f)
        {
            return deltaTime;
        }
        static bool sLogged = false;
        if (!sLogged)
        {
            sLogged = true;
            LOG_W("frame delta %f is not a finite, non-negative step: treated as 0 (logged once)", static_cast<double>(deltaTime));
        }
        return 0.0f;
    }

    /// @brief Play/pause time accumulator, owned by
    ///        @ref EdgeLightingEffect "EdgeLightingEffect": a
    ///        paused clock's @ref Update returns 0, so every animation freezes in
    ///        lockstep.
    ///
    /// @ref GetTime is a double: a float accumulator lost the 60 fps step after
    /// half a day and froze past 2^19 s (~6.07 days). No shader is handed it: each
    /// renderer reduces it on the CPU, in double, to a bounded phase driven by a
    /// rate in the config - a @ref PhaseAccumulator.
    class Clock
    {
    public:
        Clock() = default;

        /// @brief Start accumulating time.
        /// @note The clock starts playing by default.
        void Play() { mIsPlaying = true; }

        /// @brief Freeze time at the current value.
        void Pause() { mIsPlaying = false; }

        /// @brief Pause and reset accumulated time to 0.
        void Stop()
        {
            mIsPlaying = false;
            mTime = 0.0;
        }

        /// @brief Reset accumulated time to 0 without changing play state.
        void Reset() { mTime = 0.0; }

        /// @brief Advance the clock by @p deltaTime.
        /// @param deltaTime Frame delta in seconds; a non-finite or negative one
        ///                  advances nothing.
        /// @return How far the clock advanced this call - @p deltaTime while
        ///         playing, 0 while paused. Lets callers drive animations in
        ///         lockstep with the clock's play state.
        float Update(float deltaTime)
        {
            if (!mIsPlaying)
            {
                return 0.0f;
            }
            const float step = SanitizeFrameDelta(deltaTime);
            mTime += static_cast<double>(step);
            return step;
        }

        /// @brief Jump to an explicit time value.
        /// @param time New clock time in seconds (useful for scrubbing/testing).
        /// @return false, keeping the old time and logging, for a @p time that is not
        ///         finite: no later @ref Update would bring the clock back.
        bool SetTime(double time)
        {
            if (!std::isfinite(time))
            {
                LOG_E("Clock::SetTime: %f is refused (it must be finite); time kept at %f", time, mTime);
                return false;
            }
            mTime = time;
            return true;
        }

        /// @brief Current accumulated time in seconds.
        double GetTime() const { return mTime; }

        /// @brief Whether the clock is currently accumulating time.
        bool IsPlaying() const { return mIsPlaying; }

    private:
        double mTime = 0.0;
        bool mIsPlaying = true;
    };

    /// @brief @p value wrapped into [0, @p period), in double.
    ///
    /// The floor form rather than @c std::fmod so a negative @p value (a
    /// negative rate) wraps to the same non-negative range. A @p value just
    /// under a multiple of @p period can round to exactly @p period, which is
    /// returned as 0.
    /// @param period Must be positive.
    inline double WrapPeriod(double value, double period)
    {
        const double wrapped = value - period * std::floor(value / period);
        if (wrapped >= period || wrapped < 0.0)
        {
            return 0.0;
        }
        return wrapped;
    }

    /// @brief How far into its current cycle a CONSTANT rate of
    /// @p cyclesPerSecond is at @p time: the fractional part of
    /// `time * cyclesPerSecond`, computed in double and only then narrowed, in
    /// [0, 1).
    ///
    /// Bounded, so it keeps a float's full precision at any uptime, and 0
    /// exactly at a rate of 0 or a time of 0. Right only while the rate holds:
    /// a renderer whose rate is a config field, which a host or an animation
    /// may change, takes its phase from a @ref PhaseAccumulator instead - which
    /// returns exactly this until the rate first changes.
    inline float GetCyclePhase(double time, double cyclesPerSecond)
    {
        const float phase = static_cast<float>(WrapPeriod(time * cyclesPerSecond, 1.0));
        // Narrowing a value just under 1 can round up to 1.0f.
        return (phase >= 1.0f) ? 0.0f : phase;
    }

    /// @brief A phase driven by a rate that may change while it runs: the rate
    ///        integrated over the clock's time, wrapped into a period.
    ///
    /// `rate * time` is that integral only while the rate holds; under a moving
    /// rate it races by `time * d(rate)/dt` (the HueRotationEaseReverse preset
    /// moved the hue 0.44 turn a frame a minute in). So the phase is advanced
    /// from an anchor at the current rate, and a new rate re-anchors with the
    /// phase the old one reached. Until the rate first changes the result is
    /// `rate * time` wrapped, bit for bit @ref GetCyclePhase / @ref WrapPeriod.
    /// A renderer advances it in its Update every frame (so a rate moved while
    /// hidden is integrated) and reads it again in its draw. A paused clock holds
    /// the phase; a clock set back runs it back. A non-finite rate counts as 0; a
    /// non-finite time returns the last phase and changes nothing.
    class PhaseAccumulator
    {
    public:
        /// The phase at @p time, in [0, @p period), for @p rate units per
        /// second. @p period must be positive and the same on every call.
        double Advance(double time, double rate, double period)
        {
            rate = std::isfinite(rate) ? rate : 0.0;
            if (!std::isfinite(time))
            {
                return mLastPhase;
            }
            if (!mStarted)
            {
                mStarted = true;
                mRate = rate;
            }
            else if (rate != mRate)
            {
                mAnchorPhase = WrapPeriod(mAnchorPhase + (time - mAnchorTime) * mRate, period);
                mAnchorTime = time;
                mRate = rate;
            }
            const double phase = WrapPeriod(mAnchorPhase + (time - mAnchorTime) * mRate, period);
            if (!std::isfinite(phase))
            {
                // An overflowing product: start again from this time.
                mAnchorPhase = 0.0;
                mAnchorTime = time;
                mLastPhase = 0.0;
                return 0.0;
            }
            mLastPhase = phase;
            return phase;
        }

        /// @ref Advance over one cycle, narrowed: the [0, 1) phase of a rate
        /// in cycles per second, as @ref GetCyclePhase narrows it.
        float AdvanceCyclePhase(double time, double cyclesPerSecond)
        {
            const float phase = static_cast<float>(Advance(time, cyclesPerSecond, 1.0));
            // Narrowing a value just under 1 can round up to 1.0f.
            return (phase >= 1.0f) ? 0.0f : phase;
        }

    private:
        bool mStarted = false;     ///< A rate has been seen; until then there is nothing to re-anchor from.
        double mRate = 0.0;        ///< The rate the phase is advancing at since mAnchorTime.
        double mAnchorTime = 0.0;  ///< The clock time of the anchor.
        double mAnchorPhase = 0.0; ///< The phase at mAnchorTime, in [0, period).
        double mLastPhase = 0.0;   ///< The phase the last finite-time Advance returned; what a non-finite time returns.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CLOCK_H_
