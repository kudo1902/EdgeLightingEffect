#ifndef _EDGE_LIGHTING_MODULATOR_H_
#define _EDGE_LIGHTING_MODULATOR_H_

#include "animation/easing-function.h"
#include "util/constants.h"
#include "util/log-util.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// @defgroup modulators Modulators
    /// Time -> float signal sources: pure functions of time, with no
    /// coupling to Config, so they can be shared, tested and composed
    /// (multiplier, adder, sequence, remap).
    ///
    /// Time is a double, for the @ref Clock's reason: an animation of duration 0
    /// is never wrapped, so its elapsed time is as unbounded as the clock. Each
    /// modulator reduces time in double to the bounded quantity it shapes (a
    /// phase, a local time, an ease's progress) before narrowing to float.
    /// @{

    /// Base of all modulators: maps a time to a float.
    class Modulator
    {
    public:
        virtual ~Modulator() = default;

        /// The value at @p time, in seconds. Implementations are pure: no state is advanced.
        virtual float Evaluate(double time) const = 0;

        /// Whether this modulator is @p target or depends on it through any input, so
        /// @ref Sequence::Append can refuse a loop (evaluating one never returns). A modulator
        /// that holds others overrides this to ask each of them.
        virtual bool Reaches(const Modulator *target) const { return this == target; }
    };

    using ModulatorPtr = std::shared_ptr<Modulator>;

    /// Always returns the same value.
    class Constant : public Modulator
    {
    public:
        explicit Constant(float value) : mValue(value) {}
        float Evaluate(double) const override { return mValue; }

    private:
        float mValue;
    };

    /// @p input, or a @ref Constant of @p neutral in place of a null one,
    /// logged as an error under @p owner's name.
    /// For a composite's constructor, which cannot refuse: a missing
    /// input then leaves the other one's value as it is, rather than
    /// being dereferenced on the first frame.
    inline ModulatorPtr RequireInput(ModulatorPtr input, float neutral, const char *owner)
    {
        if (input)
        {
            return input;
        }
        LOG_E("%s: null input, a constant %g is used in its place", owner, static_cast<double>(neutral));
        return std::make_shared<Constant>(neutral);
    }

    typedef enum class Waveform
    {
        SINE,     ///< Smooth periodic (default).
        TRIANGLE, ///< Linear up + linear down.
        SQUARE,   ///< Hard on/off - useful for strobes.
        SAWTOOTH  ///< Linear ramp 0->1, snap back.
    } Waveform;

    /// Periodic modulator producing a @ref Waveform in [min, max].
    /// @code
    ///     Oscillator pulse(1.0f, 0.3f, 1.0f);              // 1 Hz sine, 0.3..1.0
    ///     Oscillator strobe(4.0f, 0.0f, 1.0f, 0.0f,         // 4 Hz square
    ///                       Waveform::SQUARE);
    /// @endcode
    class Oscillator : public Modulator
    {
    public:
        /// @param frequency Cycles per second (Hz).
        /// @param phase     Initial phase offset in cycles [0, 1).
        Oscillator(float frequency,
                   float min = 0.0f,
                   float max = 1.0f,
                   float phase = 0.0f,
                   Waveform waveform = Waveform::SINE)
            : mFreq(frequency), mMin(min), mMax(max), mPhase(phase), mWave(waveform)
        {
        }

        float Evaluate(double time) const override
        {
            // Reduced in double, then narrowed: a float product of an unbounded time has no
            // fractional part left.
            double cycle = static_cast<double>(mFreq) * time + static_cast<double>(mPhase);
            cycle -= std::floor(cycle);
            float t = static_cast<float>(cycle);
            // Narrowing a value just under 1 can round up to 1.0f.
            t = (t >= 1.0f) ? 0.0f : t;
            float w;
            switch (mWave)
            {
            case Waveform::SINE:
            {
                w = 0.5f + 0.5f * std::sin(t * 2.0f * PI);
                break;
            }
            case Waveform::TRIANGLE:
            {
                w = (t < 0.5f) ? (t * 2.0f) : (2.0f - t * 2.0f);
                break;
            }
            case Waveform::SQUARE:
            {
                w = (t < 0.5f) ? 0.0f : 1.0f;
                break;
            }
            case Waveform::SAWTOOTH:
            default:
            {
                w = t;
                break;
            }
            }
            return mMin + (mMax - mMin) * w;
        }

    private:
        float mFreq;
        float mMin, mMax;
        float mPhase;
        Waveform mWave;
    };

    /// One-shot or looping interpolation from @p from to @p to, shaped by an easing curve.
    /// @code
    ///     Ease fadeIn(0.0f, 1.0f, 0.3f, EasingFunction::OutCubic);        // 300 ms fade-in
    ///     Ease wobble(5.0f, 20.0f, 2.0f, EasingFunction::InOutSine, true); // looping 2 s
    /// @endcode
    class Ease : public Modulator
    {
    public:
        /// @param duration Seconds; 0 or less gives @p to at once.
        /// @param loop     Repeat after @p duration instead of holding @p to.
        Ease(float from,
             float to,
             float duration,
             EasingFunction::Curve curve = EasingFunction::Linear,
             bool loop = false)
            : mFrom(from), mTo(to), mDuration(duration), mCurve(curve), mLoop(loop)
        {
        }

        float Evaluate(double time) const override
        {
            if (mDuration <= 0.0f)
            {
                return mTo;
            }
            double progress = time / static_cast<double>(mDuration);
            if (mLoop)
            {
                progress -= std::floor(progress);
            }
            else
            {
                progress = std::min(1.0, std::max(0.0, progress));
            }
            float t = static_cast<float>(progress);
            // A looping progress just under 1 can narrow to 1.0f: that is the
            // next cycle's start.
            t = (mLoop && t >= 1.0f) ? 0.0f : t;
            float eased = mCurve ? mCurve(t) : t;
            return mFrom + (mTo - mFrom) * eased;
        }

    private:
        float mFrom, mTo;
        float mDuration;
        EasingFunction::Curve mCurve;
        bool mLoop;
    };

    /// Chain modulators back-to-back in time, each for its own duration, then loop (default)
    /// or hold the final value. Empty gives 0.
    /// @code
    ///     auto flash = std::make_shared<Sequence>();
    ///     flash->Append(std::make_shared<Constant>(1.0f), 0.05f);
    ///     flash->Append(std::make_shared<Constant>(0.0f), 0.05f);
    ///     flash->Append(std::make_shared<Constant>(1.0f), 0.05f);
    ///     flash->Append(std::make_shared<Ease>(1.0f, 0.6f, 1.0f, EasingFunction::OutCubic), 1.0f);
    /// @endcode
    class Sequence : public Modulator
    {
    public:
        /// Append a segment lasting @p duration seconds.
        /// @return false, appending nothing and logging an error, for a null
        ///         @p mod, a @p mod that reaches this sequence (itself, or a
        ///         mutual pair, also through a Multiplier / Adder / Remap) or a
        ///         non-finite or negative @p duration.
        bool Append(ModulatorPtr mod, float duration)
        {
            if (!mod)
            {
                LOG_E("Sequence::Append: null stage refused");
                return false;
            }
            if (!std::isfinite(duration) || duration < 0.0f)
            {
                LOG_E("Sequence::Append: duration %f refused (must be finite and not negative)", static_cast<double>(duration));
                return false;
            }
            if (mod->Reaches(this))
            {
                LOG_E("Sequence::Append: stage refused, it contains this sequence (a loop would never finish evaluating)");
                return false;
            }
            mTotalDuration += duration;
            mSegments.push_back({std::move(mod), duration});
            return true;
        }

        bool Reaches(const Modulator *target) const override
        {
            if (this == target)
            {
                return true;
            }
            for (const auto &seg : mSegments)
            {
                if (seg.first->Reaches(target))
                {
                    return true;
                }
            }
            return false;
        }

        void SetLoop(bool loop) { mLoop = loop; }

        float Evaluate(double time) const override
        {
            if (mSegments.empty())
            {
                return 0.0f;
            }
            double t = time;
            if (mLoop && mTotalDuration > 0.0f)
            {
                t = std::fmod(t, static_cast<double>(mTotalDuration));
            }
            for (const auto &seg : mSegments)
            {
                if (t < seg.second)
                {
                    return seg.first->Evaluate(t);
                }
                t -= seg.second;
            }
            return mSegments.back().first->Evaluate(mSegments.back().second);
        }

    private:
        std::vector<std::pair<ModulatorPtr, float>> mSegments;
        float mTotalDuration = 0.0f;
        bool mLoop = true;
    };

    /// Product of two modulators, e.g. fade-in x pulse.
    class Multiplier : public Modulator
    {
    public:
        /// A null input counts as 1 (@ref RequireInput).
        Multiplier(ModulatorPtr a, ModulatorPtr b)
            : mA(RequireInput(std::move(a), 1.0f, "Multiplier")), mB(RequireInput(std::move(b), 1.0f, "Multiplier")) {}
        float Evaluate(double time) const override { return mA->Evaluate(time) * mB->Evaluate(time); }
        bool Reaches(const Modulator *target) const override { return this == target || mA->Reaches(target) || mB->Reaches(target); }

    private:
        ModulatorPtr mA, mB;
    };

    /// Sum of two modulators, e.g. base level + sparkle.
    class Adder : public Modulator
    {
    public:
        /// A null input counts as 0 (@ref RequireInput).
        Adder(ModulatorPtr a, ModulatorPtr b)
            : mA(RequireInput(std::move(a), 0.0f, "Adder")), mB(RequireInput(std::move(b), 0.0f, "Adder")) {}
        float Evaluate(double time) const override { return mA->Evaluate(time) + mB->Evaluate(time); }
        bool Reaches(const Modulator *target) const override { return this == target || mA->Reaches(target) || mB->Reaches(target); }

    private:
        ModulatorPtr mA, mB;
    };

    /// Rescale a modulator's [0,1]-ish output into [outMin, outMax].
    class Remap : public Modulator
    {
    public:
        /// A null @p inner counts as 0, so the result holds @p outMin (@ref RequireInput).
        Remap(ModulatorPtr inner, float outMin, float outMax)
            : mInner(RequireInput(std::move(inner), 0.0f, "Remap")), mMin(outMin), mMax(outMax) {}
        float Evaluate(double time) const override
        {
            float v = mInner->Evaluate(time);
            return mMin + (mMax - mMin) * v;
        }
        bool Reaches(const Modulator *target) const override { return this == target || mInner->Reaches(target); }

    private:
        ModulatorPtr mInner;
        float mMin, mMax;
    };

    /// @}

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_MODULATOR_H_
