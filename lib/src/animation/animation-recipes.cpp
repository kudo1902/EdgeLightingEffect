#include "animation/animation-recipes.h"
#include "animation/recipe-modulators.h"

namespace EdgeLighting
{
    namespace
    {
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

        FieldIndex itemIndex(size_t item)
        {
            FieldIndex index;
            index.item = static_cast<int>(item);
            return index;
        }

        FieldBoundAnimationPtr segmentRecipe(float duration, float length, float boost, size_t index,
                                             Waveform waveform)
        {
            auto animation = std::make_shared<FieldBoundAnimation>();
            // A slot this adds is lit like the driven one (its position stays
            // at the default 0).
            animation->RequireElements(FieldCollection::SEGMENTS, FieldIndex(), static_cast<int>(index) + 1,
                                       {{FieldId::NEON_RECT_SEGMENT_LENGTH, 0, length},
                                        {FieldId::NEON_RECT_SEGMENT_BOOST, 0, boost}});
            const FieldIndex at = itemIndex(index);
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
                                              EasingFunction::Curve curve)
        {
            FieldBoundAnimationPtr animation = easing(FieldId::NEON_RECT_ARC_LENGTH, itemIndex(0), from, to,
                                                      duration, curve);
            animation->RequireElements(FieldCollection::ARCS, FieldIndex(), 1);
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
        return oscillating(FieldId::NEON_RECT_INTENSITY, duration, min, max, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeIntensityStrobe(float duration, float offIntensity, float onIntensity)
    {
        return oscillating(FieldId::NEON_RECT_INTENSITY, duration, offIntensity, onIntensity, Waveform::SQUARE);
    }

    FieldBoundAnimationPtr MakeIntensityFadeIn(float targetIntensity, float duration, EasingFunction::Curve curve)
    {
        return easing(FieldId::NEON_RECT_INTENSITY, FieldIndex(), 0.0f, targetIntensity, duration, curve);
    }

    FieldBoundAnimationPtr MakeIntensityFadeOut(float startIntensity, float duration, EasingFunction::Curve curve)
    {
        return easing(FieldId::NEON_RECT_INTENSITY, FieldIndex(), startIntensity, 0.0f, duration, curve);
    }

    FieldBoundAnimationPtr MakeGlowRadiusBreath(float duration, float minRadius, float maxRadius)
    {
        return oscillating(FieldId::NEON_RECT_GLOW_RADIUS, duration, minRadius, maxRadius, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeBloomPulse(float duration, float min, float max)
    {
        return oscillating(FieldId::NEON_RECT_BLOOM_STRENGTH, duration, min, max, Waveform::SINE);
    }

    FieldBoundAnimationPtr MakeHueRotationReverse(float baseRate, float duration)
    {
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
        return oscillating(FieldId::NEON_RECT_HUE_ROTATION_RATE, duration, -maxRate, maxRate, Waveform::TRIANGLE);
    }

    FieldBoundAnimationPtr MakeSegmentTravel(float duration, float length, float boost, size_t index)
    {
        return segmentRecipe(duration, length, boost, index, Waveform::SAWTOOTH);
    }

    FieldBoundAnimationPtr MakeSegmentBounce(float duration, float length, float boost, size_t index)
    {
        return segmentRecipe(duration, length, boost, index, Waveform::TRIANGLE);
    }

    FieldBoundAnimationPtr MakeOutlineTracer(float duration, EasingFunction::Curve curve, float maxLength)
    {
        return arcLengthSweep(duration, 0.0f, maxLength, curve);
    }

    FieldBoundAnimationPtr MakeOutlineCollapse(float duration, EasingFunction::Curve curve)
    {
        return arcLengthSweep(duration, 1.0f, 0.0f, curve);
    }

    FieldBoundAnimationPtr MakeArcWipe(float duration, float startPos, float endPos, float maxLength,
                                       EasingFunction::Curve curve)
    {
        auto animation = std::make_shared<FieldBoundAnimation>(duration, PlaybackMode::ONE_SHOT);
        animation->RequireElements(FieldCollection::ARCS, FieldIndex(), 1);
        const FieldIndex first = itemIndex(0);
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
