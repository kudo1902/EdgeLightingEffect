#ifndef _EDGE_LIGHTING_RECIPE_MODULATORS_H_
#define _EDGE_LIGHTING_RECIPE_MODULATORS_H_

#include "animation/easing-function.h"
#include "animation/modulator.h"

#include <algorithm>
#include <cmath>

namespace EdgeLighting
{
    /// @brief Two values that swap every half period: @c +base, then @c -base,
    ///        with an abrupt flip, forever.
    /// @details The step is taken from the half-period count
    ///          @c floor(time / halfPeriod), odd counts negative. It is NOT an
    ///          @ref Oscillator with a SQUARE waveform: that reduces time to a
    ///          cycle phase first, and a flip on the very boundary rounds the
    ///          other way. This is the shape @ref MakeHueRotationReverse needs
    ///          to stay bit-identical to the animation it replaced.
    class AlternatingSign : public Modulator
    {
    public:
        /// @param base       The magnitude of both values.
        /// @param halfPeriod Seconds between flips.
        AlternatingSign(float base, float halfPeriod) : mBase(base), mHalfPeriod(halfPeriod) {}

        float Evaluate(double time) const override
        {
            // A half period of 0 or less has no second half: the first value holds.
            if (!(mHalfPeriod > 0.0f))
            {
                return mBase;
            }
            // The parity of the half-period count, taken in double: an int cast of
            // floor(t / half) is undefined past INT_MAX (a long run, a tiny half).
            // fmod keeps the sign of its operand, so an odd count is +/-1.
            const double count = std::floor(time / static_cast<double>(mHalfPeriod));
            return std::fabs(std::fmod(count, 2.0)) == 1.0 ? -mBase : mBase;
        }

    private:
        float mBase;
        float mHalfPeriod;
    };

    /// @brief One output of the three-phase arc wipe (grow, chase, shrink).
    /// @details The wipe sets TWO channels of one arc, its start and its length,
    ///          from one timeline, so each is a modulator over the same phase
    ///          math: bind one @c START and one @c LENGTH built from the same
    ///          arguments. The math is the one @c ArcWipe used (see
    ///          @ref MakeArcWipe for the geometry): per-phase durations that keep
    ///          the head and the tail at one constant speed, an optional easing
    ///          of the whole timeline, a start wrapped into [0, 1).
    class ArcWipeProfile : public Modulator
    {
    public:
        typedef enum class Output
        {
            START,
            LENGTH
        } Output;

        /// @param output    Which channel this modulator is.
        /// @param duration  Total wipe time in seconds.
        /// @param startPos  Where the tail begins [0, 1).
        /// @param endPos    Where both ends meet at the end; <= startPos means
        ///                  "around through 0", so equal is a full loop.
        /// @param maxLength Arc length during the chase.
        /// @param curve     Easing applied to the whole timeline.
        ArcWipeProfile(Output output, float duration, float startPos, float endPos,
                       float maxLength, EasingFunction::Curve curve)
            : mOutput(output), mDuration(duration), mStartPos(startPos), mCurve(curve)
        {
            // Unwrap endPos forward so an endPos <= startPos means "loop around
            // through 0" - the wipe always advances forward, never reverses.
            float endUnwrapped = endPos;
            if (endUnwrapped <= startPos)
            {
                endUnwrapped += 1.0f;
            }
            mTotalDist = endUnwrapped - startPos;
            // Clamp to totalDist so a wipe from 0.1 to 0.2 with maxLength 0.5
            // does not overshoot endPos; with effMax == totalDist the chase
            // vanishes and the wipe is grow-then-shrink between the endpoints.
            mEffMaxLength = std::min(maxLength, mTotalDist);

            // Constant-speed timing at s = (totalDist + effMaxLength) / duration:
            //   t1 = t3 = effMaxLength / s ; t2 = duration - t1 - t3.
            if (duration > 0.0f)
            {
                float speed = (mTotalDist + mEffMaxLength) / duration;
                mT1 = (speed > 0.0f) ? (mEffMaxLength / speed) : 0.0f;
                mT3 = mT1;
                mT2 = duration - mT1 - mT3;
            }
            else
            {
                mT1 = mT2 = mT3 = 0.0f;
            }
        }

        float Evaluate(double time) const override
        {
            float arcStart = mStartPos;
            float arcLength = 0.0f;

            // The curve maps [0, 1] to [0, 1]; multiplying back by the duration
            // keeps t in seconds for the phase comparisons. A one-shot (or a LOOP
            // wrapped at the duration), so the time is bounded by it and a float
            // holds it exactly enough.
            float t = static_cast<float>(time);
            float dur = mDuration;
            if (mCurve && dur > 0.0f)
            {
                t = mCurve(t / dur) * dur;
            }

            if (t <= mT1)
            {
                // Phase 1: grow. Tail fixed at startPos, head advances.
                float p = mT1 > 0.0f ? (t / mT1) : 1.0f;
                arcStart = mStartPos;
                arcLength = p * mEffMaxLength;
            }
            else if (t <= mT1 + mT2)
            {
                // Phase 2: chase. Head and tail advance in lockstep, length
                // constant; ends when the HEAD reaches endPos.
                float p = mT2 > 0.0f ? ((t - mT1) / mT2) : 1.0f;
                arcStart = mStartPos + p * (mTotalDist - mEffMaxLength);
                arcLength = mEffMaxLength;
            }
            else
            {
                // Phase 3: shrink. Head parks at endPos; the tail travels its
                // final stretch as the length winds down to 0.
                float p = mT3 > 0.0f ? ((t - mT1 - mT2) / mT3) : 1.0f;
                arcLength = (1.0f - p) * mEffMaxLength;
                arcStart = mStartPos + mTotalDist - arcLength;
            }

            if (mOutput == Output::LENGTH)
            {
                return arcLength;
            }
            // The raw start must live in [0, 1); the shader's arcInside handles
            // the wrap at start + length.
            return arcStart - std::floor(arcStart);
        }

    private:
        Output mOutput;
        float mDuration;
        float mStartPos;
        EasingFunction::Curve mCurve;
        float mTotalDist = 0.0f;
        float mEffMaxLength = 0.0f;
        float mT1 = 0.0f;
        float mT2 = 0.0f;
        float mT3 = 0.0f;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_RECIPE_MODULATORS_H_
