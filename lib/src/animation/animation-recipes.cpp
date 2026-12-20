#include "animation/animation-recipes.h"
#include "animation/recipe-modulators.h"
#include "util/log-util.h"

#include <cmath>

namespace EdgeLighting
{
    namespace
    {
        // The default durations of the public recipes (the defaults in
        // animation-recipes.h), used when a caller passes one that cannot be a
        // cycle length.
        constexpr float PULSE_DURATION = 1.0f;
        constexpr float STROBE_DURATION = 0.25f;
        constexpr float FADE_DURATION = 0.4f;
        constexpr float BREATH_DURATION = 2.0f;
        constexpr float BLOOM_PULSE_DURATION = 1.5f;
        constexpr float HUE_REVERSE_DURATION = 8.0f;
        constexpr float HUE_EASE_REVERSE_DURATION = 6.0f;
        constexpr float SEGMENT_TRAVEL_DURATION = 3.0f;
        constexpr float SEGMENT_BOUNCE_DURATION = 4.0f;
        constexpr float ARC_DURATION = 2.0f;

        /// @p duration when it is a positive finite number; else @p fallback, with an
        /// error logged. Every recipe built here installs a rebuild hook that divides
        /// by its duration (an oscillator's frequency is 1 / duration), so a fresh
        /// recipe must never be built with 0, a negative or a non-finite one: that
        /// is an infinite frequency and a NaN in the config (I111).
        float positiveDuration(float duration, float fallback, const char *recipe)
        {
            if (std::isfinite(duration) && duration > 0.0f)
            {
                return duration;
            }
            LOG_E("%s: duration %f is not a positive finite number; using the default %f", recipe,
                  static_cast<double>(duration), static_cast<double>(fallback));
            return fallback;
        }

        // The looping recipes: one channel on an oscillator whose frequency is
        // 1 / duration, retimed by SetDuration.
        FieldBoundAnimationPtr oscillating(FieldId field, float duration, float min, float max,
                                           Waveform waveform)
        {
            auto animation = std::make_shared<FieldBoundAnimation>();
            animation->Bind(field, std::make_shared<Oscillator>(1.0f / duration, min, max, 0.0f, waveform));
            animation->SetDuration(duration);
            animation->SetDurationRebuild([min, max, waveform](FieldBoundAnimation &self, float d)
                                          { self.SetBindingModulator(
                                                0, std::make_shared<Oscillator>(1.0f / d, min, max, 0.0f, waveform)); });
            return animation;
        }

        // The one-shot fades and sweeps: one channel on an ease of the
        // duration, rebuilt with it so the visual keeps pace with the latch.
        FieldBoundAnimationPtr easing(FieldId field, const FieldIndex &index, float from, float to,
                                      float duration, EasingFunction::Curve curve)
        {
            auto animation = std::make_shared<FieldBoundAnimation>(duration, PlaybackMode::ONE_SHOT);
            animation->Bind(field, index, std::make_shared<Ease>(from, to, duration, curve, false));
            animation->SetDurationRebuild([from, to, curve](FieldBoundAnimation &self, float d)
                                          { self.SetBindingModulator(0, std::make_shared<Ease>(from, to, d, curve, false)); });
            return animation;
        }

        // A light is addressed by its id, which rides in FieldIndex::item.
        FieldIndex lightIndex(uint32_t id)
        {
            FieldIndex index;
            index.item = static_cast<int>(id);
            return index;
        }

