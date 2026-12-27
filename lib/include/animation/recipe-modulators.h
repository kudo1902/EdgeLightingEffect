#ifndef _EDGE_LIGHTING_RECIPE_MODULATORS_H_
#define _EDGE_LIGHTING_RECIPE_MODULATORS_H_

#include "animation/easing-function.h"
#include "animation/modulator.h"

#include <algorithm>
#include <cmath>

namespace EdgeLighting
{
    /// Two values that swap every half period: @c +base, then @c -base.
    /// Not an @ref Oscillator with a SQUARE waveform, which reduces time
    /// to a cycle phase first and rounds a flip on the boundary the other
    /// way. For @ref MakeHueRotationReverse.
    class AlternatingSign : public Modulator
    {
    public:
        /// @param halfPeriod Seconds between flips.
        AlternatingSign(float base, float halfPeriod) : mBase(base), mHalfPeriod(halfPeriod) {}

        float Evaluate(double time) const override
        {
            // A half period of 0 or less has no second half: the first value holds.
            if (!(mHalfPeriod > 0.0f))
            {
                return mBase;
            }
            // The half-period count's parity, in double: an int cast of it would
            // overflow on a long run. fmod keeps the sign, so an odd count is +/-1.
            const double count = std::floor(time / static_cast<double>(mHalfPeriod));
            return std::fabs(std::fmod(count, 2.0)) == 1.0 ? -mBase : mBase;
        }

    private:
        float mBase;
        float mHalfPeriod;
    };

    /// One output of the three-phase arc wipe (grow, chase, shrink): bind one @c START and
    /// one @c LENGTH built from the same arguments. See @ref MakeArcWipe.
    class ArcWipeProfile : public Modulator
    {
    public:
        typedef enum class Output
        {
            START,
            LENGTH
        } Output;

        /// @param duration  Total wipe time in seconds.
        /// @param startPos  Where the tail begins, in laps; outside [0, 1) it wraps.
        /// @param endPos    Where both ends meet at the end; <= startPos means "around through
        ///                  0", by as many laps as it takes, so equal is a full loop.
        /// @param maxLength Arc length during the chase.
        ArcWipeProfile(Output output, float duration, float startPos, float endPos,
                       float maxLength, EasingFunction::Curve curve)
            : mOutput(output), mDuration(duration), mStartPos(startPos), mCurve(curve)
        {
            // Unwrap endPos forward, so the wipe never reverses.
            float endUnwrapped = endPos;
            if (endUnwrapped <= startPos)
            {
                endUnwrapped += 1.0f + std::floor(startPos - endPos);
            }
            mTotalDist = endUnwrapped - startPos;
            // Clamp to mTotalDist so the wipe does not overshoot endPos; at the clamp the
            // chase vanishes and the wipe is grow-then-shrink.
            mEffMaxLength = std::min(maxLength, mTotalDist);

            // Constant-speed timing at s = (mTotalDist + mEffMaxLength) / duration:
            //   mT1 = mT3 = mEffMaxLength / s ; mT2 = duration - mT1 - mT3.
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

            // Eased on [0, 1] and multiplied back, so t stays in seconds. Bounded by the
            // duration, so a float holds it.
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
            // Kept in [0, 1), the field's documented range; the shaders take the
            // wrap at start + length.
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
