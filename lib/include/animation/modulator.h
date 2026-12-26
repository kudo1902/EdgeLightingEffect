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
    /// @brief Time -> float signal sources: pure functions of time, with no
    ///        coupling to Config, so they can be shared, tested and composed
    ///        (multiplier, adder, sequence, remap).
    ///
    /// Time is a double, for the @ref Clock's reason: an animation of duration 0
    /// is never wrapped, so its elapsed time is as unbounded as the clock. Each
    /// modulator reduces time in double to the bounded quantity it shapes (a
    /// phase, a local time, an ease's progress) before narrowing to float.
    /// @{

    /// @brief Pure virtual base for all modulators.
    /// @details A Modulator is a callable that maps a time value to a float.
    ///          Subclasses must implement @ref Evaluate.
    class Modulator
    {
    public:
        virtual ~Modulator() = default;

        /// @brief Evaluate the modulator at the given time.
        /// @param time Current clock time in seconds.
        /// @return The modulated value at @p time.
        /// @note Implementations should be pure (no side effects, no state
        ///       advanced by this call).
        virtual float Evaluate(double time) const = 0;

        /// @brief Whether this modulator is @p target or depends on it through
        ///        any input it holds.
        /// @details Walks the inputs, so @ref Sequence::Append can refuse a
        ///          stage that would close a loop (evaluating one never
        ///          returns). The default is right for a leaf, which holds no
        ///          other modulator; a modulator that holds others overrides it
        ///          to ask each of them.
        virtual bool Reaches(const Modulator *target) const { return this == target; }
    };

    /// @brief Shared owning reference to a Modulator.
    using ModulatorPtr = std::shared_ptr<Modulator>;

    /// @brief Always returns the same constant value.
    /// @details Useful as a sentinel, placeholder, or fixed offset in
    ///          compositions.
    class Constant : public Modulator
    {
    public:
        /// @param value The value returned for every time input.
        explicit Constant(float value) : mValue(value) {}
        float Evaluate(double) const override { return mValue; }

    private:
        float mValue;
    };

    /// @brief @p input, or a @ref Constant of @p neutral in place of a null one,
    ///        logged as an error under @p owner's name.
    /// @details For a composite's constructor, which cannot refuse: a missing
    ///          input then leaves the other one's value as it is, rather than
    ///          being dereferenced on the first frame.
    inline ModulatorPtr RequireInput(ModulatorPtr input, float neutral, const char *owner)
    {
        if (input)
        {
            return input;
        }
        LOG_E("%s: null input, a constant %g is used in its place", owner, static_cast<double>(neutral));
        return std::make_shared<Constant>(neutral);
    }

    /// @brief Periodic waveform shapes for @ref Oscillator.
    typedef enum class Waveform
    {
        SINE,     ///< Smooth periodic (default).
        TRIANGLE, ///< Linear up + linear down.
        SQUARE,   ///< Hard on/off - useful for strobes.
        SAWTOOTH  ///< Linear ramp 0->1, snap back.
    } Waveform;

    /// @brief Periodic modulator producing a waveform in [min, max].
    /// @details Output cycles at the given frequency, shaped by the chosen
    ///          @ref Waveform.
    /// @code
    ///     Oscillator pulse(1.0f, 0.3f, 1.0f);              // 1 Hz sine, 0.3..1.0
    ///     Oscillator strobe(4.0f, 0.0f, 1.0f, 0.0f,         // 4 Hz square
    ///                       Waveform::SQUARE);
    /// @endcode
    class Oscillator : public Modulator
    {
    public:
        /// @param frequency Cycles per second (Hz).
        /// @param min       Lower bound of the output range.
        /// @param max       Upper bound of the output range.
        /// @param phase     Initial phase offset in cycles [0, 1).
        /// @param waveform  Shape of the oscillation.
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
            // The cycle's phase, reduced in double and only then narrowed: a
            // float product of an unbounded time has no fractional part left
            // to take.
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

    /// @brief One-shot or looping interpolation shaped by an easing curve.
    /// @details Transitions from @p from to @p to over @p duration seconds.
    ///          Loops back to the start when @p loop is true.
    /// @code
    ///     Ease fadeIn(0.0f, 1.0f, 0.3f, EasingFunction::OutCubic);        // 300 ms fade-in
    ///     Ease wobble(5.0f, 20.0f, 2.0f, EasingFunction::InOutSine, true); // looping 2 s
    /// @endcode
    class Ease : public Modulator
    {
    public:
        /// @param from     Start value at time 0.
        /// @param to       End value after @p duration seconds.
        /// @param duration Length of the transition in seconds.
        /// @param curve    Easing curve that shapes the interpolation.
        /// @param loop     If true, the transition repeats when time exceeds duration.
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

    /// @brief Chain modulators back-to-back in time.
    /// @details Each segment runs for its own duration. When the last segment
    ///          ends, the sequence either loops (default) or holds the final value.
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
        /// @brief Append a modulator segment.
        /// @param mod      The modulator to run during this segment.
        /// @param duration How long the segment lasts in seconds.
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

        /// @brief Enable or disable looping.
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

    /// @brief Product of two modulators.
    /// @details Useful for amplitude-modulating an oscillator with a slow
    ///          envelope (e.g. fade-in x pulse).
    class Multiplier : public Modulator
    {
    public:
        /// @param a First modulator; null counts as 1 (@ref RequireInput).
        /// @param b Second modulator, likewise.
        Multiplier(ModulatorPtr a, ModulatorPtr b)
            : mA(RequireInput(std::move(a), 1.0f, "Multiplier")), mB(RequireInput(std::move(b), 1.0f, "Multiplier")) {}
        float Evaluate(double time) const override { return mA->Evaluate(time) * mB->Evaluate(time); }
        bool Reaches(const Modulator *target) const override { return this == target || mA->Reaches(target) || mB->Reaches(target); }

    private:
        ModulatorPtr mA, mB;
    };

    /// @brief Sum of two modulators.
    /// @details Useful for layering (e.g. base level + sparkle).
    class Adder : public Modulator
    {
    public:
        /// @param a First modulator; null counts as 0 (@ref RequireInput).
        /// @param b Second modulator, likewise.
        Adder(ModulatorPtr a, ModulatorPtr b)
            : mA(RequireInput(std::move(a), 0.0f, "Adder")), mB(RequireInput(std::move(b), 0.0f, "Adder")) {}
        float Evaluate(double time) const override { return mA->Evaluate(time) + mB->Evaluate(time); }
        bool Reaches(const Modulator *target) const override { return this == target || mA->Reaches(target) || mB->Reaches(target); }

    private:
        ModulatorPtr mA, mB;
    };

    /// @brief Rescale a modulator's output into [outMin, outMax].
    /// @details Handy adaptor when you want to use easing curves directly
    ///          without writing an Ease modulator.
    class Remap : public Modulator
    {
    public:
        /// @param inner  Modulator whose [0,1]-ish output to rescale; null counts
        ///               as 0, so the result holds @p outMin (@ref RequireInput).
        /// @param outMin Lower bound of the output range.
        /// @param outMax Upper bound of the output range.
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