        FieldBoundAnimationPtr segmentRecipe(float duration, float length, float boost, uint32_t id,
                                             Waveform waveform)
        {
            auto animation = std::make_shared<FieldBoundAnimation>();
            if (id == 0)
            {
                LOG_E("Segment recipe: id 0 is anonymous and names no light; nothing is driven");
                return animation;
            }
            // Only the driven light is added, by id (its position stays at the
            // default 0): a recipe on id 3 no longer lights slots 0 and 1 too.
            animation->RequireLight(FieldCollection::SEGMENTS, id,
                                    {{FieldId::NEON_RECT_SEGMENT_LENGTH, 0, length},
                                     {FieldId::NEON_RECT_SEGMENT_BOOST, 0, boost}});
            const FieldIndex at = lightIndex(id);
            animation->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, at,
                            std::make_shared<Oscillator>(1.0f / duration, 0.0f, 1.0f, 0.0f, waveform));
            animation->Bind(FieldId::NEON_RECT_SEGMENT_LENGTH, at, std::make_shared<Constant>(length));
            animation->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, at, std::make_shared<Constant>(boost));
            animation->SetDuration(duration);
            animation->SetDurationRebuild([waveform](FieldBoundAnimation &self, float d)
                                          { self.SetBindingModulator(
                                                0, std::make_shared<Oscillator>(1.0f / d, 0.0f, 1.0f, 0.0f, waveform)); });
            return animation;
        }

        FieldBoundAnimationPtr arcLengthSweep(float duration, float from, float to,
                                              EasingFunction::Curve curve, uint32_t arcId)
        {
            if (arcId == 0)
            {
                LOG_E("Arc recipe: id 0 is anonymous and names no light; nothing is driven");
                return std::make_shared<FieldBoundAnimation>();
            }
            FieldBoundAnimationPtr animation = easing(FieldId::NEON_RECT_ARC_LENGTH, lightIndex(arcId), from, to,
                                                      duration, curve);
            animation->RequireLight(FieldCollection::ARCS, arcId);
            return animation;
        }

        FieldBoundAnimationPtr curveOf(FieldId field, ModulatorPtr mod, float duration, PlaybackMode mode)
        {
            auto animation = std::make_shared<FieldBoundAnimation>(duration, mode);
            animation->Bind(field, std::move(mod));
            return animation;
        }
    } // namespace

    FieldBoundAnimationPtr MakeIntensityPulse(float duration, float min, float max)
    {
        duration = positiveDuration(duration, PULSE_DURATION, "MakeIntensityPulse");
        return oscillating(FieldId::NEON_RECT_INTENSITY, duration, min, max, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeIntensityStrobe(float duration, float offIntensity, float onIntensity)
    {
        duration = positiveDuration(duration, STROBE_DURATION, "MakeIntensityStrobe");
        return oscillating(FieldId::NEON_RECT_INTENSITY, duration, offIntensity, onIntensity, Waveform::SQUARE);
    }

    FieldBoundAnimationPtr MakeIntensityFadeIn(float targetIntensity, float duration, EasingFunction::Curve curve)
    {
        duration = positiveDuration(duration, FADE_DURATION, "MakeIntensityFadeIn");
        return easing(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 0.0f, targetIntensity, duration, curve);
    }

    FieldBoundAnimationPtr MakeIntensityFadeOut(float startIntensity, float duration, EasingFunction::Curve curve)
    {
        duration = positiveDuration(duration, FADE_DURATION, "MakeIntensityFadeOut");
        return easing(FieldId::NEON_RECT_INTENSITY, FieldIndex(), startIntensity, 0.0f, duration, curve);
    }

    FieldBoundAnimationPtr MakeGlowRadiusBreath(float duration, float minRadius, float maxRadius)
    {
        duration = positiveDuration(duration, BREATH_DURATION, "MakeGlowRadiusBreath");
        return oscillating(FieldId::NEON_RECT_GLOW_RADIUS, duration, minRadius, maxRadius, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeBloomPulse(float duration, float min, float max)
    {
        duration = positiveDuration(duration, BLOOM_PULSE_DURATION, "MakeBloomPulse");
        return oscillating(FieldId::NEON_RECT_BLOOM_STRENGTH, duration, min, max, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeHueRotationReverse(float baseRate, float duration)
    {
        duration = positiveDuration(duration, HUE_REVERSE_DURATION, "MakeHueRotationReverse");
        auto animation = std::make_shared<FieldBoundAnimation>();
        animation->Bind(FieldId::NEON_RECT_HUE_ROTATION_RATE,
                        std::make_shared<AlternatingSign>(baseRate, duration * 0.5f));
        animation->SetDuration(duration);
        animation->SetDurationRebuild([baseRate](FieldBoundAnimation &self, float d)
                                      { self.SetBindingModulator(0, std::make_shared<AlternatingSign>(baseRate, d * 0.5f)); });
        return animation;
    }

    FieldBoundAnimationPtr MakeHueRotationEaseReverse(float maxRate, float duration)
    {
        duration = positiveDuration(duration, HUE_EASE_REVERSE_DURATION, "MakeHueRotationEaseReverse");
        return oscillating(FieldId::NEON_RECT_HUE_ROTATION_RATE, duration, -maxRate, maxRate, Waveform::TRIANGLE);
    }

    FieldBoundAnimationPtr MakeSegmentTravel(float duration, float length, float boost, uint32_t id)
    {
        duration = positiveDuration(duration, SEGMENT_TRAVEL_DURATION, "MakeSegmentTravel");
        return segmentRecipe(duration, length, boost, id, Waveform::SAWTOOTH);
    }

    FieldBoundAnimationPtr MakeSegmentBounce(float duration, float length, float boost, uint32_t id)
    {
        duration = positiveDuration(duration, SEGMENT_BOUNCE_DURATION, "MakeSegmentBounce");
        return segmentRecipe(duration, length, boost, id, Waveform::TRIANGLE);
    }

    FieldBoundAnimationPtr MakeOutlineTracer(float duration, EasingFunction::Curve curve, float maxLength, uint32_t arcId)
    {
        duration = positiveDuration(duration, ARC_DURATION, "MakeOutlineTracer");
        return arcLengthSweep(duration, 0.0f, maxLength, curve, arcId);
    }

    FieldBoundAnimationPtr MakeOutlineCollapse(float duration, EasingFunction::Curve curve, uint32_t arcId)
    {
        duration = positiveDuration(duration, ARC_DURATION, "MakeOutlineCollapse");
        return arcLengthSweep(duration, 1.0f, 0.0f, curve, arcId);
    }

    FieldBoundAnimationPtr MakeArcWipe(float duration, float startPos, float endPos, float maxLength,
                                       EasingFunction::Curve curve, uint32_t arcId)
    {
        duration = positiveDuration(duration, ARC_DURATION, "MakeArcWipe");
        auto animation = std::make_shared<FieldBoundAnimation>(duration, PlaybackMode::ONE_SHOT);
        if (arcId == 0)
        {
            LOG_E("Arc recipe: id 0 is anonymous and names no light; nothing is driven");
            return animation;
        }
        animation->RequireLight(FieldCollection::ARCS, arcId);
        const FieldIndex first = lightIndex(arcId);
        typedef ArcWipeProfile Profile;
        animation->Bind(FieldId::NEON_RECT_ARC_START, first,
                        std::make_shared<Profile>(Profile::Output::START, duration, startPos, endPos, maxLength, curve));
        animation->Bind(FieldId::NEON_RECT_ARC_LENGTH, first,
                        std::make_shared<Profile>(Profile::Output::LENGTH, duration, startPos, endPos, maxLength, curve));
        animation->SetDurationRebuild([startPos, endPos, maxLength, curve](FieldBoundAnimation &self, float d)
                                      {
                                          self.SetBindingModulator(0, std::make_shared<Profile>(Profile::Output::START, d, startPos, endPos, maxLength, curve));
                                          self.SetBindingModulator(1, std::make_shared<Profile>(Profile::Output::LENGTH, d, startPos, endPos, maxLength, curve)); });
        return animation;
    }

    FieldBoundAnimationPtr MakeIntensityCurve(ModulatorPtr mod)
    {
        return curveOf(FieldId::NEON_RECT_INTENSITY, std::move(mod), 0.0f, PlaybackMode::LOOP);
    }

    FieldBoundAnimationPtr MakeIntensityCurve(ModulatorPtr mod, float duration)
    {
        return curveOf(FieldId::NEON_RECT_INTENSITY, std::move(mod), duration, PlaybackMode::ONE_SHOT);
    }

    FieldBoundAnimationPtr MakeGlowRadiusCurve(ModulatorPtr mod)
    {
        return curveOf(FieldId::NEON_RECT_GLOW_RADIUS, std::move(mod), 0.0f, PlaybackMode::LOOP);
    }

    FieldBoundAnimationPtr MakeGlowRadiusCurve(ModulatorPtr mod, float duration)
    {
        return curveOf(FieldId::NEON_RECT_GLOW_RADIUS, std::move(mod), duration, PlaybackMode::ONE_SHOT);
    }

    FieldBoundAnimationPtr MakeBloomStrengthCurve(ModulatorPtr mod)
    {
        return curveOf(FieldId::NEON_RECT_BLOOM_STRENGTH, std::move(mod), 0.0f, PlaybackMode::LOOP);
    }

    FieldBoundAnimationPtr MakeBloomStrengthCurve(ModulatorPtr mod, float duration)
    {
        return curveOf(FieldId::NEON_RECT_BLOOM_STRENGTH, std::move(mod), duration, PlaybackMode::ONE_SHOT);
    }

    FieldBoundAnimationPtr MakeHueRotationRateCurve(ModulatorPtr mod)
    {
        return curveOf(FieldId::NEON_RECT_HUE_ROTATION_RATE, std::move(mod), 0.0f, PlaybackMode::LOOP);
    }

    FieldBoundAnimationPtr MakeHueRotationRateCurve(ModulatorPtr mod, float duration)
    {
        return curveOf(FieldId::NEON_RECT_HUE_ROTATION_RATE, std::move(mod), duration, PlaybackMode::ONE_SHOT);
    }

} // namespace EdgeLighting
